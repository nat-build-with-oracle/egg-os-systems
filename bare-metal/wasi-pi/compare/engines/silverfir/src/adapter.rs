// Silverfir-nano behind engine.h
#![no_std]
#![allow(non_upper_case_globals, static_mut_refs)]
extern crate alloc;

use alloc::{boxed::Box, vec::Vec};
use core::alloc::{GlobalAlloc, Layout};
use core::ffi::{CStr, c_char, c_int, c_void};
use core::fmt::Write;
use sf_nano_core::value_type::{RefType, ValueType};
use sf_nano_core::{Config, Engine, FunctionType, Import, Instance, RefValue, Value, WasmError};

#[repr(C)]
pub struct CValue { kind: u32, null: u32, bits: [u64; 2] }
#[repr(C)]
pub struct HostFunction { module: *const c_char, name: *const c_char, kind: *const c_char }
unsafe extern "C" {
    static host_functions: [HostFunction; 0];
    static host_functions_count: c_int;
    fn host_call(number: c_int, memory: *mut u8, size: usize, slots: *mut u64) -> bool;
    fn malloc(n: usize) -> *mut u8;
    fn calloc(n: usize, m: usize) -> *mut u8;
    fn realloc(p: *mut u8, n: usize) -> *mut u8;
    fn memalign(to: usize, n: usize) -> *mut u8;
    fn free(p: *mut u8);
    fn puts(s: *const c_char) -> c_int;
    fn abort() -> !;
}

// ---- what Rust wants without an operating system

struct Heap;
unsafe impl GlobalAlloc for Heap {
    unsafe fn alloc(&self, l: Layout) -> *mut u8 { unsafe { if l.align() <= 16 { malloc(l.size()) } else { memalign(l.align(), l.size()) } } }
    unsafe fn alloc_zeroed(&self, l: Layout) -> *mut u8 {
        unsafe {
            if l.align() <= 16 { return calloc(l.size(), 1) }
            let p = self.alloc(l);
            if !p.is_null() { p.write_bytes(0, l.size()) }
            p
        }
    }
    unsafe fn dealloc(&self, p: *mut u8, _: Layout) { unsafe { free(p) } }
    unsafe fn realloc(&self, p: *mut u8, l: Layout, n: usize) -> *mut u8 {
        unsafe {
            if l.align() <= 16 { return realloc(p, n) }
            let q = self.alloc(Layout::from_size_align_unchecked(n, l.align()));
            if !q.is_null() { q.copy_from_nonoverlapping(p, l.size().min(n)); free(p) }
            q
        }
    }
}
#[global_allocator]
static heap: Heap = Heap;

#[panic_handler]
fn panic(why: &core::panic::PanicInfo) -> ! {
    unsafe { puts(say(format_args!("panic: {why}"))); abort() }
}

// ---- what the compiler wants: memory for the code that it makes

#[cfg(feature = "jit")]
mod code {
    use super::*;
    unsafe extern "C" { fn __clear_cache(from: *mut u8, to: *mut u8); }
    #[unsafe(no_mangle)]
    extern "C" fn sf_os_alloc_executable(n: usize) -> *mut u8 { unsafe { memalign(4096, n) } }
    #[unsafe(no_mangle)]
    extern "C" fn sf_os_free_executable(p: *mut u8, _: usize) { unsafe { free(p) } }
    #[unsafe(no_mangle)]
    extern "C" fn sf_os_begin_write_executable(_: *mut u8, _: usize) {}
    // Called once for a module, when all of its code is there
    #[unsafe(no_mangle)]
    extern "C" fn sf_os_finish_write_executable(p: *mut u8, _: usize, from: usize, n: usize) {
        unsafe { __clear_cache(p.add(from), p.add(from + n)) }
    }
}

// ---- engine.h

