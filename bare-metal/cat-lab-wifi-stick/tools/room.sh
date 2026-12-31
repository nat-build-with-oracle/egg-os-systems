#!/usr/bin/env bash
# The room around the emulated Pi, as tools/room.sh of Cat Lab OS, with two networks: what is behind the access point of the Wi-Fi stick (tap0, we are
# 10.0.2.2), and what is behind that of the chip on the board (tap1, 10.0.3.2), and at the end of the
# cable of a USB network adapter (tap2, 10.0.4.2). So the address of the Pi says which Wi-Fi it uses. A computer at
# 10.0.2.2 has a VNC server. It can be reached from all three, but it announces itself only behind the stick: without one, vnc.txt has to name it.
# Nothing here reaches the real network.
set -euo pipefail
user=$1
for n in 0 1 2; do
  ip tuntap add dev tap$n mode tap user "$user"
  ip addr add 10.0.$((n + 2)).2/24 dev tap$n
  ip link set tap$n up
done
dnsmasq --interface=tap0 --interface=tap1 --interface=tap2 --bind-interfaces --except-interface=lo --user=root --dhcp-leasefile=/tmp/leases --no-resolv --no-hosts \
  --address=/computer.example/10.0.2.2 --dhcp-range=10.0.2.15,10.0.2.50,1h --dhcp-range=10.0.3.15,10.0.3.50,1h --dhcp-range=10.0.4.15,10.0.4.50,1h --dhcp-authoritative \
  --dhcp-host=00:00:5e:00:53:01,10.0.3.15 --dhcp-host=00:00:5e:00:53:03,10.0.2.15 --dhcp-host=00:00:5e:00:53:0a,10.0.4.15 --log-dhcp --log-facility=/tmp/dnsmasq.log
printf '[server]\nhost-name=test-computer\nenable-dbus=no\nuse-ipv6=no\nallow-interfaces=tap0\n[publish]\n[reflector]\n[rlimits]\n' > /etc/avahi/avahi-daemon.conf
rm -f /etc/avahi/services/*
cat > /etc/avahi/services/vnc.service <<'XML'
<service-group><name>Test picture</name><service><type>_rfb._tcp</type><port>5900</port></service></service-group>
XML
avahi-daemon --daemonize --no-drop-root --no-chroot --no-rlimits 2>/dev/null
websockify --web /usr/share/novnc 6080 127.0.0.1:5901 > /tmp/websockify.log 2>&1 &
echo ready > /tmp/room
exec sleep infinity
