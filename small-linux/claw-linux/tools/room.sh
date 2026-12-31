#!/usr/bin/env bash
# The room around the emulated Pi, inside of its container: a network of its own (br0, we are 10.0.5.2), and no way out of it. The Pi gets 10.0.5.15.   room.sh USER
set -euo pipefail
ip link add br0 type bridge
for t in tap0 tap1; do ip tuntap add dev $t mode tap user "$1"; ip link set $t master br0 up; done
ip addr add 10.0.5.2/24 dev br0
ip addr add 10.0.5.3/24 dev br0                                # another computer in the house, which the Pi has no business with
ip link set br0 up
echo ready > /tmp/room
exec sleep infinity
