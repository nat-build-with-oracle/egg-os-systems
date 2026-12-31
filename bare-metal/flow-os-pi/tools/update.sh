#!/usr/bin/env bash
# Gives a running Pi a new system over ssh, without touching its card until the new one has proved itself:
#
#   tools/update.sh ADDRESS [KERNEL]      starts KERNEL from the memory of the Pi, waits until it answers and has shown pictures for a minute, and
#                                         then lets it write itself onto the card. Without KERNEL: the one from ./build for that board
#
# TRY=1       stops as soon as the new one answers. The card stays as it is: later "ssh ADDRESS keep", or the power switch brings the old one back
# WAIT=180    so many seconds for the new one to answer
# SSH="ssh"   the command, for example with another key: SSH="ssh -i ~/.ssh/flow-update"
# The key belongs into flow.txt on the card, as update_key.
set -euo pipefail
address=${1:-}; kernel=${2:-}; wait=${WAIT:-180}
[ -n "$address" ] || { sed -n '2,10p' "$0"; exit 2; }
read -ra ssh <<< "${SSH:-ssh}"
pi() { "${ssh[@]}" -o ConnectTimeout=5 -o ServerAliveInterval=5 -o ServerAliveCountMax=3 "$address" "$@"; }
sum() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -c1-64; }
value() { grep -o "\"$1\":\"\{0,1\}[^,\"}]*" <<< "$state" | sed -n '1s/^[^:]*:"\{0,1\}//p'; }         # of the first of this name in the state

state=$(pi state) || { echo "$address does not answer"; exit 1; }
before=$(value version)
if [ -z "$kernel" ]; then
  kernel=$(cd "$(dirname "$0")/.." && pwd)/.work/out/kernel8.img
  case $(value board) in *"Pi 4"*) kernel=${kernel%.img}-rpi4.img ;; esac
fi
[ -f "$kernel" ] || { echo "there is no file $kernel"; exit 1; }
version=$(LC_ALL=C grep -a -o 'FLOW-KERNEL FOR BOARD [0-9] VERSION [!-~]*' "$kernel" | head -1 | cut -d ' ' -f 6) || true
[ -n "$version" ] || { echo "$kernel is no kernel of this system"; exit 1; }
echo "$address has version $before, and gets $version"

pi try "$(sum "$kernel")" < "$kernel" || { echo "nothing has changed"; exit 1; }
end=$((SECONDS + wait))
until state=$(pi state 2> /dev/null < /dev/null) && [ "$(value tried)" = true ] && [ "$(value version)" = "$version" ] && [ "$(value up | cut -d . -f 1)" -le $((SECONDS - end + wait)) ]; do
  [ $SECONDS -lt $end ] || { echo "version $version does not answer after $wait seconds. $before comes back by itself within five minutes, or with the power switch"; exit 1; }
  sleep 1
done
echo "version $version answers after $((SECONDS - end + wait)) seconds"
[ -z "${TRY:-}" ] || { echo "it runs from the memory only. \"ssh $address keep\" writes it onto the card; \"ssh $address reboot\" or the power switch brings $before back"; exit 0; }

echo "now it has to show pictures for a minute, and then it writes itself onto the card. The power may stay on or go off"
end=$((SECONDS + 90))
until answer=$(pi keep < /dev/null); do
  case $answer in "not yet"*) ;; *) echo "${answer:-the connection ended}"; exit 1 ;; esac
  [ $SECONDS -lt $end ] || { echo "$answer"; exit 1; }
  sleep 5
done
echo "$answer"
