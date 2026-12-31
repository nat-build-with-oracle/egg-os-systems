#!/usr/bin/env bash
# In the tool box: adapter.sh CIRCLE_TREE OUT. OUT is where build.sh has left the network code; the program is OUT/adapter
set -euo pipefail
circle=$1 out=$2 here=$(cd "$(dirname "$0")" && pwd)
cd "$out"
mkdir -p usb
flags="-g -O1 -fsanitize=address,undefined -fno-sanitize=alignment,vptr,function -fno-sanitize-recover=undefined -fno-omit-frame-pointer -DAARCH=64 -DRASPPI=3 -DSTDLIB_SUPPORT=1 -DMAX_TASKS=64 -DMAINPROC=circle_main -DNO_CALIBRATE_DELAY -DNO_BUSY_WAIT -D__circle__=510101 -DDEPTH=32"
export cxx="clang++ -std=c++17 -fno-exceptions -fno-rtti -fno-builtin -w $flags -I$here -I$circle/include"
{
  for f in usb/{usbdevice,usbfunction,usbrequest,usbendpoint,usbstring,usbconfigparser,usbhostcontroller} device devicenameservice numberpool; do echo "$circle/lib/$f.cpp"; done
  echo "$here/adapter.cpp"; echo "$here/adapter-pi.cpp"
} | xargs -P 6 -I{} sh -c '$cxx -c -o usb/$(basename {} .cpp).o {}'
$cxx -fsanitize-coverage=trace-pc -c -o usb/usbcdcethernet.o "$circle/lib/usb/usbcdcethernet.cpp"
clang -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -c -o usb/text.o "$here/../../src/core/text.c"
network=$(printf '%s\n' *.o | grep -v '^net\.o$')
# shellcheck disable=SC2086
clang++ -fsanitize=address,undefined -o adapter usb/*.o $network
