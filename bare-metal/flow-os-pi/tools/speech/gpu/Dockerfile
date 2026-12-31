# The box in which a speech model runs on an Intel GPU: Python, OpenVINO, and Intel's driver for programs on its GPUs.
# Nothing gets installed on the host; it only needs a Linux kernel that knows the GPU (/dev/dri/renderD128).
# Every download has its checksum here. OpenVINO's wheel is unpacked, not installed: the part of it that would report its use to Intel
# (openvino-telemetry) is not even there, and the box runs without any network.
FROM scratch AS get
ADD --checksum=sha256:9d54a23957cb695a9602d389e70d124b3734331a732e7e20074bb6894e221d22 \
    https://github.com/intel/compute-runtime/releases/download/26.44.40734.8/intel-opencl-icd_26.44.40734.8-0_amd64.deb /
ADD --checksum=sha256:053fceadb84a1d2f9a30a0d1bc9b16424b3f1a90cc49900fcd80aadcf25c8a4d \
    https://github.com/intel/compute-runtime/releases/download/26.44.40734.8/libigdgmm12_22.10.2_amd64.deb /
ADD --checksum=sha256:552916f771d8ec69a04e88f7c5a760f29c9cb2302dbf721ebde2144eae94817f \
    https://github.com/intel/intel-graphics-compiler/releases/download/v2.43.9/intel-igc-core-2_2.43.9+23453_amd64.deb /
ADD --checksum=sha256:aec09bf2e1f30f6bfb79597a42b3f7d9935c5835c5cfbf863f28ceff48fc88d6 \
    https://github.com/intel/intel-graphics-compiler/releases/download/v2.43.9/intel-igc-opencl-2_2.43.9+23453_amd64.deb /
ADD --checksum=sha256:8a237a208e312063189f97240c7f706382c6e5044ea5d30a0fc1c0ffe7df2d06 \
    https://files.pythonhosted.org/packages/96/64/af9e527e236ab98e420230743bded3dcb059e6d11f244e928982a4b1689a/openvino-2026.5.1-23908-cp313-cp313-manylinux_2_28_x86_64.whl /

FROM debian:trixie-slim@sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979
RUN --mount=from=get,target=/get apt-get update \
 && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends /get/*.deb python3 python3-numpy libopenblas0-serial \
 && python3 -m zipfile -e /get/openvino-*.whl /usr/local/lib/python3.13/dist-packages && rm -r /var/lib/apt/lists/*
ENV PYTHONDONTWRITEBYTECODE=1 HOME=/tmp
