#!/usr/bin/env bash
# In the tool box: OpenWrt's root (/work/openwrt), our kernel's drivers, the programs of claw-linux (/claw.gz, its finished root), and root/ over all, as /work/out/root.gz.
# The same files make the same root
set -euo pipefail
to=${TO:-root} new=$(mktemp -d -p /tmp); r=$new/root c=$new/claw; cp -a /work/openwrt "$r"; mkdir "$c"; zstd -dc /claw.gz > "$new/all"
(cd "$c" && { cpio -idm --quiet; while cpio -idmu --quiet 2> /dev/null; do :; done; } < "$new/all"); rm "$new/all"; chmod -R u+w "$c"          # a false model lies behind the first archive, as another one
for d in lib/modules etc/rc.d etc/modules.d etc/modules-boot.d www; do [ ! -e "$r/$d" ] || rm -r "${r:?}/$d"; done
rm -r "$r/usr/share/wayland-protocols"                                       # for building programs only; Mesa brings it along
v=$(cat /work/kernel/version); mkdir -p "$r/lib/modules/$v" "$r"/etc/{rc.d,modules.d,modules-boot.d}; cp /work/kernel/modules/*.ko "$r/lib/modules/$v/"
# glibc beside musl: Debian's loader looks into this folder first. musl and OpenWrt's own libraries never do
mkdir -p "$c/lib/aarch64-linux-gnu"; mv "$c"/lib/lib*.so* "$c/lib/aarch64-linux-gnu/"
# Commands that ours want and OpenWrt has not: from the busybox of claw-linux
mkdir -p "$r/usr/lib/claw"; mv "$c/bin/busybox" "$r/usr/lib/claw/busybox"; own=(nc wget)
# These two instead of OpenWrt's: its nc knows no -w, its wget says nothing with -q when it is refused. The checks of the cage use both, and "cannot knock" is not "closed"
for n in "${own[@]}"; do [ -L "$r/usr/bin/$n" ]; [ -L "$c/bin/$n" ]; ln -sf /usr/lib/claw/busybox "$r/usr/bin/$n"; done
for l in "$c"/bin/*; do n=${l##*/}; found=; for d in bin sbin usr/bin usr/sbin; do if [ -e "$r/$d/$n" ] || [ -L "$r/$d/$n" ]; then found=1; fi; done; [ -n "$found" ] || { ln -s /usr/lib/claw/busybox "$r/bin/$n"; own+=("$n"); }; done
[ -e "$r/bin/yes" ] || ln -s ../usr/bin/yes "$r/bin/yes"          # ./prove trial-stuck starts it as the first program
# The accounts of both, no name and no number twice
# "network" of OpenWrt has the number 101, which is that of thClaws in its cage here, and its group "users" the 100 of "door". netifd does not run, so nobody misses them
sed -i -E "/^(network|users):/d" "$r/etc/passwd" "$r/etc/group"; [ ! -f "$r/etc/shadow" ] || sed -i '/^network:/d' "$r/etc/shadow"
for f in passwd group; do awk -F: '!seen[$1]++' "$c/etc/$f" "$r/etc/$f" > "$new/$f"; [ -z "$(cut -d: -f3 "$new/$f" | sort | uniq -d)" ] || { echo "two accounts with one number in $f:"; cat "$new/$f"; exit 1; }; cat "$new/$f" > "$r/etc/$f"; done
sed -i 's|^root:.*|root:x:0:0:root:/root:/bin/ash|' "$r/etc/passwd"          # as OpenWrt has it: dropbear lets nobody in whose shell is not in /etc/shells
version=$(cat "$c/unpacked"); for f in claw.txt test-authority.der; do [ ! -f "$c/etc/$f" ] || cp "$c/etc/$f" "$r/etc/"; done      # the settings of the false model, or the authority of ./prove direct, if it is that one
cp "$c/etc/dhcp" "$c/etc/nsswitch.conf" "$r/etc/"; sed -i 's|^export PATH=/bin$|export PATH=/usr/sbin:/usr/bin:/sbin:/bin|' "$r/etc/dhcp"
rm -r "$c/bin" "$c/sbin" "$c/lib/modules" "$c/etc" "$c/init" "$c/unpacked"; [ ! -L "$r/etc/resolv.conf" ] || rm "$r/etc/resolv.conf"
rm "$r"/lib/preinit/99_10_failsafe_dropbear "$r"/etc/init.d/dropbear "$r"/etc/uci-defaults/50-dropbear "$r"/usr/bin/dbclient "$r"/etc/profile.d/apk-cheatsheet.sh      # OpenWrt's own ways to start dropbear, one of them without a password. Only root/etc/ssh does. look has its dbclient from claw-linux. And nobody installs packages here
(cd "$c" && find . \( -type f -o -type l \) -printf '%P\n') | while read -r f; do [ ! -e "$r/$f" ] || cmp -s "$c/$f" "$r/$f" || [ "$f" = lib/firmware/regulatory.db ] || { echo "in both, and not the same: $f"; exit 1; }; done
orb=; [ ! -e "$c/usr/bin/orb" ] || { orb=1; mv "$c/usr/bin/orb" "$c/usr/bin/orb-cores"; }                     # root/usr/bin/orb takes its place
cp -r "$c/." "$r/"; cp -r /lab/root/. "$r/"; if [ -n "$orb" ]; then install -m 755 /orb-chip "$r/usr/bin/orb-chip"; install -m 644 /orb.frag "$r/usr/share/orb.frag"; else rm "$r/usr/bin/orb"; fi; ln -s ../init.d/claw "$r/etc/rc.d/S10claw"
# A person with one of these public keys comes in as root; nobody ever with a password, so root has none that would open anything. Without keys nobody listens
[ ! -f "$r/etc/shadow" ] || sed -i 's/^root:[^:]*:/root:*:/' "$r/etc/shadow"
aarch64-linux-gnu-gcc -std=gnu17 -O2 -mcpu=cortex-a53 -Wall -Wextra -Werror -static -Wl,-s -o "$r/usr/bin/visitors" /lab/src/visitors.c
[ ! -d "$r/etc/dropbear" ] || mv "$r/etc/dropbear" "$new/"
if [ -s /ssh-keys ]; then
  mkdir "$r/etc/dropbear"; grep -v '^ *\(#\|$\)' /ssh-keys | while read -r kind key _; do [ "$kind" = ssh-ed25519 ] && [[ $key =~ ^[A-Za-z0-9+/]{68}$ ]] || { echo "not a public ed25519 key alone in its line: $kind"; exit 1; }
    echo "no-port-forwarding,no-agent-forwarding,no-X11-forwarding $kind $key"; done > "$r/etc/dropbear/authorized_keys"
