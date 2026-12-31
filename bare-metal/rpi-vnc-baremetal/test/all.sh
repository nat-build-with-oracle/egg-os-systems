#!/usr/bin/env bash
# In the tool box: src/core on this computer, under the sanitizers. First every test, then every fuzzer.
#   all.sh [SECONDS]       for how long each fuzzer looks for a file, a packet or a report that breaks something; 20 if nothing is given
set -euo pipefail
seconds=${1:-20}
out=$(mktemp -d)
trap 'rm -r "$out"' EXIT
cd "$out"
warnings="-std=gnu11 -g -Wall -Wextra -fno-sanitize-recover=all -DEXACT_SCRATCH"

# All of src/core, once for each compiler. A task on the Pi has a small stack, so no function may take much of it.
core() {        # NAME COMPILER...
  mkdir "$1"
  printf '%s\n' "${files[@]}" | xargs -P 8 -I{} sh -c "cd $1 && ${*:2} -c {}"
  ar rcs "$1.a" "$1"/*.o
}
files=(/lab/src/core/*.c)
core gcc gcc $warnings -O2 -fsanitize=address,undefined -Werror=frame-larger-than=2048
core clang clang $warnings -O1 -fsanitize=fuzzer-no-link,address,undefined
# And as it is on a Pi without a network port. What differs is tested once more, with "-wifi" behind its name
core gcc-wifi gcc $warnings -DWIFI -O2 -fsanitize=address,undefined -Werror=frame-larger-than=2048
core clang-wifi clang $warnings -DWIFI -O1 -fsanitize=fuzzer-no-link,address,undefined
# And the desktop alone, as rpi-vnc-boot has it on Raspberry Pi OS: "-pios"
files=(/lab/src/core/{desk,shell,paint,shapes,cat,text}.c)
core gcc-pios gcc $warnings -DRASPBERRY_PI_OS -O2 -fsanitize=address,undefined -Werror=frame-larger-than=2048
core clang-pios clang $warnings -DRASPBERRY_PI_OS -O1 -fsanitize=fuzzer-no-link,address,undefined
of() {
  file=$1 kind='' define=''
  case "$1" in *-wifi) kind=-wifi define=-DWIFI ;; *-pios) kind=-pios define=-DRASPBERRY_PI_OS ;; esac
  file=${1%"$kind"}
}

tests() { find /lab/test -name '*.c' -printf '%f\n' | sed 's/\.c$//' | grep "$@" | sort; }
run_test() { of "$1"; gcc $warnings $define -O2 -fsanitize=address,undefined -o "$1" "/lab/test/$file.c" "gcc$kind.a" -lz -lxkbcommon && "./$1"; }
run_fuzzer() {
  of "$1"
  mkdir "$1.seeds"
  # Some tests can write down what they try: the fuzzer goes on from there
  ! grep -q argc "/lab/test/${file#fuzz-}.c" || "./${1#fuzz-}" "$1.seeds" > /dev/null
  clang $warnings $define -O1 -fsanitize=fuzzer,address,undefined -o "$1" "/lab/test/$file.c" "clang$kind.a" -lz &&
    "./$1" -max_total_time="$seconds" -timeout=5 -max_len=4000 "$1.seeds"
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
all run_test $(tests -v '^fuzz-') settings-wifi waiting-wifi desk-wifi shell-wifi desk-pios shell-pios
# shellcheck disable=SC2046
[ "$seconds" = 0 ] || all run_fuzzer $(tests '^fuzz-') fuzz-settings-wifi fuzz-shell-wifi fuzz-shell-pios
[ "$failed" = 0 ] && echo "all passed" || echo "some failed"
exit "$failed"
