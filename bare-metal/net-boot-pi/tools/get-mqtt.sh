#!/usr/bin/env bash
# What the system "mqtt" needs on top of small-linux, into WORK/mqtt: Mosquitto of OpenWrt, the modules of Raspberry Pi's kernel for network adapters and the Wi-Fi stick, and our panel.
#   get-mqtt.sh WORK TEMPLATE TOOLBOX          TOOLBOX: the image of board-os-template, it has the compiler for Linux
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd) work=$1/mqtt template=$2 toolbox=$3
packages=https://downloads.openwrt.org/releases/25.12.7/packages/aarch64_cortex-a53
modules=https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68/modules/6.12.42-v8+/kernel
alpine=alpine@sha256:469c9ea410b9215eaee7976ba6c0639039b444be8e5d638f7abbada189971eb2       # only for its apk, which unpacks OpenWrt's packages
mkdir -p "$work/apk" "$work/mod"
get() {                                                        # get URL FILE SHA256
  [ -f "$2" ] || { curl -fsSL -o "$2.part" "$1" && mv "$2.part" "$2"; }
  echo "$3  $2" | sha256sum -c --quiet
}
while read -r sum path; do get "$packages/$path" "$work/apk/${path##*/}" "$sum"; done <<'END'
edd58d914c70aa4dc3e3760dff3ab1414cda1123c00b5d24360269ebdf192774 packages/cJSON-1.7.19-r1.apk
ee9af9a63d7cce8318b96b51224816f3dcc499001f3a8f44b323069dd1abc16a packages/libcares-1.34.9-r1.apk
1c2c78dddbe06037992eb694188c729e4e656809b8a84c877491d6eda9cc10d7 packages/libmosquitto-nossl-2.0.23-r2.apk
42bcc238b9075ea26a3efa27cbea5252de5ab13a6537c062ea6e81c040355667 packages/mosquitto-client-nossl-2.0.23-r2.apk
8fce7ec6a82eb468b68c5d51790bbc7b4c0d1f0b736f80d94cca297dac644e54 packages/mosquitto-nossl-2.0.23-r2.apk
7cb0095d6987bad2896d7a37f0a5c002d933f5f7eee6ddf5c2f6cb57b1f95046 base/rt2800-usb-firmware-20261019-r3.apk
END
: > "$work/order.new"
while read -r sum path; do                                     # each one behind those that it needs
  name=${path##*/}
  get "$modules/$path.ko.xz" "$work/mod/$name.ko.xz" "$sum"
  echo "$name" >> "$work/order.new"
done <<'END'
5fd9c21f4902f033e1ee0b88caeec533a838e7798d1429cbd9d472d0fba28d09 drivers/net/usb/cdc_ether
26863e3c09e64b2a6bd5bb32e9cb8bec5ae812781587a9fdb933e66261b2e8ea drivers/net/usb/cdc_ncm
35fdb40f29bd8d0ad515bf1c1893bb6caa6143f7f8a126a48aa993b168b163b7 drivers/net/usb/rndis_host
51553354d4bc35a54be0070622e55e0c90ce0dc7b4dc74db7b9741b5430195e1 drivers/net/usb/r8152
385ff896e1764e25b9464c3328778bb0208351db927ae5a65a96f55d27ff1728 drivers/net/usb/asix
5e7e665a16c855cf5d148a7f31fc9382317b87a11d085f8e17f943caf544275e drivers/net/usb/ax88179_178a
820843c12500f46a945512abfdf42d9ffd1a4d8da8677730a5bbbb0544797480 lib/crypto/libaes
71ee1f1139c9b502cdfad6321bc09c9e816bcb1f2c32e924313363479ff121ee crypto/aes_generic
962bbe87e09a726d5914bb1055330a0f517d1d281b67e042a6d30850e3bb3052 crypto/ctr
7b00345d7affa8f47817f828e2655763928690791c726b9887488c557b68d151 crypto/ccm
301e9a0b6abdeeb4c6aadb4ef3aed501e519fedce3fe4cf6d152eb26a8154a42 crypto/cmac
a6e635026eecc6b402ab1baf3bf6f5036402f92f0a67c64482a78abca940e5ac lib/crc-ccitt
e63d6a2d60c873abd3921b27d0ce7d5947bbd4c547a6c8a1cb52ad7051a51548 lib/crypto/libarc4
1a383bc3b6a84b36f5cca7fe4406aecec2f6c624f41e2f1cc9ff41c24baf458e net/rfkill/rfkill
a34a08d6c55a1b6a7231e55eb7004bab29ad9fffe6e60eb88ea2edfd3c1d4722 net/wireless/cfg80211
5cb7f74a230660157e567670e471b3ff2db4e846e39c30e1874d48935aa5eb1e net/mac80211/mac80211
edb6802e0444e16f9c7f067ee6077708230b908a0f7afd83adfca664f9a487e2 drivers/net/wireless/ralink/rt2x00/rt2x00lib
ed409cbc54e00f948454b1c9af6a21d0220db86fef7104ea01bf1b49562108ba drivers/net/wireless/ralink/rt2x00/rt2x00usb
ee07585b62f10381634aa8b347619cb0e896b81316b7699aeaf05e96ef2d0fb4 drivers/net/wireless/ralink/rt2x00/rt2800lib
7e76d7c28b7041fa0344ddad7954d1593fd1bc6a8bc8ee97d6ce49cb941912ae drivers/net/wireless/ralink/rt2x00/rt2800usb
END
mv "$work/order.new" "$work/order"
box() { docker run --rm -i --network none --user "$(id -u):$(id -g)" --memory 1g --memory-swap 1g -v "$work:/work" "$@"; }
new=$(mktemp -d "$work/root.XXXXXX"); trap '[ ! -d "$new" ] || rm -r "$new"' EXIT
box -e to="/work/${new##*/}" "$alpine" sh -ec 'for f in /work/apk/*.apk; do case $f in */wpa*) continue;; esac; apk extract --allow-untrusted --destination "$to" "$f" > /dev/null 2>&1; done
  m=$to/lib/modules/6.12.42-v8+; mkdir -p "$m"; for f in $(cat /work/order); do xzcat "/work/mod/$f.ko.xz" > "$m/$f.ko"; done; cp /work/order "$m/order"
  rm -r "$to/lib/apk" "$to/etc/init.d/mosquitto" "$to/etc/config/mosquitto" "$to/etc/mosquitto"'
box -v "$here:/lab:ro" -v "$template:/template:ro" -e to="/work/${new##*/}" "$toolbox" bash -ec 'aarch64-linux-gnu-gcc -std=gnu11 -Wall -Wextra -Werror -O2 -mcpu=cortex-a53 -mfix-cortex-a53-835769 -static \
  -Wl,--fix-cortex-a53-835769,--fix-cortex-a53-843419 -s -o "$to/usr/bin/panel" /lab/src/mqtt/panel.c /template/src/egg.c
  cp -r /lab/src/mqtt/files/. "$to/"; mkdir -p "$to/etc/rc.d"; ln -s ../init.d/mqtt-pi "$to/etc/rc.d/S11mqtt-pi"; chmod -R go+rX "$to"'
if [ -d "$work/root" ]; then rm -r "$work/root"; fi            # made by this script, a moment ago or last time
mv "$new" "$work/root"
