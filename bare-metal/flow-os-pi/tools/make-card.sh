#!/usr/bin/env bash
# In the tool box: puts our system, its settings, the firmware of the boards and that of their Wi-Fi chip on an SD card, which starts a
# Raspberry Pi 4 and a Raspberry Pi 3 A+: /work/out/rpi-flow-baremetal.img. The same files make the same image, byte by byte. If there is a
# model for speech, /work/ears.bin and perhaps /work/words.bin, it goes onto the card, too, with the licence that wants to travel along with it.
set -euo pipefail
cd /work/out
export SOURCE_DATE_EPOCH=1798243200 TZ=UTC
new=$(mktemp -d -p /work)
trap 'rm -r "$new"' EXIT
start=4 all=128 model=0                                        # MB: before the partition, and all of the card. QEMU wants a power of two
models=$(find /work -maxdepth 1 \( -name ears.bin -o -name words.bin \))
for f in $models; do model=$((model + $(stat -c %s "$f") / 1048576 + 1)); done
while [ $all -lt $((model + 100)) ]; do all=$((all * 2)); done
size=$((all - start))
mkdir "$new/firmware"
cp /opt/firmware/{start4.elf,fixup4.dat,bcm2711-rpi-4-b.dtb,bootcode.bin,start.elf,fixup.dat,LICENCE.broadcom,COPYING.linux} "$new"
cp kernel8-rpi4.img kernel8.img "$new"
cp /opt/wifi/* /lab/tools/LICENCE.cypress "$new/firmware"
if [ $model != 0 ]; then
  cp $models "$new"
  for f in /work/models/*.{LICENSE,NOTICE}; do [ ! -e "$f" ] || cp "$f" "$new/${f##*/}.txt"; done
fi
for f in /lab/card/*; do sed 's/$/\r/' "$f" > "$new/${f##*/}"; done                    # Windows shows them as lines, too
for f in LICENCES.md LICENSE; do sed 's/$/\r/' "/lab/$f" > "$new/${f%.md}.txt"; done
find "$new" -type f -exec chmod 644 {} +
find "$new" -exec touch -d @$SOURCE_DATE_EPOCH {} +

truncate -s $((size + start))M "$new.img"
printf 'label: dos\nlabel-id: 0x464c4f57\n%d, %d, c, *\n' $((start * 2048)) $((size * 2048)) | sfdisk -q "$new.img"
partition=$new.img@@${start}M
mformat -i "$partition" -F -c 2 -T $((size * 2048)) -h 16 -s 63 -H $((start * 2048)) -N 464c4f57 -v FLOW ::
# In the order of their names. A folder copied as a whole comes in the order that this computer's disk has it in
mmd -i "$partition" ::firmware
find "$new" -type f -printf '%P\n' | LC_ALL=C sort | while read -r f; do mcopy -m -i "$partition" "$new/$f" "::$f"; done
mv "$new.img" rpi-flow-baremetal.img
sha256sum rpi-flow-baremetal.img kernel8-rpi4.img kernel8.img > rpi-flow-baremetal.txt
mdir -/ -i rpi-flow-baremetal.img@@${start}M :: | sed -n '3,$p'
