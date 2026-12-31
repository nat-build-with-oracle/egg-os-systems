//! direct HOST PORT PATH MODEL TIME-SERVER: from thClaws to its model, without another computer of ours in between.
//!
//! The keeper starts it, as a user of its own ("key"), and hands it four open files and nothing else:
//!   3  the port 127.0.0.1:4000 in the network of thClaws, which has no other way out
//!   4  the key of the model, from model.key on the card. Read once. It is never an argument, never in the environment, never in a line of the log
//!   5  the log of the kernel: times and numbers, never a question or an answer
//!   6  the keeper: "S words for the monitor" and "T seconds since 1970", as this Pi has no clock of its own. And for the page Debug "D MS KIND TEXT", what went over the wire and when:
//!      Q a question, A what came back, T a tool that has run before it, E an error. Sizes, times, tools and the beginning of what they were given. Never into the log
//!
//! One kind of request goes through: POST /v1/chat/completions with MODEL. It becomes POST PATH/chat/completions at HOST, over TLS, and only if the certificate is right.
//! What comes back goes through as it is, when it is an answer. A refusal becomes a sentence that somebody before the monitor understands.
use rustls::pki_types::{CertificateDer, ServerName};
use rustls::{CertificateError, ClientConfig, ClientConnection, RootCertStore, StreamOwned};
use std::collections::VecDeque;
use std::io::{Read, Write};
use std::net::{Shutdown, SocketAddr, TcpListener, TcpStream, ToSocketAddrs, UdpSocket};
use std::os::fd::FromRawFd;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

const BUILT: u64 = 1_798_416_000; // 28 December 2026, as in keeper.c: a clock that says less has not been set
const HEAD: usize = 16 << 10;
const BODY: usize = 4 << 20;
const AT_ONCE: usize = 8;
const EACH_HOUR: usize = 240; // questions. A model that goes round in circles must not eat the plan of a week
const HERE: i64 = 7 * 3600; // Thailand
const THERE: i64 = 8 * 3600; // Z.ai says when a limit ends, but not in which zone: seen on 29 December 2026 (#93)
const TEST: &str = "/etc/test-authority.der"; // only in the systems of ./prove. No other one has this file

type Tls = StreamOwned<ClientConnection, TcpStream>;

/// What went wrong: for the line on the monitor, for thClaws, and whether another try at once is worth it
#[derive(Clone)]
struct Trouble {
    short: String,
    long: String,
    again: bool,
}

fn trouble(short: impl Into<String>, long: impl Into<String>) -> Trouble {
    Trouble { short: short.into(), long: long.into(), again: false }
}

/// The oldest question of this hour was asked so many seconds ago: when it is an hour old, there is room again. The next whole minute
fn enough(now: i64, oldest: i64) -> Trouble {
    let at = hour(now + 3600 - oldest + 60, now);
    trouble(format!("enough for this hour, until {at}"), format!("{EACH_HOUR} questions in an hour are enough. It works again at {at}, Thai time."))
}

struct Now {
    state: Option<Trouble>, // None: there
    said: String,
    spent: Option<i64>, // the plan is used up until then
    asked: VecDeque<Instant>,
    checked: Option<Instant>,
}

struct Way {
    host: String,
    port: u16,
    path: String,
    model: String,
    clock: String,
    key: Vec<u8>,
    tls: Arc<ClientConfig>,
    now: Mutex<Now>,
    open: AtomicUsize,
}

