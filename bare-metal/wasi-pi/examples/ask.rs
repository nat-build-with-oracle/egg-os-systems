// One request over the network. Without an argument it asks the server that it came from for its own plan
#[path = "pi.rs"] mod pi;

fn main() {
    let address = std::env::args().nth(1).unwrap_or("/wasi-pi-program/plan".into());
    match pi::get(&address) {
        Ok((status, what)) => {
            println!("{address}: {status}, {} bytes", what.len());
            for line in String::from_utf8_lossy(&what).lines().take(12) { println!("  {line}"); }
        }
        Err(e) => {
            println!("{address}: {}", match e { 2 => "the plan of this program does not allow it".into(), 23 => "no answer".into(), 28 => "that is no address".into(), e => format!("error {e}") });
            std::process::exit(1);
        }
    }
}
