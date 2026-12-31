"""late.py CARD KERNEL SECONDS: this program on this SD card finds, when it starts, that the Pi has been on for SECONDS already.
Where it reads the processor's counter, the machine code goes through a few unused bytes (between the exception vectors) that add to it."""
import struct, subprocess, sys

HZ, COUNTER, FREQUENCY, NOP = 62500000, 0xd53be020, 0xd53be000, 0xd503201f      # of QEMU's Pis; "mrs x0, cntpct_el0"; "mrs x0, cntfrq_el0"
card, add = [sys.argv[1] + "@@4M", "::" + sys.argv[2]], int(sys.argv[3]) * HZ
code = bytearray(subprocess.run(["mtype", "-i", *card], check=True, capture_output=True).stdout)
word = lambda at: struct.unpack_from("<I", code, at)[0]
jump = lambda at, to: 0x14000000 | (to - at) // 4 & 0x3ffffff
places = [at for at in range(0, len(code) - 4, 4) if word(at) & ~31 == COUNTER and word(at + 4) & ~31 == FREQUENCY]
free = [at + 4 for at in range(0, len(code) - 127, 128)
        if word(at) >> 26 == 5 and code[at + 4:at + 128] == struct.pack("<I", NOP) * 31]       # one jump, and nothing after it
if not places or len(free) < len(places):
    sys.exit(f"it reads the counter at {len(places)} places, and there is room for {len(free)}")
for at, to in zip(places, free):
    x = word(at) & 31
    struct.pack_into("<6I", code, to, COUNTER | x, *(m | (add >> s & 0xffff) << 5 | 16 for s, m in ((0, 0xd2800000), (16, 0xf2a00000), (32, 0xf2c00000))),
                     0x8b100000 | x << 5 | x, jump(to + 20, at + 4))       # read; x16 = add; x += x16; back
    struct.pack_into("<I", code, at, jump(at, to))
subprocess.run(["mcopy", "-o", "-i", card[0], "-", card[1]], input=code, check=True)
print(f"{len(places)} places changed")
