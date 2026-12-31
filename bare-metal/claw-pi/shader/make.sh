#!/usr/bin/env bash
# The words of orb-chip.frag for the 3D part of a Pi 3: Mesa compiles them here, once, and src/orb3d-code.h is what we ship. No Pi and no build of the system needs Mesa.
#
#   just claw-pi shader        on white, as it needs docker. The first time it builds Mesa's driver, some minutes; later it takes seconds
#
# What it makes lands in src/orb3d-code.h, but there. It also comes back here as .work/flow/out/orb3d-code.h: look at it, and copy it to src/.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd) mesa=25.2.4 sum=a370b4c549cbfbe646b319e34d73edb50ed883978f5e95133f282f0eae39ab52
work=$here/../.work/shader out=$here/../.work/flow/out
[ "$(uname -s)" != Darwin ] || { echo "never docker on a Mac: just claw-pi shader" >&2; exit 1; }
mkdir -p "$work" "$out"; work=$(cd "$work" && pwd)
exec 9> "$work/lock"; flock 9

options="-Dbuildtype=release -Dgallium-drivers=vc4 -Dvulkan-drivers= -Dtools=drm-shim -Dplatforms= -Dglx=disabled -Degl=enabled -Dgbm=enabled -Dllvm=disabled -Dgles1=disabled -Dgles2=enabled -Dopengl=true -Dvalgrind=disabled -Dlibunwind=disabled -Dglvnd=disabled"
box=claw-shader:$(sha256sum < "$here/Dockerfile" | cut -c1-12)
made=mesa-$({ echo "$box $sum $options"; cat "$here/mesa-$mesa.patch"; } | sha256sum | cut -c1-12)        # a change of any of it makes a new one
docker image inspect "$box" > /dev/null 2>&1 || docker build -t "$box" "$here"
in_box() { docker run --rm --network none --user "$(id -u):$(id -g)" --memory 4g --memory-swap 4g --cpus "$(($(nproc) < 8 ? $(nproc) : 8))" --tmpfs /tmp:exec -v "$here:/shader:ro" -v "$work:/w" -w /w "$@"; }

if [ ! -f "$work/$made/ready" ]; then
  tar=$work/mesa-$mesa.tar.xz
  echo "$sum  $tar" | sha256sum -c > /dev/null 2>&1 || curl -fsSL --retry 3 -o "$tar" "https://archive.mesa3d.org/mesa-$mesa.tar.xz"
  echo "$sum  $tar" | sha256sum -c --quiet
  new=$(mktemp -d -p "$work" new.XXXXXX); trap 'rm -r "$new"' EXIT
  tar -xJf "$tar" -C "$new" --strip-components 1
  patch -s -d "$new" -p1 < "$here/mesa-$mesa.patch"
  echo "Mesa $mesa, some minutes: $work/mesa.log"
  in_box "$box" sh -c "cd '${new##*/}' && meson setup b $options --prefix '/w/$made' && nice ninja -C b -j 8 install" > "$work/mesa.log" 2>&1 || { tail -30 "$work/mesa.log"; exit 1; }
  touch "$work/$made/ready"
fi

lib=/w/$made/lib64
in_box "$box" gcc -O1 -Wall -Wextra -I"/w/$made/include" -o dump /shader/dump.c -L"$lib" -lEGL -lGLESv2 -lgbm -lm "-Wl,-rpath-link,$lib"
one() {                                                        # one NAME WHAT WIDTH HEIGHT [-e ORB_BGRA=1]
  in_box "${@:5}" -e ORB_DUMP=1 -e "LD_LIBRARY_PATH=$lib" -e MESA_SHADER_CACHE_DISABLE=1 -e MESA_LOADER_DRIVER_OVERRIDE=vc4 "$box" \
    env "LD_PRELOAD=$lib/libvc4_noop_drm_shim.so" ./dump /shader/orb-chip.frag "$2" "$3" "$4" > "$work/$1.txt" 2>&1 || { tail -5 "$work/$1.txt"; exit 1; }
}
one sky $'#define SKY\n' 384 216
one top $'\n' 768 432 -e ORB_BGRA=1
one flames $'#define FLAMES\n' 768 432 -e ORB_BGRA=1
"$here/code.py" "$here/orb-chip.frag" "$sum" "$work"/{sky,top,flames}.txt > "$work/orb3d-code.h"
cmp -s "$work/orb3d-code.h" "$here/../src/orb3d-code.h" && echo "the same words as in src/orb3d-code.h" || echo "new words: src/orb3d-code.h is another one now"
cp "$work/orb3d-code.h" "$here/../src/orb3d-code.h"; cp "$work/orb3d-code.h" "$out/orb3d-code.h"
grep -h 'stage 2' "$work"/{sky,top,flames}.txt
