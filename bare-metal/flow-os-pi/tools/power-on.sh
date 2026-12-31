#!/usr/bin/env bash
# Does what the firmware of a Raspberry Pi does, then becomes the Pi: reads config.txt on the SD card, and takes our system and the device
# tree from there, as they are now.
#   power-on.sh 4|3a+ [OPTION ...]        a Raspberry Pi 4 Model B or a 3 Model A+; options for QEMU
set -euo pipefail
cd /pi
rm -f qmp.sock serial.sock mic.sock hat.sock
exec > qemu.log 2>&1
board=$1; shift
case $board in
  4)   mine="[pi4] [all]"        firmware="start4.elf fixup4.dat bcm2711-rpi-4-b.dtb" ;;
  3a+) mine="[pi3] [pi3+] [all]" firmware="bootcode.bin start.elf fixup.dat" ;;
esac
card() { mcopy -n -o -i card.img@@4M "::$1" .; }
# Below a [filter] a line counts only on the boards that it names, until the next one. The last line that counts wins
setting() { tr -d '\r' < config.txt | awk -F '[ =]+' -v name="$1" -v mine="$mine" 'BEGIN { on = 1 } /^\[/ { on = index(mine, $1) } on && $1 == name { v = $2 } END { print v }'; }
card config.txt
kernel=$(setting kernel)
card "$kernel"
for f in $firmware; do card "$f"; done                         # without them a real one stays dark
if [ "$board" = 4 ]; then
  usb=xhci.0
  machine=(-M raspi4b -dtb bcm2711-rpi-4-b.dtb -device qemu-xhci,id=xhci,bus=pcie.1,msi=off,msix=off,p2=1,p3=0
           -netdev tap,id=cable,ifname=tap0,script=no,downscript=no -net nic,model=bcm2838-genet,netdev=cable,macaddr=00:00:5e:00:53:01)
else                                                           # one USB socket, and our system asks it for USB 1.1 only. No socket for a cable
  usb=usb-bus.0
  machine=(-M raspi3ap -global dwc2-usb.usb_version=1)
fi
# The Wi-Fi chip takes no other files than those of the tool box: like a real one, it does not start with a damaged one
mapfile -t whole < <(python3 -I /lab/tools/wifi-files.py)
exec qemu-system-aarch64 "${machine[@]}" "${whole[@]}" -kernel "$kernel" -drive if=sd,format=raw,file=card.img \
  -netdev tap,id=air,ifname=tap1,script=no,downscript=no -net nic,model=bcm43455,netdev=air,macaddr=00:00:5e:00:53:02 \
  -device usb-hub,id=hub,bus=$usb,port=1 -device usb-kbd,id=keyboard,bus=$usb,port=1.1 -device usb-tablet,id=tablet,bus=$usb,port=1.2 \
  -chardev socket,id=mic,path=mic.sock,server=on,wait=off -device usb-gomic,id=mic,chardev=mic,bus=$usb,port=1.4 \
  -chardev socket,id=serial,path=serial.sock,server=on,wait=off,logfile=serial.log,logappend=off -serial chardev:serial \
  -display none -vnc 127.0.0.1:1,share=force-shared,lossy=on -qmp unix:qmp.sock,server=on,wait=off "$@"
