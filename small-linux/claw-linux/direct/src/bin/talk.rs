//! talk [--limit DB]: speak to this Pi, and it answers. No other computer of ours is needed for it.
//!
//!   microphones -> hat -> listen -> talk -> cage: thClaws -> talk -> the voice -> hat -> loudspeaker
//!
//! init starts it as root. This one starts four programs, waits, and ends all of them as soon as one ends; then init begins again. It reads nothing that somebody has said.
//!   hat       the only one with the sound chip. User 104. The limit for the loudspeaker is in there
//!   listen    writes down what is said. User 105
//!   orb       user 102 as soon as it has the monitor
//!   talk -    the rest of this file, as "pi": it may call the cage, and nothing more than the desk may
//!
//! WHAT ANYBODY IN THE ROOM SAYS BECOMES AN ORDER. So thClaws runs in the cage as in the desk, and here it gets only tools that read. The cage is what holds, not that list.
//! No word of what is said or answered goes into the log: it stands in /run/talk/page, in the memory, only the newest, for the monitor.
//!
//! The voice is a program of its own, /usr/bin/voice: text on stdin, a line each; 48000 Hz, 16 bit, one channel on stdout; SIGTERM: quiet. Without it the answer can only be read.
use std::collections::VecDeque;
use std::ffi::CString;
use std::fs::{self, File, OpenOptions};
use std::io::{BufRead, BufReader, Read, Write};
use std::os::fd::{AsRawFd, FromRawFd, OwnedFd, RawFd};
use std::os::unix::fs::{OpenOptionsExt, PermissionsExt};
use std::os::unix::process::CommandExt;
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::mpsc::{channel, RecvTimeoutError, Sender};
use std::sync::{Arc, OnceLock};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

const PLACE: &str = "/run/talk";
const EARS: [&str; 2] = ["/usr/share/ears/ears.bin", "/usr/share/ears/words.bin"];
const VOICE: &str = "/usr/bin/voice";
const TOOLS: &str = "Ls,Read,Grep,Glob";
const NO_ANSWER: &str = "(ไม่มีคำตอบ)";
const ASKS: &str = "ตอบสั้น ๆ เป็นประโยคที่อ่านออกเสียงได้ ไม่ใช้ตารางหรือ Markdown: "; // in front of each order, so no order can begin with a "-" either
const USUAL: &str = "-12.5"; // dB, the limit for the loudspeaker if the plan does not say otherwise
const PI: u32 = 1000;
const SCREEN: u32 = 102;
const LISTEN: u32 = 105;
const SHOWS: [&str; 4] = ["20", "40", "208", "208"]; // where the orb is, left of the terminal (term --left 248)
const LONGEST: Duration = Duration::from_secs(300); // of one order
const AFTER: Duration = Duration::from_millis(600); // the room still has the voice in it
const WAITING: usize = 4;
const LEAST: usize = 6; // letters: less is a stray word, or what a model makes of a noise
const OFF: &str = "the microphones were off";
const MUCH: &str = "too much at once for the ears";
const ITSELF: &str = "it spoke itself";
const LONG: f32 = 60.0; // s: longer than this, it may not have been meant for the Pi. It waits for the button
const TOO_LONG: f32 = 180.0; // s: nothing of it goes out
const PRESS: Duration = Duration::from_secs(15); // so long it waits
const SHORT: &str = "ทำต่อ ต่อไป อีกครั้ง continue again";
const STOP: &str = "หยุด พอแล้ว ยกเลิก stop cancel";
const SPOKEN: usize = 12 << 10; // bytes of one answer that are spoken, about five minutes. All of it has to fit into the pipe to the voice (64 KB): whoever waits there does not hear the button
const PIECE: usize = 60; // letters, before a space may end a piece of a line that still grows

/// The log of the kernel, which only root may open: the guard does, and hands it over. Not as stderr, where Rust itself might write a text that it stumbles over
static LOG: OnceLock<File> = OnceLock::new();

fn say(words: &str) {
    if let Some(mut log) = LOG.get() {
        let _ = log.write_all(format!("<5>claw: TALK: {words}\n").as_bytes());
    }
}

// ---- the guard, as root

fn pipe() -> (OwnedFd, OwnedFd) {
    let mut p = [0; 2];
    assert!(unsafe { libc::pipe2(p.as_mut_ptr(), libc::O_CLOEXEC) } == 0);
    unsafe { (OwnedFd::from_raw_fd(p[0]), OwnedFd::from_raw_fd(p[1])) }
}

/// These open files get these numbers in the program that starts
fn hand_over(c: &mut Command, files: &[(RawFd, RawFd)]) {
    let files = files.to_vec();
    unsafe {
        c.pre_exec(move || {
            let high: Vec<RawFd> = files.iter().map(|(from, _)| libc::fcntl(*from, libc::F_DUPFD_CLOEXEC, 20)).collect();
            for (from, (_, to)) in high.iter().zip(&files) {
                if libc::dup2(*from, *to) < 0 {
                    return Err(std::io::Error::last_os_error());
                }
            }
            Ok(())
        });
    }
}

/// It ends when the guard ends, however that happens
fn bound(c: &mut Command) -> &mut Command {
    unsafe {
        c.pre_exec(|| {
            libc::prctl(libc::PR_SET_PDEATHSIG, libc::SIGTERM);
            Ok(())
        })
    }
}

/// For the loudspeaker, in dB: a word in the plan, which is signed. hat refuses what is louder than -6.5; then the system would have no ears either, so here it falls back
fn limit(words: &str) -> &str {
    let said = words.split_whitespace().find_map(|w| w.strip_prefix("claw.limit=")).unwrap_or(USUAL);
    if said.parse::<f32>().is_ok_and(|db| (-40.0..=-6.5).contains(&db)) { said } else { USUAL }
}

