# The tool box that turns QEMU into WebAssembly. Only programs; what goes into the page is fetched and built by build-qemu.sh.
# Emscripten 5.0.2 is the version that QEMU 11.2.0 names itself (tests/docker/dockerfiles/emsdk-wasm64-cross.docker).
FROM docker.io/emscripten/emsdk:5.0.2@sha256:5c44c83e0c8851219f2aee6336fc341202405413cff7deab2dccae645c417481
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      autoconf automake libtool bison flex build-essential libglib2.0-dev pkgconf ninja-build patch python3-pip python3-venv xz-utils \
 && pip3 install --break-system-packages meson==1.5.0 tomli \
 && rm -rf /var/lib/apt/lists/*
