#!/usr/bin/env bash
# The room around the emulated Pi: the first process of the test container. Two networks with DHCP: a cable (tap0, we are 10.0.2.2), and
# what is behind the Wi-Fi access point (tap1, we are 10.0.3.2). Nothing here reaches the real network.
#   room.sh USER            the number of the user that QEMU runs as
set -euo pipefail
user=$1
for n in 0 1; do
  ip tuntap add dev tap$n mode tap user "$user"
  ip addr add 10.0.$((n + 2)).2/24 dev tap$n
  ip link set tap$n up
done
dnsmasq --interface=tap0 --interface=tap1 --bind-interfaces --except-interface=lo --user=root --dhcp-leasefile=/tmp/leases --no-resolv --no-hosts \
  --dhcp-range=10.0.2.15,10.0.2.50,1h --dhcp-range=10.0.3.15,10.0.3.50,1h --dhcp-authoritative --log-dhcp --log-facility=/tmp/dnsmasq.log \
  --dhcp-host=00:00:5e:00:53:01,10.0.2.15 --dhcp-host=00:00:5e:00:53:02,10.0.3.15
setpriv --reuid "$user" --regid "$user" --clear-groups /usr/bin/python3 -I /lab/tools/live/server.py > /pi/live.log 2>&1 &
# ssh wants to know who calls it
grep -q "^[^:]*:x:$user:" /etc/passwd || echo "room:x:$user:$user::/pi:/bin/sh" >> /etc/passwd
echo ready > /tmp/room
exec sleep infinity
