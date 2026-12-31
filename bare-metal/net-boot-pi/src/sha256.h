#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
struct sha256 { uint32_t h[8]; uint64_t n; uint8_t rest[64]; };
void sha256_begin(struct sha256 *s);
void sha256_more(struct sha256 *s, const void *from, size_t n);
void sha256_end(struct sha256 *s, uint8_t sum[32]);
#ifdef __cplusplus
}
#endif
