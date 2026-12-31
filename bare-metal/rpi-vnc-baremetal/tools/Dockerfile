# The tool box of rpi-vnc-baremetal: everything that builds the kernel and proves it. Nothing gets installed on the host.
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

# Arm's own compiler for programs without an operating system, the one Circle is made with
FROM debian AS arm
RUN apt-get update && apt-get install -y --no-install-recommends xz-utils
ADD --checksum=sha256:66f7ce7c1bf662f589a4caf440812375f3cd8000a033ccf0971127a0726d6921 \
    https://developer.arm.com/-/media/Files/downloads/gnu/15.2.rel1/binrel/arm-gnu-toolchain-15.2.rel1-x86_64-aarch64-none-elf.tar.xz /src/
RUN mkdir /opt/arm && tar xf /src/arm-gnu-toolchain-*.tar.xz -C /opt/arm --strip-components=1 \
 && rm -rf /opt/arm/share /opt/arm/bin/*gdb* /opt/arm/bin/*gfortran* /opt/arm/aarch64-none-elf/lib/ilp32 /opt/arm/lib/gcc/aarch64-none-elf/*/ilp32

# What a Raspberry Pi itself needs on the card besides our kernel: its firmware (start4.elf for the Pi 4, bootcode.bin and start.elf for the 3 A+), as published by Raspberry Pi. See LICENCES.md.
FROM scratch AS firmware
ADD --chmod=644 --checksum=sha256:61d198caf99fdf3b82467dc7b5319a6bae1a99fe22c94fdafaa86711490a0c23 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/start4.elf /
ADD --chmod=644 --checksum=sha256:304b53a7a5a7129531b2674b0fd55240086c5bbd276ff029c63cd68fcf28c0e1 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/fixup4.dat /
ADD --chmod=644 --checksum=sha256:78327a03eb80f4ce8869768541a116c17894f37e52475332892ac6eee1644437 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/bcm2711-rpi-4-b.dtb /
ADD --chmod=644 --checksum=sha256:c7283ff51f863d93a275c66e3b4cb08021a5dd4d8c1e7acc47d872fbe52d3d6b \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/LICENCE.broadcom /
ADD --chmod=644 --checksum=sha256:af8067302947c01fd9eee72befa54c7e3ef8a48fecde7fd71277f2290b2bf0f7 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/COPYING.linux /
ADD --chmod=644 --checksum=sha256:4948532b1c5b60935388301715154ad8d3ed394727568d830ea883468a3f5ef9 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/bootcode.bin /
ADD --chmod=644 --checksum=sha256:14d54df30f437e2120dd99f81ae0427ad033a7ed258e20b366a5ffcff5633e35 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/start.elf /
ADD --chmod=644 --checksum=sha256:bf23063135feaba121b2a8340cc1d25425d921551c8cb3446efd21f3aa50f396 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/fixup.dat /

# And the Wi-Fi chip of the Pi 3 A+: a program of its own, as Raspberry Pi OS has it
FROM scratch AS wifi
ADD --chmod=644 --checksum=sha256:3075cb0bdc4b28ed4f08e01b1a216d0ebc70f4022d9d3272a4a43b3c90456e60 \
    https://raw.githubusercontent.com/RPi-Distro/firmware-nonfree/c9d3ae6584ab79d19a4f94ccf701e888f9f87a53/debian/config/brcm80211/cypress/cyfmac43455-sdio-minimal.bin /brcmfmac43455-sdio.bin
ADD --chmod=644 --checksum=sha256:ca709be81a78bdb6932936374f39943acbd7af07fae6151011127599a3ce9e3d \
    https://raw.githubusercontent.com/RPi-Distro/firmware-nonfree/c9d3ae6584ab79d19a4f94ccf701e888f9f87a53/debian/config/brcm80211/brcm/brcmfmac43455-sdio.txt /
ADD --chmod=644 --checksum=sha256:9823842cae9fb9a5dd1e5fb31f595516ec7deee341354bef30bb3026eee29cc1 \
    https://raw.githubusercontent.com/RPi-Distro/firmware-nonfree/c9d3ae6584ab79d19a4f94ccf701e888f9f87a53/debian/config/brcm80211/cypress/cyfmac43455-sdio.clm_blob /brcmfmac43455-sdio.clm_blob

FROM debian
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      make gcc libc6-dev clang libclang-rt-19-dev zlib1g-dev libxkbcommon-dev xkb-data \
      libglib2.0-0t64 libslirp0 libpixman-1-0 libpng16-16t64 libfdt1 \
      mtools fdisk xz-utils python3 python3-pil \
      novnc websockify iproute2 procps dnsmasq-base avahi-daemon \
      tigervnc-standalone-server tigervnc-tools openbox python3-tk hsetroot xinput x11-xserver-utils fonts-dejavu-core fonts-tlwg-loma-ttf \
 && rm -rf /var/lib/apt/lists/*
COPY --from=board /out/usr/local /usr/local
COPY --from=arm /opt/arm /opt/arm
COPY --from=firmware / /opt/firmware
COPY --from=wifi / /opt/wifi
ADD --checksum=sha256:02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584 \
    https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.gz /tmp/
RUN tar xf /tmp/zlib-1.4.tar.gz -C /opt && mv /opt/zlib-1.4 /opt/zlib && rm /tmp/zlib-1.4.tar.gz
ENV PATH=/opt/arm/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin HOME=/tmp MTOOLS_SKIP_CHECK=1
WORKDIR /lab
