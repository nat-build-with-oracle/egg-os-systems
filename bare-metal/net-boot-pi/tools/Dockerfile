# The tool box of net-boot-pi: that of flow-os-pi (Arm's compiler, QEMU with a Raspberry Pi 3 A+ and a USB network adapter, the firmware, Monocypher),
# and what packs a Linux.
ARG BASE
FROM ${BASE}
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends cpio device-tree-compiler squashfs-tools openssl xxd \
 && rm -rf /var/lib/apt/lists/*
