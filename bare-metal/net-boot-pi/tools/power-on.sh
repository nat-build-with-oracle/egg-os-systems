#!/usr/bin/env bash
# Does what the firmware of a Pi 3 does, then becomes the Pi: takes the kernel from the card as it is now.   power-on.sh WIDTH HEIGHT [MORE FOR QEMU ...]
set -euo pipefail
cd /pi
# When each step was done, and how the computer was then: it may stand still for want of memory or of its disk
stage() {
  local at=$EPOCHREALTIME k v how= some full of
  for of in memory io; do { read -r _ some _; read -r _ v _ _ full; } < "/proc/pressure/$of"; how+=", $of some $some full $v $full us"; done
  while read -r k v; do [ "$k" != pgmajfault ] || how+=", major faults $v"; done < /proc/vmstat
  echo "$at $1$how" >> power.log
}
rm -f power.log; stage "the script runs"
rm -f qmp.sock
exec > qemu.log 2>&1
card() { mcopy -n -o -i card.img@@4M "::$1" .; }
card config.txt; stage "config.txt is read"; kernel=kernel8.img
# What the firmware does with its flag for one start: /pi/tryboot plays the flag, and is gone before anything starts
if [ -e tryboot ]; then rm tryboot; card tryboot.txt; kernel=$(tr -d '\r' < tryboot.txt | sed -n 's/^kernel=//p'); fi
card "$kernel"
for f in bootcode.bin start.elf fixup.dat; do card "$f"; done  # without them a real one stays dark
stage "the firmware and the kernel are read, QEMU begins"
exec qemu-system-aarch64 -M raspi3ap -kernel "$kernel" -drive if=sd,format=raw,file=card.img -nic none \
  -global bcm2835-fb.xres="$1" -global bcm2835-fb.yres="$2" -global bcm2835-fb.pixo=0 \
  -serial file:serial.log -display none -qmp unix:qmp.sock,server=on,wait=off "${@:3}"
