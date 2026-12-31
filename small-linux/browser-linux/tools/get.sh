#!/usr/bin/env bash
# What the root needs from elsewhere, into WORK/get, each with its checksum: Raspberry Pi's kernel with the drivers for network adapters, the PNG reader
set -euo pipefail
to=$1/get; mkdir -p "$to"
pi=https://raw.githubusercontent.com/raspberrypi/firmware/0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68
modules=$pi/modules/6.12.42-v8%2B/kernel net=$pi/modules/6.12.42-v8%2B/kernel/drivers/net
while read -r sum url; do
  file=$to/${url##*/}
  [ -f "$file" ] || { curl -fsSL --retry 3 -o "$file.$$" "$url" && mv "$file.$$" "$file"; }
  echo "$sum  $file" | sha256sum -c --quiet
done << END
a4596cfce5438745d92fa0d8d71ba8a1277494c507fbbfe104fcbe373530709e $pi/boot/kernel8.img
1f54bb18620b9a23cb0225a384d592ec4fcc421197532b8fb7e7252ca6b021f8 $pi/boot/bcm2710-rpi-3-b-plus.dtb
af8067302947c01fd9eee72befa54c7e3ef8a48fecde7fd71277f2290b2bf0f7 $pi/boot/COPYING.linux
51553354d4bc35a54be0070622e55e0c90ce0dc7b4dc74db7b9741b5430195e1 $net/usb/r8152.ko.xz
5fd9c21f4902f033e1ee0b88caeec533a838e7798d1429cbd9d472d0fba28d09 $net/usb/cdc_ether.ko.xz
26863e3c09e64b2a6bd5bb32e9cb8bec5ae812781587a9fdb933e66261b2e8ea $net/usb/cdc_ncm.ko.xz
35fdb40f29bd8d0ad515bf1c1893bb6caa6143f7f8a126a48aa993b168b163b7 $net/usb/rndis_host.ko.xz
385ff896e1764e25b9464c3328778bb0208351db927ae5a65a96f55d27ff1728 $net/usb/asix.ko.xz
5e7e665a16c855cf5d148a7f31fc9382317b87a11d085f8e17f943caf544275e $net/usb/ax88179_178a.ko.xz
1a383bc3b6a84b36f5cca7fe4406aecec2f6c624f41e2f1cc9ff41c24baf458e $modules/net/rfkill/rfkill.ko.xz
a34a08d6c55a1b6a7231e55eb7004bab29ad9fffe6e60eb88ea2edfd3c1d4722 $modules/net/wireless/cfg80211.ko.xz
e63d6a2d60c873abd3921b27d0ce7d5947bbd4c547a6c8a1cb52ad7051a51548 $modules/lib/crypto/libarc4.ko.xz
5cb7f74a230660157e567670e471b3ff2db4e846e39c30e1874d48935aa5eb1e $modules/net/mac80211/mac80211.ko.xz
a6e635026eecc6b402ab1baf3bf6f5036402f92f0a67c64482a78abca940e5ac $modules/lib/crc-ccitt.ko.xz
edb6802e0444e16f9c7f067ee6077708230b908a0f7afd83adfca664f9a487e2 $modules/drivers/net/wireless/ralink/rt2x00/rt2x00lib.ko.xz
ed409cbc54e00f948454b1c9af6a21d0220db86fef7104ea01bf1b49562108ba $modules/drivers/net/wireless/ralink/rt2x00/rt2x00usb.ko.xz
ee07585b62f10381634aa8b347619cb0e896b81316b7699aeaf05e96ef2d0fb4 $modules/drivers/net/wireless/ralink/rt2x00/rt2800lib.ko.xz
7e76d7c28b7041fa0344ddad7954d1593fd1bc6a8bc8ee97d6ce49cb941912ae $modules/drivers/net/wireless/ralink/rt2x00/rt2800usb.ko.xz
d0be5dcd79229d2891530dd6515423a873a71c99ddb8115af3edcf6903ea9522 $modules/drivers/net/wireless/broadcom/brcm80211/brcmutil/brcmutil.ko.xz
e7456f0237e063ea8681b4f4e59a511c56faccf3066ab165197ff7a7b09b014c $modules/drivers/net/wireless/broadcom/brcm80211/brcmfmac/brcmfmac.ko.xz
9f229bab7f542c4c2585186d979a34c5529eb0dd7c909947fde1baa4a00a5ced $modules/drivers/net/wireless/broadcom/brcm80211/brcmfmac/wcc/brcmfmac-wcc.ko.xz
820843c12500f46a945512abfdf42d9ffd1a4d8da8677730a5bbbb0544797480 $modules/lib/crypto/libaes.ko.xz
71ee1f1139c9b502cdfad6321bc09c9e816bcb1f2c32e924313363479ff121ee $modules/crypto/aes_generic.ko.xz
962bbe87e09a726d5914bb1055330a0f517d1d281b67e042a6d30850e3bb3052 $modules/crypto/ctr.ko.xz
7b00345d7affa8f47817f828e2655763928690791c726b9887488c557b68d151 $modules/crypto/ccm.ko.xz
301e9a0b6abdeeb4c6aadb4ef3aed501e519fedce3fe4cf6d152eb26a8154a42 $modules/crypto/cmac.ko.xz
69355cba5418b1beefbb0ab1dee8516ad863b19abab942b22535b6cd113012c5 https://w1.fi/releases/wpa_supplicant-2.12.2.tar.gz
dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020 https://raw.githubusercontent.com/nothings/stb/21866938dc8288aec83f31bb02e655a0d3847cd7/stb_image.h
END