fn guard(limit: &str) -> std::io::Result<()> {
    let _ = LOG.set(OpenOptions::new().write(true).open("/dev/kmsg")?);
    let mut there = String::new();
    for _ in 0..600 {
        there = fs::read_to_string("/run/state/hat").unwrap_or_default(); // /etc/hat has asked the chip
        if !there.is_empty() {
            break;
        }
        std::thread::sleep(Duration::from_millis(200));
    }
    if there.trim() != "1" || EARS.iter().any(|f| fs::metadata(f).is_err()) {
        say("no HAT, or no model for the ears: nobody listens");
        loop {
            std::thread::sleep(Duration::from_secs(3600)); // init would only start this one again
        }
    }
    fs::create_dir_all(PLACE)?;
    let (show, is, page, button) = (format!("{PLACE}/show"), format!("{PLACE}/show.is"), format!("{PLACE}/page"), format!("{PLACE}/button"));
    for (file, letter) in [(&is, "L"), (&page, "")] {
        let _ = fs::remove_file(file);
        OpenOptions::new().write(true).create_new(true).mode(0o640).open(file)?.write_all(letter.as_bytes())?;
        std::os::unix::fs::chown(file, Some(PI), Some(PI))?;
    }
    fs::set_permissions(&is, fs::Permissions::from_mode(0o644))?;
    // For the monitor, the user "screen": which page, F, T or D (term changes it, too), the large words of the page Flow and the rows of Debug (hat/words.h), where the mouse is (term writes it)
    for (file, first, mode) in [("view", "F", 0o664), ("pointer", "    0     0 0\n", 0o660), ("words", ".\n", 0o640), ("debug", ".\n", 0o640)] {
        let file = format!("{PLACE}/{file}");
        let _ = fs::remove_file(&file);
        OpenOptions::new().write(true).create_new(true).open(&file)?.write_all(first.as_bytes())?;
        std::os::unix::fs::chown(&file, Some(PI), Some(SCREEN))?;
        fs::set_permissions(&file, fs::Permissions::from_mode(mode))?;
    }
    let typed = format!("{PLACE}/typed"); // term writes there what somebody types on the page Flow
    let _ = fs::remove_file(&typed);
    unsafe { libc::mkfifo(CString::new(typed.as_str())?.as_ptr(), 0o600) };
    std::os::unix::fs::chown(&typed, Some(PI), Some(SCREEN))?;
    fs::set_permissions(&typed, fs::Permissions::from_mode(0o620))?;
    let name = CString::new(button.as_str())?;
    unsafe { libc::mkfifo(name.as_ptr(), 0o600) }; // the keeper writes a letter into it, when the button comes up
    let button = OpenOptions::new().read(true).write(true).open(&button)?;

    let (heard, hears) = pipe();
    let (words, writes) = pipe();
    let (voice, speaks) = pipe();
    let (hush, hushes) = pipe();
    unsafe { libc::fcntl(hush.as_raw_fd(), libc::F_SETFL, libc::O_NONBLOCK) };
    let log = || Stdio::from(OpenOptions::new().write(true).open("/dev/kmsg").expect("kmsg"));
    let mut all: Vec<(&str, Child)> = Vec::new();
    let mut c = Command::new("/usr/bin/hat");
    c.args(["--limit", limit, "--show", &show, "--quiet", "3"]).stdin(voice).stdout(hears).stderr(log());
    hand_over(&mut c, &[(hush.as_raw_fd(), 3)]);
    all.push(("hat", bound(&mut c).spawn()?));
    drop(c);
    let mut c = Command::new("/usr/bin/listen");
    all.push(("listen", bound(c.args(EARS).stdin(heard).stdout(writes).stderr(Stdio::null()).uid(LISTEN).gid(LISTEN)).spawn()?));
    drop(c);
    let mut c = Command::new("/usr/bin/orb");
    all.push(("orb", c.arg(&show).args(SHOWS).stdin(Stdio::null()).stdout(Stdio::null()).stderr(log()).spawn()?));
    let mut c = Command::new("/proc/self/exe");
    c.arg("-").stdin(words).stdout(speaks).stderr(Stdio::null()).uid(PI).gid(PI).env_clear().env("PATH", "/usr/bin:/bin").env("HOME", "/home/pi").current_dir("/");
    hand_over(&mut c, &[(hushes.as_raw_fd(), 3), (button.as_raw_fd(), 4), (LOG.get().expect("just set").as_raw_fd(), 5)]);
    all.push(("talk", bound(&mut c).spawn()?));
    drop(c);
    say("listening");
    let gone = unsafe { libc::waitpid(-1, std::ptr::null_mut(), 0) };
    let mut who = all.iter().find(|(_, c)| c.id() as i32 == gone).map_or("somebody", |(n, _)| n);
    // talk ends when listen does, and may be the first one to be found
    if who == "talk" && all.iter_mut().any(|(n, c)| *n == "listen" && c.try_wait().is_ok_and(|s| s.is_some())) {
        who = "listen";
    }
    say(&format!("{who} has ended: all of it begins again"));
    for (_, c) in &all {
        if c.id() as i32 != gone {
            unsafe { libc::kill(c.id() as i32, libc::SIGTERM) };
        }
    }
    std::thread::sleep(Duration::from_secs(2)); // hat closes the output of the chip
    Ok(())
}

// ---- words

/// Without colours, control characters, and all that stands there in dim letters: so an agent writes what it only thinks
fn plain(text: &str) -> String {
    let (mut out, mut dim, mut all) = (String::new(), false, text.chars().peekable());
    while let Some(c) = all.next() {
        if c == '\x1b' {
            match all.next() {
                Some('[') => {
                    let mut code = String::new();
                    let end = loop {
                        match all.next() {
                            Some(c) if ('@'..='~').contains(&c) => break c,
                            Some(c) => code.push(c),
                            None => break ' ',
                        }
                    };
                    if end == 'm' {
                        let mut n = code.split([';', ':']).map(|x| x.parse::<u32>().unwrap_or(0));
                        while let Some(one) = n.next() {
                            match one {
                                38 | 48 | 58 => {
                                    let more = if n.next() == Some(2) { 3 } else { 1 }; // a colour: these numbers are its own
                                    for _ in 0..more {
                                        n.next();
                                    }
                                }
                                2 => dim = true,
                                0 | 22 => dim = false,
                                _ => {}
                            }
                        }
                    }
                }
                Some(']') => while !matches!(all.next(), None | Some('\x07')) {},
                _ => {}
            }
        } else if !dim && (c == '\n' || c == '\t' || !c.is_control()) {
            out.push(c);
        }
    }
    out
}

/// What one says of a line. The monitor shows all of it
fn spoken(line: &str) -> String {
    let line = line.trim_start().trim_start_matches(['#', '-', '*', '•', '>', ' ']);
    let words = line.split_whitespace().map(|w| {
        let bare = w.trim_matches(['(', ')', '"', '\'', '`', ',', '*']);
        if bare.contains("://") {
            "ลิงก์".to_string()
        } else if bare.chars().any(|c| c.is_ascii_alphabetic()) && (bare.starts_with(['/', '~', '.']) || bare.matches('/').count() > 1) {
            "ไฟล์".to_string()
        } else {
            w.chars().filter(|c| !"*_`#|<>~…".contains(*c)).collect()
        }
    });
    words.filter(|w| !w.is_empty()).collect::<Vec<_>>().join(" ")
}

fn thai(c: Option<char>) -> bool {
    c.is_some_and(|c| ('\u{e01}'..='\u{e4e}').contains(&c))
}

