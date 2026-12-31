// What an ordinary mistake in Rust looks like
fn main() {
    let list = vec![1, 2, 3];
    let i = std::env::args().count() + 6;
    println!("panic");
    println!("{}", list[i]);
}
