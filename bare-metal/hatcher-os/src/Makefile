# Makes kernel8.img in the current directory. Called by ../build, which says where everything is: LAB_DIR, NETBOOT, CIRCLEHOME, and what is wanted: APP, LAB
OBJS = $(APP).o base.o broker.o mqtt.o box.o screen.o plan.o text.o
LIBS = $(addprefix $(CIRCLEHOME)/addon/, fatfs/libfatfs.a SDCard/libsdcard.a) \
       $(foreach lib, net sched usb input fs, $(CIRCLEHOME)/lib/$(lib)/lib$(lib).a) $(CIRCLEHOME)/lib/libcircle.a
VPATH = $(LAB_DIR)/src:$(NETBOOT)/src
C_STANDARD = -std=gnu11
WARNINGS = -Wall -Wextra -Wno-unused-parameter
include $(CIRCLEHOME)/Rules.mk
INCLUDE += -I $(LAB_DIR)/src -I $(NETBOOT)/src -I $(CIRCLEHOME)/addon
CPPFLAGS += -DVERSION='"$(shell cat $(LAB_DIR)/VERSION)"' -DLAB=$(LAB)
# The processor of a Pi 3 can get two patterns of instructions wrong: Arm's errata 835769 and 843419. No emulator shows that
CFLAGS += -mfix-cortex-a53-835769
LDFLAGS += --fix-cortex-a53-835769 --fix-cortex-a53-843419
$(OBJS): $(LAB_DIR)/VERSION $(LAB_DIR)/src/Makefile
-include $(DEPS)
