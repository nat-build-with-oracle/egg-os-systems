//! What a Raspberry Pi with wasi-pi can do for a program beyond WASI: pi.h says it in full. A program that does not use this module runs on every other system with WASI, too.
//! An error is a number of WASI.
#![allow(dead_code)]

mod raw {
    #[link(wasm_import_module = "pi")]
    extern "C" {
        pub fn screen(width: *mut u32, height: *mut u32) -> u32;
        pub fn show(pixels: *const u32, width: u32, height: u32) -> u32;
        pub fn frame() -> u64;
        pub fn button() -> u32;
        pub fn get(address: *const u8, length: usize, to: *mut u8, room: usize, answer: *mut [u32; 2]) -> u32;
    }
}

fn good(error: u32) -> Result<(), u32> { if error == 0 { Ok(()) } else { Err(error) } }

/// Width and height of the monitor
pub fn screen() -> Result<(u32, u32), u32> {
    let (mut w, mut h) = (0, 0);
    good(unsafe { raw::screen(&mut w, &mut h) }).map(|_| (w, h))
}

/// Shows a picture: 0x00RRGGBB, line by line. Waits until the one before is on the monitor
pub fn show(pixels: &[u32], width: usize) -> Result<(), u32> { good(unsafe { raw::show(pixels.as_ptr(), width as u32, (pixels.len() / width) as u32) }) }

/// When the next picture will be on the monitor: in ns, on the monotonic clock
pub fn frame() -> u64 { unsafe { raw::frame() } }

/// Is the button down, and how often was it pressed?
pub fn button() -> (bool, u32) { let b = unsafe { raw::button() }; (b & 1 == 1, b >> 1) }

/// The answer to a GET: the number of HTTP, and what came
pub fn get(address: &str) -> Result<(u32, Vec<u8>), u32> {
    let (mut to, mut answer) = (vec![0u8; 65536], [0u32; 2]);
    good(unsafe { raw::get(address.as_ptr(), address.len(), to.as_mut_ptr(), to.len(), &mut answer) })?;
    to.truncate(answer[1] as usize);
    Ok((answer[0], to))
}
