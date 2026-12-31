# The tool box that builds and tries blood-browser for Armv8.0. The toolchain Blood itself is fetched by ./make, with its checksum
FROM ubuntu:24.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      ca-certificates curl git clang-18 lld-18 llvm-18 clang lld binutils xz-utils python3 qemu-user fonts-liberation \
 && rm -rf /var/lib/apt/lists/*
