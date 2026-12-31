#!/usr/bin/env bash
# Does what the firmware of a Raspberry Pi 3 Model A+ does, then becomes the Pi: reads config.txt on the SD card and takes our program from there.
#   power-on.sh WxH [NAME=VALUE ...]     the size that the monitor asks for; what the Wi-Fi of the board has other than the usual
# /pi/stick says what is at the USB port: "hub" a hub with keyboard, tablet and the stick; "alone" only the stick; "none" keyboard and tablet, no stick;
# "stranger" the same with a USB device that nobody here knows (it is for people who read Braille); "wrong" only that one;
# "cable" only a USB network adapter; "both" a hub with keyboard, tablet, stick and adapter
set -euo pipefail
cd /pi
rm -f qmp.sock vnc.txt cmdline.txt
card() { mcopy -n -o -i card.img@@4M "::$1" .; }
card config.txt
setting() { tr -d '\r' < config.txt | awk '/^\[/ { off = $0 != "[all]" && $0 != "[pi3+]" } !off' | sed -n "s/^$1[ =]//p" | tail -1; }
must() { [ "$(setting "$1")" = "$2" ] || { echo "config.txt: $1 is \"$(setting "$1")\", and has to be $2" > qemu.log; exit 1; }; }
must arm_64bit 1
must kernel_address 0x80000                                     # QEMU chooses this place itself, so a mistake would show up on a real Pi only
kernel=$(setting kernel)
for f in "$kernel" cmdline.txt bootcode.bin start.elf fixup.dat; do card "$f"; done            # without the last three a real one stays dark
IFS= read -r -d '' options < cmdline.txt || true
usb=(-device usb-hub,id=socket,bus=usb-bus.0,port=1 -device usb-kbd,id=keyboard,bus=usb-bus.0,port=1.1 -device usb-tablet,id=tablet,bus=usb-bus.0,port=1.2)
# Both access points have the same name and password: which of the two Wi-Fis is used, the address says
stick="usb-rt3070,id=stick,netdev=there,mac=00:00:5e:00:53:03,bus=usb-bus.0,ssid=cat lab,passphrase=warm paws"
there=(-netdev tap,id=there,ifname=tap0,script=no,downscript=no)
adapter=usb-net,id=adapter,netdev=wire,mac=00:00:5e:00:53:0a,bus=usb-bus.0
wire=(-netdev tap,id=wire,ifname=tap2,script=no,downscript=no)
case $(cat stick) in                                           # "none": as it is
  hub) usb+=("${there[@]}" -device "$stick,port=1.3") ;;
  cable) usb=("${wire[@]}" -device "$adapter,port=1") ;;
  both) usb+=("${there[@]}" -device "$stick,port=1.3" "${wire[@]}" -device "$adapter,port=1.4") ;;
  alone) usb=("${there[@]}" -device "$stick,port=1") ;;
  stranger) usb+=(-chardev file,id=nobody,path=/dev/null -device usb-braille,id=stranger,chardev=nobody,bus=usb-bus.0,port=1.3) ;;
  wrong) usb=(-chardev file,id=nobody,path=/dev/null -device usb-braille,id=stranger,chardev=nobody,bus=usb-bus.0,port=1) ;;
esac
air=(-global bcm43455.firmware-sha256=3075cb0bdc4b28ed4f08e01b1a216d0ebc70f4022d9d3272a4a43b3c90456e60
     -global bcm43455.settings-sha256=a8215ebb905b4d1ed5cb3cfbdaa74b2591e8b65e3db838fed0c63f5226e61d80
     -global bcm43455.clm-sha256=1aa685e0b68b0798bcb4ad0f5a5bafc4d352d4036291ad9259f8ef330666e5ad
     -global bcm43455.ssid="cat lab" -global bcm43455.passphrase="warm paws")
for a in "${@:2}"; do air+=(-global "bcm43455.$a"); done
exec qemu-system-aarch64 -M raspi3ap -kernel "$kernel" -append "$options" -drive if=sd,format=raw,file=card.img \
  -global bcm2835-fb.xres="${1%x*}" -global bcm2835-fb.yres="${1#*x}" "${air[@]}" \
  -netdev tap,id=air,ifname=tap1,script=no,downscript=no -net nic,model=bcm43455,netdev=air,macaddr=00:00:5e:00:53:01 "${usb[@]}" \
  -serial file:serial.log -display none -vnc :1,share=force-shared -qmp unix:qmp.sock,server=on,wait=off > qemu.log 2>&1
