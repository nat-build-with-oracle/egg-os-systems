#!/usr/bin/env bash
# In the tool box: our programs, herdr, thClaws and what they need become the root, .work/out/root.gz. The same files make the same root
set -euo pipefail
new=$(mktemp -d -p /work); trap 'rm -r "$new"' EXIT
r=$new/root; mkdir -p "$r"/{bin,sbin,etc,lib/modules,lib/firmware/{rtl_nic,brcm},usr/bin,usr/share/{fonts,licences,desk},proc,sys,dev,tmp,run,card,claw,home/pi}
cc() { aarch64-linux-gnu-gcc -std=gnu17 -O2 -mcpu=cortex-a53 -Wall -Wextra -Wno-format-truncation -DVERSION="\"$VERSION\"" -I/work/get "$@" -Wl,-s; }
n=/opt/arm64/usr
cc -static -o "$r/usr/bin/cage" /lab/src/cage.c
cc -static -o "$r/usr/bin/trial" /lab/src/trial.c
cc -static -o "$r/usr/bin/recorder" /lab/src/recorder.c -lm
cc -static -o "$r/usr/bin/hat" /lab/hat/hat.c
cc -static -I/core -I/orb -Wno-unused-parameter -o "$r/usr/bin/orb" /lab/hat/orb.c /core/{flow,sound,thai,thai-font,thai-words}.c -lm
cc -static -I/core -o "$r/usr/bin/listen" /lab/hat/listen.c /core/{phrase,ears,ears-file,ears-math,ears-mel,ears-tidy,ears-words}.c -lm -lpthread
# The model of Flow OS that writes Thai down: .work/in/ears.bin and words.bin, not in git. Without them the system has no ears
mkdir -p "$r/usr/share/ears"; for f in ears words; do [ ! -f "/work/in/$f.bin" ] || install -m 644 "/work/in/$f.bin" "$r/usr/share/ears/"; done
# The voice of ../thai-voice: .work/in/voice is its .work/out/root (./build voice). Without it the answer can only be read
if [ -d /work/in/voice ]; then
  cp -r /work/in/voice/. "$r/"
  for l in libdl.so.2 libpthread.so.0 librt.so.1; do cp -L "$n/lib/aarch64-linux-gnu/$l" "$r/lib/$l"; done
fi
cc -o "$r/usr/bin/keeper" -I /netboot -I /opt/monocypher /lab/src/keeper.c /opt/monocypher/monocypher.c /opt/monocypher/monocypher-ed25519.c -lpthread
mkdir "$new/rust"; (cd /lab/direct && CARGO_HOME="$new/rust/home" CARGO_TARGET_DIR="$new/rust" CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=aarch64-linux-gnu-gcc CC_aarch64_unknown_linux_gnu=aarch64-linux-gnu-gcc \
  RUSTFLAGS="-C target-cpu=cortex-a53 --remap-path-prefix $new=/build" cargo build --release --frozen --quiet --target aarch64-unknown-linux-gnu \
  --config 'source.crates-io.replace-with="here"' --config 'source.here.directory="/work/get/crates"')
install -m 755 "$new/rust/aarch64-unknown-linux-gnu/release/direct" "$r/usr/bin/direct"
install -m 755 "$new/rust/aarch64-unknown-linux-gnu/release/talk" "$r/usr/bin/talk"
cc -I$n/include -o "$r/usr/bin/term" /lab/src/term.c $n/lib/aarch64-linux-gnu/libvterm.a -lm
cc -I$n/include -o "$r/usr/bin/frames" /lab/src/frames.c $n/lib/aarch64-linux-gnu/libvterm.a
/browser/tools/make-wifi.sh /work/wifi; install -m 755 /work/wifi/wpa_supplicant "$r/usr/bin/"
install -m 755 /work/in/thclaws-cli "$r/usr/bin/thclaws-cli"; install -m 755 /work/in/herdr-linux-aarch64 "$r/usr/bin/herdr"; install -m 755 $n/bin/dbclient "$r/usr/bin/"
install -m 755 $n/bin/busybox "$r/bin/busybox"
for a in sh ash mount umount mkdir rmdir chown chmod ifconfig route insmod usleep hostname rm mv cp ln touch echo printf cat ps free top kill ls dmesg ping wget nc udhcpc reboot sleep grep egrep date \
  setsid clear head tail awk sed cut sort uniq wc tr find xargs dirname basename id whoami uname env test expr seq tee diff stat du df tar gzip gunzip sha256sum md5sum od hexdump base64 vi less which true false stty tty pwd readlink realpath mktemp timeout yes; do ln -s busybox "$r/bin/$a"; done
