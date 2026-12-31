#!/usr/bin/env bash
# In the tool box: our program, the browser and what both need become the root, .work/out/root.gz. The same files make the same root
set -euo pipefail
core=/shared/src/core flow=/flow/src/core
new=$(mktemp -d -p /work); trap 'rm -rf "$new"' EXIT
r=$new/root; mkdir -p "$r"/{bin,etc/ssl/certs,lib,lib/modules,lib/firmware/rtl_nic,usr/bin,usr/share/fonts,usr/share/licences,proc,sys,dev,tmp,run,card}
aarch64-linux-gnu-gcc -std=gnu17 -O2 -mcpu=cortex-a53 -Wall -Wextra -Wno-format-truncation -DVERSION="\"$VERSION\"" -I/work/get -I/net-boot/src -I$flow -o "$r/usr/bin/browser-pi" \
  $core/{door,json,monitor,png}.c /shared/src/linux/main.c /net-boot/src/sha256.c $flow/{thai,thai-font,thai-words,letters,letters-px}.c -lpthread -Wl,-s
/lab/tools/make-wifi.sh /work/wifi; install -m 755 /work/wifi/wpa_supplicant "$r/usr/bin/wpa_supplicant"
install -m 755 /work/in/blood-browser "$r/usr/bin/blood-browser"
install -m 755 /opt/arm64/usr/bin/busybox "$r/bin/busybox"
for a in sh mount umount mkdir chown ifconfig route insmod usleep hostname rm mv echo cat ps free top kill ls dmesg ping wget udhcpc reboot sleep grep date; do ln -s busybox "$r/bin/$a"; done
ln -s bin/busybox "$r/init"
for l in ld-linux-aarch64.so.1 libc.so.6 libm.so.6 libdl.so.2 libpthread.so.0; do cp -L "/opt/arm64/usr/lib/aarch64-linux-gnu/$l" "$r/lib/$l"; done
cp /lab/root/etc/{inittab,rc,dhcp} "$r/etc/"; chmod 755 "$r"/etc/{rc,dhcp}
ln -s /run/resolv.conf "$r/etc/resolv.conf"
echo 'hosts: files dns' > "$r/etc/nsswitch.conf"; echo '127.0.0.1 localhost' > "$r/etc/hosts"
printf 'root:x:0:0::/:/bin/sh\ndoor:x:100:100::/:/bin/sh\nbrowser:x:101:101::/tmp/browser:/bin/sh\n' > "$r/etc/passwd"
printf 'root:x:0:\ndoor:x:100:\nbrowser:x:101:\n' > "$r/etc/group"
cp -L /etc/ssl/certs/ca-certificates.crt "$r/etc/ssl/certs/"
for m in /work/get/*.ko.xz; do xz -dc "$m" > "$r/lib/modules/$(basename "${m%.xz}")"; done
cp /opt/arm64/usr/lib/firmware/rtl_nic/rtl815[36]*.fw "$r/lib/firmware/rtl_nic/"
# The kernel calls it when a driver wants another one: modprobe -q -- NAME. Only what lies in /lib/modules under that very name
mkdir -p "$r/sbin"; printf '%s\n' '#!/bin/sh' 'for m; do :; done' 'case "$m" in */*) exit 1 ;; esac' '[ -f "/lib/modules/$m.ko" ] && exec /bin/insmod "/lib/modules/$m.ko"' 'exit 1' > "$r/sbin/modprobe"; chmod 755 "$r/sbin/modprobe"
mkdir -p "$r/lib/firmware/brcm"; cp /opt/wifi/rt2870.bin "$r/lib/firmware/"; cp /opt/wifi/brcmfmac43455-sdio.{bin,clm_blob,txt} "$r/lib/firmware/brcm/"
regdb=/opt/arm64/usr/lib/firmware; for f in regulatory.db regulatory.db.p7s; do cp "$regdb/$f-upstream" "$r/lib/firmware/$f"; done        # signed by the one whom this kernel knows
fonts=/usr/share/fonts/truetype
cp $fonts/liberation/Liberation{Sans,Serif,Mono}-*.ttf $fonts/noto/Noto{Sans,Serif}Thai-{Regular,Bold}.ttf $fonts/noto/NotoColorEmoji.ttf "$r/usr/share/fonts/"
for p in fonts-liberation fonts-noto-core fonts-noto-color-emoji ca-certificates; do cp /usr/share/doc/$p/copyright "$r/usr/share/licences/$p"; done
cp /opt/wifi/LICENCE.ralink /flow/tools/LICENCE.cypress "$r/usr/share/licences/"; cp /work/wifi/README "$r/usr/share/licences/wpa_supplicant"
for p in busybox-static libc6 firmware-realtek libnl-3-dev wireless-regdb; do cp "/opt/arm64/usr/share/doc/$p/copyright" "$r/usr/share/licences/$p"; done
cp /opt/plex/LICENSE.txt "$r/usr/share/licences/ibm-plex"; cp /usr/share/doc/fonts-jetbrains-mono/copyright "$r/usr/share/licences/jetbrains-mono"
cp /work/get/COPYING.linux "$r/usr/share/licences/linux"; cp /work/in/NOTICES.txt "$r/usr/share/licences/blood-browser"; cp /opt/arm64/packages "$r/usr/share/licences/debian-packages"
chmod -R u=rwX,go=rX "$r"
find "$r" -exec touch -hd @1798416000 {} +
cd "$r" && find . -mindepth 1 -printf '%P\0' | LC_ALL=C sort -z | cpio -o -0 -H newc -R 0:0 --quiet --reproducible | gzip -9n > /work/out/root.gz.new
mv /work/out/root.gz.new /work/out/root.gz
echo "root: $(du -sm "$r" | cut -f1) MB in the memory, $(du -m /work/out/root.gz | cut -f1) MB packed"
