"""ADDRESS COUNT MS SIZES...: sends COUNT pings of each size (bytes of data), one every MS ms but never more than 4 without an answer, waits up to 5 s for the last answers, and compares every byte. Prints a line for each
size with a loss, and one for all of them. ping itself does not wait for a slow last answer"""
import os, select, socket, struct, sys, time
to, count, ms, *sizes = sys.argv[1:]; count = int(count); ms = float(ms) / 1000
sizes = [s for a in sizes for s in (range(int(a.split("-")[0]), int(a.split("-")[1]) + 1) if "-" in a else [int(a)])]
s = socket.socket(socket.AF_INET, socket.SOCK_RAW, socket.IPPROTO_ICMP); s.connect((to, 0)); me = os.getpid() & 0xffff
def check(b):
    n = sum(struct.unpack(f"!{(len(b) + 1) // 2}H", b + b"\0" * (len(b) % 2))); n = (n >> 16) + (n & 0xffff); return ~(n + (n >> 16)) & 0xffff
waiting, sent, wrong, times, lost, number = {}, 0, 0, [], {}, 0
def take(until):
    global wrong
    while (left := until - time.time()) > 0 or left > -1:
        if not select.select([s], [], [], max(0, left))[0]: return
        b = s.recv(4096); b = b[(b[0] & 15) * 4:]
        if b[0] != 0 or struct.unpack("!H", b[4:6])[0] != me: continue
        if (w := waiting.pop(struct.unpack("!H", b[6:8])[0], None)): times.append((time.time() - w[1]) * 1000); wrong += b[8:] != w[2]
        if not waiting and until - time.time() > 1 or len(waiting) < 4 and ms < .002 and until - time.time() < 1: return
for size in sizes:
    for i in range(count):
        number = number + 1 & 0xffff; data = os.urandom(size); h = struct.pack("!BBHHH", 8, 0, 0, me, number); h = struct.pack("!BBHHH", 8, 0, check(h + data), me, number)
        waiting[number] = size, time.time(), data; s.send(h + data); sent += 1; take(time.time() + ms); end = time.time() + 5
        while len([w for w in waiting.values() if w[1] > end - 10]) > 3 and time.time() < end: take(time.time() + .001)
take(time.time() + 5)
for size, *_ in waiting.values(): lost[size + 42] = lost.get(size + 42, 0) + 1
times.sort(); print(f"{sent} pings of {len(sizes)} sizes: {len(times)} answers, {wrong} with wrong bytes, {times[len(times) // 2] if times else 0:.1f} ms (longest {times[-1] if times else 0:.0f}), lost for {len(lost)} lengths of frames {dict(list(lost.items())[:12])}")
sys.exit(bool(waiting) or wrong > 0)