#[cfg(feature = "jit")]
#[unsafe(no_mangle)]
pub static engine_name: [u8; 52] = *b"Silverfir-nano 0.7.0 (d3e4edec), compiles on the Pi\0";
#[cfg(not(any(feature = "jit", feature = "stop")))]
#[unsafe(no_mangle)]
pub static engine_name: [u8; 45] = *b"Silverfir-nano 0.7.0 (d3e4edec), interpreter\0";
#[cfg(feature = "stop")]
#[unsafe(no_mangle)]
pub static engine_name: [u8; 70] = *b"Silverfir-nano 0.7.0 (d3e4edec), interpreter, stopped by an interrupt\0";

static mut memory_limit: usize = 0;
static mut said: [u8; 240] = [0; 240];

struct Said(usize);
impl Write for Said {
    fn write_str(&mut self, s: &str) -> core::fmt::Result {
        for b in s.bytes() { if self.0 < 239 { unsafe { said[self.0] = b } self.0 += 1 } }
        Ok(())
    }
}
fn say(what: core::fmt::Arguments) -> *const c_char {
    let mut to = Said(0);
    let _ = to.write_fmt(what);
    unsafe { said[to.0] = 0; &raw const said as *const c_char }
}
fn wrong(e: WasmError) -> *const c_char { if e.is_exit() { c"proc_exit".as_ptr() } else { say(format_args!("{e}")) } }

// Nothing in it ends a program from outside: that is what stop.patch is for. The limit of the memory works
#[unsafe(no_mangle)]
extern "C" fn engine_limits(work: u64, memory: usize) -> bool {
    unsafe { memory_limit = memory }
    #[cfg(feature = "stop")]
    clock::begin(work);
    work == 0 || cfg!(feature = "stop")
}

// With stop.patch: a clock rings when the time of the program is over, in the middle of anything, and all that it does is sf_stop. Another core could do that as well
#[cfg(feature = "stop")]
mod clock {
    use core::arch::{asm, global_asm};
    global_asm!(include_str!("clock.S"), options(raw));
    unsafe extern "C" { static clock_vectors: u8; fn sf_stop(); fn sf_stop_forget(); }
    #[unsafe(no_mangle)]
    static mut clock_before: u64 = 0;
    static mut limit: u64 = 0;                                 // ticks for a program. 0: none
    static mut left: u64 = 0;
    fn gic(at: usize) -> *mut u32 { (0x0800_0000 + at) as *mut u32 }                         // the interrupts of QEMU's machine "virt"

    #[unsafe(no_mangle)]
    extern "C" fn clock_rang() {
        unsafe { let which = gic(0x1000c).read_volatile(); asm!("msr cntv_ctl_el0, xzr", "isb"); gic(0x10010).write_volatile(which); sf_stop() }
    }
    // A unit of work is 10 ns, which are 10 instructions here
    pub fn begin(work: u64) {
        unsafe {
            let hz: u64; asm!("mrs {}, cntfrq_el0", out(reg) hz);
            limit = (work as u128 * hz as u128 / 100_000_000).clamp((work != 0) as u128, 1 << 62) as u64;
            if clock_before != 0 { return }
            asm!("mrs {}, vbar_el1", out(reg) clock_before);
            asm!("msr vbar_el1, {}", "isb", in(reg) &raw const clock_vectors);
            for (at, v) in [(0x100, 1 << 27), (0x10004, 0xff), (0x10000, 1), (0, 1)] { gic(at).write_volatile(v) }
        }
    }
    pub fn runs<T>(f: impl FnOnce() -> T) -> T {
        unsafe {
            if limit == 0 { return f() }
            asm!("mrs {t}, cntvct_el0", "add {t}, {t}, {n}", "msr cntv_cval_el0, {t}", "msr cntv_ctl_el0, {one}", "isb", "msr daifclr, #2", t = out(reg) _, n = in(reg) left, one = in(reg) 1u64);
            let it = f();
            let (at, now): (u64, u64);
            asm!("msr daifset, #2", "mrs {}, cntv_cval_el0", "mrs {}, cntvct_el0", "msr cntv_ctl_el0, xzr", "isb", out(reg) at, out(reg) now);
            left = at.saturating_sub(now);                     // for the next call
            it
        }
    }
    // Before a program is opened
    pub fn forget() { unsafe { sf_stop_forget(); left = limit } }
}
#[cfg(not(feature = "stop"))]
mod clock {
    pub fn runs<T>(f: impl FnOnce() -> T) -> T { f() }
    pub fn forget() {}
}

