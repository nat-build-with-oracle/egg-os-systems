"""serial.py COMMAND: runs it in the shell that the Pi has on its serial port, and prints what it says. Ends with its exit code."""
import random, re, socket, sys, time

s = socket.socket(socket.AF_UNIX)
s.connect("/pi/serial.sock")
s.settimeout(0.2)
seen, n, end = "", random.randint(10000, 99999), time.monotonic() + 40


def read():
    global seen
    try:
        seen += s.recv(65536).decode(errors="replace").replace("\r", "")
    except TimeoutError:
        pass
    if time.monotonic() > end:
        sys.exit("the Pi does not answer")


while not re.search(r"[#$] $", seen):                           # the first Enter opens the shell
    s.sendall(b"\n")
    for _ in range(5):
        read()
# In one piece, as the log of the viewer goes to the same port. What we type comes back, too: there the two words have quotes in them
s.sendall(f"""x=$({sys.argv[1]} 2>&1); y=$?; echo "BEG""IN{n}
$x
EN""D{n} $y"\n""".encode())
while not (found := re.search(rf"BEGIN{n}\n(.*)\nEND{n} (\d+)\n", seen, re.S)):
    read()
print(found[1])
sys.exit(int(found[2]))
