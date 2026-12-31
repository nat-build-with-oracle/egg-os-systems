//! wasmi behind engine.h
#![no_std]
extern crate alloc;

use alloc::{boxed::Box, vec::Vec};
use core::alloc::{GlobalAlloc, Layout};
use core::ffi::{CStr, c_char, c_int};
use core::fmt::{self, Write};
use core::{ptr, slice};
use wasmi::errors::{LimiterError, MemoryError, TableError};
use wasmi::{
    Caller, Config, Engine, Error, Extern, ExternRef, F32, F64, Func, FuncType, Instance, Memory, Module, Nullable, ResourceLimiter, Store, TrapCode, V128, Val, ValType,
};

// ---- what Rust wants from below

unsafe extern "C" {
    fn malloc(n: usize) -> *mut u8;
    fn calloc(count: usize, n: usize) -> *mut u8;
    fn realloc(p: *mut u8, n: usize) -> *mut u8;
    fn memalign(to: usize, n: usize) -> *mut u8;
    fn free(p: *mut u8);
    fn write(fd: c_int, from: *const u8, n: usize) -> isize;
    fn abort() -> !;
}

struct Heap;
const ALIGNED: usize = 16;                                     // what malloc gives by itself

unsafe impl GlobalAlloc for Heap {
    unsafe fn alloc(&self, l: Layout) -> *mut u8 { unsafe { if l.align() <= ALIGNED { malloc(l.size()) } else { memalign(l.align(), l.size()) } } }
    unsafe fn dealloc(&self, p: *mut u8, _: Layout) { unsafe { free(p) } }
    unsafe fn alloc_zeroed(&self, l: Layout) -> *mut u8 {
        if l.align() <= ALIGNED { return unsafe { calloc(1, l.size()) } }
        let p = unsafe { self.alloc(l) };
        if !p.is_null() { unsafe { p.write_bytes(0, l.size()) } }
        p
    }
    unsafe fn realloc(&self, p: *mut u8, l: Layout, n: usize) -> *mut u8 {
        if l.align() <= ALIGNED { return unsafe { realloc(p, n) } }
        let q = unsafe { memalign(l.align(), n) };
        if !q.is_null() { unsafe { ptr::copy_nonoverlapping(p, q, l.size().min(n)); free(p) } }
        q
    }
}
#[global_allocator]
static HEAP: Heap = Heap;

struct Console;
impl Write for Console {
    fn write_str(&mut self, s: &str) -> fmt::Result { unsafe { write(2, s.as_ptr(), s.len()) }; Ok(()) }
}
#[panic_handler]
fn panic(why: &core::panic::PanicInfo) -> ! {
    let _ = writeln!(Console, "\n{why}");
    unsafe { abort() }
}

// ---- a clock that stops a program

// With stop.patch wasmi looks at a flag instead of counting. Here the interrupt of a clock sets it; another core would do the same
#[cfg(feature = "stop")]
mod clock {
    use core::arch::{asm, global_asm};
    use core::sync::atomic::{AtomicBool, Ordering};

    pub static RANG: AtomicBool = AtomicBool::new(false);
    static mut BEFORE: u64 = 0;
    unsafe extern "C" { static clock_vectors: [u8; 0]; }

