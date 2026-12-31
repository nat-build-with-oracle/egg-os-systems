// Draws on the monitor: waves of colour, for as many seconds as its first argument says (10)
#[path = "pi.rs"] mod pi;

const W: usize = 320;
const H: usize = 180;

fn main() {
    let seconds: u64 = std::env::args().nth(1).and_then(|s| s.parse().ok()).unwrap_or(10);
    let wave: Vec<i32> = (0..256).map(|i| ((i as f32 * std::f32::consts::TAU / 256.0).sin() * 64.0) as i32).collect();
    let colours: Vec<u32> = (0..256).map(|i| {
        let part = |shift: f32| ((((i as f32 / 256.0 + shift) * std::f32::consts::TAU).sin() * 0.5 + 0.5).powi(2) * 255.0) as u32;
        part(0.0) << 16 | part(0.18) / 2 << 8 | part(0.42)
    }).collect();
    let mut picture = vec![0u32; W * H];
    let begin = pi::frame();
    let mut pictures = 0u32;
    loop {
        let ms = (pi::frame() - begin) / 1_000_000;
        if ms >= seconds * 1000 { break; }
        let t = (ms / 12) as usize;
        for (y, line) in picture.chunks_exact_mut(W).enumerate() {
            let of_line = wave[(y * 2 + t) & 255] + wave[(y + 512 - t % 256) & 255];
            for (x, p) in line.iter_mut().enumerate() { *p = colours[((of_line + wave[(x + t) & 255] + wave[(x + y + t * 2) & 255]) & 255) as usize]; }
        }
        if let Err(e) = pi::show(&picture, W) { println!("there is no monitor: error {e}"); std::process::exit(1); }
        pictures += 1;
    }
    println!("{pictures} pictures of {W}x{H} in {seconds} s");
}
