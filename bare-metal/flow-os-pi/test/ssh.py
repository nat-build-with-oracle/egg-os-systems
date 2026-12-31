#!/usr/bin/env python3
"""src/core/ssh.c against the clients of others: OpenSSH, and dropbear, PuTTY and asyncssh if they are here.
(paramiko 3.5 does not know chacha20-poly1305, so it finds no common method.)

  ssh.py SERVER [SECONDS]      the program made from test/ssh-server.c; for how long it tries one session after the other in the end (5)

Nothing listens anywhere: each client starts its own server and talks with it through a pipe (ProxyCommand). SSH=PROGRAM is another OpenSSH.
"""
import concurrent.futures, hashlib, importlib.util, os, pathlib, pty, pwd, random, re, select, shutil, signal, subprocess, sys, tempfile, time

SERVER, SECONDS = pathlib.Path(sys.argv[1]).resolve(), float(sys.argv[2]) if len(sys.argv) > 2 else 5
SSH = os.environ.get("SSH", "ssh")
SEED = "1f" * 32
PATIENCE = 120
failed = 0


def check(good, text):
    global failed
    failed += not good
    print(f"{'ok' if good else 'FAILED'} {text}", flush=True)
    return good


def run(*command, data=b"", env=None, **more):
    return subprocess.run([str(c) for c in command], input=data, capture_output=True, timeout=PATIENCE, env=env or ENV, **more)


def known_here():
    try:
        return pwd.getpwuid(os.getuid())
    except KeyError:
        return None


def setup():
    """Keys, and a name for this user: ssh wants one, and in the tool box we are only a number."""
    global ENV
    (HOME / "me.c").write_text("""#include <pwd.h>
struct passwd *getpwuid(uid_t u)
{
    static struct passwd p = { .pw_name = "me", .pw_passwd = "", .pw_gecos = "", .pw_dir = "%s", .pw_shell = "/bin/sh" };
    p.pw_uid = p.pw_gid = u;
    return &p;
}
""" % HOME)
    subprocess.run(["gcc", "-shared", "-fPIC", "-o", "me.so", "me.c"], check=True)
    ENV = {**os.environ, "HOME": str(HOME), "LOGNAME": "me"}
    if not known_here():
        ENV["LD_PRELOAD"] = str(HOME / "me.so")
    ENV.pop("SSH_AUTH_SOCK", None)
    for name, kind in (("key", "ed25519"), ("second", "ed25519"), ("wrong", "ed25519"), ("rsa", "rsa"), ("ecdsa", "ecdsa")):
        run("ssh-keygen", "-q", "-t", kind, "-N", "", "-C", f"{name} of me", "-f", name, check=True)
    (HOME / "flow.txt").write_text("".join(f"ssh_key = {(HOME / f'{n}.pub').read_text()}" for n in ("key", "second")))


def server(flow="flow.txt", seed=SEED, *more): return f"env -u LD_PRELOAD {SERVER} {HOME / flow} {seed} {' '.join(more)}"


def ssh(*what, options=(), key="key", proxy=None, data=b"", **more):
    keys = ("-o", "IdentityFile=" + str(HOME / key), "-o", "IdentitiesOnly=yes") if key else ()
    return run(SSH, "-F", "none", "-o", f"ProxyCommand={proxy or server()}", "-o", "StrictHostKeyChecking=accept-new", "-o", "UserKnownHostsFile=known",
               *keys, *options, "pi", *what, data=data, **more)


def shell(line, data): return line.encode() + b"\n" + data


def commands():
    r = ssh("echo hello  world")
    check((r.returncode, r.stdout) == (0, b"hello  world\n"), f"a command: {r.stdout} status {r.returncode}")
    check(ssh("status 42").returncode == 42, "its exit status")
    r = ssh("nonsense")
    check((r.returncode, r.stdout) == (127, b"nonsense?\n"), "127 for a command that there is not")
    check(ssh("who", key="second").stdout == b"second of me\n", "the server knows which key it was")
    r = ssh(data=b"echo a\necho b\r\nnonsense\n\nstatus 7")
    check((r.returncode, r.stdout) == (7, b"a\nb\nnonsense?\n"), f"lines from a pipe, the last one without its end: {r.stdout} status {r.returncode}")
    check(ssh(data=b"").returncode == 0, "nothing from a pipe")
    for n in (0, 1, 70000, 1500000):                           # what "try" gets on the Pi: a kernel
        sent = random.Random(n).randbytes(n)
        r = ssh("swallow it", data=sent)
        check((r.returncode, r.stdout) == (0, sent), f"a command that takes its input gets all {n} bytes of it, and then the end")
    r = ssh("who", options=("-tt",))
    check(r.stdout == b"key of me, at a terminal\r\n", "a command at a terminal: its lines end with \\r\\n")
    check(ssh("x" * 199).stdout == b"x" * 199 + b"?\n", "the longest command")
    r = ssh("x" * 200)
    check(r.returncode == 255 and b"exec request failed" in r.stderr, "one that is too long is refused, not cut")
    p = subprocess.Popen([SSH, "-F", "none", "-q", "-o", f"ProxyCommand={server()}", "-o", "UserKnownHostsFile=known", "-i", "key", "pi", "wait 4"], stdin=subprocess.PIPE, env=ENV)
    start = time.time()
    try:
        p.stdin.write(b"y" * 3000000)
        p.stdin.close()
        took = time.time() - start
    except BrokenPipeError:
        took = None                                            # the command was over, and the client still had some
    check(p.wait() == 0 and took and took < 3.5, f"a command of 4 s that does not read what comes in: its client has got rid of 3 MB after {took and round(took, 1)} s")


