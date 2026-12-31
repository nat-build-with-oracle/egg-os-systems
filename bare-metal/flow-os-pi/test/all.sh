#!/usr/bin/env bash
# In the tool box: src/core and Circle's network code on this computer, under the sanitizers. First every test, then every fuzzer.
# core.sh, which this calls, tries picture, sound and letters without them.
# After rpi-vnc-baremetal.
#   all.sh [SECONDS]       for how long each fuzzer looks for something that breaks it; 20 if nothing is given
set -euo pipefail
seconds=${1:-20}
out=$(mktemp -d)
trap 'rm -r "$out"' EXIT
cd "$out"
warnings="-std=gnu11 -g -Wall -Wextra -fno-sanitize-recover=all"

# All of src/core and the cryptography that ssh.c uses, once for each compiler. A task on the Pi has a small stack, so no function may take much of it.
# What is not in /lab is the work of others: their warnings are not ours.
hostap=$CIRCLE/addon/wlan/hostap/src
warnings="$warnings -I/opt/monocypher -I/opt/mlkem -I$hostap -I$hostap/utils"
core() {        # NAME COMPILER...
  mkdir "$1"
  printf '%s\n' /lab/src/core/*.c /opt/monocypher/*.c "$hostap/crypto/sha256-internal.c" | xargs -P 8 -I{} sh -c "case {} in /lab/*) ;; *) others=-w; esac; cd $1 && ${*:2} \$others -c {}"
  ar rcs "$1.a" "$1"/*.o
}
core gcc gcc $warnings -O2 -fsanitize=address,undefined -Wframe-larger-than=4096
core clang clang $warnings -O1 -fsanitize=fuzzer-no-link,address,undefined

tests() { find /lab/test -maxdepth 1 -name '*.c' -printf '%f\n' | sed 's/\.c$//' | grep "$@" | sort; }
run_test() { gcc $warnings -O2 -fsanitize=address,undefined -o "$1" "/lab/test/$1.c" gcc.a -lm && "./$1"; }
run_core() { /lab/test/core.sh; }
run_hat() { /lab/test/hat/build.sh "$CIRCLE" "$out/hat-code" && hat-code/hat "" $((seconds ? 40 : 8)); }
run_mics() {
  clang -g -O1 -fsanitize=address -Wall -c -o mics-fiber.o /lab/test/net/fiber.c
  clang -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -c -o mics-text.o /lab/src/core/text.c
  clang++ -std=c++17 -fno-exceptions -fno-rtti -g -O1 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -DRASPPI=4 -I"$CIRCLE/include" \
    -o mics /lab/test/mics.cpp mics-fiber.o mics-text.o && ./mics $((seconds ? 400 : 60))
}
run_times() {                                                   # how fast the Pi says that it is
  clang++ -std=c++17 -fno-exceptions -fno-rtti -g -O1 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -DRASPPI=4 -I"$CIRCLE/include" \
    -o times /lab/test/times.cpp -lpthread && ./times
}
run_stick() {                                                   # what a Wi-Fi stick hears, with an access point that is played
  clang -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -c -o stick-text.o /lab/src/core/text.c
  clang++ -std=c++17 -fno-exceptions -fno-rtti -g -O1 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined -DRASPPI=3 -DAARCH=64 \
    -I"$CIRCLE/include" -I"$CIRCLE/addon" -o stick /lab/test/stick.cpp stick-text.o && ./stick $((seconds ? 1000000 : 200000))
}
run_update() {                                                  # update-net: behind a boot loader, with the card in the memory. update-3, update-4: a new system over ssh, and the power goes off at each moment. It has to lie where the Pi has its own system
  local flags="-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined" board=${1#update-}
  [ "$board" != net ] || board=3 flags="$flags -DALONG"
  mkdir "$1.o"
  clang -std=gnu11 $flags -w -c -o "$1.o/ff.o" "$CIRCLE/addon/fatfs/ff.c" && clang -std=gnu11 $flags -w -c -o "$1.o/letters.o" "$CIRCLE/addon/fatfs/ffunicode.c"
  clang++ -std=c++17 -fno-exceptions -fno-rtti $flags -Wall -Wextra -fno-pie -no-pie -Wl,-Ttext-segment=0x10000000 -DAARCH=64 -DRASPPI="$board" -DKERNEL_MAX_SIZE=0x1000000 -DVERSION='"9.9"' \
    -I"$CIRCLE/include" -I"$CIRCLE/addon" -o "$1" /lab/test/update.cpp "$1.o"/*.o clang.a && "./$1" $((seconds ? 300 : 50))
}
run_listen() {                                                  # listen, listen-threads: phrases, and the guesses in the pauses, with a thread for each core
  local how=address,undefined
  [ "$1" = listen ] || how=thread
  /lab/test/listen/listen.sh "$CIRCLE" "$out/$1-code" "$how" 20
}
run_gomic() { python3 -B /lab/test/gomic.py; }                  # the emulated USB microphone, without a Pi
run_chip() { python3 -B /lab/test/wifi-chip.py --inside; }      # the emulated Wi-Fi chip, without a Pi
run_server() { python3 -B /lab/test/speech-api.py; }            # tools/speech
run_clients() {                                                 # ssh, with OpenSSH's client
  gcc $warnings -O2 -fsanitize=address,undefined -o ssh-server /lab/test/ssh-server.c gcc.a && python3 -B /lab/test/ssh.py ./ssh-server
}
run_language() { python3 -B /lab/test/ears-language.py; }       # tools/ears: which words follow each other
run_gpu() { python3 -B /lab/tools/gpu-check.py 320x208 1280x720; }    # what "gpu" gives to the 3D part of a Pi 3, walked through record by record
run_measure() { python3 -B /lab/test/measure.py && python3 -B /lab/test/board-numbers.py; }  # what tools/measure.py advises, and what board-numbers.py asks
run_scripts() { python3 -B /lab/test/scripts.py; }              # their names, and whether an older Python can read them
run_arm() { /lab/test/arm/run.sh "$out/arm-code"; }             # loops that only the Arm has, and the picture with a played monitor, on an emulated Cortex-A72
run_network() { /lab/test/net/build.sh "$CIRCLE" "$out/network-code" && network-code/net known; }
fuzz_network() { network-code/net "$seconds"; }
run_adapter() {                                                 # a network adapter at the USB socket, with the code of run_network behind it
  [ -x network-code/net ] && /lab/test/net/adapter.sh "$CIRCLE" "$out/network-code" && network-code/adapter $((seconds ? 300 : 30))
}
run_fuzzer() {
  mkdir "$1.seeds"
  # Some tests can write down what they try: the fuzzer goes on from there
  ! grep -q argc "/lab/test/${1#fuzz-}.c" || "./${1#fuzz-}" "$1.seeds" > /dev/null
  [ ! -d "/lab/test/seeds-${1#fuzz-}" ] || cp "/lab/test/seeds-${1#fuzz-}"/* "$1.seeds"
  clang $warnings -O1 -fsanitize=fuzzer,address,undefined -o "$1" "/lab/test/$1.c" clang.a -lm &&
    "./$1" -max_total_time="$seconds" -timeout=5 -max_len=4000 -rss_limit_mb=800 "$1.seeds"
}

failed=0
all() {         # FUNCTION NAME...: at the same time
  local f=$1 name; shift
  declare -A running
  for name; do "$f" "$name" > "$name.log" 2>&1 & running[$name]=$!; done
  for name; do
    if wait "${running[$name]}"; then
      printf 'ok      %-15s %s\n' "$name" "$(sed -n 's/^Done \([0-9]*\) runs in \([0-9]*\) second.*/\1 tries in \2 s/p' "$name.log" | grep . || echo "$(grep -c '^ok' "$name.log") checks")"
    else
      printf 'FAILED  %s\n' "$name"
      tail -30 "$name.log"
      failed=1
    fi
  done
}
# shellcheck disable=SC2046
all run_test $(tests -v '^fuzz-\|^ssh-server$')
all run_network network
all run_adapter usb-ethernet
all run_core core.sh
all run_hat hat
all run_mics microphones
all run_times times
all run_stick wifi-stick
all run_update update-3 update-4 update-net
all run_listen listen listen-threads
all run_gomic gomic
all run_chip wifi-chip
all run_server speech-api
all run_clients ssh-clients
all run_language ears-language
all run_arm arm
all run_gpu gpu
all run_measure measure
all run_scripts scripts
# shellcheck disable=SC2046
[ "$seconds" = 0 ] || all run_fuzzer $(tests '^fuzz-')
[ "$seconds" = 0 ] || [ ! -x network-code/net ] || all fuzz_network fuzz-network
[ "$failed" = 0 ] && echo "all passed" || echo "some failed"
exit "$failed"
