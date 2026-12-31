#!/usr/bin/env bash
# In the tool box, called by build-qemu.sh. The libraries are built as QEMU's own emsdk-wasm64-cross.docker does it.
set -euo pipefail
export TARGET=/work/target
export CPATH=$TARGET/include PKG_CONFIG_PATH=$TARGET/lib/pkgconfig EM_PKG_CONFIG_PATH=$TARGET/lib/pkgconfig
export CFLAGS="-O3 -pthread -DWASM_BIGINT -sMEMORY64=1"
export CXXFLAGS=$CFLAGS LDFLAGS="-sWASM_BIGINT -sASYNCIFY=1 -L$TARGET/lib -sMEMORY64=1"
export PYTHONHASHSEED=0                                        # QEMU's decodetree.py writes in the order of Python's sets, else a new one each time
jobs=${JOBS:-6}

fresh() {                                                      # unpacks $1.tar.* into /work/build/$1, new
  mkdir -p /work/build
  [ ! -d "/work/build/$1" ] || rm -r "/work/build/$1"
  tar xf /work/dl/"$1".tar.* -C /work/build
  cd "/work/build/$1"
}

list() { printf "'%s', " $1 | sed 's/, $//'; }                 # for meson

cross() {
  cat << EOT
[host_machine]
system = 'emscripten'
cpu_family = 'wasm64'
cpu = 'wasm64'
endian = 'little'

[binaries]
c = 'emcc'
cpp = 'em++'
ar = 'emar'
ranlib = 'emranlib'
pkgconfig = ['pkg-config', '--static']

[built-in options]
c_args = [$(list "$CFLAGS $*")]
cpp_args = [$(list "$CFLAGS $*")]
c_link_args = [$(list "$LDFLAGS")]
cpp_link_args = [$(list "$LDFLAGS")]
EOT
}

deps() {
  [ ! -f $TARGET/ready ] || return 0
  mkdir -p $TARGET/lib
  fresh zlib-1.4
  emconfigure ./configure --prefix=$TARGET --static
  emmake make -j"$jobs" install

  fresh libffi-3.5.2
  emconfigure ./configure --host=wasm64-unknown-linux --prefix=$TARGET --enable-static --disable-shared --disable-dependency-tracking \
    --disable-builddir --disable-multi-os-directory --disable-raw-api --disable-docs
  emmake make -j"$jobs" install SUBDIRS=include

  fresh pixman-0.44.2
  cross > /work/build/pixman.meson
  meson setup _build --prefix=$TARGET --cross-file=/work/build/pixman.meson --default-library=static --buildtype=release \
    -Dtests=disabled -Ddemos=disabled
  meson install -C _build

  fresh glib-2.84.0
  # glib wants the name service, which a page does not have
  cat > /work/build/resolv.c << 'EOT'
#include <netdb.h>
int res_query(const char *name, int class, int type, unsigned char *dest, int len) { h_errno = HOST_NOT_FOUND; return -1; }
EOT
  emcc $CFLAGS -c /work/build/resolv.c -fPIC -o /work/build/resolv.o
  emar rcs $TARGET/lib/libresolv.a /work/build/resolv.o
  cross -Wno-incompatible-function-pointer-types > /work/build/glib.meson
  meson setup _build --prefix=$TARGET --cross-file=/work/build/glib.meson --default-library=static --buildtype=release \
    --force-fallback-for=pcre2 -Dselinux=disabled -Dxattr=false -Dlibmount=disabled -Dnls=disabled \
    -Dtests=false -Dglib_debug=disabled -Dglib_assert=false -Dglib_checks=false
  sed -i -E '/#define HAVE_(POSIX_SPAWN|PTHREAD_GETNAME_NP) 1/d' _build/config.h     # meson finds them, the linker later does not
  ninja -C _build -j"$jobs"
  meson install -C _build --no-rebuild
  touch $TARGET/ready
}

mode=${MODE:-jit} src=/work/build/${MODE:-jit}
qemu() { prepare; compile; }

prepare() {
  # MODE=jit: with patches/wasm-jit.patch. MODE=tci: QEMU's own interpreter, the only way that 11.2.0 itself knows for WebAssembly
  local made
  made=$(cat /tools/qemu.patch /page/patches/* /page/cat.mak /page/in-box.sh | sha256sum)
  if [ "$(cat $src/made-with 2> /dev/null)" != "$made" ]; then
    fresh qemu-11.2.0
    [ ! -d $src ] || rm -r $src
    cd .. && mv qemu-11.2.0 $src && cd $src
    patch -p1 < /tools/qemu.patch
    patch -p1 < /page/patches/page.patch
    patch -p1 < /page/patches/bell.patch
    local how=(--enable-tcg-interpreter --wasm64-32bit-address-limit)
    if [ $mode = jit ]; then patch -p1 < /page/patches/wasm-jit.patch; how=(--enable-wasm64-32bit-address-limit); fi
    cp /page/cat.mak configs/devices/aarch64-softmmu/cat.mak
    cp /page/page.c net/page.c
    mkdir build
    cd build
    # The libraries' flags for a link are not QEMU's: it brings its own. "32bit-address-limit": less than 4 GB is enough, and faster.
    CFLAGS='' CXXFLAGS='' LDFLAGS="-L$TARGET/lib" emconfigure ../configure --cpu=wasm64 "${how[@]}" --cross-prefix= \
      --static --target-list=aarch64-softmmu --without-default-features --enable-system --enable-pixman \
      --without-default-devices --with-devices-aarch64=cat --disable-tools --disable-docs --disable-werror --with-coroutine=wasm \
      --extra-cflags="-O3"
    echo "$made" > $src/made-with
  fi
}

compile() {
  cmp -s /page/page.c $src/net/page.c || cp /page/page.c $src/net/page.c
  cd $src/build
  emmake ninja -j"$jobs" qemu-system-aarch64.js
  mkdir -p /work/out-$mode
  cp qemu-system-aarch64.js qemu-system-aarch64.wasm /work/out-$mode/
  ls -la /work/out-$mode
}

"$@"