fn write_fd(fd: i32, text: &str) {
    unsafe { libc::write(fd, text.as_ptr().cast(), text.len()) };
}
fn log(text: &str) {
    write_fd(5, &format!("<5>claw: DIRECT: {text}\n"));
}
/// For the page Debug. The time is that since the start, as everybody in this Pi counts it
fn trace(kind: char, text: &str) {
    let mut t: libc::timespec = unsafe { std::mem::zeroed() };
    unsafe { libc::clock_gettime(libc::CLOCK_MONOTONIC, &mut t) };
    let plain: String = text.chars().map(|c| if c == ' ' || c.is_ascii_graphic() { c } else { '?' }).take(170).collect();
    write_fd(6, &format!("D {} {kind} {plain}\n", t.tv_sec * 1000 + t.tv_nsec / 1_000_000));
}
/// The tools that thClaws has run since the last answer: their names and what they were given
fn tools_before(read: &serde_json::Value) -> Vec<String> {
    let all = read["messages"].as_array().map_or(&[][..], Vec::as_slice);
    let Some(last) = all.iter().rposition(|m| m["role"] == "assistant") else { return Vec::new() };
    if all[last + 1..].iter().any(|m| m["role"] == "user") {
        return Vec::new(); // those of an older question
    }
    let calls = all[last]["tool_calls"].as_array().map_or(&[][..], Vec::as_slice);
    let size = |id: &serde_json::Value| all[last + 1..].iter().find(|m| m["tool_call_id"] == *id).map_or(0, |m| m["content"].as_str().map_or_else(|| m["content"].to_string().len(), str::len));
    calls.iter().take(4).map(|c| {
        let with: String = c["function"]["arguments"].as_str().unwrap_or("").chars().take(90).collect();
        format!("{} {with} -> {} bytes", c["function"]["name"].as_str().unwrap_or("?"), size(&c["id"]))
    }).collect()
}
fn seconds() -> u64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_secs())
}
fn wipe(b: &mut [u8]) {
    for x in b {
        unsafe { std::ptr::write_volatile(x, 0) }
    }
}
fn find(all: &[u8], what: &[u8]) -> Option<usize> {
    all.windows(what.len()).position(|w| w == what)
}

// ---- days and hours, without a library

fn days(y: i64, m: i64, d: i64) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let (era, moved) = (y.div_euclid(400), (m + 9) % 12);
    let year = y - era * 400;
    era * 146_097 + year * 365 + year / 4 - year / 100 + (153 * moved + 2) / 5 + d - 1 - 719_468
}
fn day_and_month(days: i64) -> (i64, i64) {
    let z = days + 719_468;
    let of_era = z.rem_euclid(146_097);
    let year = (of_era - of_era / 1460 + of_era / 36_524 - of_era / 146_096) / 365;
    let of_year = of_era - (365 * year + year / 4 - year / 100);
    let m = (5 * of_year + 2) / 153;
    (of_year - (153 * m + 2) / 5 + 1, if m < 10 { m + 3 } else { m - 9 })
}
/// "... will reset at 2026-12-29 16:44:20" as seconds since 1970
fn reset_at(text: &str) -> Option<i64> {
    let at = text.find("reset at ")? + 9;
    let t = text.as_bytes().get(at..at + 19)?;
    let n = |from: usize, to: usize| -> Option<i64> { std::str::from_utf8(&t[from..to]).ok()?.parse::<u32>().ok().map(i64::from) };
    if t[4] != b'-' || t[7] != b'-' || t[13] != b':' || t[16] != b':' {
        return None;
    }
    let (y, m, d, h, min, s) = (n(0, 4)?, n(5, 7)?, n(8, 10)?, n(11, 13)?, n(14, 16)?, n(17, 19)?);
    if !(1..=12).contains(&m) || !(1..=31).contains(&d) || h > 23 || min > 59 || s > 60 {
        return None;
    }
    Some(days(y, m, d) * 86_400 + h * 3600 + min * 60 + s - THERE)
}
/// 15:44, or 15:44 on 2 Jan if that is another day
fn hour(at: i64, now: i64) -> String {
    let (a, n) = (at + HERE, now + HERE);
    let clock = format!("{:02}:{:02}", a.rem_euclid(86_400) / 3600, a.rem_euclid(3600) / 60);
    if a.div_euclid(86_400) == n.div_euclid(86_400) {
        return clock;
    }
    let (d, m) = day_and_month(a.div_euclid(86_400));
    let name = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"][(m - 1) as usize];
    format!("{clock} on {d} {name}")
}

// ---- to the outside

