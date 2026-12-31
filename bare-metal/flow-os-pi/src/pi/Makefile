# Makes kernel8-rpi4.img or kernel8.img in the current directory, for the board that Circle was made for. Called by ../../build, which says where everything is: LAB, CIRCLEHOME
CORE = console ears ears-file ears-math ears-mel ears-tidy ears-words flow hid letters letters-px mlkem pace phrase pointer said settings sound speech ssh text thai thai-font thai-words v3d
PI = main log card screen cores mic hat speaker usb net wifi web state shell listen remote times loops gpu bench update leave ralink ralink-air
CRYPTO = monocypher monocypher-ed25519# from the tool box, for ssh. SHA-256 comes with wpa_supplicant

OBJS = $(addsuffix .o, $(PI) $(CORE) $(CRYPTO) $(EXTRA))
LIBS = $(addprefix $(CIRCLEHOME)/addon/, wlan/hostap/wpa_supplicant/libwpa_supplicant.a wlan/libwlan.a fatfs/libfatfs.a SDCard/libsdcard.a) \
       $(foreach lib, sound net sched usb input fs, $(CIRCLEHOME)/lib/$(lib)/lib$(lib).a) $(CIRCLEHOME)/lib/libcircle.a

VPATH = $(LAB)/src/pi:$(LAB)/src/core:/opt/monocypher
C_STANDARD = -std=gnu11
WARNINGS = -Wall -Wextra -Wno-unused-parameter

include $(CIRCLEHOME)/Rules.mk
INCLUDE += -I /opt/monocypher -I /opt/mlkem -I $(CIRCLEHOME)/addon/wlan/hostap/src

# The processor of a Pi 3 can get two patterns of instructions wrong: a multiplication right after a load or store (Arm's erratum 835769), and an address at the
# end of a page of memory (843419). No emulator shows that. ../../tools/a53.py looks whether these flags did their work
ifeq ($(strip $(RASPPI)),3)
CFLAGS += -mfix-cortex-a53-835769
LDFLAGS += --fix-cortex-a53-835769 --fix-cortex-a53-843419
endif

# For update.cpp: all cores begin in leave.S
LDFLAGS += --wrap=_start_secondary

# Another Circle, another tool box or other flags here: everything is compiled anew. The lists of headers (*.d) do not notice that, they name the folder of
# the old one
MADE_WITH ?= $(CIRCLEHOME)
ifneq ($(shell cat made-with 2> /dev/null),$(strip $(MADE_WITH)))
$(shell echo '$(strip $(MADE_WITH))' > made-with)
endif
$(OBJS) $(DEPS): made-with $(LAB)/src/pi/Makefile

# which version this is: tools/calver.py writes it
main.o state.o bench.o update.o: $(LAB)/VERSION
main.o state.o bench.o update.o: CPPFLAGS += -DVERSION='"$(shell cat $(LAB)/VERSION)"'

# "build net" links its card as well
along.o: $(wildcard card.fat)

-include $(DEPS)
