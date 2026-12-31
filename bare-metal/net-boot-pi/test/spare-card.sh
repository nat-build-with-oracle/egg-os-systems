#!/usr/bin/env bash
# tools/spare-card.sh with files that play the card. No device is touched.   spare-card.sh IMAGE-OF-A-CARD-OF-NET-BOOT-PI
set -euo pipefail
tool=$(dirname "$(readlink -f "$0")")/../tools/spare-card.sh image=$(readlink -f "$1"); d=$(mktemp -d); trap 'rm -r "$d"' EXIT; cd "$d"; bad=0
sum=$(sha256sum < "$image" | cut -d' ' -f1)
tell() { if [ "$1" = 0 ]; then echo "ok   spare card: $2"; else echo "BAD  spare card: $2"; bad=1; fi; }
card() { rm -f "$1"; truncate -s "$2" "$1"; [ -z "${3:-}" ] || printf 'label: dos\nlabel-id: 0x%s\n%b' "$3" "${4:-16384, 1048576, c\n1064960, , 83\n}" | sfdisk -q "$1"; }
fat() { mformat -i "$1@@$2" -F -T 1048576 -h 16 -s 63 -v "$3" ::; }
refused() {                                                    # FILE WORDS WHAT: neither look nor write, whatever ID and SIZE somebody names, and not one byte changes
  local before said id; before=$(sha256sum < "$1"); said=$("$tool" --image "$1" look) && { tell 1 "$3: look says yes: $said"; return; }
  for id in "${4:-none}" none 4e455442; do "$tool" --image "$1" write "$id" "$(stat -c %s "$1")" "$image" "$sum" > /dev/null && { tell 1 "$3: it was written"; return; }; done
  if [[ $said == *STOP*$2* ]] && [ "$before" = "$(sha256sum < "$1")" ]; then tell 0 "refused, $3: ${said//$'\n'/ | }"; else tell 1 "$3: $said"; fi
}
cp "$image" pi; truncate -s 5G pi; refused pi 4e455442 "the card of the Pi" 4e455442
cp pi renamed; printf '\1\2\3\4' | dd of=renamed bs=1 seek=440 conv=notrunc status=none; refused renamed NETBOOT "the card of the Pi with another id" 04030201
card os 5G 11223344; fat os 8M bootfs; refused os bootfs "Raspberry Pi OS, its first partition at 8 MB" 11223344
card os4 5G 11223344 '8192, 1048576, c\n'; fat os4 4M bootfs; refused os4 bootfs "Raspberry Pi OS, at 4 MB" 11223344
card cat 5G 57494649; refused cat CATLAB "the id 57494649" 57494649
card cat2 5G 11223344; fat cat2 8M CATLAB; refused cat2 CATLAB "the name CATLAB" 11223344
card small 3G 11223344; refused small "not between" "3 GB" 11223344
card large 140G 11223344 '16384, 1048576, c\n'; before=$("$tool" --image large look) && tell 1 "140 GB" || { [[ $before == *"not between"* ]] && tell 0 "refused, 140 GB"; }
"$tool" --image /dev/null look > /dev/null && tell 1 "a device as --image" || tell 0 "a device is no --image"

card good 5G aabbccdd; fat good 8M HOLIDAY; echo x > a-name-of-a-file; echo a-secret > boot.txt; mcopy -i good@@8M a-name-of-a-file boot.txt ::
said=$("$tool" --image good look) && [[ $said == *HOLIDAY*used*"ID aabbccdd, SIZE 5368709120"* && $said != *a-name* && ${said^^} != *A-NAME* && $said != *secret* && $said != *boot.txt* ]] && tell 0 "look: $(head -1 <<< "$said")" || tell 1 "look: $said"
before=$(sha256sum < good); w() { "$tool" --image good write "$@" > /dev/null; }; r=0
w aabbccde 5368709120 "$image" "$sum" && r=1; w aabbccdd 5368709121 "$image" "$sum" && r=1; w none 5368709120 "$image" "$sum" && r=1; w aabbccdd 5368709120 "$image" "${sum/%?/x}" && r=1
[ "$before" = "$(sha256sum < good)" ] || r=1; tell $r "another id, another size than look has shown, another image: refused, not one byte changed"
w aabbccdd 5368709120 "$image" "$sum" && cmp -n "$(stat -c %s "$image")" "$image" good && tell 0 "the right words: written, equal in every byte" || tell 1 "it was not written"
w 4e455442 5368709120 "$image" "$sum" && tell 1 "a second time" || tell 0 "a second time: refused, now it is a card of the Pi"
for s in 4000000000 128000000000; do card empty $s; said=$("$tool" --image empty look) && [[ $said == *"ID none, SIZE $s"* ]] && "$tool" --image empty write none $s "$image" "$sum" > /dev/null && cmp -n "$(stat -c %s "$image")" "$image" empty && tell 0 "an empty one of $((s / 1000000000)) GB: written" || tell 1 "an empty one of $s: $said"; done
exit $bad
