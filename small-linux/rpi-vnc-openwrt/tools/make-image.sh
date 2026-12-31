#!/usr/bin/env bash
# In the tool box: OpenWrt's packages, our files (image/) and the program become an SD card: /work/out/rpi-vnc-openwrt.img
# Nobody has to be root. The same packages and files make the same image, byte by byte.
#   /builder        OpenWrt's image builder, unpacked
#   /viewer         the program, in two variants: cable and wifi
set -euo pipefail
export SOURCE_DATE_EPOCH=1767225600 TZ=UTC LC_ALL=C
disk=4f575254                                                  # the number of this card: Linux finds its partition by it
megabytes=64 boot=44 start=4                                   # of the card (QEMU wants a power of 2), of its first partition, and before it
new=$(mktemp -d -p /work)
trap 'rm -rf "$new"' EXIT
list() { sed 's/#.*//; s/[[:space:]]*$//; /^$/d' "$1"; }       # without comments and empty lines

# ---- the system: a root file system that can only be read
mkdir -p "$new/files/usr/lib/catlab" "$new/files/lib/modules/6.12.122" "$new/builder"
cp -r /lab/image/root/. "$new/files"
cp /viewer/cable /viewer/wifi "$new/files/usr/lib/catlab"
cp /work/drivers/*.ko "$new/files/lib/modules/6.12.122"
make -C /builder image PROFILE=rpi-4 ROOTFS_FILESYSTEM=squashfs FILES="$new/files" BIN_DIR="$new/builder" \
  PACKAGES="$(list /lab/image/packages | tr '\n' ' ')" > /work/builder.log 2>&1 || { tail -40 /work/builder.log; exit 1; }
root=$(echo /builder/build_dir/target-*/root-bcm27xx) made=$(echo /builder/build_dir/target-*/linux-bcm27xx_*)
[ -x "$root/sbin/procd" ] && [ -f "$made/rpi-4-kernel.bin" ] || { echo "the image builder has other folders than expected" >&2; exit 1; }
(cd "$root" && for path in $(list /lab/image/without); do         # with all names that a pattern stands for
  [ -e "$path" ] || [ -L "$path" ] || { echo "image/without: there is no $path" >&2; exit 1; }
  rm -r "$path"
done)
ln -s ../init.d/catlab "$root/etc/rc.d/S10catlab"
# Ask for an address every second, not every three: on Wi-Fi the first question often goes out before the keys are there
sed -i 's/-f -t 0 -i /-f -t 0 -T 1 -i /' "$root/lib/netifd/proto/dhcp.sh"
grep -q -e ' -T 1 ' "$root/lib/netifd/proto/dhcp.sh" || { echo "OpenWrt's dhcp.sh has other words than expected" >&2; exit 1; }
find "$root" -type f ! -name "*.ko" -print0 | xargs -0 python3 -I /lab/tools/a53.py             # for the Pi 3
python3 -I /lab/tools/a53.py --drivers "$root"/lib/modules/*/*.ko
mkdir "$root/boot"                                             # where the first partition appears
chmod -R go-w,a+rX "$root"
"$(echo /builder/staging_dir/host/bin/mksquashfs4)" "$root" "$new/root" -noappend -root-owned -no-xattrs -comp xz -b 256k -no-progress -quiet \
  -p '/dev/console c 600 0 0 5 1' -p '/dev/null c 666 0 0 1 3' -p '/dev/fb0 c 600 0 0 29 0' -p '/dev/tty1 c 600 0 0 4 1'
[ "$(stat -c %s "$new/root")" -le $(((megabytes - start - boot) << 20)) ] || { echo "the system is too large for its partition" >&2; exit 1; }

# ---- the first partition: what the firmware needs, and vnc.txt
card=$new/card
mkdir -p "$card/overlays"
text() { sed 's/\r*$/\r/' > "$card/$1"; }                      # Windows shows it as lines, too
cp "$made"/{start4.elf,fixup4.dat,bootcode.bin,start.elf,fixup.dat,LICENCE.broadcom,COPYING.linux} "$card"           # Pi 4; Pi 3
cp "$made/rpi-4-kernel.bin" "$card/kernel8.img"
python3 -I /lab/tools/a53.py --kernel "$made/vmlinux.elf" "$card/kernel8.img"
dts=$(echo "$made"/linux-*/arch/arm64/boot/dts)
cp "$dts"/broadcom/{bcm2711-rpi-4-b,bcm2710-rpi-3-b,bcm2710-rpi-3-b-plus}.dtb "$card"      # with names in them: "dtoverlay" needs those
# The firmware looks for the last three itself: the touch of the first Touch Display, and the two sizes of a Touch Display 2
cp "$dts"/overlays/{disable-bt.dtbo,overlay_map.dtb,vc4-kms-v3d.dtbo,vc4-kms-v3d-pi4.dtbo} "$card/overlays"
cp "$dts"/overlays/{rpi-ft5406,vc4-kms-dsi-ili9881-5inch,vc4-kms-dsi-ili9881-7inch}.dtbo "$card/overlays"
for f in config.txt vnc.txt; do text $f < /lab/card/$f; done
list /lab/card/cmdline.txt | sed "s/@DISK@/$disk/" | paste -sd ' ' | tr -d '\n' > "$card/cmdline.txt"
[ ! -f /lab/LICENCES.md ] || { cat /lab/LICENCES.md; printf '\nThis card was made from commit %s.\n' "$COMMIT"; } | text LICENCES.txt
text COPYING.txt < /lab/LICENSE                                # GPL version 3: our own part
text COPYING.GPL2.txt < /lab/tools/COPYING.GPL2                # Linux and much of OpenWrt; COPYING.linux only names it
text LICENCE.cypress < /lab/tools/LICENCE.cypress
chmod -R a+rX,go-w "$card"
find "$card" -exec touch -d @$SOURCE_DATE_EPOCH {} +

# ---- both on one card
truncate -s ${megabytes}M "$new/img"
printf 'label: dos\nlabel-id: 0x%s\n%d, %d, c, *\n%d, , 83\n' $disk $((start * 2048)) $((boot * 2048)) $(((start + boot) * 2048)) | sfdisk -q "$new/img"
partition=$new/img@@${start}M
mformat -i "$partition" -F -c 1 -T $((boot * 2048)) -h 16 -s 63 -H $((start * 2048)) -N $disk -v CATLAB ::
mcopy -s -m -i "$partition" "$card"/* ::
dd if="$new/root" of="$new/img" bs=1M seek=$((start + boot)) conv=notrunc status=none
mkdir -p /work/out
{
  echo "rpi-vnc-openwrt.img: a VNC viewer for the Raspberry Pi 4 Model B and the Raspberry Pi 3, on OpenWrt"
  echo "made from commit $COMMIT"
  (cd "$new" && mv img rpi-vnc-openwrt.img && sha256sum rpi-vnc-openwrt.img)
  (cd /viewer && sha256sum cable wifi)
  echo; cat "$new"/builder/*.manifest
} > "$new/txt"
mv "$new/rpi-vnc-openwrt.img" /work/out/
mv "$new/txt" /work/out/rpi-vnc-openwrt.txt
mdir -/ -i /work/out/rpi-vnc-openwrt.img@@${start}M :: | sed -n '3,$p'
echo "the system: $(du -k --apparent-size "$new/root" | cut -f1) KB packed, $(du -sk --apparent-size "$root" | cut -f1) KB unpacked"
