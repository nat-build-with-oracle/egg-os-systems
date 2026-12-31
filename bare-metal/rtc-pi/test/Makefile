# Called by ../build: LAB, WORK, MBEDTLS
CC ?= cc
FLAGS = -std=gnu11 -O2 -g $(MORE)
WARN = -Wall -Wextra -Wno-unused-parameter
MBED = -DMBEDTLS_CONFIG_FILE='"rtc-mbedtls.h"' -I$(LAB)/src -I$(MBEDTLS)/include -I$(MBEDTLS)/library
OUT = $(WORK)/host
LIB = $(patsubst $(MBEDTLS)/library/%.c,$(OUT)/mbed/%.o,$(wildcard $(MBEDTLS)/library/*.c))

$(WORK)/play: $(OUT)/play.o $(OUT)/rtc.o $(OUT)/minih264.o $(OUT)/libmbed.a
	$(CC) $(MORE) -o $@ $^ -lm

$(WORK)/fuzz: $(LAB)/test/fuzz.c $(LAB)/src/rtc.c $(LAB)/src/rtc.h $(OUT)/libmbed.a
	$(CC) $(FLAGS) $(MBED) -fsanitize=address,undefined -fno-sanitize-recover=all -Wno-unused-parameter -o $@ $< $(OUT)/libmbed.a

$(OUT)/libmbed.a: $(LIB)
	$(AR) rcs $@ $^
$(OUT)/mbed/%.o: $(MBEDTLS)/library/%.c $(LAB)/src/rtc-mbedtls.h | $(OUT)/mbed
	$(CC) $(FLAGS) $(MBED) -w -c -o $@ $<
$(OUT)/rtc.o: $(LAB)/src/rtc.c $(LAB)/src/rtc.h $(LAB)/src/rtc-mbedtls.h | $(OUT)/mbed
	$(CC) $(FLAGS) $(MBED) $(WARN) -c -o $@ $<
$(OUT)/minih264.o: $(LAB)/test/minih264.c $(WORK)/from/minih264e.h | $(OUT)/mbed
	$(CC) $(FLAGS) -I$(WORK)/from -w -c -o $@ $<
$(OUT)/play.o: $(LAB)/test/play.c $(LAB)/src/rtc.h $(LAB)/src/g722.h | $(OUT)/mbed
	$(CC) $(FLAGS) $(MBED) -I$(WORK)/from $(WARN) -c -o $@ $<
$(OUT)/mbed:
	mkdir -p $@
clean:
	find $(OUT) -name '*.o' -delete
.PHONY: clean
