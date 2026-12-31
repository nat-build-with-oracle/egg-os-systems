# The egg of board-os-template as it stands there, with src/egg.h in front of its main.cpp. Called by pack.py: CIRCLEHOME, WORD
# With PROGRAM=button: src/button.cpp of ours instead of its main.cpp
PROGRAM ?= main
OBJS = $(PROGRAM).o egg.o
LIBS = $(CIRCLEHOME)/lib/sched/libsched.a $(CIRCLEHOME)/lib/libcircle.a
VPATH = /template/src/bare:/template/src:/lab/src
C_STANDARD = -std=gnu11
CFLAGS += -mfix-cortex-a53-835769
LDFLAGS += --fix-cortex-a53-835769 --fix-cortex-a53-843419
INCLUDE += -I /template/src
include $(CIRCLEHOME)/Rules.mk
main.o: CPPFLAGS += -include /lab/src/egg.h -DNET_WORD='"$(WORD)"'
