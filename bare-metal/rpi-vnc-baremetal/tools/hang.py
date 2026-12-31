"""hang.py: makes the program on the Pi hang, as a mistake in it would: the processor finds a jump to itself where it is just working.
Goes through QEMU's own debugger port."""
import json, socket, sys, time


def lines(path):
    s = socket.socket(socket.AF_UNIX)
    s.connect(path)
    return s, s.makefile("rwb", buffering=0)


_, qmp = lines("/pi/qmp.sock")
qmp.readline()
for c in ({"execute": "qmp_capabilities"}, {"execute": "human-monitor-command", "arguments": {"command-line": "gdbserver unix:/tmp/gdb.sock,server=on,wait=off"}}):
    qmp.write(json.dumps(c).encode() + b"\n")
    while "return" not in json.loads(qmp.readline()):
        pass
debugger, _ = lines("/tmp/gdb.sock")
debugger.settimeout(5)


def ask(command):
    debugger.sendall(b"$%s#%02x" % (command, sum(command) & 255))
    answer = b""
    while answer.count(b"#") == 0 or len(answer.split(b"#")[-1]) < 2:
        answer += debugger.recv(4096)
    debugger.sendall(b"+")
    return answer.lstrip(b"+")[1:].split(b"#")[0]


ask(b"?")                                                       # it stands still now
pc = int.from_bytes(bytes.fromhex(ask(b"p20").decode()), "little")
if ask(b"M%x,4:00000014" % pc) != b"OK":                        # "b ." is 0x14000000
    sys.exit("could not write into its memory")
ask(b"D")                                                       # and goes on
print(f"it hangs at {pc:#x}")
