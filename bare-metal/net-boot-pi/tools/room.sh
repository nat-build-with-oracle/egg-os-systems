#!/usr/bin/env bash
# The room around the emulated Pi, inside of its container: a network of its own with DHCP and names (tap0, we are 10.0.5.2). Nothing reaches the real network.
#   room.sh USER
set -euo pipefail
ip tuntap add dev tap0 mode tap user "$1"
ip addr add 10.0.5.2/24 dev tap0
ip link set tap0 up
echo ready > /tmp/room
exec sleep infinity