ln -s bin/busybox "$r/init"
lib=$n/lib/aarch64-linux-gnu
for l in ld-linux-aarch64.so.1 libc.so.6 libm.so.6 libtomcrypt.so.1 libtommath.so.1 libz.so.1 libgmp.so.10; do cp -L "$lib/$l" "$r/lib/$l"; done
cp -L /usr/aarch64-linux-gnu/lib/libgcc_s.so.1 "$r/lib/"           # what is made in Rust asks for it
cp -r /lab/root/. "$r/"
printf 'root:x:0:0::/:/bin/sh\ndoor:x:100:100::/:/bin/false\nclaw:x:101:101::/claw:/bin/sh\nscreen:x:102:102::/:/bin/false\nkey:x:103:103::/:/bin/false\nhat:x:104:104::/:/bin/false\nlisten:x:105:105::/:/bin/false\npi:x:1000:1000::/home/pi:/bin/sh\n' > "$r/etc/passwd"
printf 'root:x:0:\ndoor:x:100:\nclaw:x:101:\nscreen:x:102:\nkey:x:103:\nhat:x:104:\nlisten:x:105:\npi:x:1000:\n' > "$r/etc/group"
echo '127.0.0.1 localhost' > "$r/etc/hosts"; echo 'hosts: files dns' > "$r/etc/nsswitch.conf"
for m in /work/get/*.ko.xz; do xz -dc "$m" > "$r/lib/modules/$(basename "${m%.xz}")"; done
# The kernel calls it when a driver wants another one: modprobe -q -- NAME. Only what lies in /lib/modules under that very name
printf '%s\n' '#!/bin/sh' 'for m; do :; done' 'case "$m" in */*) exit 1 ;; esac' '[ -f "/lib/modules/$m.ko" ] && exec /bin/insmod "/lib/modules/$m.ko"' 'exit 1' > "$r/sbin/modprobe"; chmod 755 "$r/sbin/modprobe"
cp $n/lib/firmware/rtl_nic/rtl815[36]*.fw "$r/lib/firmware/rtl_nic/"
cp /opt/wifi/rt2870.bin "$r/lib/firmware/"; cp /opt/wifi/brcmfmac43455-sdio.{bin,clm_blob,txt} "$r/lib/firmware/brcm/"
for f in regulatory.db regulatory.db.p7s; do cp "$n/lib/firmware/$f-upstream" "$r/lib/firmware/$f"; done        # signed by the one whom this kernel knows
fonts=/usr/share/fonts/truetype
cp $fonts/jetbrains-mono/JetBrainsMono-{Regular,Bold}.ttf $fonts/tlwg/TlwgMono.ttf $fonts/dejavu/DejaVuSansMono.ttf "$r/usr/share/fonts/"
for p in fonts-jetbrains-mono fonts-tlwg-mono-ttf fonts-dejavu-mono; do cp /usr/share/doc/$p/copyright "$r/usr/share/licences/$p"; done
for p in busybox-static libc6 firmware-realtek libnl-3-dev wireless-regdb dropbear-bin libtomcrypt1 libtommath1 libgmp10 zlib1g libvterm-dev; do cp "$n/share/doc/$p/copyright" "$r/usr/share/licences/$p"; done
cp /opt/wifi/LICENCE.ralink /flow/LICENCE.cypress "$r/usr/share/licences/"; cp /usr/share/common-licenses/Apache-2.0 "$r/usr/share/licences/herdr-and-thclaws"; cp /work/wifi/README "$r/usr/share/licences/wpa_supplicant"
for c in /work/get/crates/*/; do for l in "$c"LICENSE* "$c"LICENCE* "$c"COPYING*; do [ ! -f "$l" ] || { printf "\n==== %s %s\n" "$(basename "$c")" "$(basename "$l")"; cat "$l"; }; done; done > "$r/usr/share/licences/direct"
cp /usr/share/doc/libgcc-s1-arm64-cross/copyright "$r/usr/share/licences/libgcc"
cp /work/get/COPYING.linux "$r/usr/share/licences/linux"; cp /opt/arm64/packages "$r/usr/share/licences/debian-packages"
for l in $(aarch64-linux-gnu-readelf -d "$r"/usr/bin/{keeper,direct,term,frames,dbclient,wpa_supplicant} "$r"/lib/lib*.so* | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | sort -u); do [ -e "$r/lib/$l" ] || { echo "a library is missing: $l" >&2; exit 1; }; done
pack_root() {                                                  # the folder $r as /work/out/NAME
chmod -R u=rwX,go=rX "$r"
find "$r" -exec touch -hd @1798416000 {} +
# zstd inside, whatever the name says: smaller than gzip, and this processor unpacks it several times faster. The loader does not look into it
# First what can say that something is missing, last a file by which it knows: the kernel stops at the first file that finds no room, and says nothing on the monitor
echo "$VERSION" > "$r/unpacked"; touch -d @1798416000 "$r/unpacked"
first=(usr usr/bin usr/bin/recorder usr/share usr/share/fonts usr/share/fonts/JetBrainsMono-Bold.ttf)
(cd "$r" && { printf '%s\0' "${first[@]}"; find . -mindepth 1 -printf '%P\0' | LC_ALL=C sort -z | grep -zvxF "$(printf '%s\n' "${first[@]}" unpacked)"; printf 'unpacked\0'; } | cpio -o -0 -H newc -R 0:0 --quiet --reproducible | zstd -q -19 -T8 > "/work/out/$1.new")
mv "/work/out/$1.new" "/work/out/$1"
}
pack_root root.gz
echo "root: $(du -sm "$r" | cut -f1) MB in the memory, $(stat -c %s /work/out/root.gz) bytes packed"; sha256sum /work/out/root.gz
# The same without the desk and thClaws, and with upgrade.c and the new loader: a system that has the card as its only work
if [ -f /work/in/new-loader.img ]; then
  (cd /work/in && grep new-loader /lab/tools/LOADER | sha256sum -c --quiet)
  rm "$r"/usr/bin/{hat,listen,orb,talk,direct,herdr,thclaws-cli,cage,dbclient,frames,claw,look,wpa_supplicant} "$r"/usr/share/licences/{herdr-and-thclaws,wpa_supplicant}
  [ ! -d /work/in/voice ] || (cd /work/in/voice && find . -type f ! -name "libgcc*" -print0) | (cd "$r" && xargs -0 rm)       # a card is written without a word
  rm -r "$r/usr/share/ears"; sed -i '/etc\/hat/d; /talk/d; s/ --left 248//' "$r/etc/inittab"
  sed -i '/cgroup/d; /cage/d' "$r/etc/rc"
  cc -static -DLOADER_SUM="\"$(sed -n "s/  new-loader.img//p" /lab/tools/LOADER)\"" -DOLD_LOADER_SUM="\"$(sed -n "s/  old-loader.img//p" /lab/tools/LOADER)\"" -I /netboot -o "$r/usr/bin/upgrade" /lab/src/{upgrade,card}.c /netboot/{door,sha256}.c
  install -D -m 644 /work/in/new-loader.img "$r/usr/share/loader/kernel8.img"
  cp -r /lab/root-card/. "$r/"
  pack_root card-root.gz
  echo "card-upgrade: $(stat -c %s /work/out/card-root.gz) bytes packed"; sha256sum /work/out/card-root.gz
fi