fi
# The kernel unpacks the root while the packed one still lies in the memory. So the largest files stay packed too: /more.sq, and /init puts each one in its place, which is an empty file until then
mkdir -p "$new/more" "$r/more"; : > "$r/etc/more"
for f in usr/bin/thclaws-cli usr/bin/herdr lib/aarch64-linux-gnu/libonnxruntime.so.1 usr/lib/libgallium-*.so; do
  f=$(cd "$r" && ls $f 2> /dev/null) || continue               # without a voice there is no library for it
  mkdir -p "$new/more/$(dirname "$f")"; mv "$r/$f" "$new/more/$f"; : > "$r/$f"; echo "$f" >> "$r/etc/more"
done
chmod -R u=rwX,go=rX "$new/more"; [ ! -d "$new/more/usr/bin" ] || chmod 755 "$new"/more/usr/bin/*
mksquashfs "$new/more" "$r/more.sq" -comp zstd -Xcompression-level 19 -b 128K -all-root -all-time 1798416000 -mkfs-time 1798416000 -no-xattrs -no-progress -quiet > /dev/null
chmod -R u=rwX,go=rX "$r"; echo "$version" > "$r/unpacked"; find "$r" -exec touch -hd @1798416000 {} +      # recorder knows its own version by that file, the last one
(cd "$r" && { find . -mindepth 1 -printf '%P\0' | LC_ALL=C sort -z | grep -zvx unpacked; printf 'unpacked\0'; } | cpio -o -0 -H newc -R 0:0 --quiet --reproducible | zstd -q -19 -T8 > /work/out/$to.new)
mv /work/out/$to.new /work/out/$to.gz
echo "root: $(du -sm "$r" | cut -f1) MB in the memory, $(stat -c %s /work/out/$to.gz) bytes packed, $(du -sk "$r/more.sq" | cut -f1) kB the pack of $(wc -l < "$r/etc/more") large files, $(find "$r/lib/modules" -name '*.ko' | wc -l) drivers; from our busybox: ${own[*]}"
