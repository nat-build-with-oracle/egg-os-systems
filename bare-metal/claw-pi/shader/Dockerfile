# What it takes to build Mesa's driver vc4 and its stand-in for the kernel: make.sh
FROM debian:13
RUN apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -qq -y --no-install-recommends meson ninja-build gcc g++ pkg-config bison flex python3-mako python3-yaml python3-packaging libdrm-dev libexpat1-dev zlib1g-dev libzstd-dev libelf-dev libgles-dev libegl-dev libwayland-dev xz-utils patch > /dev/null
