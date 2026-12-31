#!/usr/bin/env bash
# The bars for quiet and loud voices beside a fan (bars.cpp), whether a sentence is found beside it (begins.cpp), a half one told apart (half.cpp), and less of the fan in it (quiet.cpp). On this computer, in seconds
set -uo pipefail
cd "$(dirname "$0")"; t=$(mktemp -d); trap 'rm -r "$t"' EXIT
g++ -std=c++17 -O2 -Wall -Wextra smaller.cpp -o "$t/smaller" && "$t/smaller" || exit 2       # the picture for a browser (src/smaller.h)
g++ -std=c++17 -O1 -Wall -Wextra -fsanitize=address,undefined ownwords.cpp -o "$t/ownwords" && "$t/ownwords" || exit 2           # its own words come back (src/ownwords.h)
g++ -std=c++17 -O2 -Wall -Wextra calm.cpp -o "$t/calm" && "$t/calm" || exit 2                   # how the orb moves (src/calm.h)
g++ -std=c++17 -O2 -Wall -Wextra rest.cpp -o "$t/rest" && "$t/rest" || exit 2                   # how many pictures a second (src/rest.h)
gcc -O2 -c ../../flow-os-pi/src/core/sound.c -o "$t/sound.o" && gcc -O2 -c ../../flow-os-pi/src/core/phrase.c -o "$t/phrase.o" || exit 2
for x in bars:sound begins:phrase half:phrase quiet:sound; do g++ -std=c++17 -O2 -Wall -Wextra "${x%:*}.cpp" "$t/${x#*:}.o" -o "$t/${x%:*}" -lm || exit 2; done
python3 -Ic 'import array, sys, wave
w = wave.open(sys.argv[1]); n, k = w.getnchannels(), 48000 // w.getframerate(); d = memoryview(w.readframes(w.getnframes())).cast("h")[::n]
a = array.array("h", (round(d[i] + (d[i + 1] - d[i]) * j / k) for i in range(len(d) - 1) for j in range(k))); sys.stdout.buffer.write(a.tobytes())' ../../../esp32/thai-stt-esp32/test/speech/3.wav > "$t/raw"
"$t/bars" < "$t/raw" > "$t/1" & one=$!; "$t/half" < "$t/raw" > "$t/3" & two=$!; "$t/quiet" < "$t/raw" > "$t/4" & three=$!; "$t/begins" < "$t/raw" > "$t/2"; b=$?; wait $one; a=$?; wait $two; c=$?; wait $three; d=$?; cat "$t/1" "$t/2" "$t/3" "$t/4"; exit $((a | b | c | d))
