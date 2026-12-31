// A small snprintf, copied from ../../flow-os-pi/src/core. It always ends with a 0 and says how many characters it has written
#pragma once
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int text(char *to, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
int text_list(char *to, size_t size, const char *fmt, va_list a);
#ifdef __cplusplus
}
#endif
