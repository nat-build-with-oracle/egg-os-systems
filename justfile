# All systems in one place. just = the list; just NAME = the recipes of one

mod net-boot-pi 'bare-metal/net-boot-pi/justfile'
mod wasi-pi 'bare-metal/wasi-pi/justfile'
mod hatcher-os 'bare-metal/hatcher-os/justfile'
mod voice-pi 'bare-metal/voice-pi/justfile'
mod claw-pi 'bare-metal/claw-pi/justfile'
mod rtc-pi 'bare-metal/rtc-pi/justfile'
mod browser-pi 'bare-metal/browser-pi/justfile'
mod flow-os-pi 'bare-metal/flow-os-pi/justfile'
mod rpi-vnc-baremetal 'bare-metal/rpi-vnc-baremetal/justfile'
mod browser-linux 'small-linux/browser-linux/justfile'
mod claw-linux 'small-linux/claw-linux/justfile'
mod rpi-vnc-openwrt 'small-linux/rpi-vnc-openwrt/justfile'

_list:
    @just --justfile '{{ justfile() }}' --list --unsorted
