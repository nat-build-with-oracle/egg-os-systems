#!/usr/bin/env bash
# claw.txt and claw.key onto the card of net-boot-pi, beside boot.txt. boot.txt is neither opened nor shown, and nothing else on the card changes.
#
#   add-to-card.sh CARD [FOLDER]        CARD: a device such as /dev/sdX, or an image in a file. FOLDER: what "just claw-linux mine" has written (.work/mine)
#
# It writes only if the disk has the id 4e455442 of net-boot-pi, its first partition is the right one, there is a boot.txt, and nobody has mounted the card. Then it reads back
# what it wrote. A claw.txt or claw.key from earlier gets replaced. To take them away again: mdel -i CARD@@4M ::claw.txt ::claw.key
set -euo pipefail
[ $# = 1 ] || [ $# = 2 ] || { sed -n '2,7p' "$0"; exit 2; }
card=$(readlink -f "$1") from=${2:-$(cd "$(dirname "$0")/.." && pwd)/.work/mine} sudo=()
stop() { echo "STOP: $*. Nothing was written"; exit 1; }
[ -e "$card" ] || stop "there is no $1"
[ ! -b "$card" ] || sudo=(sudo -n)
names() { "${sudo[@]}" mdir -a -i "$card@@4M" :: ; }           # only the table of contents

# what is to be written. Not a word of it is shown
files=(claw.txt)
[ -s "$from/claw.txt" ] || stop "there is no $from/claw.txt. \"just claw-linux mine\" makes it"
direct=$(grep -Eq '^door *= *https://' "$from/claw.txt" && echo yes || true)          # straight to the model: no token, but model.key, which is put there by hand
for name in door ${direct:-token} model; do [ "$name" != yes ] || continue; grep -Eq "^$name *= *[^[:space:]]" "$from/claw.txt" || stop "claw.txt has no $name"; done
if grep -Eq '^look *= *[^[:space:]]' "$from/claw.txt"; then [ -s "$from/claw.key" ] || stop "claw.txt names a computer to look at, and there is no claw.key"; files+=(claw.key); fi

# is this the card?
if [ -b "$card" ]; then
  case $(lsblk -dno TYPE "$card") in disk|loop) ;; *) stop "$1 is no whole disk" ;; esac
  [ -z "$(lsblk -no MOUNTPOINTS "$card" | tr -d ' \n')" ] || stop "$1 is mounted"
fi
is=$("${sudo[@]}" blkid -p -s PTUUID -o value "$card" || true)
[ "$is" = 4e455442 ] || stop "this is another card: its id is ${is:-not there}, not 4e455442"
first=$("${sudo[@]}" dd if="$card" bs=512 count=1 status=none | od -An -v -tx1 -j450 -N8 | tr -d ' \n')
[ "${first:0:2}${first:8:8}" = 0c00200000 ] || stop "its first partition is not that of net-boot-pi"
before=$(names) || stop "its first partition cannot be read"
boot() { grep -i '^boot  *txt ' <<< "$1" || true; }
[ -n "$(boot "$before")" ] || stop "it has no boot.txt"

for f in "${files[@]}"; do "${sudo[@]}" mcopy -n -o -i "$card@@4M" "$from/$f" "::$f"; done
"${sudo[@]}" sync "$card"; [ ! -b "$card" ] || "${sudo[@]}" blockdev --flushbufs "$card"
for f in "${files[@]}"; do "${sudo[@]}" mcopy -n -i "$card@@4M" "::$f" - | cmp -s - "$from/$f" || { echo "FAILED: $f reads back as something else"; exit 1; }; done
[ "$(boot "$(names)")" = "$(boot "$before")" ] || { echo "FAILED: boot.txt has another size or date than before"; exit 1; }
echo "ok: ${files[*]} on the card, read back. boot.txt was not opened; its size and date are the same"
[ -z "$direct" ] || grep -qi '^model  *key ' <<< "$before" || echo "The key of the model is not on this card yet: model.key, one line. This tool does not write it"