/// The beginning of a text, at most so many bytes, and no letter cut in half
fn up_to(text: &str, most: usize) -> &str {
    let end = text.char_indices().map(|(i, c)| i + c.len_utf8()).take_while(|e| *e <= most).last();
    &text[..end.unwrap_or(0)]
}

/// So many bytes of a text that still grows can be said already. A line; or up to a space between two Thai words, which stands there for a comma or a full stop
fn ripe(text: &str) -> usize {
    if let Some(n) = text.find('\n') {
        return n + 1;
    }
    let mut before = None;
    for (n, (at, c)) in text.char_indices().enumerate() {
        if c == ' ' && n >= PIECE && thai(before) && thai(text[at + 1..].chars().next()) {
            return at + 1;
        }
        before = Some(c);
    }
    0
}

fn among(words: &str, list: &str) -> bool {
    let w = words.trim().trim_end_matches(['.', '!', '?']).to_lowercase();
    list.split(' ').any(|x| x == w || w.strip_prefix(x).is_some_and(|rest| ["ครับ", "ค่ะ", "คะ", "นะ"].contains(&rest.trim())))
}

// ---- the rest, as "pi"

enum News {
    Heard(String),
    Typed(Vec<u8>),
    Button(u8), // b: down, u: up again soon, n: held for a second
    Piece(u64, String),
    Done(u64, bool),
    Said(u64, bool), // the voice has ended, and nothing of it is left on the way to the loudspeaker
}

struct Voice {
    id: u64,
    child: Child,
    text: Option<ChildStdin>,
    room: usize, // of SPOKEN, what is left
}

/// The newest order, step by step, for the page Debug. Times in ms since the start, 0: not yet
#[derive(Default)]
struct Steps {
    how: String, // it came
    asked: u64,
    first: u64, // words of the answer
    done: u64,
    end: String,
    voice: u64,
    quiet: u64,
    hushed: bool,
}

struct Talk {
    steps: Steps,
    took: (f32, u32), // of what is being said: seconds, and ms until it was written down
    tell: Sender<News>,
    hush: File,
    ids: u64,
    allowed: Arc<AtomicU64>, // only this voice may still write to the loudspeaker
    order: Option<(u64, Child, Instant)>,
    voice: Option<Voice>,
    ready: Option<Child>, // the next voice: it loads its files while the agent thinks, and says nothing yet
    waits: VecDeque<(String, String)>, // the words, and how they came
    text: String,   // of the answer: what has not been said yet
    page: [String; 3], // the order, the answer, a remark
    quiet: bool,    // no more of this answer
    full: bool,     // more of this answer is not spoken: SPOKEN
    over: Instant,  // since then it is quiet
    talk: String,   // a long one, in pieces
    grows: String,  // what somebody is saying, as far as it goes
    line: String, // what is being typed on the page Flow
    held: Option<(String, String, Instant)>, // a long one waits for the button: the words, how they came, since when
    send: bool,     // this press sends it, when the button comes up
    told: Option<(String, Instant)>, // why the last sentence was no order, for the small note
    began: Instant, // the last sound
    noises: u32,    // sounds without a word, one after the other
    marks: VecDeque<&'static str>, // of each phrase that is not written down yet: why it does not count, or nothing
    mark: &'static str, // of the newest one
    open: bool,     // somebody speaks
    goes_on: bool,  // the next phrase belongs to the one before
    thai: bool,
    muted: bool,
    hushed: bool,   // this press has ended an answer: then it does not mute
    seen: bool,     // question and answer still stand on the page Flow
    away: bool,     // no network
    ears: &'static str, // L nobody speaks, H somebody does, W it is written down
}

enum Keys {
    More,
    Escape,
    Order(String),
}

/// What somebody types goes to the end of the line. Enter: an order, also a short one, for nobody types by mistake
fn typed(line: &mut String, keys: &str) -> Keys {
    if keys == "\x1b" {
        return Keys::Escape;
    }
    if keys.starts_with('\x1b') {
        return Keys::More; // an arrow or the like
    }
    for c in keys.chars() {
        match c {
            '\r' if !line.trim().is_empty() => return Keys::Order(std::mem::take(line).trim().into()),
            '\x7f' | '\x08' => drop(line.pop()),
            c if !c.is_control() && line.len() < 1500 => line.push(c),
            _ => {}
        }
    }
    Keys::More
}

/// One line: a list becomes a text, without the dashes at the beginnings
fn flat(text: &str) -> String {
    text.lines().map(|l| l.trim().trim_start_matches("- ")).filter(|l| !l.is_empty()).collect::<Vec<_>>().join(" ")
}

/// ms since the start, as the keeper and "direct" count them
fn now_ms() -> u64 {
    let mut t: libc::timespec = unsafe { std::mem::zeroed() };
    unsafe { libc::clock_gettime(libc::CLOCK_MONOTONIC, &mut t) };
    (t.tv_sec * 1000 + t.tv_nsec / 1_000_000) as u64
}

/// What a finished sentence is
#[derive(Debug, PartialEq)]
enum Verdict {
    Stop,
    Order,
    Waits,   // for the button
    TooLong,
    Short,
    Unclear, // two seconds and more, and hardly a word
}

fn verdict(words: &str, seconds: f32) -> Verdict {
    let letters = words.chars().filter(|c| c.is_alphanumeric()).count();
    if seconds > TOO_LONG {
        Verdict::TooLong
    } else if among(words, STOP) {
        Verdict::Stop
    } else if letters < LEAST && !among(words, SHORT) {
        if seconds < 2.0 { Verdict::Short } else { Verdict::Unclear }
    } else if seconds > LONG {
        Verdict::Waits
    } else {
        Verdict::Order
    }
}

/// Why there is no answer, from the line of the keeper ("10.0.5.15 | door: ... | look: ...")
fn why(line: &str) -> Option<String> {
    let door = line.split(" | ").find_map(|p| p.strip_prefix("door: "))?;
    let until = door.split_once(" until ").map(|(_, t)| t.trim());
    let again = until.map_or_else(String::new, |t| format!(" ถามได้อีกครั้งเวลา {t}"));
    Some(if door.starts_with("the plan is used up") {
        format!("โควตาของโมเดลหมดแล้ว{again}")
    } else if door.starts_with("enough for this hour") {
        format!("ถามครบจำนวนของชั่วโมงนี้แล้ว{again}")
    } else if door.starts_with("KEY REFUSED") {
        "โมเดลไม่รับกุญแจนี้".into()
    } else if door.starts_with("NO KEY") {
        "ยังไม่มีกุญแจของโมเดล".into()
    } else if door.starts_with("no answer") {
        "ติดต่อโมเดลไม่ได้".into()
    } else {
        return None;
    })
}

