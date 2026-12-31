#!/usr/bin/env bash
# In the tool box: the tests of what reads other people's bytes, then a fuzzer for SECONDS_FUZZ (20)
set -euo pipefail
cd /tmp
printf '/dts-v1/; / { #address-cells = <1>; #size-cells = <1>; chosen { bootargs = "%0600d"; linux,initrd-start = <0>; linux,initrd-end = <0>; }; memory@0 { device_type = "memory"; reg = <0 0>; }; soc { chosen { bootargs = "no"; }; }; };' 0 | dtc -q -O dtb -o tree.dtb
warn=(-std=gnu11 -Wall -Wextra -Werror -g -O1)
src=(/lab/test/plan.c /lab/src/plan.c /lab/src/sha256.c)
clang "${warn[@]}" -fsanitize=address,undefined -fno-sanitize-recover=all -o plan "${src[@]}"
./plan
[ "$(fdtget filled.dtb /chosen bootargs | tr -d '\0')" = "console=tty1 x=y" ] && [ "$(fdtget -t x filled.dtb /memory@0 reg)" = "0 1c000000" ] && [ "$(fdtget -t x filled.dtb /chosen linux,initrd-end)" = 2100000 ]
echo "ok   dtc reads in the tree what was put there"
for n in 0 1 55 56 63 64 65 119 120 128 100000 3000000; do
  head -c $n /dev/urandom > data; [ "$(./plan sha < data)" = "$(sha256sum < data | cut -d' ' -f1)" ] || { echo "BAD  SHA-256 of $n bytes"; exit 1; }
done
echo "ok   SHA-256 of 12 lengths, as sha256sum has it"
kept=(/lab/test/kept.c /lab/src/kept.c /lab/src/door.c /lab/src/plan.c /lab/src/sha256.c)
clang "${warn[@]}" -fsanitize=address,undefined -fno-sanitize-recover=all -o kept "${kept[@]}"
./kept
clang -std=c++17 -Wall -Wextra -Werror -fsyntax-only -x c++ /lab/src/door.c        # a system may include it in C++
clang "${warn[@]}" -DFUZZ -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -o fuzz-kept "${kept[@]}"
mkdir -p orders; printf 'net-boot-pi order 1\ndo reboot\nto 1.2.3.4\nnumber %032d\nsignature %0128d\n' 0 0 > orders/one
./fuzz-kept -max_total_time="${SECONDS_FUZZ:-20}" -max_len=450 orders > fuzz-kept.log 2>&1 || { tail -30 fuzz-kept.log; exit 1; }
echo "ok   fuzzed orders and partitions: $(tail -1 fuzz-kept.log)"
if [ -f /work/in/old-loader.img ] && [ -f /work/in/new-loader.img ] && [ -f /work/out/net-boot-pi.img ]; then       # the card upgrade, on a card as the old loader has it
  cp /work/out/net-boot-pi.img old-card.img; mcopy -o -i old-card.img@@4M /work/in/old-loader.img ::kernel8.img
  dd if=/dev/zero of=old-card.img bs=1 seek=462 count=16 conv=notrunc status=none; dd if=/dev/urandom of=old-card.img bs=1M seek=64 count=2 conv=notrunc status=none
  upgrade=(/lab/test/card.c /lab/src/card-work.c /lab/src/door.c /lab/src/plan.c /lab/src/text.c /lab/src/sha256.c)
  clang "${warn[@]}" -Wno-unused-parameter -O2 -o card "${upgrade[@]}"
  clang "${warn[@]}" -Wno-unused-parameter -fsanitize=address,undefined -fno-sanitize-recover=all -o card-asan "${upgrade[@]}"
  pids=(); for part in 0 1 2 3; do ./card old-card.img /work/in/new-loader.img /work/in/old-loader.img $part ${ALL:+all} > card-$part.log 2>&1 & pids+=($!); done
  ASAN_OPTIONS=detect_leaks=0 ./card-asan old-card.img /work/in/new-loader.img /work/in/old-loader.img 4 > card-4.log 2>&1 & pids+=($!)
  bad=0; for pid in "${pids[@]}"; do wait "$pid" || bad=1; done; cat card-?.log; [ $bad = 0 ]
else echo "     the card upgrade is left out: it needs .work/in/old-loader.img and new-loader.img, and the card of ./build card"; fi
python3 -IB /lab/test/server.py
clang "${warn[@]}" -DFUZZ -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -o fuzz "${src[@]}"
mkdir -p seeds; printf 'net-boot-pi 1\nsystem x\nkind linux\nwatchdog on\nkernel 100 %064d\ntree 9 %064d\nwords a\n' 0 0 > seeds/plan; printf 'server = 1.2.3.4:55\nsystem = a\nkey = %064d\nusb = slow\n' 0 > seeds/boot
./fuzz -max_total_time="${SECONDS_FUZZ:-20}" -max_len=1500 seeds > fuzz.log 2>&1 || { tail -30 fuzz.log; exit 1; }
echo "ok   fuzzed: $(tail -1 fuzz.log)"
/lab/test/names.sh
if [ -f /work/out/net-boot-pi.img ]; then /lab/test/spare-card.sh /work/out/net-boot-pi.img; else echo "     the writer of a second card is left out: it needs the card of ./build card"; fi
