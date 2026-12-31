#!/usr/bin/env bash
# For ./build pack --false-model: .work/out/root.gz, and behind it three files more, which the kernel unpacks after the others. All else is byte for byte what ./build root has made:
#   usr/bin/direct    tools/false-model.c in its place
#   etc/claw.txt      the settings that belong to it
#   usr/bin/keeper    takes its settings from there, not from the card, and does not look for a key of a model on the card. Made from a copy of src/keeper.c with these two places
#                     changed; if one of them is not there exactly once, this stops. Nothing in src/ knows of it, so there is no switch that could be left on
set -euo pipefail
t=$(mktemp -d); trap 'rm -r "$t"' EXIT
mkdir -p "$t/new/etc" "$t/new/usr/bin" "$t/src"; cp /lab/src/* "$t/src/"; chmod -R u+w "$t/src"
python3 -I - "$t/src/keeper.c" << 'END'
import sys
t = open(sys.argv[1]).read()
for old, new in (('read_file("/card/claw.txt")', 'read_file("/etc/claw.txt")'), ('open("/card/model.key", ', 'open("/etc/no-key", ')):
    if t.count(old) != 1: sys.exit(f"keeper.c: {t.count(old)} times: {old}")
    t = t.replace(old, new)
open(sys.argv[1], "w").write(t)
END
printf 'door = https://false.model/v1\nmodel = false-model\n' > "$t/new/etc/claw.txt"
cc() { aarch64-linux-gnu-gcc -std=gnu17 -O2 -mcpu=cortex-a53 -Wall -Wextra -Wno-format-truncation -DVERSION="\"$VERSION\"" -I/work/get "$@" -Wl,-s; }     # as in tools/make-root.sh
cc -o "$t/new/usr/bin/keeper" -I /netboot -I /opt/monocypher "$t/src/keeper.c" /opt/monocypher/monocypher.c /opt/monocypher/monocypher-ed25519.c -lpthread
cc -static -o "$t/new/usr/bin/direct" /lab/tools/false-model.c -lpthread
chmod 644 "$t/new/etc/claw.txt"; chmod 755 "$t"/new/usr/bin/*
touch -d @1798416000 "$t"/new/etc/claw.txt "$t"/new/usr/bin/*                    # as in tools/make-root.sh: the same files make the same bytes
{ zstd -dc /work/out/root.gz; (cd "$t/new" && printf 'etc/claw.txt\0usr/bin/keeper\0usr/bin/direct\0' | cpio -o -0 -H newc -R 0:0 --quiet --reproducible); } | zstd -q -19 -T8
