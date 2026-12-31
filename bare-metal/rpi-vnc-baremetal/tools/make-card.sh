#!/usr/bin/env bash
# In the tool box: puts our program for each board, its settings and the firmware on an SD card: /work/out/rpi-vnc-baremetal.img
# The same files make the same image, byte by byte.
set -euo pipefail
cd /work/out
export SOURCE_DATE_EPOCH=1767225600 TZ=UTC
new=$(mktemp -d -p /work)
trap 'rm -rf "$new" "$new.img"' EXIT
size=64 start=4                                                # MB: of the partition, and before it
cp /opt/firmware/{start4.elf,fixup4.dat,bcm2711-rpi-4-b.dtb,LICENCE.broadcom,COPYING.linux,bootcode.bin,start.elf,fixup.dat} kernel8-rpi{3,4}.img "$new"
text() { sed 's/$/\r/' > "$new/$1"; }                           # Windows shows it as lines, too
for f in /lab/card/*; do text "${f##*/}" < "$f"; done
printf '%s ' "$(cat /lab/card/cmdline.txt)" > "$new/cmdline.txt"  # one line without an end: Circle would read "78\r", which is no number

# The licences: what must be with every copy
head_of() { sed -n '\#^//#!q; s#^// \{0,1\}##p' "$1"; }         # the comment at the top of a source file
{ cat /lab/LICENCES.md; printf '\nThis card was made from commit %s.\n' "$COMMIT"; } | text LICENCES.txt
text COPYING.txt < /lab/LICENSE
head_of /lab/src/core/shapes.c | text LICENCE-font.txt
head_of /lab/src/core/keymaps.c | text LICENCE-keymaps.txt
{
  echo "Notices of others in the parts of Circle that our program has in it. First its lib/usb/README, then lib/cxa_guard.cpp."
  echo; cat "$CIRCLE/lib/usb/README"
  echo; sed -n '/^\/\/ The semantic/,/^#include/s#^// \{0,1\}##p' "$CIRCLE/lib/cxa_guard.cpp"
} | text LICENCE-circle.txt
{
  echo "Parts of kernel8-rpi3.img, for its Wi-Fi and SD card. First wpa_supplicant, then the driver of the Wi-Fi chip, from Plan 9, then FatFs,"
  echo "then the driver of the SD card."
  echo; cat "$CIRCLE_PI3/addon/wlan/hostap/COPYING"
  echo; cat "$CIRCLE_PI3/addon/wlan/Plan9License"
  echo; cat "$CIRCLE_PI3/addon/fatfs/LICENSE.txt"
  echo; head_of "$CIRCLE_PI3/addon/SDCard/emmc.cpp"
  echo; head_of "$CIRCLE_PI3/addon/SDCard/sdhost.cpp"
} | text LICENCE-wifi.txt
for f in LICENCE-wifi.txt:"Jouni Malinen" LICENCE-wifi.txt:"Lucent Public License" LICENCE-wifi.txt:ChaN LICENCE-wifi.txt:"John Cronin" \
         LICENCE-wifi.txt:"Phil Elwell" LICENCE-font.txt:"SIL OPEN FONT LICENSE" LICENCE-keymaps.txt:"Permission is hereby granted" LICENCE-circle.txt:"LLVM Release License" \
         LICENCE-circle.txt:"Embedded Xinu"; do
  grep -q "${f#*:}" "$new/${f%%:*}" || { echo "${f%%:*} has not got its text: ${f#*:}" >&2; exit 1; }
done
mkdir "$new/firmware"                                          # the program of the Wi-Fi chip
cp /opt/wifi/* "$new/firmware"
text firmware/LICENCE.cypress < /lab/tools/LICENCE.cypress
chmod 644 "$new"/*.* "$new"/firmware/*
touch -d @$SOURCE_DATE_EPOCH "$new"/firmware/* "$new"/*

truncate -s $((size + start))M "$new.img"
printf 'label: dos\nlabel-id: 0x56434e34\n%d, %d, c, *\n' $((start * 2048)) $((size * 2048)) | sfdisk -q "$new.img"
partition=$new.img@@${start}M
mformat -i "$partition" -F -c 1 -T $((size * 2048)) -h 16 -s 63 -H $((start * 2048)) -N 56434e34 -v RPI-VNC ::
mcopy -s -m -i "$partition" "$new"/* ::
mv "$new.img" rpi-vnc-baremetal.img
{
  echo "rpi-vnc-baremetal.img: a VNC viewer for the Raspberry Pi 4 Model B and the Raspberry Pi 3 Model A+, without an operating system"
  echo "made from commit $COMMIT"
  sha256sum rpi-vnc-baremetal.img kernel8-rpi4.img kernel8-rpi3.img
} > rpi-vnc-baremetal.txt
mdir -/ -i rpi-vnc-baremetal.img@@${start}M :: | sed -n '3,$p'
