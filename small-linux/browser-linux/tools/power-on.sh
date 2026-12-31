#!/usr/bin/env bash
# Does what the firmware of a Pi 3 does, then becomes the Pi. Takes everything from the card as it is now.   power-on.sh WIDTH HEIGHT
set -euo pipefail
cd /pi
rm -f qmp.sock
exec > qemu.log 2>&1
for f in config.txt kernel8.img bootcode.bin start.elf fixup.dat; do mcopy -n -o -i card.img@@4M "::$f" .; done
more=()
if mcopy -n -o -i card.img@@4M ::root.gz ::cmdline.txt ::bcm2710-rpi-3-b-plus.dtb . 2> /dev/null; then     # our own card; otherwise that of net-boot-pi
  # QEMU lacks half of the power controller, and resets the Pi when Linux asks for it. The other half is the watchdog. Its serial port is another one, too
  tree=bcm2710-rpi-3-b-plus.dtb
  pm=$(fdtget $tree /__symbols__ pm); read -r a b _ <<< "$(fdtget -t x $tree "$pm" reg)"
  fdtput -t x $tree "$pm" reg "$a" "$b"; fdtput -t s $tree "$pm" reg-names pm
  fdtput -t s $tree /soc/serial@7e201000/bluetooth status disabled                    # it would take the port's input for itself
  words="$(sed 's/console=ttyS0,115200 8250.nr_uarts=1/console=ttyAMA1,115200 dwc_otg.fiq_enable=0 dwc_otg.fiq_fsm_enable=0 dwc_otg.lpm_enable=0/' cmdline.txt)"
  gzip -dc kernel8.img > Image
  more=(-kernel Image -dtb $tree -initrd root.gz -append "$words")
else more=(-kernel kernel8.img); fi
# In the air, if /pi/air says so: one network, "cat lab", behind the same tap as the cable. "stick": for the USB stick, which gets plugged in later. "own": for the Pi's own chip
nic=(-nic none)
case $(cat air 2> /dev/null) in own) t=tap0 ;; both) t=tap1 ;; *) t= ;; esac         # "both": the stick over tap0, the own chip over tap1
[ -z "$t" ] || nic=(-netdev tap,id=chip,ifname=$t,script=no,downscript=no -net nic,model=bcm43455,netdev=chip,macaddr=00:00:5e:00:53:01
  -global bcm43455.ssid="cat lab" -global bcm43455.passphrase="warm paws")
# With the ReSpeaker 2-Mics HAT, for its button
exec qemu-system-aarch64 -M raspi3ap "${more[@]}" -chardev null,id=hat -device respeaker-2mic,id=hat,version=2,chardev=hat -drive if=sd,format=raw,file=card.img "${nic[@]}" \
  -global bcm2835-fb.xres="$1" -global bcm2835-fb.yres="$2" -global bcm2835-fb.pixo=0 \
  -chardev socket,id=wire,path=serial.sock,server=on,wait=off,logfile=serial.log -serial chardev:wire -display none -qmp unix:qmp.sock,server=on,wait=off
