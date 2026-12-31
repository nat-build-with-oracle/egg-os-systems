#!/usr/bin/env bash
# In the tool box: compiles the drivers of image/drivers, which are in /work/drivers, for the kernel of OpenWrt's compiler kit (SDK)
set -euo pipefail
export STAGING_DIR=/work/openwrt/sdk/staging_dir LC_ALL=C KBUILD_BUILD_TIMESTAMP=@1767225600 KBUILD_BUILD_USER=lab KBUILD_BUILD_HOST=lab
export PATH="$(echo "$STAGING_DIR"/toolchain-aarch64*/bin):$PATH"
cd /work/drivers
cat > Makefile <<'MAKE'
obj-m := raspberrypi-ts.o panel-ilitek-ili9881c.o rpi-panel-v2-regulator.o goodix_ts.o
goodix_ts-y := goodix.o goodix_fwupload.o
MAKE
make -s -C "$(echo /work/openwrt/sdk/build_dir/target-*/linux-*/linux-6.12.122)" M=/work/drivers ARCH=arm64 \
  CROSS_COMPILE=aarch64-openwrt-linux-musl- modules -j4 > make.log 2>&1 || { tail -30 make.log; exit 1; }
# The build id goes, too: it is a sum that also covers the debug parts, and they name the folder in which the compiler kit lies. With it the same
# driver would be another file where .work/openwrt/sdk is a link to another place, and so would the card
aarch64-openwrt-linux-musl-strip --strip-debug --remove-section=.note.gnu.build-id ./*.ko
/bin/ls -l ./*.ko
