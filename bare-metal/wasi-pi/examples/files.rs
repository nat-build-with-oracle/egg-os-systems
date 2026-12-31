// An ordinary program with files. Here they are in the memory of the Pi, and gone when the program ends. What --files gives it is there from the start
use std::{fs, io, io::Write};

fn list(at: &str, deep: usize) -> io::Result<()> {
    let mut all: Vec<_> = fs::read_dir(at)?.collect::<Result<_, _>>()?;
    all.sort_by_key(|e| e.file_name());
    for e in all {
        let (name, kind) = (e.file_name().into_string().unwrap(), e.file_type()?);
        println!("{}{name}{}", "  ".repeat(deep), if kind.is_dir() { "/".into() } else { format!("  {} bytes", e.metadata()?.len()) });
        if kind.is_dir() { list(&format!("{at}/{name}"), deep + 1)?; }
    }
    Ok(())
}

fn main() -> io::Result<()> {
    fs::create_dir_all("/notes/today")?;
    let mut f = fs::File::create("/notes/today/first.txt")?;
    for i in 1..=3 { writeln!(f, "line {i}")?; }
    drop(f);
    fs::rename("/notes/today/first.txt", "/notes/first.txt")?;
    fs::write("/notes/second.txt", fs::read_to_string("/notes/first.txt")?.to_uppercase())?;
    print!("{}", fs::read_to_string("/notes/second.txt")?);
    list("/", 0)?;
    match fs::read("/../outside") { Err(e) => println!("outside of its folder there is nothing for it: {e}"), Ok(_) => println!("this must not be possible") }
    Ok(())
}
