# The devices of this QEMU: one Raspberry Pi 4 with its PCI Express and USB sockets, a keyboard, a tablet
CONFIG_RASPI=y
# What the parts of a Pi 4 consist of; QEMU has it by accident in its larger builds, and does not ask for it by itself
CONFIG_ARM_GIC=y
CONFIG_OR_IRQ=y
CONFIG_SPLIT_IRQ=y
CONFIG_UNIMP=y
CONFIG_PCI=y
CONFIG_PCI_EXPRESS=y
CONFIG_PCIE_PORT=y
CONFIG_PCI_DEVICES=n
CONFIG_USB_XHCI_PCI=y
CONFIG_USB_HUB=y
CONFIG_USB_HID=y
# No Pi has one, but QEMU's code for the processor does not link without it
CONFIG_ARM_GICV5=y
