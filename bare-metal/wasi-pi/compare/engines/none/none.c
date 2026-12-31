// No engine at all: what the comparison itself takes, so that it can be subtracted
#include "engine.h"
const char engine_name[] = "none";
bool engine_limits(uint64_t work, size_t memory) { (void)work, (void)memory; return false; }
const char *engine_open(void **module, const uint8_t *wasm, size_t n) { (void)module, (void)wasm, (void)n; return "there is no engine"; }
const char *engine_call(void *m, const char *name, const struct value *a, int n, struct value *r, int *k) { (void)m, (void)name, (void)a, (void)n, (void)r, (void)k; return "no function"; }
const char *engine_global(void *m, const char *name, struct value *r) { (void)m, (void)name, (void)r; return "no global"; }
uint8_t *engine_memory(void *m, size_t *n) { (void)m; *n = 0; return NULL; }
void engine_close(void *m) { (void)m; }
