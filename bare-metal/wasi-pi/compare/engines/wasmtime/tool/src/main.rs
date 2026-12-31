//! Compiles, on this computer, every module that the comparison is going to ask for. The board finds the result by the sums of the module.
//!   tool TO WAY ... -- FILE ...
//! TO/WAY gets the code, TO/WAY-stop the code that can be stopped. FILE: a program, a script of spec.py, or a pack of broken modules
use std::sync::atomic::{AtomicUsize, Ordering::Relaxed};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{collections::BTreeMap, env, fs, path::Path, thread};
use wasmtime::Engine;

#[path = "../../settings.rs"]
mod settings;
use settings::{Stop, file_name, settings};

fn crc(b: &[u8], polynomial: u32) -> u32 { !b.iter().fold(!0, |c, x| (0..8).fold(c ^ *x as u32, |c, _| c >> 1 ^ polynomial * (c & 1))) }

fn word(b: &[u8], at: &mut usize) -> usize { *at += 4; u32::from_le_bytes(b[*at - 4..*at].try_into().unwrap()) as usize }

/// The modules of a script
fn script(b: &[u8]) -> Vec<Vec<u8>> {
    let (mut at, mut all) = (0, vec![]);
    while at < b.len() {
        let what = b[at];
        at += 5;
        if what == b'S' { continue; }
        at += 1;
        let n = word(b, &mut at);
        at += n;
        if b"MIFLU".contains(&what) { all.push(b[at - n..at].to_vec()); continue; }
        for _ in 0..2 { at += 1 + 22 * b[at] as usize; }       // arguments, results
    }
    all
}

fn pack(b: &[u8]) -> Vec<Vec<u8>> {
    let mut at = 0;
    (0..word(b, &mut at)).map(|_| { let n = word(b, &mut at); at += n; b[at - n..at].to_vec() }).collect()
}

fn main() {
    let all: Vec<String> = env::args().skip(1).collect();
    let cut = all.iter().position(|a| a == "--").unwrap();
    let mut jobs = BTreeMap::new();
    for way in &all[1..cut] {
        for (stop, name) in [(Stop::Never, way.clone()), (if way.ends_with("epoch") { Stop::Epoch } else { Stop::Fuel }, format!("{way}-stop"))] {
            let to = Path::new(&all[0]).join(name);
            fs::create_dir_all(&to).unwrap();
            let mut c = settings(stop, way.ends_with("fixed"));
            c.target(if way.contains("pulley") { "pulley64" } else { "aarch64-unknown-none" }).unwrap();
            let engine = Engine::new(&c).unwrap();
            for file in &all[cut + 1..] {
                let (b, broken) = (fs::read(file).unwrap(), file.contains("/broken/"));
                let modules = if file.ends_with(".wasm") { vec![b] } else if broken && stop != Stop::Never { pack(&b) } else if !broken && stop == Stop::Never { script(&b) } else { continue };
                for m in modules {
                    let path = to.join(str::from_utf8(&file_name(crc(&m, 0xedb88320), crc(&m, 0x82f63b78))).unwrap());
                    if !path.exists() { jobs.insert(path, (engine.clone(), m)); }
                }
            }
        }
    }
    let jobs: Vec<_> = jobs.into_iter().collect();
    let next = AtomicUsize::new(0);
    thread::scope(|s| for _ in 0..env::var("JOBS").map_or(8, |j| j.parse().unwrap()) {
        s.spawn(|| while let Some((path, (engine, module))) = jobs.get(next.fetch_add(1, Relaxed)) {
            let code = match catch_unwind(AssertUnwindSafe(|| engine.precompile_module(module))) {
                Ok(Ok(code)) => code,
                Ok(Err(e)) => format!("{e:#}").into_bytes(),   // a refusal is an answer, too
                Err(_) => { println!("the compiler has panicked: {}", path.display()); b"the compiler has panicked".to_vec() }
            };
            fs::write(path.with_extension("new"), code).unwrap();
            fs::rename(path.with_extension("new"), path).unwrap();
        });
    });
    println!("{} modules compiled", jobs.len());
}
