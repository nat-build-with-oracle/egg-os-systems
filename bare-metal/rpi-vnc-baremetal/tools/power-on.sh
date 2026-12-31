#!/usr/bin/env bash
# Does what the firmware of a Raspberry Pi does, then becomes the Pi: reads config.txt on the SD card, and takes our program, vnc.txt
# and the device tree from there, as they are now.
#   power-on.sh WxH [NAME=VALUE ...]     the size that the monitor asks for; what the Wi-Fi network of a Pi 3 A+ has other than the usual
# /pi/board says which Raspberry Pi it is: pi4 or pi3a.
set -euo pipefail
cd /pi
rm -f qmp.sock vnc.txt cmdline.txt
card() { mcopy -n -o -i card.img@@4M "::$1" .; }
board=$(cat board) section=pi4
[ "$board" = pi4 ] || section=pi3+
setting() {                                                     # the last one in the parts for every board and for this one
  tr -d '\r' < config.txt | awk -v part="[$section]" '/^\[/ { off = $0 != "[all]" && $0 != part } !off' | sed -n "s/^$1[ =]//p" | tail -1
}
must() { [ "$2" = "$3" ] || { echo "config.txt: $1 is \"$2\", and has to be $3" > qemu.log; exit 1; }; }
card config.txt
kernel=$(setting kernel) tree=bcm2711-rpi-4-b.dtb
read -r settings place <<< "$(setting initramfs)"
# QEMU chooses these places itself, so a mistake would show up on a real Pi only
must arm_64bit "$(setting arm_64bit)" 1
must kernel_address "$(setting kernel_address)" 0x80000                          # where Circle links a program: MEM_KERNEL_START
card "$kernel"
card cmdline.txt 2> /dev/null || : > cmdline.txt                # and without this one: a card may be older than it
IFS= read -r -d '' options < cmdline.txt || true                # with the end of its line, if it has one
if [ "$board" = pi3a ]; then                                    # its one USB port has a hub in it; the program reads the card itself
  # The chip takes only the three files that tools/Dockerfile downloads, as the driver sends them: the settings without their comments,
  # the third one with zeros up to a multiple of 8 bytes
  air=(-global bcm43455.firmware-sha256=3075cb0bdc4b28ed4f08e01b1a216d0ebc70f4022d9d3272a4a43b3c90456e60
       -global bcm43455.settings-sha256=a8215ebb905b4d1ed5cb3cfbdaa74b2591e8b65e3db838fed0c63f5226e61d80
       -global bcm43455.clm-sha256=1aa685e0b68b0798bcb4ad0f5a5bafc4d352d4036291ad9259f8ef330666e5ad)
  for a in "${@:2}"; do air+=(-global "bcm43455.$a"); done
  exec qemu-system-aarch64 -M raspi3ap -kernel "$kernel" -append "$options" -drive if=sd,format=raw,file=card.img \
    -global bcm2835-fb.xres="${1%x*}" -global bcm2835-fb.yres="${1#*x}" \
    -global bcm43455.ssid="cat lab" -global bcm43455.passphrase="warm paws" "${air[@]}" \
    -netdev tap,id=air,ifname=tap0,script=no,downscript=no -net nic,model=bcm43455,netdev=air,macaddr=00:00:5e:00:53:01 \
    -device usb-hub,id=socket,bus=usb-bus.0,port=1 \
    -device usb-kbd,id=keyboard,bus=usb-bus.0,port=1.1 -device usb-tablet,id=tablet,bus=usb-bus.0,port=1.2 \
    -serial file:serial.log -display none -vnc "$([ ! -f /pi/only ] || echo 127.0.0.1):1,share=force-shared" \
    -qmp unix:qmp.sock,server=on,wait=off > qemu.log 2>&1
fi
must "the address behind initramfs" "$place" 0x10000000
card "$tree"
card "$settings" 2> /dev/null || settings=                      # the firmware goes on without it, too
exec qemu-system-aarch64 -M raspi4b -kernel "$kernel" -dtb "$tree" ${settings:+-initrd "$settings"} -append "$options" \
  -global bcm2835-fb.xres="${1%x*}" -global bcm2835-fb.yres="${1#*x}" \
  -netdev tap,id=cable,ifname=tap0,script=no,downscript=no -net nic,model=bcm2838-genet,netdev=cable,macaddr=00:00:5e:00:53:01 \
  -device qemu-xhci,id=xhci,bus=pcie.1,msi=off,msix=off,p2=1,p3=0 -device usb-hub,bus=xhci.0,port=1 \
  -device usb-kbd,id=keyboard,bus=xhci.0,port=1.1 -device usb-tablet,id=tablet,bus=xhci.0,port=1.2 \
  -serial file:serial.log -display none -vnc "$([ ! -f /pi/only ] || echo 127.0.0.1):1,share=force-shared" \
  -qmp unix:qmp.sock,server=on,wait=off > qemu.log 2>&1
