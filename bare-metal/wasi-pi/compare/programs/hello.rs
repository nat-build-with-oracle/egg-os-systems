// An ordinary Rust program: the standard library, a map, sorting, text, an error that is caught
use std::collections::{BTreeMap, HashMap};
fn main() {
    let mut count: HashMap<String, usize> = HashMap::new();
    for w in "the egg the board the light and the egg".split(' ') { *count.entry(w.to_string()).or_default() += 1; }
    let mut all: Vec<_> = count.into_iter().collect();
    all.sort_by(|a, b| b.1.cmp(&a.1).then(a.0.cmp(&b.0)));
    println!("rust {all:?}");
    let squares: BTreeMap<u64, f64> = (1..6).map(|x| (x * x, (x as f64).sqrt())).collect();
    println!("rust {squares:.4?} {}", "12x".parse::<i32>().unwrap_err());
}
