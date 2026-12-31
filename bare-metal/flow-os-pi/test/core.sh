#!/usr/bin/env bash
# In the tool box: picture, sound and letters as a normal build, the way they run on the Pi (all.sh has them under the sanitizers), and
# whether letters-px.c and thai-font.c are what their scripts make, and the Thai is drawn as HarfBuzz and FreeType draw it.
#   core.sh          the tests
#   core.sh speed    milliseconds for a picture on this computer, on one core
set -euo pipefail
out=$(mktemp -d)
trap 'rm -r "$out"' EXIT
cd "$out"
for name in flow sound letters thai said; do
  gcc -std=gnu11 -O2 -Wall -Wextra -Werror -o "$name" "/lab/test/$name.c" /lab/src/core/{flow,sound,letters,letters-px,thai,thai-font,thai-words,said}.c -lm
done
if [ "${1:-}" = speed ]; then ./flow speed; ./flow speed 1920 1080; exit; fi
for name in flow sound letters thai said; do ./"$name"; done
/lab/tools/make-letters.py /usr/share/fonts/truetype/jetbrains-mono letters-px.c
cmp letters-px.c /lab/src/core/letters-px.c                  # in a line of its own: "cmp ... && echo" would not end the script
echo "ok letters-px.c is what make-letters.py makes"
/lab/tools/make-thai.py /opt/plex thai-font.c
cmp thai-font.c /lab/src/core/thai-font.c
echo "ok thai-font.c is what make-thai.py makes"
/lab/test/thai-judge.py /opt/plex
