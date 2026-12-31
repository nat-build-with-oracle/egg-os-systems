# Makes kernel8.img in the current directory. Called by ../build, which says where everything is: LAB, NET (net-boot-pi), FLOW (flow-os-pi), CIRCLEHOME, ENGINE (a library),
# MAIN. In . are copies of files of Flow OS whose "pi.h" has to be another one than theirs: pi/screen.cpp, ralink*
MAIN ?= main
OBJS = $(MAIN).o program.o core.o core1.o enter.o image.o text.o
ifeq ($(MAIN), main)
OBJS += monitor.o screen.o pace.o letters.o letters-px.o terminal.o network.o http.o wish.o wifi.o ralink-chip.o ralink-air.o plan.o sha256.o monocypher.o monocypher-ed25519.o
ADDONS = wlan/hostap/wpa_supplicant/libwpa_supplicant.a wlan/libwlan.a fatfs/libfatfs.a SDCard/libsdcard.a
NEEDS = net sched usb input fs
endif
NEEDS ?= sched
LIBS = $(addprefix $(CIRCLEHOME)/addon/, $(ADDONS)) $(foreach lib, $(NEEDS), $(CIRCLEHOME)/lib/$(lib)/lib$(lib).a) $(CIRCLEHOME)/lib/libcircle.a
VPATH = $(LAB)/src:$(LAB)/test:$(NET)/src:$(FLOW)/src/core:/opt/monocypher
C_STANDARD = -std=gnu11
WARNINGS = -Wall -Wextra -Wno-unused-parameter
include $(CIRCLEHOME)/Rules.mk
INCLUDE += -I . -I $(LAB)/src -I $(NET)/src -I $(FLOW)/src/core -I /opt/monocypher -I $(CIRCLEHOME)/addon -I $(CIRCLEHOME)/addon/wlan/hostap/src
CPPFLAGS += -DVERSION='"$(shell cat $(LAB)/VERSION)"'
# The processor of a Pi 3 can get two patterns of instructions wrong: Arm's errata 835769 and 843419. No emulator shows that
FIX = -mfix-cortex-a53-835769
FIX_LINK = --fix-cortex-a53-835769 --fix-cortex-a53-843419
CFLAGS += $(FIX)
LDFLAGS += $(FIX_LINK)
core1.o: CFLAGS += -mgeneral-regs-only
screen.o: pi/screen.cpp
	@echo "  CPP   $@"
	@$(CPP) $(CPPFLAGS) $(CFLAGS) -include $(LAB)/src/kernel.h -c -o $@ $<
image.o: side.bin

# The program's side: a program of its own, with Arm's newlib
SIDE = side-begin.o side-main.o special.o wasi.o files.o heap.o monocypher.o
SIDE_FLAGS = -mcpu=cortex-a53 $(FIX) -std=gnu11 -O2 -g -Wall -Wextra -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -I $(LAB)/src -I /opt/monocypher
$(addprefix side/, $(SIDE)): | side
side:
	@mkdir -p side
side/side-begin.o: side.S
	@$(CC) $(SIDE_FLAGS) -c -o $@ $<
side/side-main.o: side.c
	@$(CC) $(SIDE_FLAGS) -MMD -c -o $@ $<
side/%.o: %.c
	@$(CC) $(SIDE_FLAGS) -MMD -c -o $@ $<
side.elf: $(addprefix side/, $(SIDE)) $(ENGINE) $(LAB)/src/side.ld
	@$(CC) -mcpu=cortex-a53 -nostartfiles -nostdlib -static -Wl,-T,$(LAB)/src/side.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments $(addprefix -Wl$(comma), $(FIX_LINK)) -Wl,-Map,side.map \
	  -o $@ $(addprefix side/, $(SIDE)) $(ENGINE) -lm -lc -lgcc
side.bin: side.elf
	@$(OBJCOPY) -O binary $< $@
comma = ,
$(OBJS): $(LAB)/VERSION $(LAB)/src/Makefile circle-used
# Another Circle has other headers: then everything is compiled again
circle-used: always
	@echo $(CIRCLEHOME) | cmp -s - $@ || echo $(CIRCLEHOME) > $@
.PHONY: always
-include $(DEPS) $(wildcard side/*.d)
