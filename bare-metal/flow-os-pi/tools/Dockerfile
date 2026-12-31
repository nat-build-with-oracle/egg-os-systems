# The tool box of rpi-flow-baremetal: everything that builds the system and proves it. Nothing gets installed on the host.
# Every download has its checksum here, so the same box comes out every time.
FROM debian:trixie-slim@sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979 AS debian

# QEMU 11.2 is the first release that emulates the network port (GENET) and the PCI Express bridge of the Raspberry Pi 4.
# Debian 13 has 10.0, so it is built here, for this one machine type, with three corrections: see qemu.patch.
# Its VNC server sends JPEG to whoever asks for it: a picture that moves everywhere gets through a network only that way.
FROM debian AS qemu
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      build-essential patch ninja-build pkg-config python3 python3-venv flex bison xz-utils ca-certificates \
      libglib2.0-dev libfdt-dev libpixman-1-dev libslirp-dev libpng-dev libjpeg62-turbo-dev zlib1g-dev libusb-1.0-0-dev
ADD --checksum=sha256:baae6eac4a6dbeffaff194e23f0fe7f72514480071bb2d0f0e9b70c3b4aaded5 \
    https://download.qemu.org/qemu-11.2.0.tar.xz /src/
COPY qemu.patch /src/
RUN cd /src && tar xf qemu-11.2.0.tar.xz && patch -d qemu-11.2.0 -p1 < qemu.patch && mkdir build && cd build \
 && ../qemu-11.2.0/configure --prefix=/usr/local --target-list=aarch64-softmmu --disable-docs --disable-werror \
      --enable-slirp --enable-vnc --enable-vnc-jpeg --enable-png --enable-tools --enable-libusb \
 && nice -n 15 make -j"$(($(nproc) * 5 / 8))" && DESTDIR=/out make install \
 && rm -rf /out/usr/local/share/qemu/firmware /out/usr/local/share/qemu/edk2-*

# The parts of the board that QEMU has not: its Wi-Fi chip, the card slot where it is, and the microphone (qemu/).
# A step of its own: a change there compiles a few files, not all of QEMU.
FROM qemu AS board
COPY qemu /src/board
RUN cd /src/qemu-11.2.0 && cp -r /src/board/new/. . && for p in /src/board/*.patch; do patch -p1 < "$p" || exit 1; done \
 && cd ../build && nice -n 15 make -j4 qemu-system-aarch64 && strip -o /qemu-system-aarch64 qemu-system-aarch64

# Arm's own compiler for programs without an operating system, the one Circle is made with
FROM debian AS arm
RUN apt-get update && apt-get install -y --no-install-recommends xz-utils
ADD --checksum=sha256:66f7ce7c1bf662f589a4caf440812375f3cd8000a033ccf0971127a0726d6921 \
    https://developer.arm.com/-/media/Files/downloads/gnu/15.2.rel1/binrel/arm-gnu-toolchain-15.2.rel1-x86_64-aarch64-none-elf.tar.xz /src/
RUN mkdir /opt/arm && tar xf /src/arm-gnu-toolchain-*.tar.xz -C /opt/arm --strip-components=1 \
 && rm -rf /opt/arm/share /opt/arm/bin/*gdb* /opt/arm/bin/*gfortran* /opt/arm/aarch64-none-elf/lib/ilp32 /opt/arm/lib/gcc/aarch64-none-elf/*/ilp32

# What the boards themselves need on the card besides our kernel: their firmware, as published by Raspberry Pi. See LICENCES.md.
# The first three files are for a Raspberry Pi 4, the next three for a Raspberry Pi 3 A+.
FROM scratch AS firmware
ADD --chmod=644 --checksum=sha256:61d198caf99fdf3b82467dc7b5319a6bae1a99fe22c94fdafaa86711490a0c23 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/start4.elf /
ADD --chmod=644 --checksum=sha256:304b53a7a5a7129531b2674b0fd55240086c5bbd276ff029c63cd68fcf28c0e1 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/fixup4.dat /
ADD --chmod=644 --checksum=sha256:78327a03eb80f4ce8869768541a116c17894f37e52475332892ac6eee1644437 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/bcm2711-rpi-4-b.dtb /
ADD --chmod=644 --checksum=sha256:4948532b1c5b60935388301715154ad8d3ed394727568d830ea883468a3f5ef9 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/bootcode.bin /
ADD --chmod=644 --checksum=sha256:14d54df30f437e2120dd99f81ae0427ad033a7ed258e20b366a5ffcff5633e35 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/start.elf /
ADD --chmod=644 --checksum=sha256:bf23063135feaba121b2a8340cc1d25425d921551c8cb3446efd21f3aa50f396 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/fixup.dat /
ADD --chmod=644 --checksum=sha256:c7283ff51f863d93a275c66e3b4cb08021a5dd4d8c1e7acc47d872fbe52d3d6b \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/LICENCE.broadcom /
ADD --chmod=644 --checksum=sha256:af8067302947c01fd9eee72befa54c7e3ef8a48fecde7fd71277f2290b2bf0f7 \
    https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/boot/COPYING.linux /

# And what its Wi-Fi chip needs: a program of its own, as Raspberry Pi OS has it
FROM scratch AS wifi
ADD --chmod=644 --checksum=sha256:3075cb0bdc4b28ed4f08e01b1a216d0ebc70f4022d9d3272a4a43b3c90456e60 \
    https://raw.githubusercontent.com/RPi-Distro/firmware-nonfree/c9d3ae6584ab79d19a4f94ccf701e888f9f87a53/debian/config/brcm80211/cypress/cyfmac43455-sdio-minimal.bin /brcmfmac43455-sdio.bin
