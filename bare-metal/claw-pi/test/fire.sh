#!/usr/bin/env bash
# The flames in less time (patches/fire.patch), and still the same picture? flow.c as it is against ours, on this computer. After ./build tree
set -euo pipefail
cd "$(dirname "$0")/.."
w=$(mktemp -d); trap 'rm -r "$w"' EXIT
mkdir "$w/old"; cp ../flow-os-pi/src/core/*.h ../flow-os-pi/src/core/flow.c "$w/old/"
sed -i 's/^    float rest, breath; /    float smaller;                                             \/\/ 0: as large as always. 0.2: all of it a fifth smaller, so there is room for the flames\n&/' "$w/old/flow.h"                                                    # only the size, which is ours, too
sed -i 's/scale = mix(1, 0.68, box), side/scale = mix(1, 0.68, box) * (1 - 0.5 * limit(2 * look->smaller)), side/' "$w/old/flow.c"
mkdir -p "$w/bars/src/core"; cp "$w"/old/flow.[ch] "$w/bars/src/core/"; patch -s -d "$w/bars" -p1 < patches/bars.patch      # and how the bars look, which is ours, too
patch -s -d "$w/bars" -p1 < patches/half.patch                                            # and the coarsest quality, which is not the same picture: test/half.sh
cp "$w"/bars/src/core/flow.[ch] "$w/old/"
gcc -std=gnu11 -O2 -I"$w/old" -o "$w/b-old" test/fire.c "$w/old/flow.c" -lm
gcc -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter -I.work/tree/src/core -o "$w/b-new" test/fire.c .work/tree/src/core/flow.c -lm
bad=0
for a in "1280 720 -1 0" "1280 720 1 0" "1280 720 0 0" "248 240 -1 .2" "248 240 1 .2" "1920 1080 -1 0"; do            # width, height, flames (-1: all of them in turn), smaller
  old=$("$w/b-old" $a /dev/stdout | sha256sum) new=$("$w/b-new" $a /dev/stdout | sha256sum)
  set -- $a; bytes=$("$w/b-new" $a /dev/stdout | wc -c)
  [ "$bytes" = $(($1 * $2 * 4 * 60)) ] && [ "$old" = "$new" ] && echo "ok   $a: 60 pictures, the same" || { echo "BAD  $a: another picture"; bad=1; }
done
for p in 0 1; do for x in old new; do echo "     $x $("$w/b-$x" 1280 720 $p 0)"; done; done
exit $bad
