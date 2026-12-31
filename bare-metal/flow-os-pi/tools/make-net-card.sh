#!/usr/bin/env bash
# In the tool box: the card of a system that comes over the network, /work/net/card.fat. Only what our system reads itself: its settings, the programs of the
# Wi-Fi chips, the models for speech, and the licences of all of that. A small FAT disk, without its empty end
#   make-net-card.sh net|net-small       the folder in /work. The small one has no speech to text
set -euo pipefail
cd "/work/$1"
export SOURCE_DATE_EPOCH=1798243200 TZ=UTC
new=$(mktemp -d -p /work)
trap 'rm -r "$new"' EXIT
mkdir "$new/firmware"
cp /opt/wifi/* /lab/tools/LICENCE.cypress "$new/firmware"
if [ "$1" != net-small ]; then
  for f in /work/{ears,words}.bin; do [ ! -e "$f" ] || cp "$f" "$new"; done
  for f in /work/models/*.{LICENSE,NOTICE}; do [ ! -e "$f" ] || cp "$f" "$new/${f##*/}.txt"; done
fi
# Whoever has loaded us over a USB adapter at 480 Mbit/s has shown that it works
{ sed 's/^usb = full$/usb = fast/' /lab/card/flow.txt; [ ! -e /work/net.txt ] || cat /work/net.txt; } | sed 's/$/\r/' > "$new/flow.txt"
for f in LICENCES.md LICENSE; do sed 's/$/\r/' "/lab/$f" > "$new/${f%.md}.txt"; done
find "$new" -type f -exec chmod 644 {} +
find "$new" -exec touch -d @$SOURCE_DATE_EPOCH {} +

used=$(du -sm --apparent-size "$new" | cut -f1)
rm -f card.new
mformat -i card.new -C -T $(((used + 16) * 2048)) -h 16 -s 63 -c 8 -N 464c4f57 -v FLOW ::        # FAT16, and 14 MB for recordings
mmd -i card.new ::firmware
find "$new" -type f -printf '%P\n' | LC_ALL=C sort | while read -r f; do mcopy -m -i card.new "$new/$f" "::$f"; done
python3 -I - <<'PY'
all = open("card.new", "rb").read()
n = -(-len(all.rstrip(b"\0")) // 4096) * 4096
open("card.new", "wb").write(all[:n])
print(f"card: {n:,} bytes of {len(all):,}")
PY
if cmp -s card.new card.fat; then rm card.new; else mv card.new card.fat; fi