fn address(host: &str, port: u16) -> Result<SocketAddr, Trouble> {
    if !std::path::Path::new("/run/address").exists() {
        return Err(trouble("no network", "This Pi has no network."));
    }
    let found = (host, port).to_socket_addrs().ok().and_then(|mut l| l.find(SocketAddr::is_ipv4));
    found.ok_or_else(|| trouble(format!("no address for {host}"), format!("Nobody in this network knows the address of {host}: is there a way to the internet?")))
}

impl Way {
    fn connect(&self) -> Result<Tls, Trouble> {
        if seconds() < BUILT {
            return Err(trouble("no time yet", format!("This Pi does not know the time yet, and without it no certificate can be checked. It asks {}.", self.clock)));
        }
        let silent = || trouble("no answer", format!("{} does not answer.", self.host));
        let mut tcp = TcpStream::connect_timeout(&address(&self.host, self.port)?, Duration::from_secs(8)).map_err(|_| silent())?;
        let _ = (tcp.set_nodelay(true), tcp.set_read_timeout(Some(Duration::from_secs(10))), tcp.set_write_timeout(Some(Duration::from_secs(30))));
        let name = ServerName::try_from(self.host.clone()).map_err(|_| trouble("not a name", "The door in claw.txt is not a name."))?;
        let mut tls = ClientConnection::new(self.tls.clone(), name).map_err(|_| silent())?;
        while tls.is_handshaking() {
            if let Err(e) = tls.complete_io(&mut tcp) {
                return Err(match e.get_ref().and_then(|e| e.downcast_ref::<rustls::Error>()) {
                    Some(rustls::Error::InvalidCertificate(why)) => self.wrong(why),
                    Some(_) => trouble("no safe line", format!("{} does not speak TLS as it should. Nothing was sent.", self.host)),
                    None => silent(),
                });
            }
        }
        let _ = tcp.set_read_timeout(Some(Duration::from_secs(180)));
        Ok(StreamOwned::new(tls, tcp))
    }

    fn wrong(&self, why: &CertificateError) -> Trouble {
        let what = match why {
            CertificateError::Expired | CertificateError::ExpiredContext { .. } => "it is too old",
            CertificateError::NotValidYet | CertificateError::NotValidYetContext { .. } => "it is not valid yet",
            CertificateError::NotValidForName | CertificateError::NotValidForNameContext { .. } => "it is for another name",
            CertificateError::UnknownIssuer => "nobody we trust has signed it",
            _ => "it is not right",
        };
        trouble(format!("WRONG CERTIFICATE, {what}"), format!("Whoever answers as {} has a wrong certificate: {what}. The key and the question were not sent.", self.host))
    }

    /// The time from the network, unsigned. Whoever forges it can make an old certificate of the right computer look good, and nothing more
    fn time(&self) -> Result<u64, Trouble> {
        let silent = |_| trouble("no time", format!("{} does not say what time it is.", self.clock));
        let to = address(&self.clock, 123)?;
        let s = UdpSocket::bind("0.0.0.0:0").map_err(silent)?;
        s.connect(to).and_then(|()| s.set_read_timeout(Some(Duration::from_secs(3)))).map_err(silent)?;
        let (mut ask, mut back) = ([0u8; 48], [0u8; 48]);
        ask[0] = 0x23; // version 4, we ask
        std::fs::File::open("/dev/urandom").and_then(|mut f| f.read_exact(&mut ask[40..])).map_err(silent)?;
        s.send(&ask).map_err(silent)?;
        let n = s.recv(&mut back).map_err(silent)?;
        let at = u64::from(u32::from_be_bytes([back[40], back[41], back[42], back[43]]));
        if n < 48 || back[0] & 7 != 4 || back[0] >> 6 == 3 || !(1..16).contains(&back[1]) || back[24..32] != ask[40..] || at < 2_208_988_800 + BUILT {
            return Err(silent(std::io::ErrorKind::InvalidData.into()));
        }
        Ok(at - 2_208_988_800)
    }

