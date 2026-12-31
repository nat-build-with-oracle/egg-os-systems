# The tool box of wasi-pi: that of net-boot-pi (Arm's compiler, QEMU with a Raspberry Pi 3 A+, the firmware), and what makes, reads and checks WebAssembly.
# Every download has its checksum here.
ARG BASE
FROM debian:trixie-slim@sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979 AS get
RUN apt-get update && apt-get install -y --no-install-recommends xz-utils

# C and C++ to wasm32-wasip1, as the WebAssembly people publish it
FROM get AS wasi-sdk
ADD --checksum=sha256:92848e3c1e3ba924d88489232ab916af7e7ff143ae9dd5f0e437ee0ba4e88d72 \
    https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-35/wasi-sdk-35.0-x86_64-linux.tar.gz /src/sdk.tar.gz
RUN mkdir /opt/wasi-sdk && tar xf /src/sdk.tar.gz -C /opt/wasi-sdk --strip-components=1 && cd /opt/wasi-sdk && rm -rf bin/*lldb* lib/*lldb* share/doc share/man

# Rust, with what it needs for wasm32-wasip1 and for a program without an operating system
FROM get AS rust
ADD --checksum=sha256:e4b015cbd2cc8abd44ab79e97f813e9f6053069ef1cb3093829d2f25e1a6baed https://static.rust-lang.org/dist/2026-12-24/rustc-1.101.0-x86_64-unknown-linux-gnu.tar.xz /src/
ADD --checksum=sha256:3e345d27736d3fd84da125f6d9023c493bceaa3a8a6d5007cb3988a28fbca20e https://static.rust-lang.org/dist/2026-12-24/cargo-1.101.0-x86_64-unknown-linux-gnu.tar.xz /src/
ADD --checksum=sha256:6114df92459b012144a6cdefd7779549344a115cb145d55541a51cba7719b3b4 https://static.rust-lang.org/dist/2026-12-24/rust-std-1.101.0-x86_64-unknown-linux-gnu.tar.xz /src/
ADD --checksum=sha256:1c3f2ed2d67298a7eb30cda94c782005558855d56c8ef64990301a656f4bce62 https://static.rust-lang.org/dist/2026-12-24/rust-std-1.101.0-wasm32-wasip1.tar.xz /src/
ADD --checksum=sha256:f54bcc785fa44be772027fe0c13ce1b070065f08bfa7ab8c29106a95c071a506 https://static.rust-lang.org/dist/2026-12-24/rust-std-1.101.0-aarch64-unknown-none.tar.xz /src/
RUN mkdir /opt/rust && cd /src && for f in *.tar.xz; do tar xf "$f"; done && for d in */; do for part in $(cat "$d/components"); do cp -a "$d$part/." /opt/rust/; done; done \
 && rm -rf /opt/rust/share /opt/rust/manifest.in

# Reads, writes and checks modules, and turns the official tests of WebAssembly into files that a program without an operating system can read
FROM get AS wasm-tools
ADD --checksum=sha256:cd8f0476b2cf39b5ea938b1617cfd26b288323049ba623db111b49da718fd4a1 \
    https://github.com/bytecodealliance/wasm-tools/releases/download/v1.264.0/wasm-tools-1.264.0-x86_64-linux.tar.gz /src/
RUN tar xf /src/*.tar.gz -C /src && mv /src/wasm-tools-*/wasm-tools /wasm-tools

# For the comparison of the engines only: WAMR's compiler, which turns a module into code for the Pi beforehand
FROM get AS wamrc
ADD --checksum=sha256:e80b2bae235264dd6f30c03b36b85d308de0433a3e8b5c6e3b646b337af923ff \
    https://github.com/wasm-micro-runtime/wasm-micro-runtime/releases/download/WAMR-2.4.6/wamrc-2.4.6-x86_64-ubuntu-22.04.tar.gz /src/
RUN mkdir /src/w && tar xf /src/*.tar.gz -C /src/w && find /src/w -name wamrc -type f -exec mv {} /wamrc \; && chmod 755 /wamrc

FROM ${BASE}
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends cmake ninja-build git && rm -rf /var/lib/apt/lists/*
COPY --from=wasi-sdk /opt/wasi-sdk /opt/wasi-sdk
COPY --from=rust /opt/rust /opt/rust
COPY --from=wasm-tools /wasm-tools /usr/local/bin/
COPY --from=wamrc /wamrc /usr/local/bin/
ENV PATH=/opt/arm/bin:/opt/rust/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin
