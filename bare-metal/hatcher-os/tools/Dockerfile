# The tool box of Hatcher OS: that of net-boot-pi, with an emulated Pi that knows who made its last reset and can have a weak supply (chip.patch).
# EMULATOR is the stage of ../../flow-os-pi/tools/Dockerfile in which QEMU gets compiled: a few files anew, not all of it.
ARG BASE=net-boot-tools EMULATOR=rpi-flow-board
FROM ${EMULATOR} AS emulator
COPY chip.patch /src/
RUN cd /src/qemu-11.2.0 && patch -p1 < /src/chip.patch && cd ../build && nice -n 15 make -j4 qemu-system-aarch64 && strip -o /qemu-system-aarch64 qemu-system-aarch64
FROM ${BASE}
COPY --from=emulator /qemu-system-aarch64 /usr/local/bin/