def terminal():
    child, at = pty.fork()
    if not child:
        os.chdir(HOME)
        os.execvpe(SSH, [SSH, "-F", "none", "-q", "-o", f"ProxyCommand={server()}", "-o", "UserKnownHostsFile=known", "-i", str(HOME / "key"), "pi"], ENV)
    got = b""

    def until(what):
        nonlocal got
        end = time.time() + 30
        while what not in got and time.time() < end:
            if select.select([at], [], [], 0.2)[0]:
                try:
                    got += os.read(at, 65536)
                except OSError:
                    break
        seen, found, got = got.partition(what)
        return bool(found) and seen
    good = until(b"test> ") is not False
    os.write(at, b"echo hellp\x7fo\r")
    good = good and until(b"hello\r\n") is not False and until(b"test> ") is not False
    os.write(at, b"who\r")
    good = good and until(b"key of me, at a terminal\r\n") is not False
    os.write(at, b"\x04")
    until(b"never")
    check(good and os.waitstatus_to_exitcode(os.waitpid(child, 0)[1]) == 0, "a terminal: prompt, a correction, Ctrl-D")
    os.close(at)


def much():
    lines = b"".join(b"%d: the quick brown fox jumps over the lazy dog\n" % i for i in range(60000))
    check(ssh("count 60000").stdout == lines, f"{len(lines)} bytes from the server")
    r = ssh("count 60000", options=("-v", "-o", "RekeyLimit=100K"))
    times = r.stderr.count(b"NEWKEYS received")
    check(r.stdout == lines and times > 20, f"the same, with new keys {times} times in the middle of it")
    data = random.Random(1).randbytes(2000000)
    check(ssh(data=shell("mirror", data)).stdout == data, f"{len(data)} bytes there and back")
    r = ssh(data=shell("mirror", data), options=("-v", "-o", "RekeyLimit=70K"))
    times = r.stderr.count(b"NEWKEYS received")
    check(r.stdout == data and times > 40, f"the same with new keys {times} times")
    r = ssh(data=shell("mirror", data[:300000]), options=("-v", "-o", "RekeyLimit=1K"))
    times = r.stderr.count(b"NEWKEYS received")
    check(r.stdout == data[:300000] and times > 40, f"and with new keys as often as this client can, {times} times")
    check(ssh(data=shell("mirror", data[:50000]), proxy=server("flow.txt", SEED, "1")).stdout == data[:50000], "what comes in arrives byte by byte")
    p = subprocess.Popen([SSH, "-F", "none", "-q", "-o", f"ProxyCommand={server()}", "-o", "UserKnownHostsFile=known", "-i", HOME / "key", "pi", "count 60000"],
                         stdout=subprocess.PIPE, env=ENV)
    time.sleep(3)
    slow = b""
    while piece := p.stdout.read(40000):
        slow += piece
        time.sleep(0.01)
    check(slow == lines and p.wait() == 0, "somebody who reads slowly gets all of it")


