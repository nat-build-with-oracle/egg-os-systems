#!/usr/bin/env bash
# A second card for the Pi, written in the card reader of the machine black. It never writes a card of net-boot-pi: the one in the Pi may be the only one with its boot.txt.
#
#   spare-card.sh look                       what is on the card in the reader, and the line that would write it. Changes nothing
#   spare-card.sh write ID SIZE IMAGE SHA    ID and SIZE: from "look" ("none": a card without a table of partitions). SHA: the SHA-256 of IMAGE, 64 digits
#   --image FILE first                       a file plays the card, for the tests. Never a device
#
# Only with Nat's word for that card. It takes 4 to 130 GB; all other cards here are written by ../../tools/flash.sh, which only takes 16 GB
set -euo pipefail
reader=/dev/disk/by-id/usb-Generic_Mass-Storage-0:0 sudo=(sudo -n)
stop() { echo "STOP: $*. Nothing was written"; exit 1; }
if [ "${1:-}" = --image ]; then [ -f "$2" ] || stop "$2 is no file"; card=$2 sudo=(); shift 2; reader=; fi
[ "${1:-}" = look ] && [ $# = 1 ] || { [ "${1:-}" = write ] && [ $# = 5 ]; } || { sed -n '2,8p' "$0"; exit 2; }

right_place() {                                                # black's USB reader, a medium that can be taken out, and nobody uses it
  local tran rm mounted
  [ -n "$reader" ] || { size=$(stat -c %s "$card"); return; }
  [ -e "$reader" ] || stop "there is no such card reader here"
  card=$(readlink -f "$reader"); tran=$(lsblk -dno TRAN "$card") rm=$(lsblk -dno RM "$card" | tr -d ' ') size=$(lsblk -bdno SIZE "$card" | tr -d ' ')
  [ "$tran" = usb ] && [ "$rm" = 1 ] || stop "$card is not the card reader"
  mounted=$(lsblk -no MOUNTPOINTS "$card" | tr -d '\n '); [ -z "$mounted" ] || stop "$card is mounted"
}
# One line: partitions, names, how much is used. Nothing of what is in the files, and none of their names. Ends with 1 and the reason if it may not be written. The last word is its ID
inside() {
  "${sudo[@]}" python3 -Ic '
import json, os, struct, subprocess, sys
f = open(sys.argv[1], "rb"); size = int(sys.argv[2]); S = 512
def at(where, n): f.seek(where); return f.read(n)
def u(b, k, n): return int.from_bytes(b[k:k + n], "little")
def gb(n): return f"{n / 1e9:.1f} GB" if n >= 1e9 else f"{n / 1e6:.0f} MB"
def no(why): print(why); sys.exit(1)
def clean(b): return "".join(chr(c) if 32 < c < 127 else " " for c in b.split(b"\0")[0]).strip()
def look(start, long):                                         # (what, its name, bytes in use or None)
    b = at(start, 8192)
    if b[82:87] == b"FAT32":
        sectors, per, first = u(b, 32, 4), b[13], u(b, 14, 2) + b[16] * u(b, 36, 4); info = at(start + u(b, 48, 2) * S, S); free = u(info, 488, 4); name = clean(b[71:82])
        root = at(start + (first + (u(b, 44, 4) - 2) * per) * S, per * S)                 # the name may stand in the root folder, too
        for k in range(0, len(root), 32):
            if root[k] and root[k] != 0xe5 and root[k + 11] == 8: name = clean(root[k:k + 11])
        all_ = (sectors - first) // max(per, 1); return "FAT32", name, (all_ - free) * per * S if free <= all_ else None
    if b[54:58] == b"FAT1": return "FAT16", clean(b[43:54]), None
    if b[3:8] == b"EXFAT": return "exFAT", "", long * b[112] // 100 if b[112] <= 100 else None
    if b[3:7] == b"NTFS": return "NTFS", "", None
    s = b[1024:2048]
    if s[56:58] == b"\x53\xef":
        block = 1024 << u(s, 24, 4); wide = u(s, 96, 4) & 0x80; n = u(s, 4, 4) | (u(s, 0x150, 4) << 32 if wide else 0); free = u(s, 12, 4) | (u(s, 0x158, 4) << 32 if wide else 0); return "ext", clean(s[120:136]), (n - free) * block
    return "unknown", "", None
if size < S: no("there is no card in the reader")
first = at(0, S)
if len(first) != S or not at(size - S, S): no("it cannot be read to its end")
r = subprocess.run(["sfdisk", "--json", sys.argv[1]], capture_output=True, text=True); table = json.loads(r.stdout)["partitiontable"] if not r.returncode else {}
ident = table.get("id", "").lower().removeprefix("0x") or "none"; has = first[510:] == b"\x55\xaa"
parts = [(p["start"] * S, p["size"] * S, p.get("name", "")) for p in table.get("partitions", [])]
found = [(n, long, name, *look(start, long)) for n, (start, long, name) in enumerate(parts, 1)] or [(0, size, "", *look(0, size))]
names = " ".join(f"{x[2]} {x[4]}" for x in found).upper(); raw = first[440:444][::-1].hex()
print(f"{gb(size)}: " + ("no partitions, " if not parts else "") + ", ".join((f"{n}: " if n else "") + f"{what} {gb(long)}" + (f" \"{name}\"" if name else "") + (f" [{label}]" if label else "") + (f", {gb(used)} used" if used is not None else ", how much is used is not known") for n, long, label, what, name, used in found))
early = at(0, 40 << 20)
if raw == "4e455442" or "NETBOOT" in names or b"NETBOOT" in early: no("this is a card of net-boot-pi (4e455442, NETBOOT). Maybe the only one with its boot.txt")
if raw == "57494649" or "CATLAB" in names: no("this is the card CATLAB (57494649)")
if "BOOTFS" in names or b"bootfs" in early: no("there is a bootfs on it: a card of Raspberry Pi OS, with settings and maybe passwords")
if not 3.5e9 <= size <= 130e9: no(f"{gb(size)} is not between 4 and 130 GB")
if has and ident == "none" and not (first[82:87] == b"FAT32" or first[54:58] == b"FAT1" or first[3:8] in (b"EXFAT", b"NTFS ")): no("its table of partitions cannot be read")
print(ident)' "$card" "$size"
}
allowed() { local all; all=$(inside) && good=1 || good=; id=${all##*$'\n'} line=${all%$'\n'*}; }

exec 9> /tmp/flash-now.lock; flock -n 9 || stop "somebody writes a card just now"
right_place; allowed; echo "$line"; [ -n "$good" ] || stop "$id"
if [ "$1" = look ]; then echo "ID $id, SIZE $size. If Nat says yes to this card:"; echo "  $0 write $id $size IMAGE SHA"; exit; fi
image=$4 n=$(stat -c %s "$4")
[ "$(sha256sum < "$image" | cut -d' ' -f1)" = "$5" ] || stop "the image has another SHA-256"
[ "$n" -lt "$size" ] || stop "the image is larger than the card"
right_place; allowed                                           # once more, right before the writing
[ -n "$good" ] || stop "$id"
[ "$id" = "$2" ] || stop "the card in the reader has the ID $id, not $2"
[ "$size" = "$3" ] || stop "the card in the reader has $size bytes, not $3"
"${sudo[@]}" dd if="$image" of="$card" bs=4M conv=fsync,notrunc status=none
[ -z "$reader" ] || "${sudo[@]}" blockdev --flushbufs "$card"
direct=; [ -z "$reader" ] || direct=direct,
[ "$("${sudo[@]}" dd if="$card" bs=4M iflag=${direct}count_bytes count="$n" status=none | sha256sum | cut -d' ' -f1)" = "$5" ] || { echo "FAILED: the card gives back something else. Do not use it"; exit 1; }
echo "written and read back: $n bytes, equal in every byte"
[ -z "$reader" ] || "${sudo[@]}" blockdev --rereadpt "$card" || true
