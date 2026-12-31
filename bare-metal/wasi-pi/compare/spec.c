// The official tests of WebAssembly, as spec.py has put them into one file. For each line of a test: did the engine do what the specification says?
#include "engine.h"
#include <stdio.h>
#include <string.h>

enum { SLOTS = 24, SHOWN = 12 };
enum kind { EXACT, NULL_REFERENCE, SOME_REFERENCE, CANONICAL_NAN, ARITHMETIC_NAN, LANES_F32, LANES_F64 };         // the same numbers as in spec.py
struct __attribute__((packed)) wire { uint8_t type, kind, lane[4], bits[16]; };

static const uint8_t *at;
static uint32_t word(void) { uint32_t v; memcpy(&v, at, 4); at += 4; return v; }

static bool nan_ok(uint64_t bits, int kind, bool wide)         // canonical: only the highest bit of the fraction, arithmetic: at least that one
{
    const uint64_t quiet = wide ? 0x7ff8000000000000 : 0x7fc00000, sign = wide ? 1ull << 63 : 1u << 31;
    return kind == CANONICAL_NAN ? (bits & ~sign) == quiet : (bits & quiet) == quiet;
}

static bool same(const struct value *is, const struct wire *want)
{
    uint64_t low;
    memcpy(&low, want->bits, 8);
    if (is->type != want->type) return false;
    switch (want->kind) {
    case NULL_REFERENCE: return is->null;
    case SOME_REFERENCE: return !is->null;
    case CANONICAL_NAN: case ARITHMETIC_NAN: return want->type == F64 ? nan_ok(is->as.i64, want->kind, true) : nan_ok(is->as.i32, want->kind, false);
    case LANES_F32: case LANES_F64: {
        const bool wide = want->kind == LANES_F64;
        for (int i = 0, n = wide ? 8 : 4; i * n < 16; i++) {
            uint64_t bits = 0;
            memcpy(&bits, is->as.v128 + i * n, (size_t)n);
            if (want->lane[i] ? !nan_ok(bits, want->lane[i], wide) : memcmp(is->as.v128 + i * n, want->bits + i * n, (size_t)n)) return false;
        }
        return true;
    }
    }
    switch (want->type) {
    case I32: case F32: return is->as.i32 == (uint32_t)low;
    case I64: case F64: return is->as.i64 == low;
    case V128: return !memcmp(is->as.v128, want->bits, 16);
    default: return !is->null && is->as.ref == low;
    }
}

int spec(const uint8_t *script, size_t n)
{
    static void *slot[SLOTS];
    int good = 0, bad = 0, left = 0;
    at = script;
    for (const uint8_t *const end = script + n; at < end; ) {
        const char what = (char)*at++;
        const uint32_t line = word();
        const char *wrong = NULL;
        bool ok = false;
        if (what == 'S') { left++; continue; }                 // left out: it needs something that one module alone has not
        const int number = *at++;
        if (strchr("MIFLU", what)) {
            const uint32_t size = word();
            void *module = NULL;
            wrong = engine_open(&module, at, size);
            at += size;
            ok = (what == 'M') == !wrong;
            if (what == 'M') {
                if (slot[number]) engine_close(slot[number]);
                slot[number] = wrong ? NULL : module;
                if (wrong && module) engine_close(module);
            } else if (module) engine_close(module);
            if (ok && what == 'M') continue;                   // counts by what gets asked of it
        } else {
            char name[256];
            struct value args[24], results[16] = { };
            int count = 16;
            const uint32_t size = word();
            memcpy(name, at, size);
            name[size] = 0;
            at += size;
            const int in = *at++;
            for (int i = 0; i < in; i++, at += sizeof(struct wire)) {
                const struct wire *w = (const struct wire *)at;
                args[i] = (struct value){ .type = w->type, .null = w->kind == NULL_REFERENCE };
                memcpy(args[i].as.v128, w->bits, 16);
            }
            const int out = *at++;
            const struct wire *want = (const struct wire *)at;
            at += (size_t)out * sizeof *want;
            if (!slot[number]) wrong = "there is no module";
            else if (what == 'G') count = 1, wrong = engine_global(slot[number], name, results);
            else wrong = engine_call(slot[number], name, args, in, results, &count);
            if (what == 'T' || what == 'X') ok = slot[number] && wrong && !strstr(wrong, "no function");
            else if (!wrong) {
                ok = what == 'A' || count == out;
                for (int i = 0; what != 'A' && ok && i < out; i++) ok = same(&results[i], &want[i]);
                if (!ok) {
                    static char other[160];
                    int k = snprintf(other, sizeof other, "%d results", count);
                    for (int i = 0; i < count && i < 2 && i < out; i++) {
                        uint64_t low;
                        memcpy(&low, want[i].bits, 8);
                        k += snprintf(other + k, sizeof other - (size_t)k, ", type %02x %#llx for %02x/%d %#llx", (unsigned)results[i].type, (unsigned long long)results[i].as.i64, want[i].type, want[i].kind, (unsigned long long)low);
                    }
                    wrong = other;
                }
            }
        }
        if (ok) good++;
        else if (++bad <= SHOWN) printf("line %u, %c: %s\n", (unsigned)line, what, wrong ? wrong : "it should have been refused");
    }
    printf("\nRESULT {\"engine\": \"%s\", \"good\": %d, \"bad\": %d, \"left out\": %d}\n", engine_name, good, bad, left);
    return 0;
}
