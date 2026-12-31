//! Wasmtime behind engine.h. It cannot read a module here, only finished code: tool has made that on the computer outside, and here it gets loaded, linked and run
#![no_std]
extern crate alloc;

use alloc::{boxed::Box, format, sync::Arc, vec::Vec};
use core::alloc::{GlobalAlloc, Layout};
use core::ffi::{CStr, c_char, c_int, c_long, c_void};
use core::{arch::asm, fmt::Write, mem::MaybeUninit, ptr, slice};
use wasmtime::{Caller, CustomCodeMemory, Engine, Error, Extern, ExternRef, Func, FuncType, Instance, LinearMemory, Memory, MemoryCreator, MemoryRequest, Module, ResourceLimiter, Result, Store, Trap, V128, Val, ValRaw, ValType, bail, format_err};

#[path = "../../settings.rs"]
mod settings;
use settings::{Stop, file_name, settings};

#[repr(C)]
struct Value { kind: u32, null: u32, bits: [u64; 2] }
const EXTERNREF: u32 = 0x6f;
#[repr(C)]
struct HostFunction { module: *const c_char, name: *const c_char, kind: *const c_char }

unsafe extern "C" {
    static host_functions: [HostFunction; 0];
    static host_functions_count: c_int;
    fn host_call(number: c_int, memory: *mut u8, size: usize, slots: *mut u64) -> bool;
    fn outside(what: c_int, parameters: *const u64) -> c_long;
    fn outside_exit(code: c_int) -> !;
    fn malloc(n: usize) -> *mut c_void;
    fn calloc(n: usize, m: usize) -> *mut c_void;
    fn realloc(p: *mut c_void, n: usize) -> *mut c_void;
    fn memalign(to: usize, n: usize) -> *mut c_void;
    fn free(p: *mut c_void);
    fn __real_malloc(n: usize) -> *mut c_void;                 // not counted: only a real board has the finished code from the start
    fn __real_free(p: *mut c_void);
}

// ---- what Rust and Wasmtime want from below

struct Malloc;
#[global_allocator]
static MALLOC: Malloc = Malloc;
unsafe impl GlobalAlloc for Malloc {
    unsafe fn alloc(&self, l: Layout) -> *mut u8 { unsafe { if l.align() <= 16 { malloc(l.size()) } else { memalign(l.align(), l.size()) }.cast() } }
    unsafe fn alloc_zeroed(&self, l: Layout) -> *mut u8 {
        unsafe {
            if l.align() <= 16 { return calloc(1, l.size()).cast(); }
            let p = self.alloc(l);
            if !p.is_null() { p.write_bytes(0, l.size()); }
            p
        }
    }
    unsafe fn dealloc(&self, p: *mut u8, _: Layout) { unsafe { free(p.cast()) } }
    unsafe fn realloc(&self, p: *mut u8, l: Layout, n: usize) -> *mut u8 {
        unsafe {
            if l.align() <= 16 { return realloc(p.cast(), n).cast(); }
            let q = self.alloc(Layout::from_size_align_unchecked(n, l.align()));
            if !q.is_null() { q.copy_from_nonoverlapping(p, n.min(l.size())); self.dealloc(p, l); }
            q
        }
    }
}

struct Console;
impl Write for Console {
    fn write_str(&mut self, s: &str) -> core::fmt::Result { unsafe { extern_write(s.as_ptr(), s.len()) }; Ok(()) }
}
unsafe fn extern_write(p: *const u8, n: usize) { unsafe extern "C" { fn _write(fd: c_int, from: *const u8, n: c_int) -> c_int; } unsafe { _write(1, p, n as c_int); } }

#[panic_handler]
fn panic(why: &core::panic::PanicInfo) -> ! { let _ = writeln!(Console, "\nCRASH: {why}"); unsafe { outside_exit(3) } }

static mut TLS: *mut u8 = ptr::null_mut();
#[unsafe(no_mangle)]
extern "C" fn wasmtime_tls_get(_: usize) -> *mut u8 { unsafe { TLS } }
#[unsafe(no_mangle)]
extern "C" fn wasmtime_tls_set(_: usize, p: *mut u8) { unsafe { TLS = p } }

