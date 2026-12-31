#!/usr/bin/env bash
# In the tool box: build.sh CIRCLE_TREE OUT [MORE OPTIONS]. The driver of the HAT for this computer, under the sanitizers
set -euo pipefail
circle=$1 out=$2 here=$(cd "$(dirname "$0")" && pwd); shift 2
mkdir -p "$out"; cd "$out"
flags="-g -O1 -fsanitize=address,undefined -fno-sanitize=alignment,vptr,function -fno-sanitize-recover=undefined -fno-omit-frame-pointer -DAARCH=64 -DRASPPI=4 -DSTDLIB_SUPPORT=1 -DNO_CALIBRATE_DELAY -DNO_BUSY_WAIT -DARM_ALLOW_MULTI_CORE -D__circle__=510101"
cxx="clang++ -std=c++17 -fno-exceptions -fno-rtti -fno-builtin -w $flags $* -I$here -I$circle/include"
srcs="$here/test.cpp $here/board.cpp"
for f in i2cmaster gpiopin gpioclock device ptrlist string sound/soundbasedevice sound/i2ssoundbasedevice sound/dmasoundbuffers sound/pcm512xsoundcontroller sound/wm8960soundcontroller \
  sound/tlv320aic3104soundcontroller
do srcs="$srcs $circle/lib/$f.cpp"; done
for s in $srcs; do echo "$s"; done | xargs -P 6 -I{} sh -c "$cxx"' -c -o $(basename {} .cpp).o {}'
clang -g -O1 -fsanitize=address -Wall -c -o fiber.o "$here/../net/fiber.c"
clang -g -O1 -std=gnu11 -Wall -c -o text.o "${CORE:-$here/../../src/core}/text.c"
clang++ -fsanitize=address,undefined -o hat ./*.o
