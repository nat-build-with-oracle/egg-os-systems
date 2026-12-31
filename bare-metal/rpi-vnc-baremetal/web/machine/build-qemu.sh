#!/usr/bin/env bash
# From the sources of QEMU to the files of the page: .work/web-out/machine/. It needs docker and curl, and takes a while.
#
#   ./build-qemu.sh          all that is missing
#   ./build-qemu.sh deps     only the libraries that QEMU needs
#   ./build-qemu.sh qemu     QEMU again, after a change of page.c or the patches
#   ./build-qemu.sh page     only the page, the kernel and its settings
#
# KERNEL=path of kernel8-rpi4.img and CARD=path of the card image, if they are not in .work/out (made by the project's own ./build)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
work=$top/.work/machine out=$top/.work/web-out/machine
box=rpi-vnc-baremetal-wasm:$(sha256sum < "$here/Dockerfile" | cut -c1-12)
mkdir -p "$work/dl" "$out"

# name, sha256, address
fetch() {
  [ -f "$work/dl/$1" ] || curl -sSfL -o "$work/dl/$1" "$3"
  echo "$2  $work/dl/$1" | sha256sum -c --quiet
}

in_box() {                                                     # as the calling user, with little memory: this computer has other work
  docker run --rm --user "$(id -u):$(id -g)" --memory 5g --memory-swap 5g --cpus "${CPUS:-6}" -e MODE -e JOBS -e HOME=/tmp -e EM_CACHE=/work/cache \
    -v "$work:/work" -v "$here:/page:ro" -v "$top/tools:/tools:ro" "$box" nice -n 15 bash /page/in-box.sh "$@"
}

sources() {
  docker image inspect "$box" > /dev/null 2>&1 || docker build -t "$box" - < "$here/Dockerfile"
  fetch qemu-11.2.0.tar.xz baae6eac4a6dbeffaff194e23f0fe7f72514480071bb2d0f0e9b70c3b4aaded5 https://download.qemu.org/qemu-11.2.0.tar.xz
  fetch zlib-1.4.tar.gz 02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584 https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.gz
  fetch libffi-3.5.2.tar.gz f3a3082a23b37c293a4fcd1053147b371f2ff91fa7ea1b2a52e335676bac82dc https://github.com/libffi/libffi/releases/download/v3.5.2/libffi-3.5.2.tar.gz
  fetch pixman-0.44.2.tar.xz 50baf820dde0c5ff9714d03d2df4970f606a3d3b1024f5404c0398a9821cc4b0 https://www.x.org/releases/individual/lib/pixman-0.44.2.tar.xz
  fetch glib-2.84.0.tar.xz f8823600cb85425e2815cfad82ea20fdaa538482ab74e7293d58b3f64a5aff6a https://download.gnome.org/sources/glib/2.84/glib-2.84.0.tar.xz
}

# The whole texts for all that is in qemu-system-aarch64.wasm and .js
licences() {
  part() { printf '\n\n======== %s ========\n\n' "$1"; cat "$2"; }
  local lib=/emsdk/upstream/emscripten/system/lib
  printf '\xef\xbb\xbfThe licences of what is in qemu-system-aarch64.wasm and qemu-system-aarch64.js. Where the sources are: SOURCE.txt\n'
  part 'QEMU 11.2.0: about its licence' /build/$1/LICENSE
  part 'QEMU: GNU General Public License, version 2' /build/$1/COPYING
  part 'Parts of QEMU, and glib 2.84.0: GNU Lesser General Public License, version 2.1' /build/$1/COPYING.LIB
  part 'libfdt, from dtc: this one, or the GNU General Public License' /build/$1/subprojects/dtc/BSD-2-Clause
  local tcg
  for tcg in tcg.c wasm64/tcg-target.c.inc; do
    part "QEMU's code generator, tcg/$tcg" <(sed -n '/^ \* Copyright/,/^ \*\//{s/^ \*\/\? \?//p}' /build/$1/tcg/$tcg)
  done
  part 'pcre2 10.44' /build/glib-2.84.0/subprojects/pcre2-10.44/LICENCE
  part 'pixman 0.44.2' /build/pixman-0.44.2/COPYING
  part 'libffi 3.5.2' /build/libffi-3.5.2/LICENSE
  part 'zlib 1.4' /build/zlib-1.4/LICENSE
  part 'Emscripten 5.0.2' /emsdk/upstream/emscripten/LICENSE
  part 'musl, the C library, from Emscripten' $lib/libc/musl/COPYRIGHT
  part 'compiler-rt, from Emscripten' $lib/compiler-rt/LICENSE.TXT
}

page() {
  local kernel=${KERNEL:-$top/.work/out/kernel8-rpi4.img} card=${CARD:-$top/.work/out/rpi-vnc-baremetal.img}
  cp "$here"/{index.html,SOURCE.txt} "$here"/machine.{js,css} "$here"/{cable,come,headers,ticker}.js "$top"/web/viewer/demo.js "$top"/web/viewer/{cat,icon}.png "$out/"
  cp "$work/out-${MODE:-jit}"/qemu-system-aarch64.* "$out/"
  cp "$kernel" "$out/kernel8-rpi4.img"
  docker run --rm --user "$(id -u):$(id -g)" -v "$card:/card.img:ro" -v "$out:/out" "$(cat "$(dirname "$kernel")/../tools-tag")" \
    mcopy -n -o -i /card.img@@4M ::bcm2711-rpi-4-b.dtb ::vnc.txt ::LICENCES.txt ::COPYING.txt ::COPYING.linux ::LICENCE-circle.txt \
    ::LICENCE-font.txt ::LICENCE-keymaps.txt /out/
  # The settings of the page are those of the card, but its desktop stays: a visitor wants to try it
  sed -i 's/^desktop = no\(\r\?\)$/desktop = yes\1/' "$out/vnc.txt"
  grep -q '^desktop = yes' "$out/vnc.txt"
  docker run --rm -v "$work/build:/build:ro" "$box" bash -ec "$(declare -f licences); licences ${MODE:-jit}" > "$out/LICENCES-emulator.txt"
  (cd "$out" && sha256sum kernel8-rpi4.img bcm2711-rpi-4-b.dtb qemu-system-aarch64.wasm qemu-system-aarch64.js && gzip -9nf kernel8-rpi4.img bcm2711-rpi-4-b.dtb qemu-system-aarch64.wasm)
}

case "${1:-all}" in
  all) sources; in_box deps; in_box qemu; page ;;
  deps) sources; in_box deps ;;
  qemu) sources; in_box qemu; page ;;
  prepare | compile) in_box "$1" ;;                           # the two halves of "qemu"
  page) page ;;
  *) sed -n '2,9p' "$0"; exit 2 ;;
esac
