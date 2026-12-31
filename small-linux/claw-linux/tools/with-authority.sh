#!/usr/bin/env bash
# For ./prove only: .work/out/root.gz, and behind it two files more: a certificate (DER) on standard input that "direct" will trust, and test/search.c. The kernel unpacks both, one
# after the other. All else is byte for byte what a real Pi gets.
# BROKEN=1: and three programs whose walls are open on purpose (test/broken.sh), to see that the checks of ./prove notice it
set -euo pipefail
t=$(mktemp -d); trap 'rm -r "$t"' EXIT
mkdir -p "$t/etc" "$t/usr/bin"; cat > "$t/etc/test-authority.der"; [ -s "$t/etc/test-authority.der" ]; chmod 644 "$t/etc/test-authority.der"
aarch64-linux-gnu-gcc -std=gnu17 -O2 -Wall -Wextra -static -s -o "$t/usr/bin/search" /lab/test/search.c
files='etc/test-authority.der\0usr/bin/search\0'
if [ -n "${BROKEN:-}" ]; then bash /lab/test/broken.sh "$t" >&2; files+='usr/bin/keeper\0usr/bin/cage\0usr/bin/direct\0'; fi
{ zstd -dc /work/out/root.gz; (cd "$t" && printf "$files" | cpio -o -0 -H newc -R 0:0 --quiet); } | zstd -q -3 -T0
