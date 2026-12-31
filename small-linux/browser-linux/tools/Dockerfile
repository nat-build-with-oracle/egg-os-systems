# The tool box of browser-linux: that of net-boot-pi (QEMU with a Raspberry Pi 3 A+, the firmware, what packs a Linux), a compiler for programs on Linux,
# and the files of the root that come from Debian 13, for Arm
ARG BASE
FROM ${BASE}
RUN dpkg --add-architecture arm64 && sed -i 's/^Components: main$/Components: main non-free-firmware/' /etc/apt/sources.list.d/debian.sources && apt-get update \
 && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends gcc-aarch64-linux-gnu libc6-dev-arm64-cross make pkg-config iptables ca-certificates \
      fonts-liberation fonts-noto-core fonts-noto-color-emoji \
 && mkdir -p /opt/arm64 && cd /tmp && apt-get download busybox-static:arm64 libc6:arm64 firmware-realtek libnl-3-dev:arm64 libnl-genl-3-dev:arm64 wireless-regdb \
 && for p in *.deb; do dpkg-deb -f "$p" Package Version >> /opt/arm64/packages; dpkg-deb -x "$p" /opt/arm64; done \
 && rm -rf /tmp/*.deb /var/lib/apt/lists/* && chmod -R a+rX /opt/arm64
