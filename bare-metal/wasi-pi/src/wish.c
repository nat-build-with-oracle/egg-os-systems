#include "wish.h"
#include <string.h>

struct part { const char *at; size_t n; };                     // of a line, without an end of its own

static struct part cut(struct part *rest, char at)             // what stands before the next "at", which goes away, too
{
    struct part p = { rest->at, 0 };
    while (p.n < rest->n && rest->at[p.n] != at) p.n++;
    const size_t gone = p.n + (p.n < rest->n);
    rest->at += gone, rest->n -= gone;
    return p;
}

static bool is(struct part p, const char *what) { return p.n == strlen(what) && !memcmp(p.at, what, p.n); }

static bool name(char *to, struct part p)
{
    if (*to || !p.n || p.n > WISH_NAME || *p.at == '.') return false;
    for (size_t i = 0; i < p.n; i++) {
        const char c = p.at[i];
        if (!((c | 32) >= 'a' && (c | 32) <= 'z') && !(c >= '0' && c <= '9') && c != '-' && c != '_' && c != '.') return false;
    }
    memcpy(to, p.at, p.n);
    return true;
}

static bool number(uint32_t *to, struct part p, uint32_t most)
{
    uint32_t v = 0;
    if (!p.n || p.n > 9) return false;
    for (size_t i = 0; i < p.n; i++) {
        if (p.at[i] < '0' || p.at[i] > '9') return false;
        v = v * 10 + (uint32_t)(p.at[i] - '0');
    }
    *to = v;
    return v <= most;
}

static int digit(char c) { const char low = (char)(c | 32); return c >= '0' && c <= '9' ? c - '0' : low >= 'a' && low <= 'f' ? low - 'a' + 10 : -1; }

static bool hex(uint8_t *to, size_t n, struct part p)
{
    if (p.n != 2 * n) return false;
    for (size_t i = 0; i < p.n; i++) {
        const int v = digit(p.at[i]);
        if (v < 0) return false;
        to[i / 2] = (uint8_t)(to[i / 2] << 4 | v);
    }
    return true;
}

static bool sum(struct sum_of *to, struct part p)
{
    const struct part size = cut(&p, ' ');
    return !to->size && number(&to->size, size, 32 << 20) && hex(to->sum, sizeof to->sum, p);
}

static bool word(struct text_list *to, struct part p)          // what is no plain character stands as %41
{
    if (to->n + p.n + 1 > sizeof to->all) return false;
    for (size_t i = 0; i < p.n; i++) {
        int c = (uint8_t)p.at[i];
        if (c == '%') {
            if (p.n - i < 3 || digit(p.at[i + 1]) < 0 || digit(p.at[i + 2]) < 0) return false;
            c = digit(p.at[i + 1]) << 4 | digit(p.at[i + 2]);
            i += 2;
        } else if (c <= ' ' || c > '~') return false;
        if (!c) return false;
        to->all[to->n++] = (char)c;
    }
    to->all[to->n++] = 0;
    to->count++;
    return true;
}

static bool host(struct wish *w, struct part p)
{
    struct part port = p, address = cut(&port, ':');
    uint32_t v;
    if (w->hosts == WISH_HOSTS || !address.n || p.n > WISH_HOST || !number(&v, port, 65535) || !v) return false;
    for (size_t i = 0; i < address.n; i++) {
        const char c = address.at[i];
        if (!((c | 32) >= 'a' && (c | 32) <= 'z') && !(c >= '0' && c <= '9') && c != '-' && c != '.') return false;
    }
    memcpy(w->host[w->hosts++], p.at, p.n);
    return true;
}

const char *wish_read(struct wish *w, const char *text, size_t n)
{
    static const char foreign[] = "the server sent something that is no program for this system", odd[] = "a line about the program that this version does not understand";
    memset(w, 0, sizeof *w);
    w->memory = 64, w->silence = 30;
    if (n > WISH_LONGEST) return foreign;
    struct part all = { text, n };
    if (!is(cut(&all, '\n'), "wasi-pi 1")) return foreign;     // never the same as the first line for a system: a signature for one says nothing about the other
    bool has_program = false, memory = false, seconds = false, silence = false;
    while (all.n) {
        const size_t before = (size_t)(all.at - text);
        struct part line = cut(&all, '\n');
        const struct part what = cut(&line, ' ');
        bool good = false;
        if (is(what, "signature")) {                           // the last line
            if (all.n || !hex(w->signature, sizeof w->signature, line)) return odd;
            w->is_signed = before;
            break;
        }
        if (is(what, "system")) good = name(w->system, line);
        else if (is(what, "name")) good = name(w->name, line);
        else if (is(what, "run")) good = true;                 // only there to be another one: run it again
        else if (is(what, "program")) good = !has_program && sum(&w->program, line), has_program = true;
        else if (is(what, "files")) good = !w->has_files && sum(&w->files, line), w->has_files = true;
        else if (is(what, "argument")) good = word(&w->arguments, line);
        else if (is(what, "environment")) good = word(&w->environment, line);
        else if (is(what, "memory")) good = !memory && number(&w->memory, line, 4096) && w->memory, memory = true;
        else if (is(what, "seconds")) good = !seconds && number(&w->seconds, line, 1000000), seconds = true;
        else if (is(what, "silence")) good = !silence && number(&w->silence, line, 1000000), silence = true;
        else if (is(what, "ask")) good = host(w, line);
        if (!good) return odd;                                 // a word from a later version may be an important one
    }
    return *w->system && *w->name && w->program.size ? NULL : "what the server says about the program is not complete";
}

enum ask wish_ask(const struct wish *w, const char *address, char host[WISH_HOST + 1], unsigned *port, const char **path)
{
    for (const char *c = address; *c; c++) if (*c <= ' ' || *c > '~') return ASK_NONSENSE;             // a space or a new line would begin something else in the request
    if (*address == '/') return *path = address, ASK_HOME;
    if (strncmp(address, "http://", 7)) return ASK_NONSENSE;
    address += 7;
    size_t n = 0;
    while (address[n] && address[n] != '/') n++;
    for (int i = 0; i < w->hosts; i++) {
        if (strlen(w->host[i]) != n || memcmp(w->host[i], address, n)) continue;
        struct part rest = { w->host[i], n };
        const struct part name = cut(&rest, ':');
        uint32_t v;
        if (!number(&v, rest, 65535)) return ASK_NONSENSE;
        memcpy(host, name.at, name.n), host[name.n] = 0;
        *port = v;
        *path = address[n] ? address + n : "/";
        return ASK_OTHER;
    }
    return ASK_NOT_ALLOWED;
}
