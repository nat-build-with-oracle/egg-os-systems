#!/usr/bin/env bash
# In the tool box of claw-linux: its root without the desk, and with the graphics chip. /base is .work of claw-linux, /work ours
set -euo pipefail
new=$(mktemp -d -p /tmp); trap 'rm -r "$new"' EXIT; r=$new/root; mkdir "$r"
zstd -dc /base/out/root.gz | (cd "$r" && cpio -idm --quiet)
chmod -R u+w "$r"
version=$(cat "$r/unpacked"); rm "$r/unpacked"                 # the recorder of that root asks for this very word
for f in usr/share/{ears,desk} etc/hat usr/bin/{hat,listen,orb,talk,direct,herdr,thclaws-cli,cage,dbclient,frames,term,claw,look}; do [ ! -e "$r/$f" ] || rm -r "${r:?}/$f"; done
sed -i '/cgroup/d; /cage/d; /\/claw/d' "$r/etc/rc"
cp -r /lab/root/. "$r/"
: > "$r/etc/glow.modules"
while read -r _ m; do xz -dc "/work/get/${m##*/}.ko.xz" > "$r/lib/modules/${m##*/}.ko"; echo "${m##*/}" >> "$r/etc/glow.modules"; done < /lab/modules
# Mesa is large, and the root lies in the memory. So it stays packed there, and the kernel unpacks what is read, and may forget it again
mkdir "$new/chip" "$r/openwrt"; python3 -B /lab/chip.py /work/openwrt /work/glow "$new/chip"; mkdir -p "$new"/chip/{dev,proc,sys}
install -m 644 /lab/src/orb.frag /work/words.raw "$new/chip/usr/share/"; chmod -R u=rwX,go=rX "$new/chip"
(cd "$new/chip" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum) > "$r/etc/chip.sums"
mksquashfs "$new/chip" "$r/chip.sq" -comp zstd -Xcompression-level 19 -b 128K -all-root -all-time 1798416000 -mkfs-time 1798416000 -no-xattrs -no-progress -quiet > /dev/null
chmod -R u=rwX,go=rX "$r"; echo "$version" > "$r/unpacked"; find "$r" -exec touch -hd @1798416000 {} +
first=(usr usr/bin usr/bin/recorder usr/share usr/share/fonts usr/share/fonts/JetBrainsMono-Bold.ttf)        # as in claw-linux: what can say that something is missing first, /unpacked last
(cd "$r" && { printf '%s\0' "${first[@]}"; find . -mindepth 1 -printf '%P\0' | LC_ALL=C sort -z | grep -zvxF "$(printf '%s\n' "${first[@]}" unpacked)"; printf 'unpacked\0'; } | cpio -o -0 -H newc -R 0:0 --quiet --reproducible | zstd -q -12 -T4 > /work/out/root.gz.new)
mv /work/out/root.gz.new /work/out/root.gz
echo "root: $(du -sm "$r" | cut -f1) MB in the memory, $(du -sm "$r/chip.sq" | cut -f1) of it Mesa and glow, packed; $(stat -c %s /work/out/root.gz) bytes packed"