/// The time of day in Thailand for a moment since the start. Before the clock is set: seconds since the start
fn clock(ms: u64) -> String {
    let wall = SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_millis() as u64).saturating_sub(now_ms().saturating_sub(ms)) / 1000;
    if wall < 1_798_416_000 {
        return format!("+{}.{}", ms / 1000, ms / 100 % 10);
    }
    let s = (wall + 7 * 3600) % 86400;
    format!("{:02}:{:02}:{:02}", s / 3600, s / 60 % 60, s % 60)
}

/// "MS KIND TEXT" of the keeper as a row, if it belongs to an order that began then
fn wire(line: &str, since: u64) -> Option<String> {
    let mut part = line.splitn(3, ' ');
    let (ms, kind, text) = (part.next()?.parse().ok()?, part.next()?, part.next()?);
    let (what, tone) = match kind {
        "Q" => ("request", 1),
        "A" => ("", 2),
        "T" => ("tool", 1),
        "E" => ("", 3),
        _ => return None,
    };
    (ms >= since).then(|| format!("{}\t{what}\t{tone}{text}\n", clock(ms)))
}

fn voice() -> std::io::Result<Child> {
    Command::new(VOICE).stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::null()).spawn()
}

impl Talk {
    fn id(&mut self) -> u64 {
        self.ids += 1;
        self.ids
    }

    fn show(&self) {
        let letter = if self.voice.is_some() { "S" } else if self.ears != "L" { self.ears } else if self.order.is_some() { "T" } else if self.muted { "M" } else { "L" };
        let _ = OpenOptions::new().write(true).open(format!("{PLACE}/show.is")).and_then(|mut f| f.write_all(letter.as_bytes()));
        let old = format!("> {}\n\n{}\n{}\n", self.page[0], self.page[1].trim(), self.page[2]);
        let page = match (self.grows.is_empty(), self.order.is_some() || self.voice.is_some()) {
            (true, _) => old,
            (_, true) => format!("{old}\n> {} …\n", self.grows), // the answer from before still goes on
            _ => format!("> {} …\n", self.grows),
        };
        let _ = fs::write(format!("{PLACE}/page"), page);
        // Not emptied first: whoever reads it meanwhile finds no line with a dot at the end, and takes the next one
        if let Ok(mut f) = OpenOptions::new().write(true).open(format!("{PLACE}/words")) {
            let all = self.large();
            let _ = f.write_all(all.as_bytes()).and_then(|_| f.set_len(all.len() as u64));
        }
        self.show_debug();
    }

    /// Only while somebody looks at it
    fn show_debug(&self) {
        if fs::read(format!("{PLACE}/view")).is_ok_and(|v| v.first() == Some(&b'D')) {
            if let Ok(mut f) = OpenOptions::new().write(true).open(format!("{PLACE}/debug")) {
                let all = self.debug();
                let _ = f.write_all(all.as_bytes()).and_then(|_| f.set_len(all.len() as u64));
            }
        }
    }

    /// The page Debug: how things are, and the newest order step by step. Rows: time, what, and a colour with the text, see hat/words.h
    fn debug(&self) -> String {
        let line = |file: &str| fs::read_to_string(file).unwrap_or_default().trim().to_string();
        let free = line("/proc/meminfo").lines().find_map(|l| l.strip_prefix("MemAvailable:")?.trim().strip_suffix(" kB")?.parse::<u64>().ok()).unwrap_or(0) / 1024;
        let up = now_ms() / 1000;
        let mut all = format!("{}\tstate\t1{}\n", clock(now_ms()), flat(&line("/run/state/line")));
        all += &format!("\tmodel\t1{}\n", flat(&line("/run/state/model")));
        all += &format!("\t\t2{free} MB free, {} h {} min since the start, load {}\n", up / 3600, up / 60 % 60, line("/proc/loadavg").split(' ').next().unwrap_or(""));
        let ssh = line("/run/state/ssh"); // only on OpenWrt, and only with keys: ../../../claw-openwrt/root/etc/ssh
        if !ssh.is_empty() {
            all += &format!("\tssh\t2this host is {}\n", flat(&ssh));
        }
        let ears = match (self.muted, self.ears) {
            (true, _) => "the microphones are off: press the button",
            (_, "H") => "somebody speaks",
            (_, "W") => "writes it down",
            _ => "listening",
        };
        all += &format!("\tears\t1{ears}{}\n", if self.waits.is_empty() { String::new() } else { format!(", {} orders wait", self.waits.len()) });
        let s = &self.steps;
        if s.asked == 0 {
            all += "\t\t2พูดหรือพิมพ์คำสั่ง แล้วทุกขั้นตอนจะแสดงที่นี่\n";
            // Until the first order: how the system has started, as the recorder has kept it. SECONDS TEXT
            for l in line("/run/state/start").lines() {
                let (at, what) = l.split_once(' ').unwrap_or(("", l));
                all += &format!("{at}\tstart\t0{}\n", flat(what));
            }
            return all + ".\n";
        }
        all += &format!("{}\torder\t1{}\n\t\t0{}\n", clock(s.asked), s.how, flat(&self.page[0]));
        all += &format!("\tcage\t2thclaws -p --permission-mode auto --allowed-tools {TOOLS}\n");
        let wires: Vec<String> = line("/run/state/wire").lines().filter_map(|l| wire(l, s.asked)).collect();
        all += &wires[wires.len().saturating_sub(8)..].concat();
        let after = |ms: u64| ms.saturating_sub(s.asked) as f32 / 1000.0;
        if s.first > 0 {
            all += &format!("{}\tanswer\t1first words after {:.1} s{}\n", clock(s.first), after(s.first), if s.done > 0 { format!(", all after {:.1} s, {} letters", after(s.done), self.page[1].chars().count()) } else { String::new() });
            all += &format!("\t\t1{}\n", flat(&self.page[1]));
        }
        if s.done > 0 {
            all += &format!("{}\tend\t{}{}\n", clock(s.done), if s.end.starts_with("exit 0") { 2 } else { 3 }, s.end);
        } else {
            all += &format!("\t\t2it works, {:.0} s so far\n", after(now_ms()));
        }
        if s.voice > 0 {
            let how = match (s.quiet, s.hushed) {
                (0, _) => "speaks".into(),
                (at, true) => format!("quiet after {:.1} s, somebody wanted it", (at - s.voice) as f32 / 1000.0),
                (at, _) => format!("has spoken for {:.1} s", (at - s.voice) as f32 / 1000.0),
            };
            all += &format!("{}\tvoice\t1gets the text after {:.1} s, {how}\n", clock(s.voice), after(s.voice));
        }
        if !self.page[2].is_empty() {
            all += &format!("\t\t3{}\n", flat(&self.page[2]));
        }
        all + ".\n"
    }

