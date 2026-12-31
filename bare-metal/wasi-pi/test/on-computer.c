// Runs a program on this computer, with the engine and the WASI layer of the board: program [--env NAME=VALUE]... [--files ARCHIVE.tar] FILE.wasm [ARGUMENT]...
#include "../src/wasi.h"
#include "../src/engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ENTRY(name, type) { WASI_MODULE, #name, type },
const struct host_function host_functions[] = { WASI_FUNCTIONS(ENTRY) };
const int host_functions_count = sizeof host_functions / sizeof *host_functions;
int host_exit_code;
static struct wasi w;

bool host_call(int number, uint8_t *memory, size_t size, uint64_t *slots)
{
    w.memory = memory, w.size = size;
    const int error = wasi_functions[number].call(&w, slots);
    if (error == WASI_EXIT) { host_exit_code = (int)w.code; return false; }
    if (getenv("CALLS")) fprintf(stderr, "[%s: %d]\n", host_functions[number].name, error);
    slots[0] = (uint64_t)(uint32_t)error;
    return true;
}

static uint8_t *file(const char *name, size_t *n)
{
    FILE *f = fopen(name, "rb");
    if (!f) { perror(name); exit(2); }
    uint8_t *all = NULL;
    for (*n = 0; ; ) {
        all = realloc(all, *n + 65536);
        const size_t got = fread(all + *n, 1, 65536, f);
        if (!(*n += got, got)) break;
    }
    fclose(f);
    return all;
}

static void word(struct words *s, const char *text)
{
    const size_t n = strlen(text) + 1;
    s->all = realloc((char *)(uintptr_t)s->all, s->n + n);
    memcpy((char *)(uintptr_t)s->all + s->n, text, n);
    s->n += n, s->count++;
}

int main(int argc, char **argv)
{
    enum { ROOM = 64 << 20 };
    struct words arguments = { 0 }, environment = { 0 };
    struct heap *heap = heap_begin(malloc(ROOM), ROOM);
    const char *wrong, *archive = NULL;
    size_t n;
    void *module;
    int i = 1;
    for (; i + 1 < argc && !strncmp(argv[i], "--", 2); i += 2) if (!strcmp(argv[i], "--env")) word(&environment, argv[i + 1]); else archive = argv[i + 1];
    const char *const name = argv[i];
    for (; i < argc; i++) word(&arguments, argv[i]);
    if (wasi_begin(&w, heap)) return 2;
    w.arguments = arguments, w.environment = environment;
    if (archive) {
        const uint8_t *tar = file(archive, &n);
        if ((wrong = files_unpack(&w.files, tar, n))) return fprintf(stderr, "%s\n", wrong), 2;
        wasi_folder(&w, w.files.root, "/");
    }
    const uint8_t *wasm = file(name, &n);
    if (!(wrong = engine_open(&module, wasm, n, 64 << 20))) wrong = engine_start(module);
    fflush(stdout);
    if (wrong && wrong != engine_exit) return fprintf(stderr, "[%s]\n", wrong), 134;
    if (!heap_right(heap)) return fprintf(stderr, "[the heap is damaged]\n"), 135;
    return host_exit_code;
}
