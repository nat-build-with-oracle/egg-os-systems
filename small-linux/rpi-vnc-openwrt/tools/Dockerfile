# The tool box of rpi-vnc-openwrt: everything that makes the SD card and tries it. Nothing gets installed on the host.
# Every download has its checksum here, so the same box comes out every time.
FROM debian:trixie-slim@sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979 AS debian

# QEMU 11.2 is the first release that emulates the network port (GENET) and the PCI Express bridge of the Raspberry Pi 4.
# Debian 13 has 10.0, so it is built here, for this one machine type, with three corrections: see qemu.patch.
FROM debian AS qemu
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      build-essential patch ninja-build pkg-config python3 python3-venv flex bison xz-utils ca-certificates \
      libglib2.0-dev libfdt-dev libpixman-1-dev libslirp-dev libpng-dev zlib1g-dev
ADD --checksum=sha256:baae6eac4a6dbeffaff194e23f0fe7f72514480071bb2d0f0e9b70c3b4aaded5 \
    https://download.qemu.org/qemu-11.2.0.tar.xz /src/
COPY qemu.patch /src/
RUN cd /src && tar xf qemu-11.2.0.tar.xz && patch -d qemu-11.2.0 -p1 < qemu.patch && mkdir build && cd build \
 && ../qemu-11.2.0/configure --prefix=/usr/local --target-list=aarch64-softmmu --disable-docs --disable-werror \
      --enable-slirp --enable-vnc --enable-png --enable-tools \
 && nice -n 15 make -j"$(($(nproc) * 5 / 8))" && DESTDIR=/out make install \
 && rm -rf /out/usr/local/share/qemu/firmware /out/usr/local/share/qemu/edk2-*

# The Wi-Fi chip of the Raspberry Pi 3 Model A+, with an access point: see qemu/pi3.patch. Only what this changes is compiled again.
FROM qemu AS board
COPY qemu /src/board
RUN cd /src && cp -r board/hw board/include qemu-11.2.0/ && patch -d qemu-11.2.0 -p1 < board/pi3.patch && cd build \
 && nice -n 15 make -j"$(($(nproc) < 6 ? $(nproc) : 6))" qemu-system-aarch64 && strip -o /out/usr/local/bin/qemu-system-aarch64 qemu-system-aarch64

FROM debian
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      make gcc g++ libc6-dev gawk unzip bzip2 zstd curl wget file patch perl rsync ca-certificates squashfs-tools device-tree-compiler \
      libglib2.0-0t64 libslirp0 libpixman-1-0 libpng16-16t64 libfdt1 \
      mtools fdisk xz-utils python3 python3-pil \
      novnc websockify iproute2 procps dnsmasq-base avahi-daemon \
      tigervnc-standalone-server tigervnc-tools openbox python3-tk hsetroot xinput x11-xserver-utils fonts-dejavu-core fonts-tlwg-loma-ttf \
 && rm -rf /var/lib/apt/lists/*
COPY --from=board /out/usr/local /usr/local
ENV PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin HOME=/tmp MTOOLS_SKIP_CHECK=1
WORKDIR /lab