fn type_of(letter: u8) -> ValueType {
    match letter { b'i' => ValueType::I32, b'I' => ValueType::I64, b'f' => ValueType::F32, _ => ValueType::F64 }
}
fn import(number: usize) -> Import {
    let (module, name, kind) = unsafe {
        let f = &*(&raw const host_functions as *const HostFunction).add(number);
        (CStr::from_ptr(f.module).to_str().unwrap(), CStr::from_ptr(f.name).to_str().unwrap(), CStr::from_ptr(f.kind).to_bytes())
    };
    let answer = if kind[0] == b'v' { None } else { Some(type_of(kind[0])) };
    let kinds = kind[2..].iter().take_while(|&&c| c != b')').map(|&c| type_of(c)).collect();
    Import::func_typed(module, name, move |caller, args, results| {
        let mut slots = [0u64; 10];
        for (slot, arg) in slots.iter_mut().zip(args) {
            *slot = match *arg { Value::I32(v) => v as u32 as u64, Value::I64(v) => v as u64, Value::F32(v) => v.to_bits() as u64, Value::F64(v) => v.to_bits(), _ => 0 }
        }
        let (memory, size) = caller.memory_mut().map_or((core::ptr::null_mut(), 0), |m| (m.as_mut_ptr(), m.len()));
        if !unsafe { host_call(number as c_int, memory, size, slots.as_mut_ptr()) } { return Err(WasmError::exit_with_code(0)) }
        if let Some(to) = results.first_mut() {
            *to = match answer { Some(ValueType::I32) => Value::I32(slots[0] as i32), Some(ValueType::I64) => Value::I64(slots[0] as i64),
                                 Some(ValueType::F32) => Value::F32(f32::from_bits(slots[0] as u32)), _ => Value::F64(f64::from_bits(slots[0])) }
        }
        Ok(())
    }, FunctionType::new(kinds, answer.into_iter().collect()))
}

#[unsafe(no_mangle)]
unsafe extern "C" fn engine_open(module: *mut *mut c_void, wasm: *const u8, n: usize) -> *const c_char {
    let pages = unsafe { if memory_limit == 0 { 65536 } else { memory_limit >> 16 } };
    let imports: Vec<Import> = (0..unsafe { host_functions_count } as usize).map(import).collect();
    // The memory for the code of a module cannot grow. The programs here need 3 to 4 times the bytes of the module. If it was not enough: again, with more
    let mut arena = (n * 8 + (64 << 10)).next_multiple_of(4096);
    loop {
        let config = Config::new().wasm_memory_max_pages(pages as u32).wasm_stack_bytes(1 << 20).compiler_ram_budget_bytes(u32::MAX).code_arena_bytes(arena);
        let engine = match Engine::new(config) { Ok(it) => it, Err(e) => return say(format_args!("{e}")) };
        clock::forget();
        match clock::runs(|| Instance::new(&engine, unsafe { core::slice::from_raw_parts(wasm, n) }, &imports)) {
            Ok(it) => { unsafe { *module = Box::into_raw(Box::new(it)) as *mut c_void } return core::ptr::null() }
            Err(e) if arena < 64 << 20 && alloc::format!("{e}").contains("arena exhausted") => arena *= 4,
            Err(e) => return wrong(e),
        }
    }
}