    // The exceptions as start.S has them, but for the interrupt
    global_asm!(r#"
        .globl clock_vectors
        .balign 2048
clock_vectors:
        .irp at, 0, 0x80, 0x100, 0x180, 0x200, 0x280, 0x300, 0x380, 0x400, 0x480, 0x500, 0x580, 0x600, 0x680, 0x700, 0x780
        .balign 128
        .if \at - 0x280
        ldr x4, ={before}
        ldr x4, [x4]
        add x4, x4, #\at
        br x4
        .else
        stp x0, x1, [sp, #-16]!
        msr cntv_ctl_el0, xzr
        mov x0, #0x08010000
        ldr w1, [x0, #0xc]
        str w1, [x0, #0x10]
        ldr x0, ={rang}
        mov w1, #1
        strb w1, [x0]
        ldp x0, x1, [sp], #16
        eret
        .endif
        .endr
        .ltorg
    "#, before = sym BEFORE, rang = sym RANG);

    pub fn prepare() {
        let set = |at: usize, to: u32| unsafe { ((0x0800_0000 + at) as *mut u32).write_volatile(to) };
        unsafe {
            if BEFORE != 0 { return }
            let before: u64;
            asm!("mrs {}, vbar_el1", out(reg) before);
            BEFORE = before;
            asm!("msr vbar_el1, {}", "isb", in(reg) &raw const clock_vectors);
        }
        set(0x100, 1 << 27); set(0x10004, 0xff); set(0x10000, 1); set(0, 1); // the interrupts of QEMU's machine "virt"
    }
    /// How long so much work may take: 10 ns for each, or 10 instructions here. 0: no end
    pub fn time(work: u64) -> u64 {
        let hz: u64;
        unsafe { asm!("mrs {}, cntfrq_el0", out(reg) hz) }
        if work == 0 || work >= 1 << 36 { 0 } else { (work * hz / 100_000_000).max(1) }
    }
    pub fn on(left: u64) {
        RANG.store(false, Ordering::Relaxed);
        if left == 0 { return }
        unsafe { asm!("mrs {t}, cntvct_el0", "add {t}, {t}, {left}", "msr cntv_cval_el0, {t}", "msr cntv_ctl_el0, {one}", "isb", "msr daifclr, #2", t = out(reg) _, left = in(reg) left, one = in(reg) 1u64) }
    }
    /// What is left for the next call
    pub fn off(before: u64) -> u64 {
        if before == 0 { return 0 }
        let left: i64;
        unsafe { asm!("msr daifset, #2", "mrs {left}, cntv_cval_el0", "mrs {t}, cntvct_el0", "sub {left}, {left}, {t}", "msr cntv_ctl_el0, xzr", "isb", t = out(reg) _, left = out(reg) left) }
        left.max(1) as u64
    }
    pub fn rang() -> bool { RANG.load(Ordering::Relaxed) }
}
#[cfg(not(feature = "stop"))]
mod clock {
    pub fn prepare() {}
    pub fn time(_: u64) -> u64 { 0 }
    pub fn on(_: u64) {}
    pub fn off(_: u64) -> u64 { 0 }
    pub fn rang() -> bool { false }
}

// ---- engine.h

#[repr(C)]
#[derive(Clone, Copy)]
union Bits { i32: u32, i64: u64, v128: [u8; 16] }
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Value { kind: u32, null: u32, bits: Bits }
#[repr(C)]
pub struct HostFunction { module: *const c_char, name: *const c_char, kind: *const c_char }
const HOST_EXIT: &CStr = c"proc_exit";
unsafe extern "C" {
    static host_functions: [HostFunction; 0];
    static host_functions_count: c_int;
    static host_exit_code: c_int;
    fn host_call(number: c_int, memory: *mut u8, size: usize, slots: *mut u64) -> bool;
}

const NAME: &str = concat!("wasmi 2.0.6 (73043945), ", env!("WAY"), "\0");
#[unsafe(no_mangle)]
pub static engine_name: [u8; NAME.len()] = {
    let (mut a, mut i) = ([0; NAME.len()], 0);
    while i < a.len() { a[i] = NAME.as_bytes()[i]; i += 1 }
    a
};

/// The bytes that all memories and tables of a program may still get together. The limit that wasmi brings counts each memory by itself
pub struct Limit { left: usize, last: usize }
impl Limit {
    fn take(&mut self, now: usize, then: usize) -> Result<bool, LimiterError> {
        self.last = then.saturating_sub(now);
        let fits = self.last <= self.left;
        if fits { self.left -= self.last }
        Ok(fits)
    }
    fn back(&mut self) -> Result<(), LimiterError> { self.left += self.last; Ok(()) }
}
impl ResourceLimiter for Limit {
    fn memory_growing(&mut self, now: usize, then: usize, _: Option<usize>) -> Result<bool, LimiterError> { self.take(now, then) }
    fn memory_grow_failed(&mut self, _: &MemoryError) -> Result<(), LimiterError> { self.back() }
    fn table_growing(&mut self, now: usize, then: usize, _: Option<usize>) -> Result<bool, LimiterError> { self.take(now * 4, then.saturating_mul(4)) }
    fn table_grow_failed(&mut self, _: &TableError) -> Result<(), LimiterError> { self.back() }
    fn instances(&self) -> usize { usize::MAX }
    fn tables(&self) -> usize { usize::MAX }
    fn memories(&self) -> usize { usize::MAX }
}

pub struct Data { limit: Limit, memory: Option<Memory> }
pub struct Open { store: Store<Data>, instance: Instance, left: u64 }

// What went wrong, for C. There is only one processor and one program here, so there is only one such text
struct Text { at: [u8; 256], n: usize }
static mut TEXT: Text = Text { at: [0; 256], n: 0 };
impl Write for Text {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        let n = s.len().min(self.at.len() - 1 - self.n);
        self.at[self.n..self.n + n].copy_from_slice(&s.as_bytes()[..n]);
        self.n += n;
        Ok(())
    }
}
fn say(what: impl fmt::Display) -> *const c_char {
    let text = unsafe { &mut *&raw mut TEXT };
    *text = Text { at: [0; 256], n: 0 };
    let _ = write!(text, "{what}");
    text.at.as_ptr().cast()
}
fn wrong(e: Error) -> *const c_char {
    if e.i32_exit_status().is_some() { return HOST_EXIT.as_ptr() }
    if e.as_trap_code() == Some(TrapCode::OutOfFuel) && clock::rang() { c"stopped by the clock".as_ptr() } else { say(e) }
}

static mut WORK: u64 = 0;
static mut MEMORY: usize = 0;
#[unsafe(no_mangle)]
pub extern "C" fn engine_limits(work: u64, memory: usize) -> bool { unsafe { WORK = work; MEMORY = memory }; clock::prepare(); true }

fn kind(c: u8) -> ValType { match c { b'i' => ValType::I32, b'I' => ValType::I64, b'f' => ValType::F32, _ => ValType::F64 } }

fn host(mut caller: Caller<'_, Data>, number: usize, args: &[Val], results: &mut [Val]) -> Result<(), Error> {
    let mut slots = [0u64; 10];
    for (slot, v) in slots.iter_mut().zip(args) {
        *slot = match v { Val::I32(x) => *x as u32 as u64, Val::I64(x) => *x as u64, Val::F32(x) => x.to_bits() as u64, Val::F64(x) => x.to_bits(), _ => 0 };
    }
    if caller.data().memory.is_none() {                        // only a start function comes here more than once
        caller.data_mut().memory = caller.get_export("memory").and_then(Extern::into_memory);
    }
    let (at, size) = match caller.data().memory {
        Some(m) => { let all = m.data_mut(&mut caller); (all.as_mut_ptr(), all.len()) }
        None => (ptr::null_mut(), 0),
    };
    if !unsafe { host_call(number as c_int, at, size, slots.as_mut_ptr()) } { return Err(Error::i32_exit(unsafe { host_exit_code })) }
    if let [result] = results {
        *result = match result.ty() {
            ValType::I32 => Val::I32(slots[0] as i32), ValType::I64 => Val::I64(slots[0] as i64), ValType::F32 => Val::F32(F32::from_bits(slots[0] as u32)), _ => Val::F64(F64::from_bits(slots[0])),
        };
    }
    Ok(())
}

fn open(wasm: &[u8]) -> Result<Open, Error> {
    let (work, memory) = unsafe { (WORK, MEMORY) };
    let engine = Engine::new(Config::default().consume_fuel(work != 0).ignore_custom_sections(true));
    let module = Module::new(&engine, wasm)?;
    let mut store = Store::new(&engine, Data { limit: Limit { left: if memory != 0 { memory } else { usize::MAX }, last: 0 }, memory: None });
    store.limiter(|data| &mut data.limit);
    if work != 0 { store.set_fuel(if cfg!(feature = "stop") { u64::MAX } else { work })? }
    #[cfg(feature = "stop")]
    store.set_stop(&clock::RANG);
    let all = unsafe { slice::from_raw_parts((&raw const host_functions).cast::<HostFunction>(), host_functions_count as usize) };
    let text = |s| unsafe { CStr::from_ptr(s) }.to_bytes();
    let mut links = Vec::new();
    for import in module.imports() {
        let it = all.iter().position(|f| text(f.module) == import.module().as_bytes() && text(f.name) == import.name().as_bytes());
        let Some(number) = it else { return Err(Error::new(alloc::format!("nothing here to import: {}.{}", import.module(), import.name()))) };
        let t = text(all[number].kind);                        // "i(iIfF)"
        let ty = FuncType::new(t[2..t.len() - 1].iter().map(|c| kind(*c)), (t[0] != b'v').then(|| kind(t[0])));
        links.push(Extern::Func(Func::new(&mut store, ty, move |caller, args, results| host(caller, number, args, results))));
    }
    let time = clock::time(work);
    clock::on(time);
    let instance = Instance::new(&mut store, &module, &links);
    let left = clock::off(time);
    Ok(Open { store, instance: instance?, left })
}

/// # Safety
/// As engine.h says
#[unsafe(no_mangle)]
pub unsafe extern "C" fn engine_open(module: *mut *mut Open, wasm: *const u8, n: usize) -> *const c_char {
    match open(unsafe { slice::from_raw_parts(wasm, n) }) {
        Ok(o) => { unsafe { *module = Box::into_raw(Box::new(o)) }; ptr::null() }
        Err(e) => { unsafe { *module = ptr::null_mut() }; wrong(e) }
    }
}

fn from_c(store: &mut Store<Data>, v: &Value) -> Val {
    unsafe {
        match v.kind {
            0x7f => Val::I32(v.bits.i32 as i32),
            0x7e => Val::I64(v.bits.i64 as i64),
            0x7d => Val::F32(F32::from_bits(v.bits.i32)),
            0x7c => Val::F64(F64::from_bits(v.bits.i64)),
            0x7b => Val::V128(V128::from(u128::from_le_bytes(v.bits.v128))),
            0x6f if v.null == 0 => Val::ExternRef(Nullable::Val(ExternRef::new(store, v.bits.i64))),
            0x6f => Val::ExternRef(Nullable::Null),
            _ => Val::FuncRef(Nullable::Null),
        }
    }
}
fn to_c(store: &Store<Data>, v: &Val) -> Value {
    let (kind, null, v128) = match v {
        Val::I32(x) => (0x7f, 0, *x as u32 as u128),
        Val::I64(x) => (0x7e, 0, *x as u64 as u128),
        Val::F32(x) => (0x7d, 0, x.to_bits() as u128),
        Val::F64(x) => (0x7c, 0, x.to_bits() as u128),
        Val::V128(x) => (0x7b, 0, x.as_u128()),
        Val::FuncRef(x) => (0x70, x.is_null() as u32, 0),
        Val::ExternRef(Nullable::Null) => (0x6f, 1, 0),
        Val::ExternRef(Nullable::Val(x)) => (0x6f, 0, x.data(store).downcast_ref::<u64>().map_or(0, |n| *n as u128)),
    };
    Value { kind, null, bits: Bits { v128: v128.to_le_bytes() } }
}

/// # Safety
/// As engine.h says
#[unsafe(no_mangle)]
pub unsafe extern "C" fn engine_call(module: *mut Open, name: *const c_char, args: *const Value, count: c_int, results: *mut Value, results_count: *mut c_int) -> *const c_char {
    let Open { store, instance, left } = unsafe { &mut *module };
    let Some(f) = unsafe { CStr::from_ptr(name) }.to_str().ok().and_then(|name| instance.get_func(&*store, name)) else { return c"no function".as_ptr() };
    let ty = f.ty(&*store);
    if ty.params().len() != count as usize { return c"no function with so many arguments".as_ptr() }
    let args = if count == 0 { &[] } else { unsafe { slice::from_raw_parts(args, count as usize) } };
    let args: Vec<Val> = args.iter().map(|v| from_c(store, v)).collect();
    let mut back: Vec<Val> = ty.results().iter().map(|t| Val::default_for_ty(*t)).collect();
    if back.len() > 16 { return c"too many results".as_ptr() }
    clock::on(*left);
    let end = f.call(&mut *store, &args, &mut back);
    *left = clock::off(*left);
    if let Err(e) = end { return wrong(e) }
    for (i, v) in back.iter().enumerate() { unsafe { results.add(i).write(to_c(store, v)) } }
    unsafe { *results_count = back.len() as c_int };
    ptr::null()
}

/// # Safety
/// As engine.h says
#[unsafe(no_mangle)]
pub unsafe extern "C" fn engine_global(module: *mut Open, name: *const c_char, result: *mut Value) -> *const c_char {
    let Open { store, instance, .. } = unsafe { &*module };
    let Some(g) = unsafe { CStr::from_ptr(name) }.to_str().ok().and_then(|name| instance.get_global(store, name)) else { return c"no global".as_ptr() };
    unsafe { result.write(to_c(store, &g.get(store))) };
    ptr::null()
}

/// # Safety
/// As engine.h says
#[unsafe(no_mangle)]
pub unsafe extern "C" fn engine_memory(module: *mut Open, n: *mut usize) -> *mut u8 {
    let Open { store, instance, .. } = unsafe { &mut *module };
    let all = instance.exports(&*store).find_map(|e| e.into_memory()).map(|m| m.data_mut(store));
    unsafe { *n = all.as_ref().map_or(0, |m| m.len()) };
    all.map_or(ptr::null_mut(), |m| m.as_mut_ptr())
}

/// # Safety
/// As engine.h says
#[unsafe(no_mangle)]
pub unsafe extern "C" fn engine_close(module: *mut Open) { drop(unsafe { Box::from_raw(module) }) }