    /// The page Flow: a small note, the question or what is going on, and large the answer or what somebody says. The number is a colour, see hat/words.h
    fn large(&self) -> String {
        let busy = self.order.is_some() || self.voice.is_some();
        let (mut note, above, large) = if !self.line.is_empty() {
            (String::new(), format!("2พิมพ์อยู่ · {}", if self.thai { "ไทย" } else { "EN" }), format!("2{}_", self.line))
        } else if !busy && self.ears != "L" {
            let words = if self.grows.is_empty() { "..." } else { &self.grows };
            (String::new(), format!("2{}", if self.ears == "W" { "กำลังเขียน" } else { "กำลังฟัง" }), format!("2{words}"))
        } else if self.seen {
            let (answer, remark) = (self.page[1].trim(), self.page[2].as_str());
            let large = match (answer.is_empty(), remark.is_empty()) {
                (true, true) => "1กำลังคิด".to_string(),
                (true, false) => format!("3{remark}"),
                _ => format!("{}{answer}", if self.order.is_some() { 2 } else { 1 }),
            };
            (if answer.is_empty() { String::new() } else { remark.to_string() }, format!("0{}", self.page[0]), large)
        } else if self.muted {
            (String::new(), "2กดปุ่มเพื่อฟังต่อ".into(), "2ปิดเสียงอยู่".into())
        } else {
            (String::new(), "2พูดได้เลย".into(), "1ฟังอยู่".into())
        };
        if let Some((_, how, since)) = &self.held {
            note = format!("พูดยาว {} วินาที · กดปุ่มเพื่อส่ง · {} s", how.split(' ').nth(1).and_then(|s| s.split('.').next()).unwrap_or("?"), PRESS.saturating_sub(since.elapsed()).as_secs());
        } else if busy && !self.grows.is_empty() {
            note = self.grows.clone();
        } else if let Some((why, _)) = &self.told {
            note = why.clone();
        } else if !self.waits.is_empty() {
            note = format!("รออยู่อีก {} คำสั่ง", self.waits.len());
        } else if self.away {
            note = "ไม่มีเครือข่าย".into();
        } else if self.muted && self.seen {
            note = "ปิดเสียงอยู่ กดปุ่มเพื่อฟังต่อ".into();
        }
        format!("N{}{}\nA{}\nL{}\n.\n", if self.away { 3 } else { 2 }, flat(&note), flat(&above), flat(&large))
    }

    /// A sentence that is no order: why, for the log (never its words) and, in Thai, for the small note
    fn no(&mut self, log: &str, seconds: f32, note: &str) {
        say(&format!("no order, {seconds:.1} s: {log}"));
        if !note.is_empty() {
            self.told = Some((note.into(), Instant::now()));
        }
    }

    /// Once a second: what waits for the button, and how long a note stands there
    fn waited(&mut self) {
        if self.held.as_ref().is_some_and(|h| h.2.elapsed() >= PRESS) {
            self.held = None;
            self.no("a long one, and nobody has pressed the button", PRESS.as_secs_f32(), "ไม่ได้กดปุ่ม จึงไม่ได้ส่ง");
        } else if self.told.as_ref().is_some_and(|t| t.1.elapsed() > Duration::from_secs(6)) {
            self.told = None;
        } else if self.held.is_none() {
            return;
        }
        self.show();
    }

    /// No answer: what the line at the bottom of the terminal says, in Thai and for somebody who only looks at Flow. The keeper needs a moment for it
    fn look(&mut self) {
        if self.page[2] == NO_ANSWER && now_ms() - self.steps.done < 6000 {
            if let Some(w) = why(&fs::read_to_string("/run/state/line").unwrap_or_default()) {
                self.page[2] = w;
                self.show();
            }
        }
    }

