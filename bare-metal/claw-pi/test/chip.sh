#!/usr/bin/env bash
# The graphics chip that draws the large orb, on a chip made of memory: chip.c says what it checks, and what only a real board can show. On this computer, in a minute or two.
#   ./chip.sh [PART]       PART: only what has this in its name, for example "pictures" or "wrong bit"
set -euo pipefail
cd "$(dirname "$0")/.."; t=$(mktemp -d); trap 'rm -r "$t"' EXIT
sum() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -c1-64; }
grep -qi "$(sum shader/orb-chip.frag)" src/orb3d-code.h || { echo "FAILED src/orb3d-code.h is not made from this shader/orb-chip.frag: just claw-pi shader"; exit 1; }
# The same places as in the joined sources of ./build, without all that it fetches: flow.c and flow.h with those parts of the patches that are about them, in the order of ./build
mkdir -p "$t/src/core" "$t/src/pi"; cp ../flow-os-pi/src/core/*.h ../flow-os-pi/src/core/flow.c "$t/src/core/"; cp src/orb3d*.[ch] src/v3d-run.[ch] "$t/src/pi/"
for p in $(sed -n 's/^for p in \([a-z ]*\); do patch .*/\1/p; s/^patch .*patches\/\([a-z]*\)\.patch".*/\1/p' build); do
  awk '/^--- /{ on = $2 ~ /src\/core\/flow\.[ch]$/ } on' "patches/$p.patch" > "$t/part"; [ ! -s "$t/part" ] || patch -s -d "$t" -p1 < "$t/part"
done
cp ../flow-os-pi/test/flow-exact.h "$t/src/pi/orb-exact.h"; patch -s "$t/src/pi/orb-exact.h" patches/exact.patch
build() { gcc -std=gnu11 "$@" -w -I"$t/src/core" -c "$t/src/core/flow.c" -o "$t/flow-$name.o" && gcc -std=gnu11 -Wall -Wextra -Wno-misleading-indentation "$@" -I"$t/src/pi" -I"$t/src/core" -Itest test/chip.c "$t/src/pi/orb3d.c" "$t/src/pi/v3d-run.c" "$t/flow-$name.o" -o "$t/$name" -lm; }
name=strict build -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all & one=$!; name=fast build -O2 & two=$!; wait $one && wait $two || exit 2
bad=0; SECONDS=0; "$t/fast" "${1:-}" || bad=1; echo "in $SECONDS s"
"$t/strict" "${1:-}" > "$t/said" || bad=1; grep -v '^ok' "$t/said" || true; echo "the same with address and undefined sanitizers, in $SECONDS s all together"
exit $bad
