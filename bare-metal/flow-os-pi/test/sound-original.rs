// The original analysis of sound on the signals of test/sound.c: prints sound-original.h. Not part of any build here. To make it again:
//   cargo new --name original /tmp/original && cd /tmp/original && cargo add realfft@=3.5.0            the version that flowengine-wgpu has
//   cp LAB/test/sound-original.rs src/main.rs && cp COMPUTE5-ORACLE/flowengine-wgpu/src/dsp.rs src/    unchanged
//   ./sound write signals (of test/sound.c), then: cargo run --release signals 20 > LAB/test/sound-original.h
// The number says that each 20th picture gets printed; 1: all of them, for "gcc -DORIGINAL='\"FILE\"' test/sound.c".
#[allow(dead_code)]
mod dsp;

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let every: usize = args[2].parse().unwrap();
    let file = std::fs::read(&args[1]).unwrap();
    let mut numbers = file.chunks_exact(4).map(|b| f32::from_le_bytes(b.try_into().unwrap()));
    println!("// What the original analysis, flowengine-wgpu/src/dsp.rs, makes of the signals of sound.c. Made by sound-original.rs: do not edit.");
    println!("static const struct {{ int signal, frame; float level, peak, bass, voice, peak_hz; int speaking; const char *spectrum; }} originals[] = {{");
    let mut signal = 0;
    while let Some(rate) = numbers.next() {
        let mut analyzer = dsp::AudioAnalyzer::new(rate as u32);
        for frame in 0..numbers.next().unwrap() as usize {
            let dt = numbers.next().unwrap();
            let window: Vec<f32> = numbers.by_ref().take(1024).collect();
            let (level, peak, bass) = analyzer.process(&window, dt);
            if frame % every != every - 1 {
                continue;
            }
            println!(
                "    {{ {signal}, {frame}, {level:e}f, {peak:e}f, {bass:e}f, {:e}f, {:e}f, {},",
                analyzer.voice_env, analyzer.peak_hz, analyzer.speaking as u8
            );
            for part in analyzer.bytes.chunks(64) {
                println!("      \"{}\"", part.iter().map(|b| format!("{b:02x}")).collect::<String>());
            }
            println!("    }},");
        }
        signal += 1;
    }
    println!("}};");
}
