# rpi-vnc-openwrt: a Raspberry Pi that is only a screen, on OpenWrt: first a kitten, then the desktop of Cat Lab OS, or another computer's.
# Every recipe but pack is a line around ./build, ./run or ./prove. Without just (https://just.systems), call those.

set positional-arguments

# what there is
default:
    @just --list --unsorted

# the image, from the sources to .work/out/rpi-vnc-openwrt.img (or one step: tools, openwrt, program, drivers, image)
build *step:
    ./build "$@"

# a new emulated Pi, until the remote picture is on its screen; then a link to it, also when a pixel is wrong. A size is that of its monitor; just up pi3a: a Raspberry Pi 3 A+
up *what:
    @./run up "$@"; up=$?; ! ./run ps | grep -q "Pi on" || ./run view && exit $up

# a link to its screen, with keyboard and mouse: in your tailnet if this computer is in one (or --local, --window)
view *where:
    ./run view "$@"

# what runs
ps:
    ./run ps

# its screen against the remote one, pixel by pixel
check:
    ./run check

# its screen as a picture
shot file="shown.png":
    ./run shot "$@"

# its log, or only the lines with a word
log *word:
    ./run log "$@"

# a command in the shell on its serial port, like: just serial ps
serial +command:
    ./run serial "$@"

# the test computer: desktop, clock, stop, start, freeze, thaw, hostile, real HOST
server +what:
    ./run server "$@"

# pull the plug, or put it back: off, on
power what:
    ./run power "$@"

# the network cable: out, in
cable what:
    ./run cable "$@"

# the Wi-Fi network of a Raspberry Pi 3 A+: just wifi up=off, up=on, passphrase=WORD, state
wifi +what:
    ./run wifi "$@"

# change vnc.txt on its card while the power is off: just set "view_only = yes"
set +settings:
    ./run set "$@"

# stop it and throw its card away
rm:
    ./run rm

# every case again, on new cards; writes .work/proof/ (or only some parts: just prove start login)
prove *parts:
    ./prove "$@"

# the image compressed, with its sha256, to give away: .work/out/rpi-vnc-openwrt-NAME.img.xz
pack name=`date +%Y-%m-%d`:
    cd "${RPI_VNC_WORK:-.work}/out" && nice xz -T0 -6 -c rpi-vnc-openwrt.img > "rpi-vnc-openwrt-$1.img.xz" && xz -t "rpi-vnc-openwrt-$1.img.xz"
    cd "${RPI_VNC_WORK:-.work}/out" && sha256sum "rpi-vnc-openwrt-$1.img.xz" | tee "rpi-vnc-openwrt-$1.img.xz.sha256"
