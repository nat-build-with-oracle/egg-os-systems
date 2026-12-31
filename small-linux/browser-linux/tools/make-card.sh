#!/usr/bin/env bash
# In the tool box: kernel, device tree, root and the firmware of the Pi 3 become a card that needs no server. The same files make the same card
set -euo pipefail
export SOURCE_DATE_EPOCH=1798416000 TZ=UTC LC_ALL=C
new=$(mktemp -d -p /work); trap 'rm -r "$new"' EXIT
mkdir "$new/card"
cp /opt/firmware/{bootcode.bin,start.elf,fixup.dat,LICENCE.broadcom} /work/get/{kernel8.img,bcm2710-rpi-3-b-plus.dtb,COPYING.linux} /work/out/root.gz "$new/card"
cp /lab/card/cmdline.txt "$new/card"
for f in config.txt browser.txt; do sed 's/$/\r/' "/lab/card/$f" > "$new/card/$f"; done
sed 's/$/\r/' /lab/LICENCES.md > "$new/card/LICENCES.txt"
chmod 644 "$new"/card/*; touch -d @$SOURCE_DATE_EPOCH "$new"/card/*
truncate -s 128M "$new/card.img"
printf 'label: dos\nlabel-id: 0x42524f57\n8192, , c, *\n' | sfdisk -q "$new/card.img"
mformat -i "$new/card.img@@4M" -F -c 1 -T $((124 * 2048)) -h 16 -s 63 -H 8192 -N 42524f57 -v BROWSER ::
mcopy -m -i "$new/card.img@@4M" "$new"/card/* ::
mv "$new/card.img" /work/out/browser-linux.img
cd /work/out && sha256sum browser-linux.img | tee browser-linux.sha256 && stat -c '%s bytes' browser-linux.img
