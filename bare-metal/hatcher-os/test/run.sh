#!/usr/bin/env bash
# In the tool box: the tests of what reads other people's bytes and of what decides why we have started, then a fuzzer for SECONDS_FUZZ (20)
set -euo pipefail
cd "$(mktemp -d)"
warn=(-std=gnu11 -Wall -Wextra -Werror -g -O1)
clang "${warn[@]}" -fsanitize=address,undefined -fno-sanitize-recover=all -o mqtt /lab/test/mqtt.c /lab/src/mqtt.c
./mqtt
clang "${warn[@]}" -I /netboot/src -fsanitize=address,undefined -fno-sanitize-recover=all -o box /lab/test/box.c /lab/src/box.c /netboot/src/text.c
./box
python3 -I /lab/test/record.py
python3 -I /lab/test/shelf.py
clang "${warn[@]}" -DFUZZ -Wno-unused -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -o fuzz /lab/test/mqtt.c /lab/src/mqtt.c
mkdir seeds; printf '\x05\x20\x02\x00\x00\x90\x03\x00\x01\x00\x31\x07\x00\x03a/bhi\x40\x02\x00\x01\xd0\x00' > seeds/talk; printf '\x01\x32\x0a\x00\x03a/b\x00\x07hiX\x30\xff\x7f\x00\x01t' > seeds/long
./fuzz -max_total_time="${SECONDS_FUZZ:-20}" -max_len=9000 seeds > fuzz.log 2>&1 || { tail -30 fuzz.log; exit 1; }
echo "ok   fuzzed: $(tail -1 fuzz.log)"