    fn ask(&mut self, words: String, how: String) {
        if self.order.is_some() || self.voice.is_some() {
            if self.waits.len() < WAITING {
                self.waits.push_back((words, how));
            } else {
                self.no("too many orders wait", 0.0, "มีคำสั่งรออยู่เต็มแล้ว คำสั่งนี้ไม่ได้ส่ง");
                self.show();
            }
            return;
        }
        let id = self.id();
        self.page = [words.clone(), String::new(), String::new()];
        (self.quiet, self.full, self.seen, self.text) = (false, false, true, String::new());
        self.steps = Steps { how, asked: now_ms(), ..Steps::default() };
        let mut c = Command::new("/usr/bin/cage");
        c.args(["-p", "--permission-mode", "auto", "--allowed-tools", TOOLS]).arg(format!("{ASKS}{words}"));
        match c.stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::null()).spawn() {
            Err(e) => say(&format!("the cage does not start: {}", e.kind())),
            Ok(mut child) => {
                let (mut from, tell) = (child.stdout.take().expect("piped"), self.tell.clone());
                std::thread::spawn(move || {
                    let (mut raw, mut some, mut sent) = (Vec::new(), [0; 4096], 0);
                    let mut all = 0;
                    while let Ok(n @ 1..) = from.read(&mut some) {
                        all += n;
                        if all > 1 << 20 {
                            break;
                        }
                        raw.extend_from_slice(&some[..n]);
                        // Only whole lines go through plain(): a colour or a letter may be cut in half. What comes after the last one waits for the end
                        if let Some(end) = raw.iter().rposition(|b| *b == b'\n') {
                            let text = plain(&String::from_utf8_lossy(&raw[..=end]));
                            if text.len() > sent {
                                let _ = tell.send(News::Piece(id, text[sent..].to_string()));
                                sent = text.len();
                            }
                        }
                    }
                    let text = plain(&String::from_utf8_lossy(&raw));
                    if text.len() > sent && text.is_char_boundary(sent) {
                        let _ = tell.send(News::Piece(id, text[sent..].to_string()));
                    }
                    let _ = tell.send(News::Done(id, all > 0));
                });
                self.order = Some((id, child, Instant::now()));
                say(&format!("order {id}"));
                self.not_needed();
                self.ready = voice().ok();
            }
        }
        self.show();
    }

    fn stop(&mut self) {
        self.waits.clear();
        self.cancel();
        self.hush();
    }

    fn speak(&mut self, line: &str) {
        let words = spoken(line);
        if self.quiet || self.full || !words.chars().any(char::is_alphanumeric) {
            return;
        }
        if self.voice.is_none() && !self.begin_voice() {
            self.quiet = true;
            self.page[2] = "(ไม่มีเสียงพูด อ่านคำตอบได้ที่นี่)".into();
            return;
        }
        if let Some(v) = &mut self.voice {
            let words = up_to(&words, v.room);
            v.room -= words.len();
            if let Some(to) = v.text.as_mut() {
                let _ = to.write_all(format!("{words}\n").as_bytes()); // the pipe takes it: see SPOKEN
            }
            if v.room < 4 {
                self.full = true;
                self.page[2] = "(ยาวเกินกว่าจะพูดหมด อ่านต่อได้ที่นี่)".into();
            }
        }
    }

    /// Nobody will speak after all
    fn not_needed(&mut self) {
        if let Some(mut c) = self.ready.take() {
            let _ = c.kill();
            let _ = c.wait();
        }
    }

    fn begin_voice(&mut self) -> bool {
        let id = self.id();
        let mut child = match self.ready.take().map_or_else(voice, Ok) {
            Ok(c) => c,
            Err(e) => {
                say(&format!("no voice: {}", e.kind()));
                return false;
            }
        };
        let (mut from, text) = (child.stdout.take().expect("piped"), child.stdin.take());
        let (tell, allowed) = (self.tell.clone(), self.allowed.clone());
        allowed.store(id, Ordering::SeqCst);
        std::thread::spawn(move || {
            let (mut some, mut any) = ([0; 960], false); // 10 ms: no more than that is on its way when somebody wants quiet
            while let Ok(n @ 1..) = from.read(&mut some) {
                let mut at = 0;
                while at < n && allowed.load(Ordering::SeqCst) == id {
                    match unsafe { libc::write(1, some[at..n].as_ptr().cast(), n - at) } {
                        w @ 1.. => at += w as usize,
                        _ => return,
                    }
                }
                any = true;
            }
            loop {
                let mut left: libc::c_int = 0;
                if allowed.load(Ordering::SeqCst) != id || unsafe { libc::ioctl(1, libc::FIONREAD, &mut left) } < 0 || left < 1920 {
                    break;
                }
                std::thread::sleep(Duration::from_millis(20));
            }
            let _ = tell.send(News::Said(id, any));
        });
        self.voice = Some(Voice { id, child, text, room: SPOKEN });
        self.steps.voice = now_ms();
        true
    }

    /// No more of this answer, at once. False: there was none
    fn hush(&mut self) -> bool {
        let Some(v) = &mut self.voice else { return false };
        self.allowed.store(0, Ordering::SeqCst);
        let _ = self.hush.write_all(b"q");
        unsafe { libc::kill(v.child.id() as i32, libc::SIGTERM) };
        v.text = None;
        self.quiet = true;
        true
    }

    fn cancel(&mut self) {
        if let Some((_, c, _)) = &self.order {
            unsafe { libc::kill(c.id() as i32, libc::SIGTERM) };
            self.page[2] = "(หยุดแล้ว)".into();
        }
    }

    /// What listen says (hat/listen.c). The text of a phrase can come after the next one has begun: so each has a mark of its own, in the order in which they began
    fn heard(&mut self, line: &str) {
        let (what, rest) = line.split_once(' ').unwrap_or((line, ""));
        if !["GROWS", "ENDS", "CUT"].contains(&what) {
            self.grows.clear();
        }
        match what {
            "BEGINS" => {
                self.began = Instant::now();
                if !std::mem::take(&mut self.goes_on) {
                    self.mark = if self.muted {
                        OFF
                    } else if self.voice.is_some() || self.over.elapsed() < AFTER {
                        ITSELF
                    } else {
                        ""
                    };
                }
                self.marks.push_back(self.mark); // who speaks on is as deaf, or not, as at the beginning
                self.open = true;
            }
            "GROWS" if self.open && self.mark.is_empty() => {
                self.grows = format!("{} {}", self.talk, rest.trim()).trim().into();
            }
            "ENDS" => self.open = false,
            "CUT" => (self.open, self.goes_on) = (false, true),
            "LOST" => {
                let mark = self.marks.pop_back().unwrap_or("");
                self.marks.iter_mut().for_each(|m| *m = MUCH); // half of a talk must not go out as if it were all of it
                self.mark = MUCH;
                if mark.is_empty() {
                    self.no(MUCH, 0.0, "ฟังไม่ทัน ลองพูดอีกครั้ง");
                }
            }
            "NOTHING" => {
                let mark = self.marks.pop_front().unwrap_or("");
                if self.took.0 > 0.0 {
                    self.finish(mark); // the end of a long talk, without a word in it
                } else if mark.is_empty() {
                    self.noises += 1; // one line for all of them, not one for each door that shuts
                    let seconds = self.began.elapsed().as_secs_f32();
                    if seconds > 4.0 {
                        self.no("no word in it", seconds, "ฟังไม่ออก ลองพูดใกล้ขึ้น");
                    } else if self.noises == 1 {
                        self.no("a sound without a word", seconds, "");
                    }
                }
            }
            "SAID" => {
                let mark = self.marks.pop_front().unwrap_or("");
                let mut part = rest.splitn(4, ' ');
                let (seconds, ms, cut, words) = (part.next(), part.next(), part.next(), part.next().unwrap_or("").trim());
                let of = |s: Option<&str>| s.and_then(|s| s.parse::<f32>().ok()).unwrap_or(0.0);
                self.took = (self.took.0 + of(seconds), self.took.1 + of(ms) as u32);
                if mark.is_empty() && self.took.0 <= TOO_LONG {
                    if !self.talk.is_empty() {
                        self.talk.push(' ');
                    }
                    self.talk.push_str(words);
                }
                if cut != Some("1") || (self.marks.is_empty() && !self.open && !self.goes_on) {
                    self.finish(mark);
                }
            }
            _ => {}
        }
        self.ears = if self.muted || self.marks.iter().all(|m| !m.is_empty()) {
            "L" // nobody, or its own voice
        } else if self.open && self.mark.is_empty() {
            "H"
        } else {
            "W"
        };
        self.show();
    }

    /// All that somebody said is written down
    fn finish(&mut self, mark: &'static str) {
        let words = std::mem::take(&mut self.talk);
        let (seconds, ms) = std::mem::take(&mut self.took);
        if !mark.is_empty() {
            if !self.muted {
                self.no(mark, seconds, ""); // while the microphones are off, nothing at all is noted
            }
            return;
        }
        if self.noises > 1 {
            say(&format!("{} sounds without a word before this one", self.noises));
        }
        (self.noises, self.told) = (0, None);
        let how = format!("microphones, {seconds:.1} s, written down in {ms} ms");
        match verdict(&words, seconds) {
            Verdict::Stop => {
                self.held = None;
                say("stop");
                self.stop();
            }
            Verdict::Order => self.ask(words, how),
            Verdict::Waits => {
                say(&format!("{seconds:.1} s: it waits for the button"));
                self.held = Some((words, how, Instant::now()));
            }
            Verdict::TooLong => self.no("too long, nothing of it goes out", seconds, "ยาวเกิน 3 นาที ไม่ได้ส่งอะไร"),
            Verdict::Short => self.no("too short", seconds, "สั้นเกินไป"),
            Verdict::Unclear => self.no("hardly a word in it", seconds, "ฟังไม่ออก ลองพูดใกล้ขึ้น"),
        }
    }

    fn news(&mut self, n: News) {
        match n {
            News::Heard(line) => return self.heard(&line),
            News::Typed(keys) if keys == b"R" => {
                // the right button of the mouse: as that of the HAT, short
                self.news(News::Button(b'b'));
                return self.news(News::Button(b'u'));
            }
            News::Typed(keys) => {
                let (lang, keys) = keys.split_first().map_or((b'E', &[][..]), |(l, k)| (*l, k));
                self.thai = lang == b'T';
                match typed(&mut self.line, &String::from_utf8_lossy(keys)) {
                    Keys::Order(words) if among(&words, STOP) => self.stop(),
                    Keys::Order(words) => return self.ask(words, "typed".into()),
                    Keys::Escape if self.order.is_some() || self.voice.is_some() => {
                        self.quiet |= self.order.is_some();
                        self.hush();
                        self.not_needed();
                    }
                    Keys::Escape => self.line.clear(),
                    Keys::More => {}
                }
            }
            News::Button(b'n') => {
                self.send = false; // held for a second: another page, nothing else
                let file = format!("{PLACE}/view");
                let next = match fs::read(&file).ok().and_then(|v| v.first().copied()) {
                    Some(b'F') => "T",
                    Some(b'T') => "D",
                    _ => "F",
                };
                let _ = OpenOptions::new().write(true).open(&file).and_then(|mut f| f.write_all(next.as_bytes()));
            }
            News::Button(b'u') if std::mem::take(&mut self.send) => {
                if let Some((words, how, _)) = self.held.take() {
                    return self.ask(words, how);
                }
            }
            News::Button(b'u') => {
                if !std::mem::take(&mut self.hushed) {
                    self.muted = !self.muted;
                    self.seen &= !self.muted;
                    self.marks.iter_mut().for_each(|m| *m = OFF); // also what somebody is in the middle of
                    self.mark = OFF;
                    self.told = None;
                    self.ears = "L";
                    (self.talk, self.grows, self.took) = (String::new(), String::new(), (0.0, 0));
                    say(if self.muted { "muted" } else { "listens again" });
                }
            }
            News::Button(_) => {
                self.hushed = self.order.is_some() || self.voice.is_some();
                // Half a second: whoever wants to mute at that very moment does not send by accident
                self.send = !self.hushed && self.held.as_ref().is_some_and(|h| h.2.elapsed() > Duration::from_millis(500));
                self.quiet |= self.order.is_some(); // the whole answer, also what has not come yet. It never mutes
                self.hush();
                self.not_needed();
            }
            News::Piece(id, text) if self.order.as_ref().is_some_and(|o| o.0 == id) => {
                if self.steps.first == 0 {
                    self.steps.first = now_ms();
                }
                self.page[1].push_str(&text);
                self.text.push_str(&text);
                while let n @ 1.. = ripe(&self.text) {
                    let line: String = self.text.drain(..n).collect();
                    self.speak(&line);
                }
            }
            News::Done(id, any) if self.order.as_ref().is_some_and(|o| o.0 == id) => {
                let (_, mut c, since) = self.order.take().expect("it is there");
                let end = c.wait();
                let good = end.as_ref().is_ok_and(|s| s.success());
                self.steps.done = now_ms();
                self.steps.end = end.map_or_else(|e| e.kind().to_string(), |s| s.code().map_or_else(|| "ended by a signal".into(), |c| format!("exit {c}")));
                say(&format!("order {id}: {} after {:.1} s", if good && any { "an answer" } else { "no answer" }, since.elapsed().as_secs_f32()));
                let line = std::mem::take(&mut self.text);
                self.speak(&line);
                self.not_needed();
                if !(good && any) && self.page[2].is_empty() {
                    self.page[2] = NO_ANSWER.into(); // look() finds out why
                }
                if let Some(v) = &mut self.voice {
                    v.text = None; // nothing more comes
                }
            }
            News::Said(id, any) if self.voice.as_ref().is_some_and(|v| v.id == id) => {
                let mut v = self.voice.take().expect("it is there");
                (self.steps.quiet, self.steps.hushed) = (now_ms(), self.quiet);
                let good = v.child.wait().is_ok_and(|s| s.success());
                if self.quiet {
                    let _ = self.hush.write_all(b"q"); // the last 10 ms, too
                    say("quiet");
                } else if !(good && any) {
                    self.quiet = true;
                    self.page[2] = "(ไม่มีเสียงพูด อ่านคำตอบได้ที่นี่)".into();
                    say("the voice has failed");
                }
                self.over = Instant::now();
            }
            _ => {}
        }
        if self.order.is_none() && self.voice.is_none() {
            if let Some((words, how)) = self.waits.pop_front() {
                return self.ask(words, how);
            }
        }
        self.show();
    }
}