    fn tell(&self, state: Option<Trouble>) {
        let mut now = self.now.lock().unwrap();
        now.state = state;
        let short = now.state.as_ref().map_or("there", |t| &t.short).to_string();
        if short != now.said {
            write_fd(6, &format!("S {short}\n"));
            log(&short);
            now.said = short;
        }
    }

    fn used_up(&self) -> Option<Trouble> {
        let mut now = self.now.lock().unwrap();
        let until = now.spent?;
        let t = seconds() as i64;
        if t >= until {
            now.spent = None;
            return None;
        }
        let at = hour(until, t);
        Some(trouble(format!("the plan is used up until {at}"), format!("The plan of the model is used up. It works again at {at}, Thai time.")))
    }

    /// Looks after the line on the monitor while nobody asks anything
    fn watch(&self) -> ! {
        let mut pause = 3;
        loop {
            if self.key.is_empty() {
                self.tell(Some(no_key()));
                std::thread::sleep(Duration::from_secs(3600));
                continue;
            }
            if seconds() < BUILT {
                match self.time() {
                    Ok(t) => {
                        write_fd(6, &format!("T {t}\n"));
                        for _ in 0..30 {
                            if seconds() < BUILT {
                                std::thread::sleep(Duration::from_millis(100));
                            }
                        }
                    }
                    Err(t) => self.tell(Some(t)),
                }
            }
            if seconds() >= BUILT {
                if let Some(t) = self.used_up().or_else(|| self.full()) {
                    self.tell(Some(t));
                } else {
                    let (bad, old) = {
                        let now = self.now.lock().unwrap();
                        (now.state.as_ref().map(|t| t.short.clone()), now.checked.is_none_or(|c| c.elapsed() > Duration::from_secs(600)))
                    };
                    // A refused key stays refused until a question goes through: to look at the door says nothing about it
                    if !bad.as_ref().is_some_and(|b| b.starts_with("KEY")) && (bad.is_some() || old || !std::path::Path::new("/run/address").exists()) {
                        let r = self.connect().err();
                        pause = if r.is_some() { (pause * 2).min(30) } else { 3 };
                        self.now.lock().unwrap().checked = Some(Instant::now());
                        self.tell(r);
                    }
                }
            }
            std::thread::sleep(Duration::from_secs(pause));
        }
    }

    // ---- a question

    /// So many questions in the last hour that the next one has to wait
    fn full(&self) -> Option<Trouble> {
        let mut now = self.now.lock().unwrap();
        while now.asked.front().is_some_and(|t| t.elapsed() > Duration::from_secs(3600)) {
            now.asked.pop_front();
        }
        if now.asked.len() < EACH_HOUR {
            return None;
        }
        Some(enough(seconds() as i64, now.asked.front()?.elapsed().as_secs() as i64))
    }

    /// Ok: all of the answer went through. What the other side said, after how many ms it began, and how many bytes came
    fn ask(&self, body: &[u8], to: &mut TcpStream) -> Result<(u16, u128, usize), Trouble> {
        let begin = Instant::now();
        if self.key.is_empty() {
            return Err(no_key());
        }
        if let Some(t) = self.used_up() {
            return Err(t);
        }
        if let Some(t) = self.full() {
            return Err(t);
        }
        self.now.lock().unwrap().asked.push_back(Instant::now());
        let mut far = self.connect()?;
        let mut head = Vec::with_capacity(1024);              // all at once: a buffer that grows leaves its old bytes behind, and the key is in them
        let _ = write!(head, "POST {}/chat/completions HTTP/1.1\r\nHost: {}\r\nContent-Type: application/json\r\nAccept: text/event-stream, application/json\r\nConnection: close\r\nContent-Length: {}\r\nAuthorization: Bearer ", self.path, self.host, body.len());
        head.extend_from_slice(&self.key);
        head.extend_from_slice(b"\r\n\r\n");
        let sent = far.write_all(&head).and_then(|()| far.write_all(body)).and_then(|()| far.flush());
        wipe(&mut head);
        let lost = || trouble("no answer", format!("The line to {} broke before the answer came.", self.host));
        sent.map_err(|_| lost())?;

        let (mut got, mut piece) = (Vec::new(), [0u8; 16 << 10]);
        let end = loop {
            if let Some(at) = find(&got, b"\r\n\r\n") {
                break at + 4;
            }
            let n = far.read(&mut piece).map_err(|_| lost())?;
            if n == 0 || got.len() > HEAD {
                return Err(lost());
            }
            got.extend_from_slice(&piece[..n]);
        };
        let status: u16 = got.get(9..12).and_then(|s| std::str::from_utf8(s).ok()).and_then(|s| s.parse().ok()).ok_or_else(lost)?;
        if status == 200 {
            self.tell(None);
            let (first, mut bytes) = (begin.elapsed().as_millis(), got.len());
            let mut good = to.write_all(&got).is_ok();
            while good {
                match far.read(&mut piece) {                   // an end without a goodbye is an error here. Whether something is missing, the letters themselves say
                    Ok(n) if n > 0 => {
                        bytes += n;
                        good = to.write_all(&piece[..n]).is_ok();
                    }
                    _ => break,
                }
            }
            return Ok((status, first, bytes));
        }
        while got.len() < end + (64 << 10) {
            match far.read(&mut piece) {
                Ok(n) if n > 0 => got.extend_from_slice(&piece[..n]),
                _ => break,
            }
        }
        Err(self.refused(status, &got[end..]))
    }

