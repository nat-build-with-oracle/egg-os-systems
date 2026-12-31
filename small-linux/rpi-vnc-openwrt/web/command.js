// The command line of QEMU, for the page and for save-state.mjs: the state of a machine fits only into the same machine.
//   w, h             the size of the monitor
//   card             the SD card
//   kernel, tree, words    for a start from zero: Linux, the device tree, and the words for Linux
export function command({ w, h, card, kernel, tree, words }) {
  return ['-M', 'raspi4b', ...(kernel ? ['-kernel', kernel, '-dtb', tree, '-append', words] : []),
    // The clock of the Pi goes on by 8 ns with each instruction, and by itself while the Pi has nothing to do. A busy computer makes the
    // whole Pi slower, not the Pi late.
    '-accel', 'tcg,tb-size=64', '-icount', 'shift=3',
    '-global', `bcm2835-fb.xres=${w}`, '-global', `bcm2835-fb.yres=${h}`, '-global', 'bcm2835-fb.pixo=0',
    '-drive', `if=sd,format=raw,file=${card},file.locking=off`,
    '-netdev', 'hubport,id=cable,hubid=0', '-net', 'nic,model=bcm2838-genet,netdev=cable,macaddr=00:00:5e:00:53:01',
    '-device', 'qemu-xhci,id=xhci,bus=pcie.1,msi=off,msix=off,p2=1,p3=0', '-device', 'usb-hub,bus=xhci.0,port=1',
    '-device', 'usb-kbd,id=keyboard,bus=xhci.0,port=1.1', '-device', 'usb-tablet,id=tablet,bus=xhci.0,port=1.2',
    '-monitor', 'none', '-display', 'none'];
}

// What the firmware of a real Pi, or this machine, adds to the words for Linux on the card (cmdline.txt)
export const more = (w, h) => `bcm2708_fb.fbwidth=${w} bcm2708_fb.fbheight=${h} bcm2708_fb.fbdepth=32 bcm2708_fb.fbswap=1 nr_cpus=1 mem=256M`;
