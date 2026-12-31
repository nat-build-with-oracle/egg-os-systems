// What WAMR wants to know about the system below it. Here: none, and one thread. Most types are only there because its headers name them
#pragma once
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int korp_tid, korp_thread, korp_mutex, korp_cond, korp_sem, korp_rwlock;
typedef int os_file_handle, os_raw_file_handle;
typedef void *os_dir_stream;

#define BH_APPLET_PRESERVED_STACK_SIZE (2 * BH_KB)
#define BH_THREAD_DEFAULT_PRIORITY 0

static inline os_file_handle os_get_invalid_handle(void) { return -1; }
static inline int os_getpagesize(void) { return 4096; }
