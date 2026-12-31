# Makes kernel8.img in the current directory. Called by ../build, which says where everything is: LAB, NETBOOT, FLOW, HATCHER, CIRCLEHOME, SERVER, PORT
OBJS = main.o take.o send.o screen.o shrink.o hat.o speech.o text.o thai.o thai-font.o thai-words.o broker.o mqtt.o
LIBS = $(foreach lib, sound net sched usb input fs, $(CIRCLEHOME)/lib/$(lib)/lib$(lib).a) $(CIRCLEHOME)/lib/libcircle.a
VPATH = $(LAB)/src:$(FLOW)/src/core:$(HATCHER)/src
C_STANDARD = -std=gnu11
WARNINGS = -Wall -Wextra -Wno-unused-parameter
include $(CIRCLEHOME)/Rules.mk
# In . is hat.cpp, copied there by ../build
INCLUDE += -I $(LAB)/src -I $(FLOW)/src/core -I $(NETBOOT)/src -I $(HATCHER)/src
CPPFLAGS += -DVERSION='"$(shell cat $(LAB)/VERSION)"' -DSERVER='"$(SERVER)"' -DPORT=$(PORT)
# The processor of a Pi 3 can get two patterns of instructions wrong: Arm's errata 835769 and 843419. No emulator shows that
CFLAGS += -mfix-cortex-a53-835769
LDFLAGS += --fix-cortex-a53-835769 --fix-cortex-a53-843419
$(OBJS): $(LAB)/VERSION $(LAB)/src/Makefile
-include $(DEPS)
