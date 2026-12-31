#!/usr/bin/env bash
# In a container with a network: OpenWrt's kernel and drivers from its source, with what kernel/config and kernel/more switch on. /src: the source, at the tag. JOBS=N
set -euo pipefail
cd /src; cp /lab/config .config
c=target/linux/bcm27xx/bcm2710/config-6.12; git checkout -q -- "$c"
while IFS== read -r name is; do sed -i "/^$name=/d; /^# $name is not set/d" "$c"; echo "$name=$is" >> "$c"; done < /lab/more
make defconfig > /dev/null
while read -r l; do case $l in CONFIG*) grep -qxF "$l" .config || echo "NOT TAKEN: $l" ;; esac; done < /lab/config
for step in tools/install toolchain/install target/linux/compile package/kernel/linux/compile package/kernel/mac80211/compile; do
  s=$(date +%s); make -j"${JOBS:-12}" "$step" > "/src/log-${step//\//-}" 2>&1 || { echo "FAILED: $step"; tail -n 25 "/src/log-${step//\//-}"; exit 1; }; echo "$step: $(($(date +%s) - s)) s"
done
k=$(ls -d build_dir/target-*/linux-bcm27xx_bcm2710/linux-6.12.*/ | head -1)
while read -r l; do grep -qxF "$l" "$k/.config" || echo "NOT IN THE KERNEL: $l"; done < /lab/more
ls -l "$k/arch/arm64/boot/Image"; find "$k/.." -name '*.ko' -not -path '*/.pkgdir/*' -not -path '*/ipkg-*' | wc -l
