#!/usr/bin/env bash
# patches/half.patch: the coarsest quality (8x8) in less time. Its picture is not the same to the last pixel, so: how far is it from the one before? And the test of
# Flow OS itself, which compares with the original shaders, has to stay green with it. On this computer, after ./build tree
set -euo pipefail
cd "$(dirname "$0")/.."
w=$(mktemp -d); trap 'rm -r "$w"' EXIT
for x in old new flow; do mkdir -p "$w/$x/src/core"; cp .work/tree/src/core/*.h .work/tree/src/core/flow.c "$w/$x/src/core/"; done
patch -s -R -d "$w/old" -p1 < patches/half.patch
for x in old new; do gcc -std=gnu11 -O2 -I"$w/$x/src/core" -o "$w/b-$x" test/fire.c "$w/$x/src/core/flow.c" -lm; done
cp ../flow-os-pi/src/core/*.h ../flow-os-pi/src/core/flow.c "$w/flow/src/core/"; patch -s -d "$w/flow" -p1 < patches/half.patch
mkdir "$w/flow/test"; cp ../flow-os-pi/test/flow*.[ch] "$w/flow/test/"; (cd "$w/flow/test" && gcc -std=gnu11 -O2 -o flow flow.c ../src/core/flow.c -lm -lpthread && ./flow > out 2>&1) && r=ok || r=BAD
echo "$r   the test of Flow OS, against the original shaders: $(grep -c '^ok' "$w/flow/test/out") ok, $(grep -c '^FAILED' "$w/flow/test/out" || true) failed"
export CELL=8
bad=0; [ $r = ok ] || bad=1
one() {                                                        # 0 apart would mean that the new way was not even taken
  "$w/b-old" $1 "$w/o$2" > /dev/null & "$w/b-new" $1 "$w/n$2" > /dev/null; wait
  uv run -q --with numpy python3 - "$w/o$2" "$w/n$2" "$1" <<'P'
import sys, numpy as np
a, b = (np.memmap(f, np.uint8, "r") for f in sys.argv[1:3]); d = np.abs(a.astype(np.int16) - b); mean, most, far = d.mean(), int(d.max()), 100 * (d > 6).mean()
good = len(a) == len(b) and 0 < mean < .15 and most <= 24 and far < .01
print(f"{'ok  ' if good else 'BAD '} {sys.argv[3]}: 60 pictures, {mean:.3f} of 255 apart in the mean, {most} at most, {far:.4f} % by more than 6"); sys.exit(not good)
P
}
one "1280 720 -1 0" 1 & a=$!; one "1280 720 0 0" 2 & b=$!; one "1920 1080 -1 0" 3 & c=$!             # as in fire.sh
for p in $a $b $c; do wait $p || bad=1; done
for p in 0 1; do for x in old new; do echo "     $x $("$w/b-$x" 1280 720 $p 0)"; done; done
exit $bad
