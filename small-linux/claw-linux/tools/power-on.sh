#!/usr/bin/env bash
# Does what the firmware of a Pi 3 does with the card of net-boot-pi, then becomes the Pi.   power-on.sh WIDTH HEIGHT
set -euo pipefail
cd /pi
rm -f qmp.sock
exec > qemu.log 2>&1
for f in config.txt kernel8.img bootcode.bin start.elf fixup.dat; do mcopy -n -o -i card.img@@4M "::$f" .; done
nic=(-nic none)
[ "$(cat air 2> /dev/null)" != both ] || nic=(-netdev tap,id=chip,ifname=tap1,script=no,downscript=no -net nic,model=bcm43455,netdev=chip,macaddr=00:00:5e:00:53:01
  -global bcm43455.ssid="cat lab" -global bcm43455.passphrase="warm paws")
hat=(-chardev socket,id=hat,path=hat.sock,server=on,wait=off -device respeaker-2mic,id=hat,version=2,chardev=hat,speaker=said.raw)
[ ! -e no-hat ] || hat=()
exec qemu-system-aarch64 -M raspi3ap -kernel kernel8.img "${hat[@]}" -drive if=sd,format=raw,file=card.img "${nic[@]}" \
  -global bcm2835-fb.xres="$1" -global bcm2835-fb.yres="$2" -global bcm2835-fb.pixo=0 \
  -chardev socket,id=wire,path=serial.sock,server=on,wait=off,logfile=serial.log -serial chardev:wire -display none -qmp unix:qmp.sock,server=on,wait=off