/// All memory here can be executed. What is missing: the instructions have to leave the data cache, and what the processor has read before has to go
struct Code;
impl CustomCodeMemory for Code {
    fn required_alignment(&self) -> usize { 4096 }
    fn publish_executable(&self, p: *const u8, n: usize) -> Result<()> {
        unsafe {
            for line in (p as usize..p as usize + n).step_by(64) { asm!("dc cvau, {}", in(reg) line); }
            asm!("dsb ish");
            for line in (p as usize..p as usize + n).step_by(64) { asm!("ic ivau, {}", in(reg) line); }
            asm!("dsb ish", "isb");
        }
        Ok(())
    }
    fn unpublish_executable(&self, _: *const u8, _: usize) -> Result<()> { Ok(()) }
}

/// Linear memory that takes what the program asks for and no more. Wasmtime's own takes twice as much each time it grows
struct Linear { at: *mut u8, size: usize, room: usize }
unsafe impl Send for Linear {}
unsafe impl Sync for Linear {}
unsafe impl LinearMemory for Linear {
    fn byte_size(&self) -> usize { self.size }
    fn byte_capacity(&self) -> usize { self.room }
    fn as_ptr(&self) -> *mut u8 { self.at }
    fn grow_to(&mut self, n: usize) -> Result<()> {
        if n > self.room {
            if cfg!(feature = "fixed") { bail!("no more memory"); }
            let to: *mut u8 = unsafe { realloc(self.at.cast(), n) }.cast();
            if to.is_null() { bail!("no more memory"); }
            unsafe { to.add(self.size).write_bytes(0, n - self.size); }
            (self.at, self.room) = (to, n);
        }
        self.size = n;
        Ok(())
    }
}
impl Drop for Linear { fn drop(&mut self) { unsafe { free(self.at.cast()) } } }
struct Linears;
unsafe impl MemoryCreator for Linears {
    fn new_memory(&self, r: &MemoryRequest<'_>) -> Result<Box<dyn LinearMemory>> {
        let room = if cfg!(feature = "fixed") { r.minimum().max(r.maximum().unwrap_or(usize::MAX).min(64 << 20)) } else { r.minimum().max(16) };
        let at: *mut u8 = unsafe { calloc(1, room) }.cast();
        if at.is_null() { bail!("no memory of {room} bytes"); }
        Ok(Box::new(Linear { at, size: r.minimum(), room }))
    }
}

// ---- a clock that stops a program from outside