    fn refused(&self, status: u16, body: &[u8]) -> Trouble {
        // Whole or in chunks: what counts lies between the first and the last bracket
        let from = body.iter().position(|b| *b == b'{').unwrap_or(0);
        let to = body.iter().rposition(|b| *b == b'}').map_or(from, |t| t + 1);
        let said: serde_json::Value = serde_json::from_slice(body.get(from..to).unwrap_or(b"")).unwrap_or_default();
        let code = said["error"]["code"].as_str().map(str::to_string).or_else(|| said["error"]["code"].as_i64().map(|c| c.to_string())).unwrap_or_default();
        let code: String = code.chars().filter(char::is_ascii_alphanumeric).take(12).collect();
        let words = said["error"]["message"].as_str().unwrap_or("");
        log(&format!("refused: {status} {code}"));
        match status {
            401 | 403 => trouble("KEY REFUSED", format!("{} does not take the key ({status}). It stands in model.key on the card.", self.host)),
            429 if code == "1308" || code == "1310" => {
                if let Some(at) = reset_at(words).filter(|at| *at > seconds() as i64) {
                    self.now.lock().unwrap().spent = Some(at);
                    return self.used_up().unwrap_or_else(|| trouble("there", "Ask again."));
                }
                trouble("the plan is used up", "The plan of the model is used up. It did not say until when.")
            }
            429 => Trouble { again: true, ..trouble("too many questions at once", "Too many questions at once. In a moment it works again.") },
            500..=599 => trouble("a fault over there", format!("{} has a fault of its own ({status}).", self.host)),
            _ => {
                let plain: String = words.chars().filter(|c| !c.is_control()).take(200).collect();
                let plain = std::str::from_utf8(&self.key).map_or(String::new(), |k| plain.replace(k, "KEY"));
                trouble("there", format!("{} did not take this question ({status} {code}). {plain}", self.host))
            }
        }
    }

    fn visitor(&self, mut c: TcpStream) {
        let _ = (c.set_read_timeout(Some(Duration::from_secs(20))), c.set_write_timeout(Some(Duration::from_secs(30))), c.set_nodelay(true));
        let begin = Instant::now();
        let body = match question(&mut c, &self.model) {
            Ok(b) => b,
            Err((status, why)) => {
                log(&format!("not let through: {why}"));
                return answer(&mut c, status, why);
            }
        };
        trace('Q', &format!("POST https://{}{}/chat/completions, {} bytes", self.host, self.path, body.len()));
        match self.ask(&body, &mut c) {
            Ok((status, first, bytes)) => {
                log(&format!("{status}, {} ms", begin.elapsed().as_millis()));
                trace('A', &format!("HTTP {status}, begins after {first} ms, all of it after {} ms, {bytes} bytes", begin.elapsed().as_millis()));
            }
            Err(t) => {
                trace('E', &format!("after {} ms: {}", begin.elapsed().as_millis(), t.short));
                log(&format!("no answer after {} ms: {}", begin.elapsed().as_millis(), t.short));
                // 403: thClaws tries everything else four times, and nothing here gets better by that
                answer(&mut c, if t.again { "429 Too Many Requests" } else { "403 Forbidden" }, &t.long);
                self.tell(if t.short == "there" { None } else { Some(t) });
            }
        }
    }
}

