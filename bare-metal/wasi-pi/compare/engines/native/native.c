// The same program, compiled for the processor: what an engine is measured against
#include "engine.h"
#include <stdio.h>
const char engine_name[] = "native";
int program_main(int argc, char **argv);
bool engine_limits(uint64_t work, size_t memory) { (void)work, (void)memory; return false; }
const char *engine_open(void **module, const uint8_t *wasm, size_t n) { (void)wasm, (void)n; *module = NULL; return NULL; }
const char *engine_call(void *m, const char *name, const struct value *a, int n, struct value *r, int *k)
{
    (void)m, (void)name, (void)a, (void)n, (void)r;
    char *argv[] = { "program", NULL };
    host_exit_code = program_main(1, argv);
    fflush(stdout);
    *k = 0;
    return NULL;
}
const char *engine_global(void *m, const char *name, struct value *r) { (void)m, (void)name, (void)r; return "no global"; }
uint8_t *engine_memory(void *m, size_t *n) { (void)m; *n = 0; return NULL; }
void engine_close(void *m) { (void)m; }