fn brain() {
    let (tell, news) = channel();
    let (hush, button) = unsafe { (File::from_raw_fd(3), File::from_raw_fd(4)) };
    let _ = LOG.set(unsafe { File::from_raw_fd(5) });
    for fd in 3..6 {
        unsafe { libc::fcntl(fd, libc::F_SETFD, libc::FD_CLOEXEC) }; // neither the cage nor the voice gets them
    }
    let t = tell.clone();
    std::thread::spawn(move || {
        for line in BufReader::new(std::io::stdin()).lines() {
            let Ok(line) = line else { break };
            let _ = t.send(News::Heard(line));
        }
        std::process::exit(0); // listen has ended
    });
    let t = tell.clone();
    std::thread::spawn(move || {
        let (mut button, mut some) = (button, [0; 16]);
        while let Ok(n @ 1..) = button.read(&mut some) {
            for what in &some[..n] {
                let _ = t.send(News::Button(*what));
            }
        }
    });
    let t = tell.clone();
    std::thread::spawn(move || {
        // Open for writing as well: so it does not end when term does
        let Ok(from) = OpenOptions::new().read(true).write(true).open(format!("{PLACE}/typed")) else { return };
        for keys in BufReader::new(from).split(b'\n') {
            let Ok(keys) = keys else { return };
            let _ = t.send(News::Typed(keys));
        }
    });
    let mut talk = Talk {
        steps: Steps::default(),
        took: (0.0, 0),
        tell,
        hush,
        ids: 0,
        allowed: Arc::new(AtomicU64::new(0)),
        order: None,
        voice: None,
        ready: None,
        waits: VecDeque::new(),
        text: String::new(),
        page: Default::default(),
        quiet: false,
        full: false,
        over: Instant::now(),
        talk: String::new(),
        grows: String::new(),
        line: String::new(),
        held: None,
        send: false,
        told: None,
        began: Instant::now(),
        noises: 0,
        marks: VecDeque::new(),
        mark: "",
        open: false,
        goes_on: false,
        thai: false,
        muted: false,
        hushed: false,
        seen: false,
        away: false,
        ears: "L",
    };
    let mut shown = Instant::now();
    loop {
        match news.recv_timeout(Duration::from_secs(1)) {
            Ok(n) => talk.news(n),
            Err(RecvTimeoutError::Timeout) => {}
            Err(RecvTimeoutError::Disconnected) => return,
        }
        talk.look();
        talk.waited();
        let away = fs::metadata("/run/address").is_err();
        if away != talk.away {
            talk.away = away;
            talk.show();
        }
        if shown.elapsed() > Duration::from_millis(900) {
            shown = Instant::now();
            talk.show_debug(); // its times go on, and what the keeper has written since
        }
        if talk.order.as_ref().is_some_and(|o| o.2.elapsed() > LONGEST) {
            talk.cancel();
        }
    }
}

