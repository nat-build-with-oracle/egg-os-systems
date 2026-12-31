#!/usr/bin/env bash
# Does what the firmware of a Raspberry Pi does, then becomes the Pi: reads config.txt on the SD card, and takes the kernel, the device
# tree and the words for Linux from there, as they are now.
#   power-on.sh WxH [WORDS FOR LINUX ...]     the size that the monitor asks for
# /pi/board says which Raspberry Pi it is: pi4, pi3a or pi3b. /pi/air: what the Wi-Fi network of a Pi 3 A+ has other than the usual.
set -euo pipefail
cd /pi
rm -f ./*.sock kernel8.img tree.dtb tree.new overlay.dtbo cmdline.txt
card() { mcopy -n -o -i card.img@@4M "::$1" "${2:-.}"; }
case $(cat board) in
  pi4) section=pi4 tree=bcm2711-rpi-4-b.dtb model="Raspberry Pi 4 Model B Rev 1.1" ;;
  pi3a) section=pi3+ tree=bcm2710-rpi-3-b-plus.dtb model="Raspberry Pi 3 Model A Plus Rev 1.0" ;;
  pi3b) section=pi3 tree=bcm2710-rpi-3-b.dtb model="Raspberry Pi 3 Model B Rev 1.2" ;;      # QEMU has not its network port
esac
settings() {                                                    # all of one name in the parts for every board and for this one
  tr -d '\r' < config.txt | awk -v part="[$section]" '/^\[/ { off = $0 != "[all]" && $0 != part } !off' | sed -n "s/^$1=//p"
}
must() { [ "$2" = "$3" ] || { echo "config.txt: $1 is \"$2\", and has to be $3" > qemu.log; exit 1; }; }
card config.txt
must arm_64bit "$(settings arm_64bit | tail -1)" 1
must enable_uart "$(settings enable_uart | tail -1)" 1
card "$(settings kernel | tail -1)" kernel8.img
card "$tree" tree.dtb
for overlay in $(settings dtoverlay); do                        # small changes of the device tree
  card "overlays/$overlay.dtbo" overlay.dtbo
  fdtoverlay -i tree.dtb -o tree.new overlay.dtbo 2> qemu.log
  mv tree.new tree.dtb
done
fdtput -t s tree.dtb / model "$model"
card cmdline.txt
serial=$(fdtget tree.dtb /aliases serial0)                      # the firmware puts the right name in the place of "serial0"
case $serial in */serial@7e201000) serial=ttyAMA0 ;; *) serial=ttyS0 ;; esac
# The size of the monitor: the firmware asks it, and tells the driver of the picture in these words. Blue comes first in memory (fbswap=1);
# QEMU calls that pixo=0
depth=$(settings framebuffer_depth | tail -1)
picture="bcm2708_fb.fbwidth=${1%x*} bcm2708_fb.fbheight=${1#*x} bcm2708_fb.fbdepth=${depth:-16} bcm2708_fb.fbswap=1"
words="$picture $(sed "s/serial0/$serial/" cmdline.txt) ${*:2}"

all=(-kernel kernel8.img -dtb tree.dtb -drive if=sd,format=raw,file=card.img
  -global bcm2835-fb.xres="${1%x*}" -global bcm2835-fb.yres="${1#*x}" -global bcm2835-fb.pixo=0
  -chardev socket,id=serial,path=serial.sock,server=on,wait=off,logfile=serial.log -serial chardev:serial
  -display none -vnc "$([ ! -f /pi/only ] || echo 127.0.0.1):1,share=force-shared" -qmp unix:qmp.sock,server=on,wait=off)
if [ "$section" != pi4 ]; then                                  # the one USB port of an A+ has a hub in it
  pm=$(fdtget tree.dtb /__symbols__ pm)                         # QEMU lacks one of its two sets of registers, and Linux would stop there
  read -r -a registers <<< "$(fdtget -t x tree.dtb "$pm" reg)"
  fdtput -t x tree.dtb "$pm" reg "${registers[@]:0:2}"
  fdtput -t s tree.dtb "$pm" reg-names pm
  air=()
  while IFS= read -r one; do air+=(-global "bcm43455.$one"); done < <(printf 'ssid=cat lab\npassphrase=warm paws\n'; cat air 2> /dev/null)
  air+=(-netdev tap,id=air,ifname=tap0,script=no,downscript=no -net nic,model=bcm43455,netdev=air,macaddr=00:00:5e:00:53:01)
  machine=raspi3ap
  [ "$section" = pi3+ ] || { machine=raspi3b; air=(-net none); }
  exec qemu-system-aarch64 -M $machine "${all[@]}" -append "$words" "${air[@]}" \
    -device usb-hub,id=socket,bus=usb-bus.0,port=1 \
    -device usb-kbd,id=keyboard,bus=usb-bus.0,port=1.1 -device usb-tablet,id=tablet,bus=usb-bus.0,port=1.2 > qemu.log 2>&1
fi
# The address of the network port: a real board has it in its memory for such things
fdtput -t bx tree.dtb "$(fdtget tree.dtb /aliases ethernet0)" local-mac-address 00 00 5e 00 53 01
exec qemu-system-aarch64 -M raspi4b "${all[@]}" -append "$words" \
  -netdev tap,id=cable,ifname=tap0,script=no,downscript=no -net nic,model=bcm2838-genet,netdev=cable,macaddr=00:00:5e:00:53:01 \
  -device qemu-xhci,id=xhci,bus=pcie.1,msi=off,msix=off,p2=1,p3=0 -device usb-hub,bus=xhci.0,port=1 \
  -device usb-kbd,id=keyboard,bus=xhci.0,port=1.1 -device usb-tablet,id=tablet,bus=xhci.0,port=1.2 > qemu.log 2>&1