def refused():
    for name in ("wrong", "rsa", "ecdsa"):
        r = ssh("who", key=name)
        check(r.returncode == 255 and not r.stdout and b"Permission denied (publickey)" in r.stderr, f"a key that is not in the list ({name})")
    r = ssh("who", key=None, options=("-o", "PreferredAuthentications=password,keyboard-interactive,hostbased,gssapi-with-mic", "-o", "NumberOfPasswordPrompts=3"))
    check(r.returncode == 255 and b"Permission denied (publickey)" in r.stderr, "a password")
    (HOME / "none.txt").write_text("fps = 30\n")
    check(ssh("who", proxy=server("none.txt")).returncode == 255, "without any key in the list nobody gets in")
    many = [x for i in range(25) for x in ("-i", f"k{i}")]
    for i in range(25):
        run("ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", f"k{i}")
    check(ssh("who", options=many[:24], key="wrong").returncode == 255 and b"too many tries" in ssh("who", options=many, key="wrong").stderr, "25 wrong keys are too many")
    check(ssh("who", options=(*many[:36], "-i", "key"), key="wrong").stdout == b"key of me\n", "18 wrong ones and then the right one are not")
    r = ssh("who", proxy=server("flow.txt", "2e" * 32))
    check(r.returncode == 255 and b"REMOTE HOST IDENTIFICATION HAS CHANGED" in r.stderr, "another server under the same name: the client notices")
    for option, wrong in (("Ciphers=aes256-gcm@openssh.com", b"no matching cipher"), ("KexAlgorithms=ecdh-sha2-nistp256", b"no matching key exchange"),
                          ("HostKeyAlgorithms=rsa-sha2-512", b"no matching host key")):
        r = ssh("who", options=("-o", option))
        check(r.returncode == 255 and wrong in r.stderr, f"only another method: {option}")
    r = ssh("who", options=("-R", "2222:localhost:22", "-o", "ExitOnForwardFailure=no"))
    check(r.stdout == b"key of me\n" and b"remote port forwarding failed" in r.stderr, "no port gets opened here for others")
    r = run(SSH, "-F", "none", "-o", f"ProxyCommand={server()}", "-o", "UserKnownHostsFile=known", "-i", "key", "-W", "example.com:80", "pi")
    check(r.returncode == 255 and b"open failed: unknown channel type" in r.stderr, "nor a way through to somewhere else")
    r = ssh("who", options=("-A", "-X", "-o", "SendEnv=HOME", "-o", "SetEnv=A=b", "-o", "Compression=yes"))
    check(r.stdout == b"key of me\n", "agent, X11, environment and packing are refused, and the command runs")
    r = ssh("sftp", options=("-s",))
    check(r.returncode == 255 and b"subsystem request failed" in r.stderr, "no sftp")


def ways():
    for kex in ("curve25519-sha256", "curve25519-sha256@libssh.org", "mlkem768x25519-sha256", "ecdh-sha2-nistp256,curve25519-sha256"):
        r = ssh("who", options=("-v", "-o", f"KexAlgorithms={kex}"))
        check(r.stdout == b"key of me\n" and b"kex: algorithm: " + kex.rpartition(",")[2].encode() + b"\n" in r.stderr.replace(b"\r", b""), f"key exchange {kex}")
    check(ssh("who", options=("-o", "MACs=umac-64@openssh.com")).stdout == b"key of me\n", "a client that knows none of the seals that nobody uses here")
    if b"\nkexalgorithms mlkem768x25519-sha256," in run(SSH, "-G", "-F", "none", "pi").stdout:
        check(b"kex: algorithm: mlkem768x25519-sha256\n" in ssh("who", options=("-v",)).stderr.replace(b"\r", b""), "a client that may choose takes the exchange with ML-KEM")
    else:
        print("not tried: this client does not begin with ML-KEM by itself", flush=True)
    r = ssh("wait 4", options=("-o", "ServerAliveInterval=1", "-o", "ServerAliveCountMax=2"))
    check(r.returncode == 0, "a client that asks each second whether the server is alive")
    r = ssh("wait 12")
    check(r.returncode == 0, "and a server that asks the client")
    master = [SSH, "-F", "none", "-q", "-o", f"ProxyCommand={server()}", "-o", "UserKnownHostsFile=known", "-i", "key", "-S", "master"]
    p = subprocess.Popen([*master, "-M", "pi", "wait 6"], env=ENV, stdin=subprocess.DEVNULL)
    time.sleep(2)
    r = run(*master, "pi", "who")
    check(r.stdout == b"key of me\n" and p.wait() == 0, "one connection for several sessions (ControlMaster): the second one makes its own")


def gone():
    """A client that dies: its server must notice."""
    p = subprocess.Popen([SSH, "-F", "none", "-q", "-o", f"ProxyCommand=exec {server()} 2> gone.txt", "-o", "UserKnownHostsFile=known", "-i", "key", "pi", "count 100000000"],
                         stdout=subprocess.PIPE, env=ENV)
    p.stdout.read(100000)
    p.send_signal(signal.SIGKILL)
    p.wait()
    time.sleep(2)
    check(not run("pgrep", "-f", f"{SERVER.name} {HOME}").stdout, "the client was killed in the middle: the server ends, too")


