// What the compiler on the computer and the runtime on the board have to agree on

/// How a program can be stopped
#[derive(Clone, Copy, PartialEq)]
pub enum Stop { Never, Fuel, Epoch }

/// fixed: a linear memory never gets another address
pub fn settings(stop: Stop, fixed: bool) -> wasmtime::Config {
    let mut c = wasmtime::Config::new();
    // Nobody here turns a fault of the processor into a trap, and no address is without memory behind it: the code has to check every bound itself
    c.signals_based_traps(false).memory_reservation(0).memory_guard_size(0).memory_init_cow(false).memory_reservation_for_growth(1 << 20);
    c.memory_may_move(!fixed).wasm_backtrace_max_frames(None);
    c.consume_fuel(stop == Stop::Fuel).epoch_interruption(stop == Stop::Epoch);
    c
}

/// The name of the file with the code of a module: two sums of it by different polynomials. The processor of the Pi has instructions for both
pub fn file_name(crc32: u32, crc32c: u32) -> [u8; 16] {
    let both = (crc32 as u64) << 32 | crc32c as u64;
    core::array::from_fn(|i| b"0123456789abcdef"[(both >> (60 - 4 * i)) as usize & 15])
}
