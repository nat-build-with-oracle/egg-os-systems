#!/usr/bin/env bash
# In the tool box: the finished root of claw-linux, or the one with the false model, and in it what the graphics chip needs. with-claw.sh ROOT.gz TO
# Nothing in claw-linux knows of it: its own root stays as it is
#
# The kernel unpacks all of the root into the memory while the packed one still lies there. With Mesa and the 64 MB of the chip there were less than 16 MB left at that moment (measured with
# less and less memory in the emulator, asked by black:hatcher). So the largest programs stay packed too: /more.sq, and /etc/chip puts each one in its place
set -euo pipefail
more=(usr/bin/thclaws-cli usr/bin/herdr lib/libonnxruntime.so.1)
new=$(mktemp -d -p /tmp); trap 'rm -r "$new"' EXIT; r=$new/root; mkdir -p "$r"
zstd -dc "$1" > "$new/all"                                     # the false model lies behind the first archive, as another one: cpio reads one at a time
(cd "$r" && { cpio -idm --quiet; while cpio -idmu --quiet 2> /dev/null; do :; done; } < "$new/all"); rm "$new/all"
version=$(cat "$r/unpacked"); rm "$r/unpacked"; chmod -R u+w "$r"
mv "$r/usr/bin/orb" "$r/usr/bin/orb-cores"; cp -r /lab/claw/. "$r/"; mkdir -p "$r"/{openwrt,more} "$new/more"
sed -i '1i ::sysinit:/etc/chip' "$r/etc/inittab"
# Some drivers of the sound are there already then
cp "$r/etc/hat" "$new/hat"; sed -i 's|^  why=\$(insmod|  ! grep -q "^$(echo $m \| tr - _) " /proc/modules \|\| continue\n&|' "$r/etc/hat"; ! cmp -s "$r/etc/hat" "$new/hat"
while read -r _ m; do m=${m##*/}; echo "$m" >> "$r/etc/chip.modules"; [ -f "$r/lib/modules/$m.ko" ] || xz -dc "/work/get/$m.ko.xz" > "$r/lib/modules/$m.ko"; done < /lab/modules
squash() { chmod -R u=rwX,go=rX "$1"; mksquashfs "$1" "$2" -comp zstd -Xcompression-level 19 -b 128K -all-root -all-time 1798416000 -mkfs-time 1798416000 -no-xattrs -no-progress -quiet > /dev/null; }
python3 -B /lab/chip.py /work/openwrt /work/orb-chip "$new/chip"; mv "$new/chip/usr/bin/glow" "$new/chip/usr/bin/orb-chip"; mkdir -p "$new"/chip/{dev,proc,sys,run}
install -m 644 /lab/src/orb.frag "$new/chip/usr/share/"; squash "$new/chip" "$r/chip.sq"
for f in "${more[@]}"; do                                      # an empty file holds its place; without its program nobody starts by mistake
  [ -f "$r/$f" ] || continue                                   # without a voice there is no library for it
  f=$(realpath --relative-to="$r" "$r/$f"); mkdir -p "$new/more/$(dirname "$f")"; mv "$r/$f" "$new/more/$f"; : > "$r/$f"; echo "$f" >> "$r/etc/more"
done
squash "$new/more" "$r/more.sq"
chmod -R u=rwX,go=rX "$r"; echo "$version" > "$r/unpacked"; find "$r" -exec touch -hd @1798416000 {} +
first=(usr usr/bin usr/bin/recorder usr/share usr/share/fonts usr/share/fonts/JetBrainsMono-Bold.ttf)        # as in claw-linux: what can say that something is missing first, /unpacked last
(cd "$r" && { printf '%s\0' "${first[@]}"; find . -mindepth 1 -printf '%P\0' | LC_ALL=C sort -z | grep -zvxF "$(printf '%s\n' "${first[@]}" unpacked)"; printf 'unpacked\0'; } | cpio -o -0 -H newc -R 0:0 --quiet --reproducible | zstd -q -19 -T8 > "$2.new")
mv "$2.new" "$2"
echo "with the chip: $(du -sm "$r" | cut -f1) MB in the memory, $(du -sk "$r/chip.sq" | cut -f1) kB of it Mesa and the orb, $(du -sk "$r/more.sq" | cut -f1) kB the programs of $(wc -l < "$r/etc/more") files; $(stat -c %s "$2") bytes packed"
