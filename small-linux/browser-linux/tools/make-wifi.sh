#!/usr/bin/env bash
# In the tool box: wpa_supplicant for Arm, with only what a home network with WPA2 needs, and cryptography of its own, so without OpenSSL.   make-wifi.sh FOLDER
set -euo pipefail
to=$1 v=wpa_supplicant-2.12.2
made=$(cat "$0" /opt/arm64/packages | sha256sum); [ "$(cat "$to/made" 2> /dev/null)" != "$made" ] || exit 0
new=$(mktemp -d -p /tmp); tar -xzf /work/get/$v.tar.gz -C "$new" --no-same-owner; cd "$new/$v/wpa_supplicant"
n=/opt/arm64/usr
cat > .config << END
CONFIG_DRIVER_NL80211=y
CONFIG_CTRL_IFACE=y
CONFIG_BACKEND=file
CONFIG_TLS=internal
CONFIG_INTERNAL_LIBTOMMATH=y
CONFIG_NO_WPA_PASSPHRASE=
CONFIG_NO_CONFIG_WRITE=y
CONFIG_NO_ACCOUNTING=y
CONFIG_LIBNL32=y
CFLAGS += -Os -mfix-cortex-a53-835769 -I$n/include/libnl3
LIBS += -L$n/lib/aarch64-linux-gnu -Wl,--fix-cortex-a53-843419 -Wl,-s
END
make -j8 CC=aarch64-linux-gnu-gcc PKG_CONFIG=false BINDIR=/bin wpa_supplicant LIBS="-Wl,-Bstatic -L$n/lib/aarch64-linux-gnu -lnl-genl-3 -lnl-3 -Wl,-Bdynamic -lm -lpthread -Wl,--fix-cortex-a53-843419 -Wl,-s" > make.log 2>&1 || { grep -E "error|undefined|cannot" make.log | head -20; tail -5 make.log; exit 1; }
mkdir -p "$to"; cp wpa_supplicant README "$to/"; echo "$made" > "$to/made"; rm -r "$new"
aarch64-linux-gnu-readelf -d "$to/wpa_supplicant" | grep NEEDED; ls -l "$to/wpa_supplicant"
