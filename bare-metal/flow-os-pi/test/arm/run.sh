#!/usr/bin/env bash
# In the tool box: the tests of code that has loops of its own for the Arm, on an emulated Cortex-A72 without any system, compiled as the
# kernel is. The other tests say nothing about these loops: the computer runs plain C there. Once every product was right here and wrong on the Pi.
#   run.sh FOLDER
set -uo pipefail
here=$(dirname "$(readlink -f "$0")")
mkdir -p "$1"; cd "$1" || exit 1
gcc=${ARM_GCC:-/opt/arm/bin/aarch64-none-elf-gcc} failed=0
try() {         # NAME FILE.c...
  local name=$1; shift
  # -DAARCH to -fdata-sections: Circle's Rules.mk. With -ffreestanding the compiler does not know what fmaxf is, for example
  "$gcc" -std=gnu11 -O2 -g -mcpu=cortex-a72 -mlittle-endian -DAARCH=64 -fsigned-char -ffreestanding -ffunction-sections -fdata-sections -Wall -Wextra -Werror \
    --specs=rdimon.specs -nostartfiles -T "$here/virt.ld" -Wl,--no-warn-rwx-segments -o "$name.elf" "$here/boot.S" "$@" \
    "$("$gcc" -print-file-name=rdimon-crt0.o)" -lm || { echo "FAILED  $name: does not compile"; failed=1; return; }
  timeout "${ARM_SECONDS:-900}" qemu-system-aarch64 -M virt,gic-version=2 -cpu cortex-a72 -m 512M -display none -monitor none -serial none -no-reboot \
    -semihosting-config enable=on,target=native,arg="$name" -kernel "$name.elf"
  local code=$?
  [ $code = 0 ] || { echo "FAILED  $name: code $code"; failed=1; }
}
try ears "$here/../ears.c" "$here"/../../src/core/ears*.c
try ears-end "$here/ears-end.c" "$here"/../../src/core/ears*.c
try loops "$here/loops.c" "$here"/../../src/core/{ears*,flow,letters,letters-px}.c
try ears-words "$here/../ears-words.c" "$here"/../../src/core/ears*.c
pi() {          # what of src/pi has the picture in it, with a monitor that is played: pi.cpp
  local f objects=() flags=(-O2 -g -mcpu=cortex-a53 -mlittle-endian -DAARCH=64 -DRASPPI=3 -DVERSION='"9.9"' -fsigned-char -ffunction-sections -fdata-sections -Wall -Wextra -Werror)
  for f in "$here/pi.cpp" "$here"/../../src/pi/{cores,screen,times,bench}.cpp; do
    objects+=("pi-$(basename "$f" .cpp).o")
    "${gcc%gcc}g++" -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit "${flags[@]}" -I"$CIRCLE/include" -include "$here/played.h" -c -o "${objects[-1]}" "$f" || { failed=1; return; }
  done
  "${gcc%gcc}objcopy" --globalize-symbol=_ZL4rest --globalize-symbol=_ZL5piece pi-cores.o        # pi.cpp plays core 2, and looks at them
  try pi "${objects[@]}" "$here"/../../src/core/{console,letters,letters-px,pace,said,settings,text,thai,thai-font,thai-words}.c
}
pi
[ $failed = 0 ] && echo "all passed on the emulated Cortex-A72"
exit $failed
