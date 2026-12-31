# The tool box: that of Cat Lab OS (compiler, VNC servers), with the emulated Raspberry Pi and Wi-Fi stick of Flow OS and the stick's program.
# ../build makes sure that both are there, with the names that the sources of the neighbours give them.
ARG CATLAB FLOW
FROM ${FLOW} AS flow
FROM ${CATLAB}
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      libjpeg62-turbo libusb-1.0-0 iputils-ping && rm -rf /var/lib/apt/lists/*
COPY --from=flow /usr/local/bin/qemu-system-aarch64 /usr/local/bin/
COPY --from=flow /usr/local/share/qemu /usr/local/share/qemu
COPY --from=flow /opt/wifi/rt2870.bin /opt/wifi/LICENCE.ralink /opt/wifi/
