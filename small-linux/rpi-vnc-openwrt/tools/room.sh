#!/usr/bin/env bash
# The room around the emulated Pi: the first process of the test container. A network cable (tap0) with DHCP and DNS, and a computer
# at 10.0.2.2 that announces its VNC server as a Linux desktop does (avahi). Nothing here reaches the real network.
set -euo pipefail
user=$1
ip tuntap add dev tap0 mode tap user "$user"
ip addr add 10.0.2.2/24 dev tap0
ip link set tap0 up
dnsmasq --interface=tap0 --bind-interfaces --except-interface=lo --user=root --dhcp-leasefile=/tmp/leases --no-resolv --no-hosts \
  --address=/computer.example/10.0.2.2 --dhcp-range=10.0.2.15,10.0.2.50,1h --dhcp-authoritative --log-dhcp --log-facility=/tmp/dnsmasq.log
printf '[server]\nhost-name=test-computer\nenable-dbus=no\nuse-ipv6=no\nallow-interfaces=tap0\n[publish]\n[reflector]\n[rlimits]\n' > /etc/avahi/avahi-daemon.conf
rm -f /etc/avahi/services/*
cat > /etc/avahi/services/vnc.service <<'XML'
<service-group><name>Test picture</name><service><type>_rfb._tcp</type><port>5900</port></service></service-group>
XML
avahi-daemon --daemonize --no-drop-root --no-chroot --no-rlimits 2>/dev/null
if [ -f /pi/only ]; then                                       # for one person: no port outside this container
  websockify --web /usr/share/novnc 127.0.0.1:6080 127.0.0.1:5901 > /tmp/websockify.log 2>&1 &
  setpriv --reuid="$user" --clear-groups /usr/bin/python3 -I /lab/tools/guard.py "$(cat /pi/only)" /web $(cat /pi/own) > /tmp/guard.log 2>&1 &
else
  websockify --web /usr/share/novnc 6080 127.0.0.1:5901 > /tmp/websockify.log 2>&1 &
fi
echo ready > /tmp/room
exec sleep infinity
