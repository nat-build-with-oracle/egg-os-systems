# Makes kernel8-rpi4.img in the current directory, for test/wifi.py: Circle's driver for the Wi-Fi chip, alone. CIRCLEHOME: a built Circle
VPATH := $(dir $(realpath $(lastword $(MAKEFILE_LIST))))
OBJS = main.o
LIBS = $(addprefix $(CIRCLEHOME)/addon/, wlan/hostap/wpa_supplicant/libwpa_supplicant.a wlan/libwlan.a) \
       $(addprefix $(CIRCLEHOME)/addon/, fatfs/libfatfs.a SDCard/libsdcard.a) \
       $(foreach lib, net sched usb input fs, $(CIRCLEHOME)/lib/$(lib)/lib$(lib).a) $(CIRCLEHOME)/lib/libcircle.a
WARNINGS = -Wall -Wextra -Wno-unused-parameter

include $(CIRCLEHOME)/Rules.mk
-include $(DEPS)
