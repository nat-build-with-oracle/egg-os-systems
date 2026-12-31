/* Stands in for QEMU's header of this name, so that test/wifi-crypto.c can compile hw/sd/bcm43455-wpa.c without QEMU */
#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define QEMU_BUILD_BUG_ON(x) _Static_assert(!(x), #x)