fn main() {
    let a: Vec<String> = std::env::args().skip(1).collect();
    match a.iter().map(String::as_str).collect::<Vec<_>>()[..] {
        ["-"] => brain(),
        [] | ["--limit", _] if unsafe { libc::getuid() } == 0 => {
            let words = fs::read_to_string("/proc/cmdline").unwrap_or_default();
            if let Err(e) = guard(a.get(1).map_or_else(|| limit(&words), String::as_str)) {
                say(&format!("it does not start: {e}"));
                std::thread::sleep(Duration::from_secs(5));
            }
        }
        _ => {
            eprintln!("talk [--limit DB], as root");
            std::process::exit(2);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn cuts_between_letters() {
        assert_eq!((up_to("กขค", 9), up_to("กขค", 8), up_to("กขค", 2), up_to("", 5)), ("กขค", "กข", "", ""));
    }

    #[test]
    fn verdicts() {
        use super::{verdict, Verdict::*};
        assert_eq!([verdict("หยุดครับ", 1.0), verdict("ทำต่อ", 1.0), verdict("วันนี้วันอะไร", 2.5)], [Stop, Order, Order]);
        assert_eq!([verdict("ab", 1.2), verdict("ab", 2.0), verdict("", 5.0)], [Short, Unclear, Unclear]);
        assert_eq!([verdict("one two three", 60.0), verdict("one two three", 60.1), verdict("one two three", 180.1), verdict("stop", 200.0)], [Order, Waits, TooLong, TooLong]);
    }

    #[test]
    fn reasons() {
        assert_eq!(super::why("10.0.5.15 | door: there | look: there"), None);
        assert_eq!(super::why("NO CABLE"), None);
        assert_eq!(super::why("10.0.5.15 | door: enough for this hour, until 14:05 | look: there").unwrap(), "ถามครบจำนวนของชั่วโมงนี้แล้ว ถามได้อีกครั้งเวลา 14:05");
        assert_eq!(super::why("10.0.5.15 | door: the plan is used up until 15:44 on 29 Dec").unwrap(), "โควตาของโมเดลหมดแล้ว ถามได้อีกครั้งเวลา 15:44 on 29 Dec");
        assert_eq!(super::why("10.0.5.15 | door: the plan is used up").unwrap(), "โควตาของโมเดลหมดแล้ว");
    }

    #[test]
    fn what_is_shown() {
        assert_eq!(plain("\x1b[2mhm\x1b[0mสวัสดี \x1b[38;5;2mครับ\x1b[0m\r\n"), "สวัสดี ครับ\n");
        assert_eq!(plain("\x1b[38;2;2;2;2ma\x1b]0;title\x07b\x1b[1;2mc\x1b[22md"), "abd");
    }

    #[test]
    fn what_is_said() {
        assert_eq!(spoken("- **ดู** `/etc/passwd` ที่ https://example.org/a ครับ"), "ดู ไฟล์ ที่ ลิงก์ ครับ");
        assert_eq!(spoken("## วันนี้ 12/5 กม./ชม."), "วันนี้ 12/5 กม./ชม.");
        assert_eq!(spoken("---"), "");
    }

    #[test]
    fn pieces_of_a_text_that_grows() {
        let long = "ก".repeat(PIECE);
        assert_eq!(ripe("สวัสดี ครับ"), 0);
        assert_eq!(ripe("สวัสดี\nครับ"), "สวัสดี\n".len());
        assert_eq!(ripe(&format!("{long} ข")), long.len() + 1);
        assert_eq!(ripe(&format!("{long} 5 ข")), 0);
        assert_eq!(ripe(&format!("{long} ")), 0);
    }

    #[test]
    fn a_typed_line() {
        let mut line = String::new();
        assert!(matches!(typed(&mut line, "น้ำx\x7f"), Keys::More) && line == "น้ำ");
        assert!(matches!(typed(&mut line, "\x1b[A"), Keys::More) && line == "น้ำ");
        assert!(matches!(typed(&mut line, "\x1b"), Keys::Escape));
        assert!(matches!(typed(&mut line, " \r"), Keys::Order(w) if w == "น้ำ") && line.is_empty());
        assert!(matches!(typed(&mut line, " \r"), Keys::More)); // nothing is no order
    }

    #[test]
    fn rows_of_the_wire() {
        assert!(wire("1500 Q POST https://a.b/c, 12 bytes", 1000).is_some_and(|r| r.ends_with("\trequest\t1POST https://a.b/c, 12 bytes\n")));
        assert!(wire("900 Q of the order before", 1000).is_none());
        for bad in ["", "x Q y", "1500", "1500 Q", "1500 Z y"] {
            assert!(wire(bad, 0).is_none(), "{bad}");
        }
    }

    #[test]
    fn a_list_on_one_line() {
        assert_eq!(flat("สวัสดี\n\n- หนึ่ง\n- สอง \n"), "สวัสดี หนึ่ง สอง");
        assert_eq!(flat("\n.\n"), "."); // no line of its own: it would end the page
    }

    #[test]
    fn how_loud_at_most() {
        assert_eq!(limit("quiet claw.limit=-6.5 mem=446M"), "-6.5");
        for bad in ["", "claw.limit=", "claw.limit=0", "claw.limit=-6.4", "claw.limit=nan", "claw.limit=-inf", "xclaw.limit=-6.5", "claw.limit=-6.5x"] {
            assert_eq!(limit(bad), USUAL, "{bad}");
        }
    }

    #[test]
    fn short_words() {
        assert!(among("หยุด", STOP) && among("หยุดครับ", STOP) && among("Stop.", STOP) && among("ทำต่อ", SHORT));
        assert!(!among("หยุดงานวันไหน", STOP) && !among("", STOP));
    }
}
