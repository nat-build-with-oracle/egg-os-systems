# rpi-vnc-baremetal: a Raspberry Pi 4, or a Raspberry Pi 3 Model A+, that is only a screen, without an operating system.
# Every recipe is a line around ./build, ./run or ./prove. Without just (https://just.systems), call those.

set positional-arguments

# what there is
default:
    @just --list --unsorted

# the image, from the sources to .work/out/rpi-vnc-baremetal.img (or one step: tools, circle, kernel, card, clean)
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

# the tests of src/core on this computer, then its fuzzers for a while (seconds)
test seconds="20":
    ./build test "$@"

# every case again, on new cards; writes .work/proof/ (or only some parts: just prove start login, just prove pi3a wifi)
prove *parts:
    ./prove "$@"

# the image compressed, with its sha256, to give away: .work/out/rpi-vnc-baremetal-NAME.img.xz
pack name=`date +%Y-%m-%d`:
    cd "${RPI_VNC_WORK:-.work}/out" && nice xz -T0 -6 -c rpi-vnc-baremetal.img > "rpi-vnc-baremetal-$1.img.xz" && xz -t "rpi-vnc-baremetal-$1.img.xz"
    cd "${RPI_VNC_WORK:-.work}/out" && sha256sum "rpi-vnc-baremetal-$1.img.xz" | tee "rpi-vnc-baremetal-$1.img.xz.sha256"
