#!/usr/bin/env bash
# The orb of the chip beside somebody who draws into /dev/fb0 (chip.h, test/hand.c), where there is no Pi: a small x86 computer in QEMU with the kernel of this one and its virtual graphics
# card, vkms. After that the real orb-chip of claw-linux: its pages, the arrow, flames, muted, with a picture of each in .work/virtual/*.png. Nothing gets loaded into the kernel of this computer. The card has layers but cannot make them larger, and the processor draws. For Ubuntu with /dev/kvm; a minute
set -euo pipefail
lab=$(cd "$(dirname "$0")/.." && pwd); v=$lab/.work/virtual; k=$(uname -r); lib=/usr/lib/x86_64-linux-gnu; mkdir -p "$v/get"
[ -d "$v/kernel" ] || { (cd "$v/get" && apt-get download "linux-image-$k" > /dev/null); mkdir "$v/kernel"; dpkg-deb -x "$v"/get/linux-image-*.deb "$v/kernel"; }          # /boot is only for root
r=$(mktemp -d -p "$v" root.XXXX); trap 'rm -r "$r"' EXIT
mkdir -p "$r"/{bin,dev,proc,sys,lib/m,usr/share/drirc.d,usr/share/glvnd/egl_vendor.d}
gcc -std=gnu17 -O2 -Wall -Wextra -Werror -DEGL_NO_X11 -DMESA_EGL_NO_X11_HEADERS -I/usr/include/libdrm -o "$r/bin/hand" "$lab/test/hand.c" -lEGL -lGLESv2 -lgbm -ldrm -lm
linux=$lab/../claw-linux; tree=${CLAW_PI_TREE:-$lab/../../bare-metal/claw-pi/.work/tree/src}
[ -d "$tree/core" ] || { echo "First ../../bare-metal/claw-pi/build, or CLAW_PI_TREE=.../claw-pi/.work/tree/src" >&2; exit 1; }
flags=(-std=gnu17 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -DEGL_NO_X11 -DMESA_EGL_NO_X11_HEADERS -I/usr/include/libdrm "-I$tree/core" "-I$tree/pi" "-I$linux/src" "-I$lab/src")
gcc "${flags[@]}" -DCHIP -o "$r/bin/orb-chip" "$linux/hat/orb.c" "$tree"/core/{flow,sound,thai,thai-font,thai-words}.c -lEGL -lGLESv2 -lgbm -ldrm -lm
gcc "${flags[@]}" -o "$r/bin/look" "$lab/test/look.c" -ldrm
python3 -c '
import math, struct, sys
v = [int(9000 * math.sin(i * .021) * (1 + math.sin(i * .0021)) / 2 + 5000 * math.sin(i * .083)) for i in range(8192)]
sys.stdout.buffer.write(struct.pack("<I8192h", 8192, *v))' > "$r/show"
printf 'L0 สวัสดีครับ นี่คือวงกลมจากชิปกราฟิก\nA1 What do you see?\nN2 test\n.\n' > "$r/words"
printf '07:00:01\tHEARD\t0 a row of the page Debug\n07:00:02\tMODEL\t1 and a second one\n.\n' > "$r/debug"
cp /usr/bin/busybox "$r/bin/"; for a in sh mount insmod sleep poweroff cat mkdir cp mv od kill grep tar echo ls dd; do ln -s busybox "$r/bin/$a"; done
files=("$lib/gbm/dri_gbm.so" "$lib/dri/kms_swrast_dri.so" "$lib/dri/vkms_dri.so" "$lib/libEGL_mesa.so.0")
{ printf '%s\n' "${files[@]}"; for f in "$r/bin/hand" "${files[@]}"; do ldd "$f" | grep -o '/[^ ]*'; done; } | sort -u | while read -r f; do mkdir -p "$r$(dirname "$f")"; [ -e "$r$f" ] || cp -L "$f" "$r$f"; done
cp /usr/share/glvnd/egl_vendor.d/50_mesa.json "$r/usr/share/glvnd/egl_vendor.d/"; cp "$lab/src/orb.frag" "$r/"
zstd -dqc "/lib/modules/$k/kernel/drivers/gpu/drm/vkms/vkms.ko.zst" > "$r/lib/m/vkms.ko"
cat > "$r/init" <<'I'
#!/bin/sh
export PATH=/bin; mount -t proc p /proc; mount -t sysfs s /sys; mount -t devtmpfs d /dev; mount -t debugfs g /sys/kernel/debug
insmod /lib/m/vkms.ko enable_overlay=1; sleep 1
hand /orb.frag; echo "RC $?"
hand /orb.frag die; echo "KILLED $?"; sleep 1
grep=$(cat /sys/kernel/debug/dri/0/state); case $grep in *"allocated by = hand"*) echo "BAD  after a kill something of it is still on the monitor" ;; *"allocated by = [fbcon]"*) echo "ok   after a kill fb0 is on the monitor again, alone" ;; *) echo "BAD  after a kill nothing is on the monitor" ;; esac
T=/run/talk; mkdir -p $T /shots /run/state; : > /run/state/screen; cp /show /words /debug $T/; echo -n L > $T/show.is; echo T > $T/view
put() { echo "$2" > $T/new; mv $T/new $T/$1; }                  # never half a file
shot() { sleep 2; look /shots/$1.ppm > /shots/$1.txt || echo "BAD  no picture of $1"; echo "     $1: $(cat /shots/$1.txt | while read -r l; do echo -n "$l; "; done)"; }
want() { [ "$(grep -c . /shots/$1.txt)" = $2 ] && echo "ok   $1: $2 layers" || echo "BAD  $1: not $2 layers"; }
cat /dev/zero 2> /dev/null > /dev/fb0; echo "     fb0: $(od -An -tx1 -N8 /dev/fb0)"
export ORB_SHADER=/orb.frag; orb-chip $T/show 20 40 208 208 0.2 2> /orb.log & p=$!
shot terminal; want terminal 2
put pointer "100 120 1"; shot arrow; want arrow 3; put pointer "600 500 1"; shot elsewhere; want elsewhere 2; put pointer "100 120 0"
echo F > $T/view; shot flow; want flow 2; put pointer "300 300 1"; echo -n T > $T/show.is; shot flames; want flames 2; put pointer "300 300 0"
echo -n M > $T/show.is; echo D > $T/view; shot debug; want debug 2
kill -0 $p && echo "ok   it still runs" || echo "BAD  it is gone"
kill $p; sleep 1; look /shots/after.ppm > /shots/after.txt; want after 1; while read -r l; do echo "     $l"; done < /orb.log
tar -cf /dev/vda -C /shots . ; echo THE END; poweroff -f
I
chmod 755 "$r"; chmod +x "$r/init"; (cd "$r" && find . | cpio -o -H newc --quiet | zstd -q -3) > "$v/root.zst"
truncate -s 40M "$v/shots.tar"
timeout 90 qemu-system-x86_64 -enable-kvm -cpu host -smp 4 -m 1500 -nographic -no-reboot -nic none -vga none -drive "file=$v/shots.tar,format=raw,if=virtio" -kernel "$v/kernel/boot/vmlinuz-$k" -initrd "$v/root.zst" -append "console=ttyS0 quiet panic=1" > "$v/log" 2>&1 < /dev/null || echo "qemu: rc $?"
mkdir -p "$v/shots"; tar -C "$v/shots" -xf "$v/shots.tar" 2> /dev/null || true
for f in "$v"/shots/*.ppm; do [ ! -f "$f" ] || python3 -c 'import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])' "$f" "$v/$(basename "$f" .ppm).png"; done
tr -d '\r' < "$v/log" > "$v/said"; grep -aE '^(ok|BAD|RC|KILLED|     )' "$v/said" | cut -c1-200 || true
if ! grep -aq 'THE END' "$v/said"; then tail -n 20 "$v/said"; exit 1; fi
grep -aqx 'RC 0' "$v/said" && ! grep -aq '^BAD' "$v/said"
