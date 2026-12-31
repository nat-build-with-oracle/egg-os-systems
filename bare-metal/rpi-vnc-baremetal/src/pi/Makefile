# Makes kernel8-rpi4.img in the current directory. Called by ../../build, which says where everything is: LAB, CIRCLEHOME, ZLIB
# With a Circle for the Raspberry Pi 3 it is kernel8-rpi3.img, with Wi-Fi instead of the Ethernet port.
CORE = auth cat desk find hid keymaps keys mouse paint rfb scale settings shapes shell text turn waiting zrle
PI = art main net screen usb view
INFLATE = adler32 inffast inflate inftrees zutil

RASPPI = 4
ART = cable.art look.art connect.art
-include $(CIRCLEHOME)/Config.mk
ifeq ($(strip $(RASPPI)), 3)
TARGET = kernel8-rpi3
DEFINE += -DWIFI
PI += wifi
ART = alone.art
# Two faults of this processor, errata 843419 and 835769: the linker keeps away from them, in Circle's part, too
LDFLAGS += --fix-cortex-a53-843419 --fix-cortex-a53-835769
WLANLIBS = $(addprefix $(CIRCLEHOME)/addon/, wlan/hostap/wpa_supplicant/libwpa_supplicant.a wlan/libwlan.a fatfs/libfatfs.a SDCard/libsdcard.a)
endif

OBJS = $(addsuffix .o, $(PI) $(CORE) $(INFLATE) $(EXTRA))
LIBS = $(WLANLIBS) $(foreach lib, usb input fs net sched, $(CIRCLEHOME)/lib/$(lib)/lib$(lib).a) $(CIRCLEHOME)/lib/libcircle.a

VPATH = $(LAB)/src/pi:$(LAB)/src/core:$(ZLIB)
EXTRAINCLUDE = -I $(ZLIB) -DNO_GZIP
C_STANDARD = -std=gnu11
WARNINGS = -Wall -Wextra -Wno-unused-parameter

include $(CIRCLEHOME)/Rules.mk
-include $(DEPS)

# The pictures: from JPEG to what src/core/paint.c reads
art.o: EXTRAINCLUDE += -I .
art.o: $(ART)
%.art: $(LAB)/src/art/%.jpg $(LAB)/tools/make-art.py
	python3 $(LAB)/tools/make-art.py $< $@
