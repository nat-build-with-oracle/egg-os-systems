# Makes kernel8.img in the current directory. Called by ../build, which says where everything is: LAB, CIRCLEHOME
OBJS = main.o wifi.o ralink-chip.o ralink-air.o text.o show.o start.o leave.o plan.o door.o kept.o sha256.o monocypher.o monocypher-ed25519.o
# ../build card-upgrade: the same loader, as the system that brings new-loader.img onto the card (card-upgrade.h). NEW_LOADER and OLD_LOADER: their SHA-256
ifdef CARD_UPGRADE
OBJS += card-work.o new-loader.o
endif
ifdef DEAF
OBJS += deaf.o
endif
LIBS = $(addprefix $(CIRCLEHOME)/addon/, wlan/hostap/wpa_supplicant/libwpa_supplicant.a wlan/libwlan.a fatfs/libfatfs.a SDCard/libsdcard.a) \
       $(foreach lib, net sched usb input fs, $(CIRCLEHOME)/lib/$(lib)/lib$(lib).a) $(CIRCLEHOME)/lib/libcircle.a
VPATH = $(LAB)/src:/opt/monocypher
C_STANDARD = -std=gnu11
WARNINGS = -Wall -Wextra -Wno-unused-parameter
include $(CIRCLEHOME)/Rules.mk
# In . are the files of the driver, copied by ../build from Flow OS
INCLUDE += -I . -I $(LAB)/src -I /opt/monocypher -I $(CIRCLEHOME)/addon -I $(CIRCLEHOME)/addon/wlan/hostap/src
CPPFLAGS += -DVERSION='"$(shell cat $(LAB)/VERSION)"'
ifdef CARD_UPGRADE
CPPFLAGS += -DCARD_UPGRADE -DNEW_LOADER='"$(NEW_LOADER)"' -DOLD_LOADER='"$(OLD_LOADER)"'
ifdef FLAG_PLAYED
CPPFLAGS += -DFLAG_PLAYED
endif
ifdef LOOK_ONLY
CPPFLAGS += -DLOOK_ONLY
endif
new-loader.o: new-loader.img
endif
# The processor of a Pi 3 can get two patterns of instructions wrong: Arm's errata 835769 and 843419. No emulator shows that
CFLAGS += -mfix-cortex-a53-835769
LDFLAGS += --fix-cortex-a53-835769 --fix-cortex-a53-843419
# Another Circle: everything is compiled anew. Its folder has another name then, and the lists of headers (*.d) do not notice that: they name the folder of the old one
ifneq ($(shell cat made-with 2> /dev/null),$(strip $(CIRCLEHOME)))
$(shell echo '$(strip $(CIRCLEHOME))' > made-with)
endif
$(OBJS): made-with $(LAB)/VERSION $(LAB)/src/Makefile
-include $(DEPS)