def others():
    if shutil.which("dbclient") and known_here():
        run("dropbearconvert", "openssh", "dropbear", "key", "key.db")
        def dropbear(*what, data=b""): return run("dbclient", "-y", "-y", "-i", "key.db", "-J", server(), *what, data=data)
        check(dropbear("me@pi", "who").stdout == b"key of me\n", "dropbear: a command")
        r = dropbear("-T", "me@pi", data=b"echo a\nstatus 3\n")
        check((r.returncode, r.stdout) == (3, b"a\n"), "dropbear: lines from a pipe")
        check(len(dropbear("me@pi", "count 20000").stdout.splitlines()) == 20000, "dropbear: 20000 lines")
        r = run("dbclient", "-y", "-y", "-J", server(), "me@pi", "who")
        check(r.returncode and not r.stdout, "dropbear: without a key")
    if shutil.which("plink"):
        run("puttygen", "key", "-O", "private", "-o", "key.ppk")
        print = run("ssh-keygen", "-l", "-f", "known").stdout.split()[1].decode()
        def putty(*what, data=b""): return run("plink", "-batch", "-ssh", "-hostkey", print, "-i", "key.ppk", "-proxycmd", server(), *what, data=data)
        check(putty("me@pi", "who").stdout == b"key of me\n", "PuTTY: a command")
        r = putty("-T", "me@pi", data=b"echo a\nstatus 3\n")
        check((r.returncode, r.stdout) == (3, b"a\n"), "PuTTY: lines from a pipe")
        check(len(putty("me@pi", "count 20000").stdout.splitlines()) == 20000, "PuTTY: 20000 lines")
        r = run("plink", "-batch", "-ssh", "-hostkey", print, "-proxycmd", server(), "me@pi", "who")
        check(r.returncode and not r.stdout, "PuTTY: without a key")
    if importlib.util.find_spec("asyncssh"):
        r = run(sys.executable, "-c", f"""
import asyncio, asyncssh, sys
async def main():
    async with asyncssh.connect("pi", username="me", known_hosts=None, client_keys=["key"], proxy_command={server()!r}.split(), rekey_bytes=50000) as c:
        r = await c.run("who"); print(r.stdout, r.exit_status, end="")
    async with asyncssh.connect("pi", username="me", known_hosts=None, client_keys=["key"], proxy_command={server()!r}.split(), rekey_bytes=50000) as c:
        r = await c.run("count 20000"); print(len(r.stdout.splitlines()), r.exit_status)
asyncio.run(main())
""", env={**ENV, "LD_PRELOAD": ""})
        check(r.stdout == b"key of me\n 020000 0\n", f"asyncssh: a command, and 20000 lines with new keys on the way {r.stdout} {r.stderr[-300:].decode()}")


def again_and_again():
    """One session after the other, of all kinds, four at a time."""
    end, chance = time.time() + SECONDS, random.Random(SEED)

    def one(i):
        if i and time.time() > end:
            return None
        what, data = chance.randrange(4), chance.randbytes(chance.randrange(30000))
        options = ("-o", f"RekeyLimit={chance.choice(('default none', '4K', '20K'))}", "-o", "KexAlgorithms=" + chance.choice(("curve25519-sha256", "mlkem768x25519-sha256")))
        proxy = server("flow.txt", SEED, chance.choice(("", "7", "300")))
        if what == 0:
            r, wanted = ssh(data=shell("mirror", data), options=options, proxy=proxy), data
        elif what == 1:
            r, wanted = ssh("count 200", options=options, proxy=proxy), b"".join(b"%d: the quick brown fox jumps over the lazy dog\n" % k for k in range(200))
        elif what == 2:
            r, wanted = ssh(f"echo {i}", options=options, proxy=proxy), b"%d\n" % i
        else:
            r = ssh("who", options=options, proxy=proxy, key="wrong")
            return r.returncode == 255 and not r.stdout or f"{i}: {r}"
        return r.returncode == 0 and r.stdout == wanted or f"{i}: {r.returncode} {r.stderr[-300:]}"
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        results = [r for r in pool.map(one, range(1000000 if SECONDS > 60 else 20000)) if r is not None]
    bad = [r for r in results if r is not True]
    check(not bad, f"{len(results)} sessions one after the other {bad[:3] or ''}")


with tempfile.TemporaryDirectory() as folder:
    HOME = pathlib.Path(folder)
    os.chdir(HOME)
    setup()
    print(subprocess.run([SSH, "-V"], capture_output=True, text=True, env=ENV).stderr.strip())
    for part in (commands, terminal, much, refused, ways, gone, others, again_and_again):
        try:
            part()
        except Exception as e:
            check(False, f"{part.__name__}: {type(e).__name__} {e}")
sys.exit(bool(failed))