fn no_key() -> Trouble {
    trouble("NO KEY: no model.key on the card", "There is no key for the model on this Pi. It belongs onto the card, into the file model.key, beside boot.txt.")
}

fn answer(c: &mut TcpStream, status: &str, why: &str) {
    let body = serde_json::json!({"error": {"message": why}}).to_string();
    let _ = write!(c, "HTTP/1.1 {status}\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: {}\r\n\r\n{body}", body.len());
}

/// The body of the one kind of request that may go through
fn question(c: &mut TcpStream, model: &str) -> Result<Vec<u8>, (&'static str, &'static str)> {
    const BAD: (&str, &str) = ("400 Bad Request", "this is not a question");
    let (mut got, mut piece) = (Vec::new(), [0u8; 16 << 10]);
    let end = loop {
        if let Some(at) = find(&got, b"\r\n\r\n") {
            break at + 4;
        }
        if got.len() > HEAD {
            return Err(("431 Too Large", "the head of this question is too long"));
        }
        match c.read(&mut piece) {
            Ok(n) if n > 0 => got.extend_from_slice(&piece[..n]),
            _ => return Err(BAD),
        }
    };
    let head = std::str::from_utf8(&got[..end]).map_err(|_| BAD)?;
    let mut lines = head.split("\r\n");
    if lines.next() != Some("POST /v1/chat/completions HTTP/1.1") {
        return Err(("404 Not Found", "only questions to the model go through here"));
    }
    let size = lines.filter_map(|l| l.split_once(':')).find(|(n, _)| n.eq_ignore_ascii_case("content-length")).and_then(|(_, v)| v.trim().parse::<usize>().ok()).ok_or(("411 Length Required", "how long is it?"))?;
    if size == 0 || size > BODY {
        return Err(("413 Too Large", "this question is too long"));
    }
    let mut body = got.split_off(end);
    let have = body.len().min(size);
    body.resize(size, 0);
    c.read_exact(&mut body[have..]).map_err(|_| BAD)?;
    let read: serde_json::Value = serde_json::from_slice(&body).map_err(|_| BAD)?;
    if read["model"].as_str() != Some(model) {
        return Err(("403 Forbidden", "only the model that stands in claw.txt"));
    }
    for tool in tools_before(&read) {
        trace('T', &tool);
    }
    serde_json::to_vec(&read).map_err(|_| BAD)                 // what we have read, and not what somebody else could read into it
}

