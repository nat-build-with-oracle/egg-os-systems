#!/usr/bin/env bash
# A card that has a loader already gets this one, and the place where it keeps a system. boot.txt stays as it is, and is never shown.
#
#   upgrade-card.sh CARD KERNEL       CARD: a device such as /dev/sdX, or an image in a file. KERNEL: .work/out/kernel8.img
#
# It stops, before it writes anything, if this is no card of net-boot-pi, if something else lies behind the first partition, or if somebody has mounted it. Then:
# the old loader stays on the card as kernel8.old, the new one is kernel8.img, and partition 2 (type da, 268 MB from 64 MB on) comes into being, empty. All of it is read back.
# The way back: the old MBR lies in ~/.cache/net-boot-pi/, and kernel8.old gets its name back. An old loader stops at a line "keep = ..." in boot.txt: take it out then.
set -euo pipefail
card=$(readlink -f "$1") kernel=$2 sudo=()
[ ! -b "$card" ] || sudo=(sudo -n)
new=$(mktemp -d); trap 'rm -r "$new"' EXIT
stop() { echo "STOP: $*. Nothing was written"; exit 1; }
get() { "${sudo[@]}" mcopy -n -o -i "$card@@4M" "::$1" - ; }
put() { "${sudo[@]}" mcopy -o -i "$card@@4M" "$1" "::$2"; }
mbr() { "${sudo[@]}" dd if="$card" bs=512 count=1 status=none; }

if [ -b "$card" ]; then
  [ "$(lsblk -dno TYPE "$card")" = disk ] || stop "$card is no whole disk"
  [ -z "$(lsblk -no MOUNTPOINTS "$card" | tr -d '\n ')" ] || stop "$card is mounted"
  size=$(lsblk -bdno SIZE "$card")
else size=$(stat -c %s "$card"); fi
[ "$(head -c 16777216 "$kernel" | grep -c "keeps no system yet")" != 0 ] || stop "$kernel is no loader that keeps a system"
mbr > "$new/mbr"
# What there is: "old", "done" (partition 2 is there), or a reason to stop. And the new MBR
is=$(python3 -Ic '
import struct, sys
b = bytearray(open(sys.argv[1], "rb").read()); size = int(sys.argv[2]) // 512
e = [(b[446 + 16 * i + 4], *struct.unpack_from("<II", b, 446 + 16 * i + 8)) for i in range(4)]
place = (0xda, 131072, 548864)
if len(b) != 512 or b[510:] != b"\x55\xaa" or b[440:444] != bytes.fromhex("4254454e"): print("this is no card of net-boot-pi")
elif e[0] != (0x0c, 8192, 122880): print("its first partition is another one")
elif size < place[1] + place[2]: print("it is smaller than 332 MB")
elif e[1] == place and not any(map(any, e[2:])): print("done")
elif any(map(any, e[1:])): print("there are other partitions on it")
else:
    b[462:478] = bytes([0, 0xfe, 0xff, 0xff, 0xda, 0xfe, 0xff, 0xff]) + struct.pack("<II", *place[1:]); open(sys.argv[3], "wb").write(b); print("old")
' "$new/mbr" "$size" "$new/mbr.new")
[ "$is" = old ] || [ "$is" = "done" ] || stop "$is"
before=$(get boot.txt | sha256sum); get kernel8.img > "$new/kernel.old"
[ -s "$new/kernel.old" ] || stop "it has no kernel8.img"

if [ "$is" = old ]; then
  keep=${XDG_CACHE_HOME:-$HOME/.cache}/net-boot-pi; mkdir -p "$keep"; cp "$new/mbr" "$keep/mbr-$(date +%Y%m%d-%H%M%S).bin"; echo "the old MBR: $(ls -t "$keep"/mbr-*.bin | head -1)"
  head -c 2097152 /dev/zero | "${sudo[@]}" dd of="$card" bs=1M seek=64 conv=notrunc,fsync status=none       # nothing that lies there from earlier times counts
  "${sudo[@]}" dd if="$new/mbr.new" of="$card" bs=512 conv=notrunc,fsync status=none
fi
cmp -s "$new/kernel.old" "$kernel" || { put "$new/kernel.old" kernel8.old; put "$kernel" kernel8.img; }
sync; [ ! -b "$card" ] || "${sudo[@]}" blockdev --flushbufs "$card"
[ "$is" = "done" ] || mbr | cmp -s - "$new/mbr.new" || { echo "FAILED: the MBR reads back as something else"; exit 1; }
get kernel8.img | cmp -s - "$kernel" || { echo "FAILED: kernel8.img reads back as something else"; exit 1; }
[ "$(get boot.txt | sha256sum)" = "$before" ] || { echo "FAILED: boot.txt is not what it was"; exit 1; }
[ ! -b "$card" ] || "${sudo[@]}" blockdev --rereadpt "$card" || true
echo "ok: kernel8.img $(sha256sum < "$kernel" | cut -c1-16), the old one is kernel8.old, boot.txt is the same, and there is a place to keep a system"