#[cfg(feature = "epoch")]
mod clock {
    //! An interrupt, which no program can hold up, moves Wasmtime's epoch on. On the Pi another core can do it: it is one atomic addition
    use super::*;
    const TICK: u64 = 1_000_000;                               // instructions. QEMU's clock counts them here
    static mut ENGINE: Option<Engine> = None;
    unsafe extern "C" { static clock_vectors: u8; static mut clock_other_vectors: u64; }
    core::arch::global_asm!(r#"
        .section .text.clock, "ax"
        .balign 2048
    clock_vectors:                                             // interrupts come to us, everything else goes where it went before
        .set n, 0
        .rept 16
        .if n == 5
        b clock_interrupt
        .else
        adrp x16, clock_other_vectors
        ldr x16, [x16, :lo12:clock_other_vectors]
        add x16, x16, #(n * 128)
        br x16
        .endif
        .balign 128
        .set n, n + 1
        .endr
    clock_interrupt:
        sub sp, sp, #688
        stp x0, x1, [sp]
        stp x2, x3, [sp, #16]
        stp x4, x5, [sp, #32]
        stp x6, x7, [sp, #48]
        stp x8, x9, [sp, #64]
        stp x10, x11, [sp, #80]
        stp x12, x13, [sp, #96]
        stp x14, x15, [sp, #112]
        stp x16, x17, [sp, #128]
        stp x18, x30, [sp, #144]
        add x0, sp, #176
        st1 {{v0.16b-v3.16b}}, [x0], #64
        st1 {{v4.16b-v7.16b}}, [x0], #64
        st1 {{v8.16b-v11.16b}}, [x0], #64
        st1 {{v12.16b-v15.16b}}, [x0], #64
        st1 {{v16.16b-v19.16b}}, [x0], #64
        st1 {{v20.16b-v23.16b}}, [x0], #64
        st1 {{v24.16b-v27.16b}}, [x0], #64
        st1 {{v28.16b-v31.16b}}, [x0], #64
        mrs x1, fpsr
        mrs x2, fpcr
        stp x1, x2, [sp, #160]
        bl clock_tick
        ldp x1, x2, [sp, #160]
        msr fpsr, x1
        msr fpcr, x2
        add x0, sp, #176
        ld1 {{v0.16b-v3.16b}}, [x0], #64
        ld1 {{v4.16b-v7.16b}}, [x0], #64
        ld1 {{v8.16b-v11.16b}}, [x0], #64
        ld1 {{v12.16b-v15.16b}}, [x0], #64
        ld1 {{v16.16b-v19.16b}}, [x0], #64
        ld1 {{v20.16b-v23.16b}}, [x0], #64
        ld1 {{v24.16b-v27.16b}}, [x0], #64
        ld1 {{v28.16b-v31.16b}}, [x0], #64
        ldp x0, x1, [sp]
        ldp x2, x3, [sp, #16]
        ldp x4, x5, [sp, #32]
        ldp x6, x7, [sp, #48]
        ldp x8, x9, [sp, #64]
        ldp x10, x11, [sp, #80]
        ldp x12, x13, [sp, #96]
        ldp x14, x15, [sp, #112]
        ldp x16, x17, [sp, #128]
        ldp x18, x30, [sp, #144]
        add sp, sp, #688
        eret
        .bss
        .balign 8
    clock_other_vectors: .space 8
        .text
    "#);

    const DISTRIBUTOR: usize = 0x0800_0000; const INTERFACE: usize = 0x0801_0000; const CLOCK: u32 = 27;                    // of QEMU's machine "virt"
    unsafe fn put(at: usize, v: u32) { unsafe { (at as *mut u32).write_volatile(v) } }
    unsafe fn next() { unsafe { let hz: u64; asm!("mrs {}, cntfrq_el0", out(reg) hz); asm!("msr cntv_tval_el0, {}", in(reg) TICK * hz / 1_000_000_000) } }

    #[unsafe(no_mangle)]
    unsafe extern "C" fn clock_tick() {
        unsafe {
            let who = ((INTERFACE + 12) as *const u32).read_volatile();
            if who == CLOCK { next(); if let Some(e) = &*&raw const ENGINE { e.increment_epoch(); } }
            put(INTERFACE + 16, who);
        }
    }

    /// Ticks for so much work: about two instructions of the processor for each one of WebAssembly
    pub fn ticks(work: u64) -> u64 { work / (TICK / 2) + 1 }

    pub fn start(e: &Engine) {
        unsafe {
            ENGINE = Some(e.clone());
            if clock_other_vectors == 0 {
                asm!("mrs {}, vbar_el1", out(reg) clock_other_vectors);
                asm!("msr vbar_el1, {}", "isb", in(reg) &raw const clock_vectors);
                put(DISTRIBUTOR, 1); put(DISTRIBUTOR + 0x100, 1 << CLOCK); put(INTERFACE + 4, 0xff); put(INTERFACE, 1);
            }
            next();
            asm!("msr cntv_ctl_el0, {}", "isb", "msr daifclr, #2", in(reg) 1u64);
        }
    }
    pub fn stop() { unsafe { asm!("msr daifset, #2", "msr cntv_ctl_el0, xzr", "isb"); ENGINE = None; } }
}

// ---- the finished code of a module

/// Two sums of the module: see file_name
fn sums(b: &[u8]) -> (u32, u32) {
    let (mut a, mut c) = (!0u32, !0u32);
    let (words, rest) = b.as_chunks::<8>();
    for w in words { let w = u64::from_le_bytes(*w); unsafe { asm!(".arch_extension crc", "crc32x {a:w}, {a:w}, {w}", "crc32cx {c:w}, {c:w}, {w}", a = inout(reg) a, c = inout(reg) c, w = in(reg) w, options(pure, nomem, nostack)) } }
    for x in rest { unsafe { asm!(".arch_extension crc", "crc32b {a:w}, {a:w}, {x:w}", "crc32cb {c:w}, {c:w}, {x:w}", a = inout(reg) a, c = inout(reg) c, x = in(reg) *x as u32, options(pure, nomem, nostack)) } }
    (!a, !c)
}

struct Finished(*mut u8, usize);
impl Drop for Finished { fn drop(&mut self) { unsafe { __real_free(self.0.cast()) } } }
impl core::ops::Deref for Finished { type Target = [u8]; fn deref(&self) -> &[u8] { unsafe { slice::from_raw_parts(self.0, self.1) } } }

fn finished(wasm: &[u8], stop: bool) -> Result<Finished> {
    const OPEN: c_int = 1; const CLOSE: c_int = 2; const READ: c_int = 6; const LENGTH: c_int = 12;
    let (a, c) = sums(wasm);
    let name = format!("{}{}/{}\0", env!("STORE"), if stop { "-stop" } else { "" }, str::from_utf8(&file_name(a, c)).unwrap());
    unsafe {
        let f = outside(OPEN, [name.as_ptr() as u64, 1, name.len() as u64 - 1].as_ptr());
        if f < 0 { bail!("nobody has compiled this module"); }
        let n = outside(LENGTH, [f as u64].as_ptr()) as usize;
        let code = Finished(__real_malloc(n.max(1)).cast(), n);
        outside(READ, [f as u64, code.0 as u64, n as u64].as_ptr());
        outside(CLOSE, [f as u64].as_ptr());
        if !code.starts_with(b"\x7fELF") { bail!("{}", str::from_utf8(&code).unwrap_or("?")); }
        Ok(code)
    }
}

// ---- engine.h

struct Limit { left: usize }                                   // of bytes, for the memories and tables of a program together
impl Limit { fn take(&mut self, now: usize, then: usize) -> Result<bool> { Ok(match self.left.checked_sub(then - now) { Some(left) => { self.left = left; true } None => false }) } }
impl ResourceLimiter for Limit {
    fn memory_growing(&mut self, now: usize, then: usize, _: Option<usize>) -> Result<bool> { self.take(now, then) }
    fn table_growing(&mut self, now: usize, then: usize, _: Option<usize>) -> Result<bool> { self.take(now * 8, then.saturating_mul(8)) }
}
struct Data { limit: Limit, memory: Option<Memory> }
pub struct Open { store: Store<Data>, instance: Instance }

const NAME: &str = concat!(env!("NAME"), "\0");
#[unsafe(no_mangle)]
static engine_name: [u8; NAME.len()] = { let mut to = [0; NAME.len()]; let mut i = 0; while i < to.len() { to[i] = NAME.as_bytes()[i]; i += 1; } to };

static mut WORK: u64 = 0;
static mut MEMORY: usize = 0;
#[unsafe(no_mangle)]
extern "C" fn engine_limits(work: u64, memory: usize) -> bool { unsafe { WORK = work; MEMORY = memory; } true }

#[derive(Debug)]
struct Exit;
impl core::fmt::Display for Exit { fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result { f.write_str("proc_exit") } }
impl core::error::Error for Exit {}

/// An answer in C: NULL, or what is wrong. It stays until the next one
fn answer(r: Result<()>) -> *const c_char {
    struct Text { text: [u8; 512], n: usize }
    impl Write for Text { fn write_str(&mut self, s: &str) -> core::fmt::Result { for b in s.bytes() { if self.n < 511 { self.text[self.n] = b; self.n += 1; } } Ok(()) } }
    static mut SAID: Text = Text { text: [0; 512], n: 0 };
    let Err(e) = r else { return ptr::null() };
    let said = unsafe { &mut *&raw mut SAID };
    said.n = 0;
    let _ = match e.downcast_ref::<Trap>() { Some(t) => write!(said, "{t}"), None => write!(said, "{e:#}") };
    said.text[said.n] = 0;
    said.text.as_ptr().cast()
}

/// "i(iIfF)": what comes back, then what goes in
fn types(kind: &[u8]) -> impl Iterator<Item = ValType> { kind.iter().filter_map(|k| Some(match k { b'i' => ValType::I32, b'I' => ValType::I64, b'f' => ValType::F32, b'F' => ValType::F64, _ => return None })) }

fn host(number: usize, kind: &[u8], mut caller: Caller<'_, Data>, slots: &mut [MaybeUninit<ValRaw>]) -> Result<()> {
    let memory = caller.data().memory.or_else(|| caller.get_export("memory")?.into_memory());        // the second while the start function runs
    let (at, size) = memory.map_or((ptr::null_mut(), 0), |m| (m.data_ptr(&caller), m.data_size(&caller)));
    let mut all = [0u64; 10];
    for (i, k) in kind[2..kind.len() - 1].iter().enumerate() {
        let v = unsafe { slots[i].assume_init_ref() };
        all[i] = match k { b'i' => v.get_u32() as u64, b'I' => v.get_u64(), b'f' => v.get_f32() as u64, _ => v.get_f64() };
    }
    if !unsafe { host_call(number as c_int, at, size, all.as_mut_ptr()) } { return Err(Error::new(Exit)); }
    if kind[0] == b'i' { slots[0].write(ValRaw::u32(all[0] as u32)); }
    Ok(())
}

fn open(wasm: &[u8]) -> Result<Box<Open>> {
    let (work, memory) = unsafe { (WORK, MEMORY) };
    let epoch = cfg!(feature = "epoch");
    let mut c = settings(match work { 0 => Stop::Never, _ if epoch => Stop::Epoch, _ => Stop::Fuel }, cfg!(feature = "fixed"));
    c.with_host_memory(Arc::new(Linears));
    if cfg!(feature = "pulley") { c.target("pulley64")?; } else { c.with_custom_code_memory(Some(Arc::new(Code))); }
    let engine = Engine::new(&c)?;
    let module = unsafe { Module::deserialize(&engine, &*finished(wasm, work != 0)?)? };             // as good as the computer that has made it
    let mut store = Store::try_new(&engine, Data { limit: Limit { left: if memory == 0 { usize::MAX } else { memory } }, memory: None })?;
    store.limiter(|d| &mut d.limit);
    if work != 0 && !epoch { store.set_fuel(work)?; }
    #[cfg(feature = "epoch")]
    if work != 0 { store.set_epoch_deadline(clock::ticks(work)); clock::start(&engine); }
    let functions = unsafe { slice::from_raw_parts((&raw const host_functions).cast::<HostFunction>(), host_functions_count as usize) };
    let mut imports = Vec::new();
    for i in module.imports() {
        let same = |a: *const c_char, b: &str| unsafe { CStr::from_ptr(a) }.to_bytes() == b.as_bytes();
        let number = functions.iter().position(|f| same(f.name, i.name()) && same(f.module, i.module())).ok_or_else(|| format_err!("unknown import: {}.{}", i.module(), i.name()))?;
        let kind = unsafe { CStr::from_ptr(functions[number].kind) }.to_bytes();
        let ty = FuncType::try_new(&engine, types(&kind[2..]), types(&kind[..1]))?;
        imports.push(Extern::Func(unsafe { Func::new_unchecked(&mut store, ty, move |caller, slots| host(number, kind, caller, slots)) }));
    }
    let instance = Instance::new(&mut store, &module, &imports)?;
    let first = instance.exports(&mut store).find_map(|e| e.into_memory());
    store.data_mut().memory = first;
    Ok(Box::new(Open { store, instance }))
}

#[unsafe(no_mangle)]
unsafe extern "C" fn engine_open(module: *mut *mut Open, wasm: *const u8, n: usize) -> *const c_char {
    unsafe { *module = ptr::null_mut(); }
    answer(open(unsafe { slice::from_raw_parts(wasm, n) }).map(|o| unsafe { *module = Box::into_raw(o) }))
}

fn give(store: &mut Store<Data>, v: &Value) -> Result<Val> {
    let low = v.bits[0];
    Ok(match v.kind {
        0x7f => Val::I32(low as i32), 0x7e => Val::I64(low as i64), 0x7d => Val::F32(low as u32), 0x7c => Val::F64(low),
        0x7b => Val::V128(V128::from((v.bits[1] as u128) << 64 | low as u128)),
        0x70 => Val::FuncRef(None),
        _ if v.null != 0 => Val::ExternRef(None),
        _ => Val::ExternRef(Some(ExternRef::new(store, low)?.into())),
    })
}

fn take(store: &Store<Data>, v: &Val) -> Result<Value> {
    let (kind, null, low) = match v {
        Val::I32(x) => (0x7f, false, *x as u32 as u64), Val::I64(x) => (0x7e, false, *x as u64), Val::F32(x) => (0x7d, false, *x as u64), Val::F64(x) => (0x7c, false, *x),
        Val::V128(x) => { let x = x.as_u128(); return Ok(Value { kind: 0x7b, null: 0, bits: [x as u64, (x >> 64) as u64] }) }
        Val::FuncRef(f) => (0x70, f.is_none(), 0),
        Val::ExternRef(None) => (EXTERNREF, true, 0),
        Val::ExternRef(Some(e)) => {
            let data = match e.as_rooted() { Some(e) => e.data(store)?, None => e.unwrap_unrooted().data(store)? };
            (EXTERNREF, false, data.and_then(|d| d.downcast_ref::<u64>().copied()).unwrap_or(0))
        }
        _ => (0, false, 0),
    };
    Ok(Value { kind, null: null as u32, bits: [low, 0] })
}

fn call(o: &mut Open, name: &str, args: &[Value], results: *mut Value, count: &mut c_int) -> Result<()> {
    let Some(f) = o.instance.get_func(&mut o.store, name) else { bail!("no function") };
    let args = args.iter().map(|v| give(&mut o.store, v)).collect::<Result<Vec<_>>>()?;
    let mut out = alloc::vec![Val::I32(0); f.ty(&o.store).results().len()];
    f.call(&mut o.store, &args, &mut out)?;
    *count = out.len().min(16) as c_int;
    for (i, v) in out.iter().take(16).enumerate() { unsafe { results.add(i).write(take(&o.store, v)?); } }
    Ok(())
}

unsafe fn text<'a>(name: *const c_char) -> &'a str { unsafe { CStr::from_ptr(name) }.to_str().unwrap_or("") }

#[unsafe(no_mangle)]
unsafe extern "C" fn engine_call(o: &mut Open, name: *const c_char, args: *const Value, count: c_int, results: *mut Value, results_count: &mut c_int) -> *const c_char {
    answer(unsafe { call(o, text(name), if count > 0 { slice::from_raw_parts(args, count as usize) } else { &[] }, results, results_count) })
}

#[unsafe(no_mangle)]
unsafe extern "C" fn engine_global(o: &mut Open, name: *const c_char, result: *mut Value) -> *const c_char {
    answer((|| {
        let Some(g) = o.instance.get_global(&mut o.store, unsafe { text(name) }) else { bail!("no global") };
        let v = g.get(&mut o.store);
        unsafe { result.write(take(&o.store, &v)?); }
        Ok(())
    })())
}

#[unsafe(no_mangle)]
extern "C" fn engine_memory(o: &mut Open, n: &mut usize) -> *mut u8 {
    let Some(m) = o.store.data().memory else { *n = 0; return ptr::null_mut() };
    *n = m.data_size(&o.store);
    m.data_ptr(&o.store)
}

#[unsafe(no_mangle)]
unsafe extern "C" fn engine_close(o: *mut Open) {
    #[cfg(feature = "epoch")]
    clock::stop();
    if !o.is_null() { drop(unsafe { Box::from_raw(o) }); }
}
