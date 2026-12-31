"""usbfault.py CASE: faults that QEMU's USB devices do not have, for the program while it runs, through QEMU's own debugger port.
It says "ready", waits until the program gets there, and goes away again. /pi/kernel.elf says where everything is.
  silent N          the next N first questions to a device get no answer
  power PORT S C [lost]  the hub that reports something next has just lost the power of its sockets 1 and 2; PORT 0: it says so itself, with status S and
                    change C; else its socket PORT says it. Asked again, it answers as it is; or, with "lost", not at all
  edge N            the memory for the next N bytes begins 64 bytes before a multiple of 64 KB; says where these N bytes from a device go
  contexts          when the next device is there: where the controller keeps each of them
  held              the controller does not let go of the next device that is pulled out
  requests [AT...]  the requests that are open: how many, and their buffers; then for each buffer AT whether it is still in use"""
import json, signal, socket, struct, subprocess, sys

PC, SP, LR = 32, 31, 30
symbols = {}
for line in subprocess.run(["aarch64-none-elf-nm", "-C", "/pi/kernel.elf"], check=True, capture_output=True, text=True).stdout.splitlines():
    at, _, name = line.partition(" ")
    if at and ")::" not in name:                                # what is inside of a function has its name, too
        symbols[name[2:].split("(")[0]] = int(at, 16)


def lines(path):
    s = socket.socket(socket.AF_UNIX)
    s.connect(path)
    return s, s.makefile("rwb", buffering=0)


monitor, qmp = lines("/pi/qmp.sock")
qmp.readline()
for c in ({"execute": "qmp_capabilities"}, {"execute": "human-monitor-command", "arguments": {"command-line": "gdbserver unix:/tmp/gdb.sock,server=on,wait=off"}}):
    qmp.write(json.dumps(c).encode() + b"\n")
    while "return" not in json.loads(qmp.readline()):
        pass
qmp.close()                                                     # it talks to one at a time
monitor.close()
debugger, stream = lines("/tmp/gdb.sock")
debugger.settimeout(30)


def ask(command):
    debugger.sendall(b"$%s#%02x" % (command.encode(), sum(command.encode()) & 255))
    while stream.read(1) != b"$":
        pass
    answer = b""
    while (c := stream.read(1)) != b"#":
        answer += c
    stream.read(2)
    debugger.sendall(b"+")
    return answer.decode()


def must(command):
    if (answer := ask(command)) != "OK":
        sys.exit(f"{command[:40]}: {answer}")


def read(at, n):
    return b"".join(bytes.fromhex(ask(f"m{at + i:x},{min(n - i, 1024):x}")) for i in range(0, n, 1024))


def write(at, data): must(f"M{at:x},{len(data):x}:{data.hex()}")
def word(at): return struct.unpack("<Q", read(at, 8))[0]
def get(r): return int.from_bytes(bytes.fromhex(ask(f"p{r:x}")), "little")
def put(r, value): must(f"P{r:x}={(value & 2**64 - 1).to_bytes(8, 'little').hex()}")


def go(*places):                                                # until the program is at one of these: names, or addresses
    places = [symbols[p] if isinstance(p, str) else p for p in places]
    if get(PC) in places:                                       # a breakpoint here would stop it at once
        ask("s")
    for p in places: must(f"Z0,{p:x},4")
    stopped = ask("c")
    for p in places: must(f"z0,{p:x},4")
    if "thread:" in stopped:
        must("Hg" + stopped.split("thread:")[1].split(";")[0])
    return get(PC)


def answer(value):                                              # the function where it stands does nothing, and returns this
    put(0, value)
    put(PC, get(LR))


def call(name, *arguments):                                     # at the beginning of a function: another one first
    here, before = get(PC), [get(r) for r in range(32)]
    for r, a in enumerate(arguments): put(r, a)
    put(LR, here)
    put(PC, symbols[name])
    while go(here) != here or get(SP) != before[SP]:
        pass
    for r, a in enumerate(before): put(r, a)


def silent(n):
    for _ in range(int(n)):
        go("CUSBHostController::GetDescriptor")
        answer(-1)


def power(port, status, change, lost=""):
    port = int(port)
    begin = go("CUSBStandardHub::HandlePortStatusChange")
    before = [get(r) for r in range(32)]
    if not port:
        put(LR, begin)
        put(PC, symbols["CUSBStandardHub::HandleHubStatusChange"])
    end = min(at for at in symbols.values() if at > begin)
    def asked():                                                # GET_STATUS, and not from where the hub looks through all its sockets
        while go("CUSBHostController::ControlMessage") and ((get(3) & 255, get(5) & 65535) != (0, port) or port and not begin < get(LR) < end):
            pass
    asked()
    for p in 1, 2:
        call("CUSBHostController::ControlMessage", get(0), get(1), 0x23, 1, 8, p, 0, 0)                   # CLEAR_FEATURE PORT_POWER
    write(get(6), struct.pack("<HH", int(status, 0), int(change, 0)))
    answer(4)
    if lost:
        asked()
        answer(-1)
    if not port:
        go(begin)
        for r, a in enumerate(before): put(r, a)


def edge(n):
    n = int(n)
    while go("CHeapAllocator::DoAllocate") and get(1) != n:
        pass
    heap, bucket = get(0), get(0) + 32
    while struct.unpack("<I", read(bucket, 4))[0] < n:
        bucket += 16
    write(bucket + 8, bytes(8))                                 # no block of this size waits to be used again
    write(heap + 8, struct.pack("<Q", (word(heap + 8) + 128 | 65535) - 127))
    while go("CUSBHostController::GetDescriptor") and get(5) != n:
        pass
    print(get(4))


def contexts():
    go("CXHCISlotManager::AssignDevice")
    table = word(get(0) + 16)
    go(get(LR))
    print(json.dumps([at for at, in struct.iter_unpack("<Q", read(table + 8, 8 * 32)) if at]))


def held():
    go("CXHCICommandManager::DisableSlot")
    answer(-2)                                                  # it did not answer in time


def requests(*buffers):
    pool = word(symbols["CUSBRequest::s_pAllocator"])
    size, count, memory, free = word(pool), word(pool + 8) & 2**32 - 1, word(pool + 24), word(pool + 32)
    blocks = read(memory, size * count)
    unused = set()
    while free:
        unused.add(free)
        free, = struct.unpack_from("<Q", blocks, free - memory + 8)
    print(json.dumps([struct.unpack_from("<Q", blocks, at - memory + 32)[0] for at in range(memory, memory + size * count, size) if at not in unused]))
    print(json.dumps([read(int(b) - 64, 4) == b"AMLB" for b in buffers]))


ask("?")                                                        # it stands still now
signal.signal(signal.SIGALRM, lambda *_: sys.exit("the program never got there"))
signal.alarm(20)
print("ready", flush=True)
try:
    {f.__name__: f for f in (silent, power, edge, contexts, held, requests)}[sys.argv[1]](*sys.argv[2:])
finally:
    signal.alarm(0)
    debugger.sendall(b"\3")                                     # it may run, after sys.exit
    ask("D")                                                    # and goes on
