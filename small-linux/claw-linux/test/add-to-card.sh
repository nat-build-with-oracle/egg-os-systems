#!/usr/bin/env bash
# tools/add-to-card.sh on images of a card.   test/add-to-card.sh net-boot-pi.img
set -uo pipefail
tool=$(cd "$(dirname "$0")/.." && pwd)/tools/add-to-card.sh; t=$(mktemp -d); trap 'rm -r "$t"' EXIT; bad=0
check() { if [ "$2" = 0 ]; then echo "ok   $1"; else echo "BAD  $1"; bad=1; fi; }
mkdir "$t/mine"; printf 'door = http://192.0.2.1:1/v1\r\ntoken = SECRET-TOKEN\r\nmodel = m\r\nlook = a@192.0.2.1\r\n' > "$t/mine/claw.txt"; head -c 83 /dev/urandom > "$t/mine/claw.key"
fresh() { cp "$1" "$t/card"; printf 'wifi_password = SECRET-BOOT\r\n' | mcopy -o -i "$t/card@@4M" - ::boot.txt; }
file() { mcopy -n -i "$t/card@@4M" "::$1" - 2> /dev/null; }
refused() {                                                     # NAME WORDS: it says so, and the card is what it was
  local was; was=$(sha256sum < "$t/card"); out=$("$tool" "$t/card" "$t/mine" 2>&1); local rc=$?
  [ $rc = 1 ] && grep -q "STOP: .*$2" <<< "$out" && [ "$was" = "$(sha256sum < "$t/card")" ]; check "$1: $out" $?
}
fresh "$1"; kernel=$(file kernel8.img | sha256sum)
out=$(bash -x "$tool" "$t/card" "$t/mine" 2>&1); check "it writes" $?
[ "$(file claw.txt | sha256sum)" = "$(sha256sum < "$t/mine/claw.txt")" ] && [ "$(file claw.key | sha256sum)" = "$(sha256sum < "$t/mine/claw.key")" ]; check "both files are on the card" $?
[ "$(file boot.txt)" = $'wifi_password = SECRET-BOOT\r' ] && [ "$(file kernel8.img | sha256sum)" = "$kernel" ]; check "boot.txt and the loader are what they were" $?
! grep -Eq 'SECRET|(mcopy|mtype|cat).*boot\.txt' <<< "$out"; check "every step it takes, written down: boot.txt is never opened, and no secret is shown" $?
"$tool" "$t/card" "$t/mine" > /dev/null; check "a second time" $?
printf '\x00' | dd of="$t/card" bs=1 seek=440 conv=notrunc status=none; refused "another id" "another card"
fresh "$1"; mdel -i "$t/card@@4M" ::boot.txt; refused "no boot.txt" "no boot.txt"
fresh "$1"; mv "$t/mine/claw.key" "$t/key"; refused "no key" "no claw.key"; mv "$t/key" "$t/mine/claw.key"
sed -i 's/^token.*/token =\r/' "$t/mine/claw.txt"; refused "an empty token" "no token"
head -c 1M /dev/zero > "$t/card"; printf 'door = a\ntoken = b\nmodel = c\n' > "$t/mine/claw.txt"; refused "an empty card" "another card"
fresh "$1"; "$tool" "$t/card" "$t/mine" > /dev/null && [ -z "$(file claw.key)" ]; check "nothing to look at: no key on the card" $?
printf 'door = https://door.test/v1\ntoken =\nmodel = c\n' > "$t/mine/claw.txt"; fresh "$1"; out=$("$tool" "$t/card" "$t/mine"); [ $? = 0 ] && grep -q 'not on this card yet: model.key' <<< "$out"; check "straight to the model: no token needed, and it says that the key is missing" $?
echo SECRET-KEY | mcopy -o -i "$t/card@@4M" - ::model.key; out=$(bash -x "$tool" "$t/card" "$t/mine" 2>&1); [ $? = 0 ] && [ "$(file model.key)" = SECRET-KEY ] && ! grep -q 'SECRET\|not on this card yet: model.key, one line. This' <<< "$(grep -v '^+' <<< "$out")" && ! grep -q SECRET <<< "$out"; check "a model.key that is there stays, and nobody reads it" $?
exit $bad
