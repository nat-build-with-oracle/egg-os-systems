#!/usr/bin/env bash
# The room around the emulated Pi, inside of its container: a network of its own (br0, we are 10.0.5.2) with a way to the internet. The Pi gets 10.0.5.15,
# and what comes to port 9222 of the container goes there.   room.sh USER
set -euo pipefail
ip link add br0 type bridge
for t in tap0 tap1; do ip tuntap add dev $t mode tap user "$1"; ip link set $t master br0 up; done     # tap0 is the usual way, tap1 a cable beside the Wi-Fi
ip addr add 10.0.5.2/24 dev br0
ip link set br0 up
iptables -t nat -A POSTROUTING -s 10.0.5.0/24 ! -o br0 -j MASQUERADE
iptables -t nat -A PREROUTING ! -i br0 -p tcp --dport 9222 -j DNAT --to-destination 10.0.5.15
iptables -t nat -A OUTPUT -d 127.0.0.1 -p tcp --dport 9222 -j DNAT --to-destination 10.0.5.15
iptables -t nat -A POSTROUTING -o br0 -p tcp --dport 9222 -j MASQUERADE
echo ready > /tmp/room
exec sleep infinity
