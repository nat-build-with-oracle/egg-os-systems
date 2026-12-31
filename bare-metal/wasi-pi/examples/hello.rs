// An ordinary program: nothing in it knows of a Raspberry Pi. rustc --target wasm32-wasip1 hello.rs, and it runs here, in wasmtime, or anywhere else with WASI
use std::time::{SystemTime, UNIX_EPOCH};

fn main() {
    let words: Vec<String> = std::env::args().skip(1).collect();
    println!("Hello from Rust{}{}", if words.is_empty() { "" } else { ", " }, words.join(" "));
    for (name, value) in std::env::vars() { println!("{name} is {value}"); }
    let now = SystemTime::now().duration_since(UNIX_EPOCH).unwrap().as_secs();
    let (days, s) = (now / 86400, now % 86400);
    println!("{days} days after 1 January 1970, at {:02}:{:02}:{:02} UTC", s / 3600, s / 60 % 60, s % 60);
}