fn main() {
    unsafe {
        libc::prctl(libc::PR_SET_DUMPABLE, 0, 0, 0, 0); // nobody of the same user looks into this memory, and it never lands in a file
        libc::setrlimit(libc::RLIMIT_CORE, &libc::rlimit { rlim_cur: 0, rlim_max: 0 });
        libc::signal(libc::SIGPIPE, libc::SIG_IGN);
        if libc::getuid() == 0 || libc::geteuid() == 0 {
            libc::_exit(2);
        }
    }
    let a: Vec<String> = std::env::args().collect();
    let [_, host, port, path, model, clock] = &a[..] else { std::process::exit(2) };

    let mut raw = Vec::with_capacity(4096);
    let _ = unsafe { std::fs::File::from_raw_fd(4) }.take(4000).read_to_end(&mut raw);
    let key: Vec<u8> = raw.split(|b| *b == b'\n').map(<[u8]>::trim_ascii).find(|l| !l.is_empty() && l[0] != b'#').unwrap_or(b"").to_vec();
    wipe(&mut raw);
    let good = key.len() >= 8 && key.len() <= 400 && key.iter().all(u8::is_ascii_graphic);
    if !key.is_empty() && !good {
        log("model.key: the first line is not a key");
    }

    let mut roots = RootCertStore { roots: webpki_roots::TLS_SERVER_ROOTS.to_vec() };
    if let Ok(der) = std::fs::read(TEST) {
        log("A TEST: this system trusts an authority of its own");
        let _ = roots.add(CertificateDer::from(der));
    }
    #[allow(deprecated)]                                       // it warns that ring knows no keys against quantum computers yet. The other one needs cmake and more
    let tls = ClientConfig::builder_with_provider(rustls::crypto::ring::default_provider().into())
        .with_safe_default_protocol_versions()
        .expect("TLS")
        .with_root_certificates(roots)
        .with_no_client_auth();
    let way = Arc::new(Way {
        host: host.clone(),
        port: port.parse().unwrap_or(443),
        path: path.clone(),
        model: model.clone(),
        clock: clock.clone(),
        key: if good { key } else { Vec::new() },
        tls: Arc::new(tls),
        now: Mutex::new(Now { state: Some(trouble("asks", "")), said: String::new(), spent: None, asked: VecDeque::new(), checked: None }),
        open: AtomicUsize::new(0),
    });
    let w = way.clone();
    std::thread::spawn(move || w.watch());

    let door = unsafe { TcpListener::from_raw_fd(3) };
    for c in door.incoming() {
        let Ok(mut c) = c else {
            std::thread::sleep(Duration::from_millis(100));
            continue;
        };
        if way.open.fetch_add(1, Ordering::SeqCst) >= AT_ONCE {
            way.open.fetch_sub(1, Ordering::SeqCst);
            answer(&mut c, "429 Too Many Requests", "Too many questions at once.");
            continue;
        }
        let w = way.clone();
        std::thread::spawn(move || {
            let last = c.try_clone();
            w.visitor(c);
            if let Ok(c) = last {
                let _ = c.shutdown(Shutdown::Write);
            }
            w.open.fetch_sub(1, Ordering::SeqCst);
        });
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn tools() {
        let call = serde_json::json!({"role": "assistant", "tool_calls": [{"id": "a", "function": {"name": "Read", "arguments": "{\"path\":\"/etc/passwd\"}"}}]});
        let back = serde_json::json!({"role": "tool", "tool_call_id": "a", "content": "12345"});
        let (one, two) = (serde_json::json!({"role": "user", "content": "x"}), serde_json::json!({"role": "user", "content": "y"}));
        assert_eq!(tools_before(&serde_json::json!({"messages": [one, call, back]})), ["Read {\"path\":\"/etc/passwd\"} -> 5 bytes"]);
        assert!(tools_before(&serde_json::json!({"messages": [one, call, back, two]})).is_empty());
        assert!(tools_before(&serde_json::json!({"messages": [one]})).is_empty() && tools_before(&serde_json::json!({})).is_empty());
    }

    #[test]
    fn hours() {
        // Z.ai on 29 December 2026: 16:44:20 over there was 15:44:20 here
        let at = reset_at("Usage limit reached for 5 hour. Your limit will reset at 2026-12-29 16:44:20").unwrap();
        assert_eq!(at, 1_798_533_860);
        assert_eq!(hour(at, at - 3600), "15:44");
        assert_eq!(hour(at, at - 86_400), "15:44 on 29 Dec");
        assert_eq!(hour(reset_at("reset at 2027-01-01 00:30:00").unwrap(), at), "23:30 on 31 Dec");
        assert_eq!(hour(reset_at("reset at 2028-02-29 12:00:00").unwrap(), at), "11:00 on 29 Feb");
        assert_eq!(enough(at, 600).short, "enough for this hour, until 16:35");
        for bad in ["", "reset at ", "reset at soon, very soon indeed", "reset at 2026-13-29 16:44:20", "reset at 2026-12-29 16:44", "reset at 2026-12-29 1\u{e01}:44:2"] {
            assert_eq!(reset_at(bad), None, "{bad}");
        }
    }
}
