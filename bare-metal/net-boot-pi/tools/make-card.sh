#!/usr/bin/env bash
# In the tool box: the loader, its settings and the firmware of the Pi 3 become a card. The same files make the same card, byte by byte
set -euo pipefail
export SOURCE_DATE_EPOCH=1798416000 TZ=UTC LC_ALL=C
new=$(mktemp -d -p /work); trap 'rm -r "$new"' EXIT
mkdir -p "$new/card/firmware"
cp /opt/firmware/{bootcode.bin,start.elf,fixup.dat,LICENCE.broadcom} /work/out/kernel8.img "$new/card"
cp /opt/wifi/rt2870.bin /opt/wifi/LICENCE.ralink "$new/card/firmware"
for f in /lab/card/*; do sed 's/$/\r/' "$f" > "$new/card/${f##*/}"; done       # Windows shows them as lines, too
sed 's/$/\r/' /lab/LICENCES.md > "$new/card/LICENCES.txt"
sed 's/$/\r/' /lab/LICENSE > "$new/card/COPYING.txt"
find "$new/card" -type f -exec chmod 644 {} +; find "$new/card" -exec touch -d @$SOURCE_DATE_EPOCH {} +
truncate -s 512M "$new/card.img"
printf 'label: dos\nlabel-id: 0x4e455442\n8192, 122880, c, *\n131072, 548864, da\n' | sfdisk -q "$new/card.img"
mformat -i "$new/card.img@@4M" -F -c 1 -T $((60 * 2048)) -h 16 -s 63 -H 8192 -N 4e455442 -v NETBOOT ::
for f in "$new"/card/*; do                                     # not "mcopy -s": it takes the files of a folder as the disk lists them, and that is another order on another computer
  if [ -d "$f" ]; then mmd -i "$new/card.img@@4M" "::${f##*/}"; mcopy -m -i "$new/card.img@@4M" "$f"/* "::${f##*/}"
  else mcopy -m -i "$new/card.img@@4M" "$f" ::; fi
done
# The second partition is for the system that the loader keeps (src/door.h). Only its first 2 MB are in the image, empty: so a card that is written anew has forgotten what it had
truncate -s 66M "$new/card.img"
mv "$new/card.img" /work/out/net-boot-pi.img
cd /work/out && sha256sum net-boot-pi.img | tee net-boot-pi.sha256 && stat -c '%s bytes' net-boot-pi.img
