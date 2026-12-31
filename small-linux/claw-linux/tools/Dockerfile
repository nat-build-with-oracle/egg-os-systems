# The tool box of claw-linux: that of browser-linux (QEMU with a Raspberry Pi 3 A+, the firmware, the compiler for Linux on Arm, busybox), and what the terminal
# and the look at black need. The parts for x86 play black and draw pictures of the terminal, in the tests
ARG BASE
FROM ${BASE}
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends gcc libc6-dev libvterm-dev fonts-tlwg-mono-ttf fonts-dejavu-mono openssh-server dropbear-bin zstd python3-pil cargo rustc libxkbcommon-dev xkb-data \
 && mkdir -p /tmp/get && cd /tmp/get && apt-get download libvterm-dev:arm64 dropbear-bin:arm64 libtomcrypt1:arm64 libtommath1:arm64 libgmp10:arm64 libcrypt1:arm64 zlib1g:arm64 libstd-rust-dev:arm64 \
 && for p in *.deb; do dpkg-deb -f "$p" Package Version >> /opt/arm64/packages; dpkg-deb -x "$p" /opt/arm64; done \
 && mv /opt/arm64/usr/lib/rustlib/aarch64-unknown-linux-gnu /usr/lib/rustlib/ && rm -rf /opt/arm64/usr/lib/rustlib \
 && rm -rf /tmp/get /var/lib/apt/lists/* && mkdir -p /run/sshd && chmod -R a+rX /opt/arm64