ADD --chmod=644 --checksum=sha256:ca709be81a78bdb6932936374f39943acbd7af07fae6151011127599a3ce9e3d \
    https://raw.githubusercontent.com/RPi-Distro/firmware-nonfree/c9d3ae6584ab79d19a4f94ccf701e888f9f87a53/debian/config/brcm80211/brcm/brcmfmac43455-sdio.txt /
ADD --chmod=644 --checksum=sha256:9823842cae9fb9a5dd1e5fb31f595516ec7deee341354bef30bb3026eee29cc1 \
    https://raw.githubusercontent.com/RPi-Distro/firmware-nonfree/c9d3ae6584ab79d19a4f94ccf701e888f9f87a53/debian/config/brcm80211/cypress/cyfmac43455-sdio.clm_blob /brcmfmac43455-sdio.clm_blob
# The same for a Wi-Fi stick with Ralink's RT3070, as Linux has it, with its licence: it may be passed on unchanged, and nobody may take it apart
ADD --chmod=644 --checksum=sha256:251b8918391eac6415d60dca239e415aad0177e885376f2a17782e64fcbbe317 \
    https://gitlab.com/kernel-firmware/linux-firmware/-/raw/9023bf7dc753c99ea29be742fe4f09d455f379ba/rt2870.bin /
ADD --chmod=644 --checksum=sha256:d7bec70668ddd4aae8fb4aa32870e54b49fcdb0b9b007aa9f54b53a1ac7461bd \
    https://gitlab.com/kernel-firmware/linux-firmware/-/raw/9023bf7dc753c99ea29be742fe4f09d455f379ba/LICENCE.ralink-firmware.txt /LICENCE.ralink

# The font of the texts, from which tools/make-thai.py made src/core/thai-font.c, for the check that it still does
FROM scratch AS plex
ADD --chmod=644 --checksum=sha256:0e1267897c22105ee0b7f67762f5db3dcfeabd86791899a26f6f804313aea6ee \
    https://raw.githubusercontent.com/IBM/plex/8b06138d4db20ddf4436d25717e9e6fe0be7ed7f/packages/plex-sans-thai-looped/fonts/complete/ttf/IBMPlexSansThaiLooped-SemiBold.ttf /
ADD --chmod=644 --checksum=sha256:c51119b25f4a296da2b66edf3201b9aa1735091ed7efc1fca0313346f3851a4d \
    https://raw.githubusercontent.com/IBM/plex/8b06138d4db20ddf4436d25717e9e6fe0be7ed7f/packages/plex-sans/fonts/complete/ttf/IBMPlexSans-SemiBold.ttf /
ADD --chmod=644 --checksum=sha256:7e6b2818edbd8f6a01ae80641cc8f16a51080d08fb4e532be3a0b6f74adb07da \
    https://raw.githubusercontent.com/IBM/plex/8b06138d4db20ddf4436d25717e9e6fe0be7ed7f/packages/plex-sans-thai-looped/LICENSE.txt /

# The cryptography of ssh (src/core/ssh.c), from people who do nothing else: Monocypher has X25519, Ed25519, ChaCha20 and Poly1305; mlkem-native has
# ML-KEM, the part that a quantum computer could not break either. SHA-256 is in Circle's wpa_supplicant already. See LICENCES.md.
FROM debian AS crypto
ADD --checksum=sha256:38d07179738c0c90677dba3ceb7a7b8496bcfea758ba1a53e803fed30ae0879c \
    https://monocypher.org/download/monocypher-4.0.2.tar.gz /src/
ADD --checksum=sha256:ae8d178cc14c15721644898cbe36234a434568306e8d5e3000e36b538f41d598 \
    https://github.com/pq-code-package/mlkem-native/archive/refs/tags/v2.1.0.tar.gz /src/mlkem.tar.gz
RUN mkdir -p /src/m /src/k /out/monocypher && tar xf /src/monocypher-4.0.2.tar.gz -C /src/m --strip-components=1 \
 && tar xf /src/mlkem.tar.gz -C /src/k --strip-components=1 \
 && cp /src/m/src/monocypher.[ch] /src/m/src/optional/monocypher-ed25519.[ch] /src/m/LICENCE.md /out/monocypher \
 && cp -r /src/k/mlkem /out/mlkem && cp /src/k/LICENSE /out/mlkem && chmod -R a+rX,go-w /out

FROM debian
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      make gcc libc6-dev clang libclang-rt-19-dev \
      libglib2.0-0t64 libslirp0 libpixman-1-0 libpng16-16t64 libjpeg62-turbo libfdt1 libusb-1.0-0 \
      mtools fdisk xz-utils python3 python3-pil python3-numpy python3-freetype fonts-jetbrains-mono \
      novnc websockify iproute2 iputils-ping curl procps dnsmasq-base openssh-client \
 && rm -rf /var/lib/apt/lists/*
COPY --from=qemu /out/usr/local /usr/local
COPY --from=board /qemu-system-aarch64 /usr/local/bin/
COPY --from=arm /opt/arm /opt/arm
COPY --from=firmware / /opt/firmware
COPY --from=wifi / /opt/wifi
COPY --from=plex / /opt/plex
COPY --from=crypto /out /opt
ENV PATH=/opt/arm/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin HOME=/tmp MTOOLS_SKIP_CHECK=1
WORKDIR /lab