const I32: u32 = 0x7f; const I64: u32 = 0x7e; const F32: u32 = 0x7d; const F64: u32 = 0x7c; const V128: u32 = 0x7b; const FUNCREF: u32 = 0x70; const EXTERNREF: u32 = 0x6f;
fn from_c(v: &CValue) -> Value {
    let two = || { let mut b = [0; 16]; b[..8].copy_from_slice(&v.bits[0].to_le_bytes()); b[8..].copy_from_slice(&v.bits[1].to_le_bytes()); b };
    match v.kind {
        I32 => Value::I32(v.bits[0] as i32), I64 => Value::I64(v.bits[0] as i64), F32 => Value::F32(f32::from_bits(v.bits[0] as u32)), F64 => Value::F64(f64::from_bits(v.bits[0])),
        V128 => Value::V128(two()),
        EXTERNREF => Value::Ref(if v.null != 0 { RefValue::null() } else { RefValue::externref(v.bits[0] as usize) }, RefType::externref()),
        _ => Value::Ref(RefValue::null(), RefType::funcref()),
    }
}
fn to_c(v: &Value) -> CValue {
    let one = |kind, bits| CValue { kind, null: 0, bits: [bits, 0] };
    match *v {
        Value::I32(v) => one(I32, v as u32 as u64), Value::I64(v) => one(I64, v as u64), Value::F32(v) => one(F32, v.to_bits() as u64), Value::F64(v) => one(F64, v.to_bits()),
        Value::V128(b) => CValue { kind: V128, null: 0, bits: [u64::from_le_bytes(b[..8].try_into().unwrap()), u64::from_le_bytes(b[8..].try_into().unwrap())] },
        Value::Ref(r, t) => CValue { kind: if t.is_externref() { EXTERNREF } else if t.is_funcref() { FUNCREF } else { 0 }, null: r.is_null() as u32, bits: [r.host_id().unwrap_or(0) as u64, 0] },
        Value::Unknown => one(0, 0),
    }
}
unsafe fn name<'a>(s: *const c_char) -> &'a str { unsafe { CStr::from_ptr(s) }.to_str().unwrap_or("") }

#[unsafe(no_mangle)]
unsafe extern "C" fn engine_call(module: *mut c_void, called: *const c_char, args: *const CValue, count: c_int, results: *mut CValue, results_count: *mut c_int) -> *const c_char {
    let it = unsafe { &mut *(module as *mut Instance) };
    let Some(f) = it.get_func(unsafe { name(called) }) else { return c"no function".as_ptr() };
    if f.arity().0 != count as usize { return c"no function with so many arguments".as_ptr() }
    let args: Vec<Value> = (0..count as usize).map(|i| from_c(unsafe { &*args.add(i) })).collect();
    let mut answers = [Value::Unknown; 16];
    let Some(answers) = answers.get_mut(..f.arity().1) else { return c"too many results".as_ptr() };
    if let Err(e) = clock::runs(|| it.call(&f, &args, answers)) { return wrong(e) }
    for (i, v) in answers.iter().enumerate() { unsafe { results.add(i).write(to_c(v)) } }
    unsafe { *results_count = answers.len() as c_int }
    core::ptr::null()
}

#[unsafe(no_mangle)]
unsafe extern "C" fn engine_global(module: *mut c_void, called: *const c_char, result: *mut CValue) -> *const c_char {
    match unsafe { (*(module as *mut Instance)).get_global(name(called)) } {
        Ok(Some(v)) => { unsafe { result.write(to_c(&v)) } core::ptr::null() }
        Ok(None) => c"no global".as_ptr(),
        Err(e) => wrong(e),
    }
}

#[unsafe(no_mangle)]
unsafe extern "C" fn engine_memory(module: *mut c_void, n: *mut usize) -> *mut u8 {
    unsafe {
        *n = 0;
        let Ok(mut it) = (*(module as *mut Instance)).memory_mut() else { return core::ptr::null_mut() };
        *n = it.len();
        it.as_mut_ptr()
    }
}

#[unsafe(no_mangle)]
unsafe extern "C" fn engine_close(module: *mut c_void) { drop(unsafe { Box::from_raw(module as *mut Instance) }) }
