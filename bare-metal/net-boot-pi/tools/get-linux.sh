#!/usr/bin/env bash
# What small-linux needs, into WORK/linux: the kernel and the device tree as Raspberry Pi publishes them, and the card small-linux of board-os-template.
#   get-linux.sh WORK TEMPLATE          SMALL_LINUX=FILE.img: take this finished card instead of making one (some minutes)
set -euo pipefail
work=$1 template=$2 to=$1/linux
mkdir -p "$to"
from=https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot
get() {
  [ -f "$to/$1" ] || { curl -fsSL -o "$to/$1.part" "$from/$1" && mv "$to/$1.part" "$to/$1"; }
  echo "$2  $to/$1" | sha256sum -c --quiet
}
get kernel8.img a4596cfce5438745d92fa0d8d71ba8a1277494c507fbbfe104fcbe373530709e
get bcm2710-rpi-3-b-plus.dtb 1f54bb18620b9a23cb0225a384d592ec4fcc421197532b8fb7e7252ca6b021f8
get COPYING.linux af8067302947c01fd9eee72befa54c7e3ef8a48fecde7fd71277f2290b2bf0f7
if [ -n "${SMALL_LINUX:-}" ]; then cp --sparse=always "$SMALL_LINUX" "$to/small-linux.img"
elif [ ! -f "$to/small-linux.img" ]; then
  BOARD_OS_WORK=$work/template "$template/scripts/build" small-linux
  cp --sparse=always "$work/template/out/small-linux.img" "$to/small-linux.img"
fi
