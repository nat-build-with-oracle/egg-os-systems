// Tries the parts that need no Pi: parts heap | linux | wild | words [SEED]. By chance, but the same every time
//   heap   the memory manager, against what should be in each piece
//   linux  the same operations with files on the WASI layer and on the Linux below, and each answer compared
//   wild   calls with numbers that make no sense, on a memory that ends where the address sanitizer looks
//   words  what the server says about a program, with every mistake; the text on the monitor; and archives that are damaged
#define _GNU_SOURCE
#include "../src/http.h"
#include "../src/terminal.h"
#include "../src/wasi.h"
#include "../src/wish.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

extern bool outside_quiet;
static uint64_t seed = 1;
static uint32_t chance(uint32_t n) { seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17; return (uint32_t)(seed >> 20) % n; }
static _Noreturn void wrong(int line, const char *what, const char *format, ...)
{
    va_list all;
    va_start(all, format);
    printf("parts.c:%d: %s: ", line, what), vprintf(format, all), puts("");
    va_end(all);
    exit(1);
}
#define MUST(what, ...) ((what) ? (void)0 : wrong(__LINE__, #what, __VA_ARGS__))

static void heap(void)
{
    enum { ROOM = 1 << 20, PIECES = 600 };
    static char at[ROOM + 7];
    static struct { uint8_t *p; size_t n; uint8_t mark; } piece[PIECES];
    struct heap *h = heap_begin(at + 7, ROOM);
    long full = 0;
    MUST(h && heap_right(h), "at the beginning");
    void *all = NULL;
    size_t most = ROOM;
    while (!(all = heap_get(h, most))) most -= 16;
    heap_free(h, all);
    for (long i = 0; i < 400000; i++) {
        const uint32_t k = chance(PIECES);
        const size_t n = chance(20) ? chance(chance(4) ? 300 : 6000) : chance(300000);
        for (size_t j = 0; j < piece[k].n; j++) MUST(piece[k].p[j] == piece[k].mark, "byte %zu of a piece of %zu is another one, after %ld", j, piece[k].n, i);
        const bool change = piece[k].p && chance(3);
        uint8_t *p = change ? heap_change(h, piece[k].p, n) : NULL;
        if (change && !p) full++;
        if (change && p) for (size_t j = 0; j < n && j < piece[k].n; j++) MUST(p[j] == piece[k].mark, "byte %zu was not taken along, after %ld", j, i);
        if (piece[k].p && !change) heap_free(h, piece[k].p), piece[k].p = NULL, piece[k].n = 0;
        else if (!piece[k].p) p = heap_get(h, n), full += !p;
        if (p) piece[k].p = p, piece[k].n = n, piece[k].mark = (uint8_t)i, memset(p, (uint8_t)i, n);
        MUST((uintptr_t)p % 16 == 0, "not aligned");
        if (i % 16 == 0) MUST(heap_right(h), "after %ld", i);
    }
    for (int k = 0; k < PIECES; k++) heap_free(h, piece[k].p);
    MUST(heap_right(h) && !heap_used(h), "at the end %zu bytes are in use", heap_used(h));
    MUST(heap_get(h, most), "it is in pieces");
    MUST(!heap_get(h, SIZE_MAX) && !heap_get(h, SIZE_MAX - 40) && !heap_get(h, (size_t)1 << 40), "too much");
    printf("heap: 400000 steps, %ld times there was no room, %zu KB of 1024 for one piece\n", full, most >> 10);
}

// ---- WASI and Linux side by side

static struct wasi w;
static struct heap *arena;
enum { MEMORY = 1 << 17, PATH1 = 1000, PATH2 = 6000, RESULT = 12000, LIST = 12100, BYTES = 20000 };

#define NAME(name, type) #name,
static const char *const names[] = { WASI_FUNCTIONS(NAME) };
enum { FUNCTIONS = sizeof names / sizeof *names };

static int call(const char *name, int n, const uint64_t *a)
{
    for (int i = 0; i < FUNCTIONS; i++) if (!strcmp(names[i], name)) {
        MUST((int)strcspn(wasi_functions[i].type + 2, ")") == n, "%s has not %d arguments", name, n);
        uint64_t all[10];
        for (int k = 0; k < n; k++) all[k] = a[k];
        return wasi_functions[i].call(&w, all);
    }
    MUST(0, "no %s", name);
}
#define CALL(name, ...) call(name, sizeof (uint64_t[]){ __VA_ARGS__ } / 8, (uint64_t[]){ __VA_ARGS__ })

static int as_wasi(int e)
{
    static const struct { int here, there; } t[] = { { 0, 0 }, { EBADF, E_BADF }, { EBUSY, E_BUSY }, { EEXIST, E_EXIST }, { EINVAL, E_INVAL }, { EISDIR, E_ISDIR }, { ELOOP, E_LOOP },
        { ENOENT, E_NOENT }, { ENOTDIR, E_NOTDIR }, { ENOTEMPTY, E_NOTEMPTY }, { EPERM, E_PERM }, { ENAMETOOLONG, E_NAMETOOLONG }, { EFBIG, E_FBIG } };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) if (t[i].here == e) return t[i].there;
    MUST(0, "Linux says %s", strerror(e));
}

static uint32_t put_path(uint32_t at, const char *s) { const size_t n = strlen(s); memcpy(w.memory + at, s, n); return (uint32_t)n; }
static uint64_t u64(uint32_t at) { uint64_t v; memcpy(&v, w.memory + at, 8); return v; }
static uint32_t u32(uint32_t at) { uint32_t v; memcpy(&v, w.memory + at, 4); return v; }

static void path_by_chance(char *s)                            // few names and short ways, so that they meet
{
    static const char *const some[] = { "a", "b", "c", "dd", "e.e", ".", ".." };
    *s = 0;
    for (uint32_t n = 1 + chance(chance(3) ? 2 : 5), i = 0; i < n; i++) {
        if (i) strcat(s, chance(12) ? "/" : "//");
        strcat(s, some[chance(chance(3) ? 5 : 7)]);
    }
    if (!chance(9)) strcat(s, chance(4) ? "/" : "//");
}

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void same_tree(uint32_t fd, int dir, long step)         // a folder, and all that is below it
{
    char *mine[64], *its[64];
    int n = 0, m = 0;
    for (uint64_t cookie = 0;;) {
        const uint32_t room = 24 + 10 + chance(200);
        const int error = CALL("fd_readdir", fd, LIST, room, cookie, RESULT);
        MUST(!error, "fd_readdir says %d after %ld", error, step);
        const uint32_t used = u32(RESULT);
        MUST(used <= room, "more than there is room for");
        for (uint32_t at = 0; at + 24 <= used; ) {
            const uint32_t length = u32(LIST + at + 16);
            if (at + 24 + length > used) break;
            char *s;
            MUST(asprintf(&s, "%.*s", (int)length, (char *)w.memory + LIST + at + 24) >= 0, "memory");
            cookie = u64(LIST + at);
            if (strcmp(s, ".") && strcmp(s, "..")) mine[n++] = s;
            else free(s);
            at += 24 + length;
        }
        if (used < room) break;
    }
    DIR *d = fdopendir(openat(dir, ".", O_RDONLY | O_DIRECTORY));
    MUST(d, "fdopendir");
    for (struct dirent *e; (e = readdir(d)); ) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) its[m++] = strdup(e->d_name);
    closedir(d);
    qsort(mine, (size_t)n, sizeof *mine, by_name);
    qsort(its, (size_t)m, sizeof *its, by_name);
    MUST(n == m, "%d entries, Linux has %d, after %ld", n, m, step);
    for (int i = 0; i < n; i++) {
        struct stat s;
        MUST(!strcmp(mine[i], its[i]), "%s, Linux has %s, after %ld", mine[i], its[i], step);
        const uint32_t length = put_path(PATH1, mine[i]);
        MUST(!fstatat(dir, its[i], &s, AT_SYMLINK_NOFOLLOW) && !CALL("path_filestat_get", fd, 0, PATH1, length, RESULT), "%s", mine[i]);
        const int type = w.memory[RESULT + 16];
        MUST(type == (S_ISDIR(s.st_mode) ? FOLDER : S_ISLNK(s.st_mode) ? LINK : PLAIN), "%s is a %d after %ld", mine[i], type, step);
        if (type != FOLDER) MUST(u64(RESULT + 24) == s.st_nlink && u64(RESULT + 32) == (uint64_t)s.st_size, "%s: %lu names, %lu bytes, after %ld", mine[i], u64(RESULT + 24), u64(RESULT + 32), step);
        if (type == LINK) {
            char target[5000];
            const ssize_t k = readlinkat(dir, its[i], target, sizeof target);
            MUST(!CALL("path_readlink", fd, PATH1, length, BYTES, 5000, RESULT) && u32(RESULT) == (uint32_t)k && !memcmp(target, w.memory + BYTES, (size_t)k), "%s leads elsewhere", mine[i]);
        }
        if (type == PLAIN) {
            static uint8_t bytes[1 << 16];
            int its_fd = openat(dir, its[i], O_RDONLY);
            const ssize_t k = read(its_fd, bytes, sizeof bytes);
            close(its_fd);
            MUST(!CALL("path_open", fd, 0, PATH1, length, 0, 2, 0, 0, RESULT), "%s", mine[i]);
            const uint32_t mine_fd = u32(RESULT), list[2] = { BYTES, sizeof bytes };
            memcpy(w.memory + LIST, list, 8);
            MUST(!CALL("fd_read", mine_fd, LIST, 1, RESULT) && u32(RESULT) == (uint32_t)k && !memcmp(bytes, w.memory + BYTES, (size_t)k), "%s has other contents after %ld", mine[i], step);
            MUST(!CALL("fd_close", mine_fd), "close");
        }
        if (type == FOLDER) {
            MUST(!CALL("path_open", fd, 0, PATH1, length, 2, 1 << 13 | 1 << 14 | 1 << 15 | 1 << 18, 0x1fffffff, 0, RESULT), "%s", mine[i]);
            const uint32_t below = u32(RESULT);
            const int its_fd = openat(dir, its[i], O_RDONLY | O_DIRECTORY);
            same_tree(below, its_fd, step);
            close(its_fd);
            MUST(!CALL("fd_close", below), "close");
        }
        free(mine[i]), free(its[i]);
    }
}

static void take_away(uint32_t fd)                              // all that is in a folder
{
    for (;;) {
        MUST(!CALL("fd_readdir", fd, LIST, 24 + NAME_MOST, 2, RESULT), "fd_readdir");                  // the first one behind . and ..
        if (u32(RESULT) < 24) return;
        const uint32_t length = u32(LIST + 16);
        const bool folder = w.memory[LIST + 20] == FOLDER;
        memmove(w.memory + PATH1, w.memory + LIST + 24, length);
        if (folder) {
            MUST(!CALL("path_open", fd, 0, PATH1, length, 2, (1 << 30) - 1 - 64, (1 << 30) - 1, 0, RESULT), "open");
            const uint32_t below = u32(RESULT);
            char name[NAME_MOST];
            memcpy(name, w.memory + PATH1, length);
            take_away(below);
            memcpy(w.memory + PATH1, name, length);
            MUST(!CALL("fd_close", below), "close");
        }
        MUST(!CALL(folder ? "path_remove_directory" : "path_unlink_file", fd, PATH1, length), "take away");
    }
}

static bool slash(const char *path) { const size_t n = strlen(path); return n && path[n - 1] == '/'; }

static void side_by_side(void)
{
    enum { STEPS = 300000, OPEN = 6 };
    static const uint64_t ALL = (1 << 30) - 1;
    struct { uint32_t mine; int its; bool folder, append; } open[OPEN] = { 0 };
    char here[] = "/tmp/parts-XXXXXX", p[200], q[200], deep[120];
    long done[16] = { 0 }, good[16] = { 0 }, outside = 0, others_rules = 0;
    static uint8_t bytes[1 << 16], more[1 << 16];
    char detail[60];
    int others = 0, major = 0, minor = 0;
    struct utsname its_name;
    MUST(!uname(&its_name) && sscanf(its_name.release, "%d.%d", &major, &minor) == 2, "which Linux is it?");
    const bool older = major < 6 || (major == 6 && minor < 19);                                        // its rename looks for a / at the end first. Since 6.19: for a folder above
    MUST(mkdtemp(here), "mkdtemp");
    strcpy(deep, here);
    for (int i = 0; i < 12; i++) strcat(deep, "/x"), MUST(!mkdir(deep, 0700), "mkdir");                // room for ..
    const int root = openat(AT_FDCWD, deep, O_RDONLY | O_DIRECTORY);
    MUST(root >= 0 && !wasi_begin(&w, arena) && !wasi_folder(&w, w.files.root, "/"), "begin");
    for (int i = 0; i < 1000; i++) MUST(!CALL("path_open", 3, 0, PATH1, put_path(PATH1, "."), 0, 0, 0, 0, RESULT), "open");        // the list of open files gets as long as it can
    for (uint32_t i = 0; i < 1000; i++) MUST(!CALL("fd_close", 4 + i), "close");
    const size_t before = heap_used(arena);
    for (long step = 0; step < STEPS; step++) {
        const uint32_t what = chance(16), k = chance(OPEN);
        const char *name = "";
        *detail = 0;
        path_by_chance(p), path_by_chance(q);
        const uint32_t n = put_path(PATH1, p), m = put_path(PATH2, q);
        int mine = 0, its = 0;
        bool follow = false;
        #define LINUX(x) (mine == E_NOTCAPABLE ? 0 : (its = (x) < 0 ? as_wasi(errno) : 0))
        switch (what) {
        case 0: name = "mkdir", mine = CALL("path_create_directory", 3, PATH1, n), LINUX(mkdirat(root, p, 0700)); break;
        case 1: name = "rmdir", mine = CALL("path_remove_directory", 3, PATH1, n), LINUX(unlinkat(root, p, AT_REMOVEDIR)); break;
        case 2: name = "unlink", mine = CALL("path_unlink_file", 3, PATH1, n), LINUX(unlinkat(root, p, 0)); break;
        case 3: name = "symlink", mine = CALL("path_symlink", PATH2, m, 3, PATH1, n), LINUX(symlinkat(q, root, p)); break;
        case 4: name = "link", follow = chance(2), mine = CALL("path_link", 3, follow, PATH1, n, 3, PATH2, m), LINUX(linkat(root, p, root, q, follow ? AT_SYMLINK_FOLLOW : 0)); break;
        case 5: case 6: name = "rename", mine = CALL("path_rename", 3, PATH1, n, 3, PATH2, m), LINUX(renameat(root, p, root, q)); break;
        case 7: {
            struct stat s = { 0 };
            name = "stat", follow = chance(2), mine = CALL("path_filestat_get", 3, follow, PATH1, n, RESULT), LINUX(fstatat(root, p, &s, follow ? 0 : AT_SYMLINK_NOFOLLOW));
            if (!mine && !its) MUST((w.memory[RESULT + 16] == FOLDER) == !!S_ISDIR(s.st_mode), "stat %s", p);
            break;
        }
        case 8: case 9: case 10: {
            const uint32_t how = chance(16), flags = chance(3) ? 0 : 1;
            const bool wants_write = chance(3);
            if ((how & 3) == 3) break;                                                      // CREAT with DIRECTORY: Linux has changed its mind about it more than once
            name = "open", follow = chance(2);
            sprintf(detail, " how %u%s%s", how, wants_write || how & 8 ? " write" : "", flags ? " append" : "");
            if (open[k].mine) MUST(!CALL("fd_close", open[k].mine) && !close(open[k].its), "close"), open[k].mine = 0;
            mine = CALL("path_open", 3, follow, PATH1, n, how, wants_write || how & 8 ? ALL : ALL & ~(uint64_t)(1 << 6), ALL, flags, RESULT);
            int fd = -1;
            LINUX(fd = openat(root, p, (wants_write || how & 8 ? O_RDWR : O_RDONLY) | (how & 1 ? O_CREAT : 0) | (how & 2 ? O_DIRECTORY : 0) | (how & 4 && how & 1 ? O_EXCL : 0) | (how & 8 ? O_TRUNC : 0)
                | (flags ? O_APPEND : 0) | (follow ? 0 : O_NOFOLLOW), 0600));
            if (!mine && !its) {
                struct stat s;
                fstat(fd, &s);
                open[k].mine = u32(RESULT), open[k].its = fd, open[k].folder = S_ISDIR(s.st_mode), open[k].append = flags;
                if (!open[k].folder && !(wants_write || how & 8)) MUST(!CALL("fd_close", open[k].mine) && !close(fd), "close"), open[k].mine = 0;       // only those that can be written stay
            } else if (fd >= 0) close(fd);
            break;
        }
        default: {
            if (!open[k].mine || open[k].folder) break;
            const uint32_t length = chance(chance(5) ? 300 : 9000), at = chance(chance(5) ? 500 : 20000), first = chance(length + 1);
            const uint32_t list[4] = { BYTES, first, BYTES + 10000, length - first };                  // in two pieces
            const uint64_t fd = open[k].mine;
            off_t place = 0;
            ssize_t moved = 0;
            memcpy(w.memory + LIST, list, 16);
            const bool writes = what == 11 || what == 12;
            for (uint32_t i = 0; i < length; i++) bytes[i] = (uint8_t)chance(256);
            if (writes) memcpy(w.memory + BYTES, bytes, first), memcpy(w.memory + BYTES + 10000, bytes + first, length - first);
            switch (what) {
            case 11: name = "write", mine = CALL("fd_write", fd, LIST, 2, RESULT), LINUX(moved = write(open[k].its, bytes, length)); break;
            case 12: if (open[k].append) break;                                                        // Linux: pwrite appends then, POSIX and WASI: not
                name = "pwrite", mine = CALL("fd_pwrite", fd, LIST, 2, at, RESULT), LINUX(moved = pwrite(open[k].its, bytes, length, at)); break;
            case 13: name = "read", mine = CALL("fd_read", fd, LIST, 2, RESULT), LINUX(moved = read(open[k].its, more, length)); break;
            case 14: name = "pread", mine = CALL("fd_pread", fd, LIST, 2, at, RESULT), LINUX(moved = pread(open[k].its, more, length, at)); break;
            case 15: {
                const int64_t by = (int64_t)chance(3000) - 1000;
                const uint32_t from = chance(3);
                if (chance(3)) name = "seek", mine = CALL("fd_seek", fd, (uint64_t)by, from, RESULT), LINUX(place = lseek(open[k].its, by, (int[]){ SEEK_SET, SEEK_CUR, SEEK_END }[from]));
                else if (chance(2)) name = "set_size", mine = CALL("fd_filestat_set_size", fd, at), LINUX(ftruncate(open[k].its, at));
                else name = "allocate", mine = CALL("fd_allocate", fd, at, length), LINUX(length ? fallocate(open[k].its, 0, at, length) : (errno = EINVAL, -1));
                if (!mine && !its && !strcmp(name, "seek")) MUST(u64(RESULT) == (uint64_t)place, "seek to %lu, Linux %ld", u64(RESULT), place);
            }
            }
            if (*name && !mine && !its && what < 15) {
                MUST(u32(RESULT) == (uint32_t)moved, "%s of %u bytes: %u, Linux %zd, after %ld", name, length, u32(RESULT), moved, step);
                const uint32_t one = moved < first ? (uint32_t)moved : first;
                if (!writes) MUST(!memcmp(more, w.memory + BYTES, one) && !memcmp(more + one, w.memory + BYTES + 10000, (size_t)moved - one), "%s has read something else, after %ld", name, step);
            }
        }
        }
        if (!*name) continue;
        if (mine == E_NOTCAPABLE) { outside++; continue; }
        const char *known = NULL;                                                                      // where it is as WASI's own tests want it, and not as in Linux
        if (mine != its && what == 1 && its == E_NOTEMPTY && mine == E_INVAL) known = "rmdir of a/..";
        if (mine != its && older && (what == 5 || what == 6) && its == E_NOTDIR && mine == E_NOTEMPTY && (slash(p) || slash(q))) known = "rename of FILE/ onto a folder above it";
        if (mine != its && !known) {                                                                   // both say no: go on, and show each kind once
            static struct { const char *name; int mine, its; } seen[99];
            int i = 0;
            while (i < others && (seen[i].name != name || seen[i].mine != mine || seen[i].its != its)) i++;
            if (i == others && others < 99) printf("step %ld: %s \"%s\" \"%s\"%s%s says %d, Linux %d\n", step, name, p, q, follow ? " follow" : "", detail, mine, its), seen[others].name = name, seen[others].mine = mine, seen[others++].its = its;
            MUST(mine && its, "from here on they are different");
        }
        if (known) { others_rules++; continue; }
        done[what]++, good[what] += !mine;
        if (step % 500 == 0) same_tree(3, root, step);
    }
    long all = 0, fine = 0;
    for (int i = 0; i < 16; i++) all += done[i], fine += good[i];
    same_tree(3, root, STEPS);
    for (int k = 0; k < OPEN; k++) if (open[k].mine) MUST(!CALL("fd_close", open[k].mine) && !close(open[k].its), "close");
    take_away(3);
    MUST(heap_used(arena) == before, "%zu bytes are lost", heap_used(arena) - before);
    MUST(!others, "%d kinds of answers are not as Linux has them", others);
    MUST(heap_right(arena), "the heap");
    printf("linux: %ld operations with the same answer, %ld of them worked. %ld more wanted to leave the folder, and were not allowed to. %ld where WASI wants another answer than Linux\n",
        all, fine, outside, others_rules);
}

// ---- nonsense

static void wild(void)
{
    static const char *const words[] = { "a", "b", "..", "a/b", "/", "a/", "./b/../a", "\xff", "\xe0\xb8\x81", "", "b/../../a" };
    long answers[80] = { 0 };
    uint64_t steps = 3000000;
    outside_quiet = true;
    MUST(!wasi_begin(&w, arena) && !wasi_folder(&w, w.files.root, "/"), "begin");
    w.arguments = (struct words){ "one\0two", 8, 2 }, w.environment = (struct words){ "A=1", 4, 1 };
    for (uint64_t i = 0; i < steps; i++) {
        const uint32_t which = chance(FUNCTIONS);
        const char *const name = names[which];
        uint64_t a[10];
        for (int k = 0; k < 10; k++) switch (chance(8)) {
        case 0: a[k] = chance(12); break;
        case 1: a[k] = 3 + chance(4); break;
        case 2: a[k] = chance(MEMORY); break;
        case 3: a[k] = MEMORY - chance(100); break;
        case 4: a[k] = (uint64_t)0 - chance(100); break;
        case 5: a[k] = (uint64_t)1 << chance(64); break;
        case 6: a[k] = seed; break;
        default: a[k] = chance(200) * 8; break;
        }
        if (chance(2)) {                                                                               // something that looks like a path or a list, and rights enough
            const char *word = words[chance(11)];
            const uint32_t at = chance(1500) & ~7u;
            memcpy(w.memory + at, word, strlen(word));
            for (int k = 1; k < 6; k++) if (chance(3) == 0) a[k] = at, a[k + 1] = strlen(word), k++;
            a[0] = 3 + chance(6);
            if (!strcmp(name, "path_open")) a[4] = chance(16), a[5] = a[6] = chance(2) ? (1 << 30) - 1 : (1 << 30) - 1 - 64, a[7] = chance(2);
        }
        for (int k = 0; k < 4; k++) { const uint32_t v = chance(3) ? chance(2000) : (uint32_t)seed; memcpy(w.memory + (chance(2000) & ~3u), &v, 4); }
        if (*name != 'p' && chance(8)) a[0] = chance(4) ? 3 + chance(5) : chance(3);                // most of the time a file that is open
        if ((!strcmp(name, "fd_close") || !strcmp(name, "fd_renumber") || !strcmp(name, "fd_fdstat_set_rights")) && chance(60)) continue;
        if (!strcmp(name, "random_get")) a[1] = chance(3) ? a[1] % 5000 : a[1];
        if (!strcmp(name, "poll_oneoff")) a[2] = chance(3) ? chance(6) : a[2], w.memory[(uint32_t)a[0] < MEMORY - 10 ? (uint32_t)a[0] + 8 : 0] = (uint8_t)chance(4);
        if (!strcmp(name, "poll_oneoff") && (uint32_t)a[0] <= MEMORY - 48) memset(w.memory + (uint32_t)a[0], 0, 48);       // the first one rings at once, or it waits for ever
        if (!strcmp(name, "fd_read") && (uint32_t)a[0] == 0) continue;                              // the same: it may wait
        const int error = wasi_functions[which].call(&w, a);
        MUST(error >= WASI_EXIT && error < 77, "%s says %d", name, error);
        answers[error + 1]++;
        if (i % 5000 == 4999) {                                                                      // begin anew, as after a program
            for (unsigned fd = 0; fd < w.opens; fd++) CALL("fd_close", fd);
            MUST(heap_right(arena), "the heap after %lu", i);
            arena = heap_begin(arena, 4 << 20);
            MUST(!wasi_begin(&w, arena) && !wasi_folder(&w, w.files.root, "/"), "begin");
            w.arguments = (struct words){ "one\0two", 8, 2 }, w.environment = (struct words){ "A=1", 4, 1 };
        }
    }
    printf("wild: %lu calls, %ld worked, errors:", steps, answers[1]);
    for (int i = 2; i < 80; i++) if (answers[i]) printf(" %d (%ld)", i - 1, answers[i]);
    puts("");
}

// ---- text from others

static void rows(struct terminal *t, char *to)                 // as somebody would read it
{
    for (int y = 0; y < t->rows; y++) {
        for (int x = 0; x < t->columns; x++) { const struct cell c = terminal_row(t, y)[x]; *to++ = !c.code ? '.' : c.code < 127 ? (char)c.code : '#'; }
        *to++ = '|';
    }
    *to = 0;
}

static void words(void)
{
    static const char good[] = "wasi-pi 1\nsystem wasi-pi\nname hello\nprogram 12 000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\n"
        "files 512 ff0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\nargument hello\nargument the%20%22second%22\nargument \nenvironment A=b\nmemory 16\nseconds 5\n"
        "silence 0\nask example.test:8080\nrun 7\n";
    static struct wish p;
    char s[9000];
    const char *fault = wish_read(&p, good, sizeof good - 1);
    MUST(!fault, "%s", fault);
    MUST(!strcmp(p.system, "wasi-pi") && !strcmp(p.name, "hello") && p.program.size == 12 && p.program.sum[31] == 0x1f && p.files.size == 512 && p.files.sum[0] == 0xff && p.has_files, "names and sums");
    MUST(p.arguments.count == 3 && p.arguments.n == 20 && !memcmp(p.arguments.all, "hello\0the \"second\"\0", 20) && p.environment.count == 1 && !strcmp(p.environment.all, "A=b"), "words: %u %u", p.arguments.count, p.arguments.n);
    MUST(p.memory == 16 && p.seconds == 5 && !p.silence && p.hosts == 1 && !strcmp(p.host[0], "example.test:8080") && !p.is_signed, "limits");
    sprintf(s, "%ssignature %0128d\n", good, 0);
    MUST(!wish_read(&p, s, strlen(s)) && p.is_signed == sizeof good - 1, "signed");
    strcat(s, "memory 9\n");
    MUST(wish_read(&p, s, strlen(s)), "a line behind the signature");
    static const char *const bad[] = { "name ..", "name x", "argument a b", "argument %0", "argument %00", "argument %zz", "memory 0", "memory 5000", "memory 1x", "seconds -1", "ask a:0", "ask :80",
        "ask a:70000", "ask a/b:80", "new-word 1", "program 1 00", "system other", "", "ask b:1\nask c:1\nask d:1\nask e:1" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) sprintf(s, "%s%s\n", good, bad[i]), MUST(wish_read(&p, s, strlen(s)), "takes \"%s\"", bad[i]);
    MUST(wish_read(&p, "net-boot-pi 1\nsystem x\n", 24), "takes a plan for a system");
    long taken = 0;
    for (int i = 0; i < 400000; i++) {                         // one to four letters are others
        memcpy(s, good, sizeof good);
        for (uint32_t k = 0; k <= chance(4); k++) s[chance(sizeof good - 1)] = (char)(chance(2) ? chance(256) : (uint32_t)good[chance(sizeof good - 1)]);
        char *exact = malloc(sizeof good);
        const size_t n = chance(3) ? sizeof good - 1 : chance(sizeof good);
        memcpy(exact, s, n);
        exact = realloc(exact, n ? n : 1);
        taken += !wish_read(&p, exact, n);
        MUST(p.arguments.n <= sizeof p.arguments.all && p.hosts <= WISH_HOSTS && strlen(p.name) <= WISH_NAME, "sizes");
        free(exact);
    }

    // Whom may it ask?
    MUST(!wish_read(&p, good, sizeof good - 1), "again");
    static const struct { const char *in; enum ask is; unsigned port; const char *path; } asks[] = {
        { "/a/b?c=d", ASK_HOME, 0, "/a/b?c=d" }, { "http://example.test:8080/x", ASK_OTHER, 8080, "/x" }, { "http://example.test:8080", ASK_OTHER, 8080, "/" },
        { "http://example.test:8081/x", ASK_NOT_ALLOWED, 0, 0 }, { "http://example.test:80800/x", ASK_NOT_ALLOWED, 0, 0 }, { "http://example.test/x", ASK_NOT_ALLOWED, 0, 0 },
        { "http://example.test:8080@other.test/x", ASK_NOT_ALLOWED, 0, 0 }, { "https://example.test:8080/x", ASK_NONSENSE, 0, 0 }, { "/a b", ASK_NONSENSE, 0, 0 },
        { "/a\r\nHost: other", ASK_NONSENSE, 0, 0 }, { "", ASK_NONSENSE, 0, 0 }, { "a", ASK_NONSENSE, 0, 0 },
    };
    for (size_t i = 0; i < sizeof asks / sizeof *asks; i++) {
        char host[WISH_HOST + 1];
        unsigned port = 0;
        const char *path = NULL;
        const enum ask is = wish_ask(&p, asks[i].in, host, &port, &path);
        MUST(is == asks[i].is && (is != ASK_OTHER || (port == asks[i].port && !strcmp(host, "example.test"))) && (!asks[i].path || !strcmp(path, asks[i].path)), "asks \"%s\": %d", asks[i].in, is);
    }

    // The head of an answer
    static const char head[] = "HTTP/1.0 200 OK\r\nServer: x\r\nDate: Mon, 28 Dec 2026 09:14:34 GMT\r\nContent-LENGTH:  1234 \r\n\r\nbody";
    struct http answer;
    MUST(http_end(head, sizeof head - 1) == sizeof head - 5 && !http_end(head, sizeof head - 6), "its end");
    MUST(http_read(&answer, head, sizeof head - 5) && answer.status == 200 && answer.length == 1234 && answer.date == 1798449274, "head: %d %lld %llu", answer.status, (long long)answer.length, (unsigned long long)answer.date);
    static const struct { const char *date; uint64_t is; } dates[] = {
        { "Thu, 01 Jan 1970 00:00:00 GMT", 0 }, { "Tue, 29 Feb 2028 23:59:59 GMT", 1835481599 }, { "Wed, 01 Mar 2028 00:00:00 GMT", 1835481600 }, { "Mon, 28 Xyz 2026 09:14:34 GMT", 0 },
        { "Fri, 31 Dec 2100 12:00:00 GMT", 4133937600 }, { "Mon, 28 Dec 2026 09:14:34", 0 }, { "Mon, 28 Dec 2026 25:14:34 GMT", 0 }, { "now", 0 },
    };
    for (size_t i = 0; i < sizeof dates / sizeof *dates; i++) {
        const int n = sprintf(s, "HTTP/1.1 404 No\r\ndate:%s\r\n\r\n", dates[i].date);
        MUST(http_read(&answer, s, (size_t)n) && answer.status == 404 && answer.length == -1 && answer.date == dates[i].is, "\"%s\" is %llu", dates[i].date, (unsigned long long)answer.date);
    }
    MUST(!http_read(&answer, "SSH-2.0-something else\r\n\r\n", 26) && !http_read(&answer, "HTTP/1.0 2x0 OK\r\n\r\n", 19), "no HTTP");
    for (int i = 0; i < 400000; i++) {
        memcpy(s, head, sizeof head);
        for (uint32_t k = 0; k <= chance(4); k++) s[chance(sizeof head - 1)] = (char)chance(256);
        const size_t n = chance(3) ? sizeof head - 5 : chance(sizeof head);
        char *exact = malloc(n ? n : 1);
        memcpy(exact, s, n);
        MUST(http_end(exact, n) <= n, "end");
        if (http_read(&answer, exact, n)) MUST(answer.status >= 0 && answer.length >= -1, "numbers");
        free(exact);
    }

    static struct terminal t;
    static const struct { const char *in, *out; } look[] = {
        { "ab\ncd", "ab....|cd....|......|" }, { "abcdefgh", "abcdef|gh....|......|" }, { "abcdef\ngh", "abcdef|gh....|......|" }, { "1\n2\n3\n4\n5", "3.....|4.....|5.....|" },
        { "abc\rX", "Xbc...|......|......|" }, { "a\033[31mb\033[0mc", "abc...|......|......|" }, { "abc\033[2J\033[Hx", "x.....|......|......|" }, { "abc\033[2D\033[K", "a.....|......|......|" },
        { "\xe0\xb8\x81z", "#z....|......|......|" }, { "\xe0z", "#z....|......|......|" }, { "\xffz", "#z....|......|......|" }, { "ab\bc", "ac....|......|......|" }, { "\033]0;title\007x", "x.....|......|......|" },
        { "a\tb", "a     |b.....|......|" }, { "\033[2;3Hx\033[Ay", "...y..|..x...|......|" }, { "\033[99;99Hx", "......|......|.....x|" }, { "\033[38;5;31mab", "ab....|......|......|" },
    };
    for (size_t i = 0; i < sizeof look / sizeof *look; i++) {
        terminal_start(&t, 6, 3);
        terminal_put(&t, INK_USUAL, look[i].in, strlen(look[i].in));
        rows(&t, s);
        MUST(!strcmp(s, look[i].out), "terminal %zu: %s and not %s", i, s, look[i].out);
    }
    for (int i = 0; i < 3000; i++) {
        terminal_start(&t, (int)chance(300) - 5, (int)chance(100) - 5);
        for (int k = 0; k < 3000; k++) { const char c = "\033[;0123456789ABCDGHfJKm]\007\r\n\t\b\xe0\xb8\x81\xf0\x9f az"[chance(38)], any = (char)chance(256); terminal_put(&t, (int)chance(30), chance(4) ? &c : &any, 1); }
        MUST(t.row >= 0 && t.row < t.rows && t.column >= 0 && t.column < t.columns && t.first < t.rows, "the cursor is outside");
    }

    // An archive with something wrong in it. What stands in the two files of a good one has to come out
    enum { TAR = 512 * 9 };
    uint8_t *tar = calloc(1, TAR), *copy = malloc(TAR);
    static const struct { const char *name; char type; const char *what; } parts[] = { { "a/", '5', "" }, { "a/hello.txt", '0', "Hello" }, { "link", '2', "a/hello.txt" }, { "deep/er/b", '0', "x" } };
    size_t at = 0;
    for (int i = 0; i < 4; i++) {
        uint8_t *h = tar + at;
        const size_t n = parts[i].type == '0' ? strlen(parts[i].what) : 0;
        strcpy((char *)h, parts[i].name), sprintf((char *)h + 100, "%07o", 0644), sprintf((char *)h + 124, "%011zo", n), sprintf((char *)h + 136, "%011o", 1700000000), h[156] = (uint8_t)parts[i].type;
        if (parts[i].type == '2') strcpy((char *)h + 157, parts[i].what);
        memcpy(h + 257, "ustar\00000", 8), memset(h + 148, ' ', 8);
        unsigned all = 0;
        for (int k = 0; k < 512; k++) all += h[k];
        sprintf((char *)h + 148, "%06o", all);
        memcpy(h + 512, parts[i].what, n);
        at += n ? 1024 : 512;
    }
    int fine = 0;
    for (int i = 0; i < 60000; i++) {
        arena = heap_begin(arena, 4 << 20);
        MUST(!wasi_begin(&w, arena), "begin");
        memcpy(copy, tar, TAR);
        for (uint32_t k = 0; i && k <= chance(3); k++) {
            const uint32_t block = chance(7) * 512, place = block + (chance(2) ? chance(512) : 100 + chance(80));
            copy[place] = (uint8_t)(chance(2) ? chance(256) : '0' + chance(8));
            if (chance(3)) { unsigned all = 8 * ' '; for (int q = 0; q < 512; q++) all += q >= 148 && q < 156 ? 0 : copy[block + (uint32_t)q]; char sum[8]; sprintf(sum, "%06o", all & 0777777); memcpy(copy + block + 148, sum, 8); }
        }
        uint8_t *exact = malloc(i ? at - chance(2) * chance(600) : at);
        const size_t n = i ? malloc_usable_size(exact) < at ? malloc_usable_size(exact) : at : at;
        memcpy(exact, copy, n);
        fault = files_unpack(&w.files, exact, n);
        MUST(i || !fault, "%s", fault);
        if (!fault) {
            struct place place;
            char five[5];
            fine++;
            if (!files_walk(&w.files, w.files.root, "link", 4, FOLLOW, &place) && place.node && place.node->type == PLAIN) files_read(place.node, 0, five, 5), MUST(i || !memcmp(five, "Hello", 5), "contents");
            else MUST(i, "no link");
        }
        MUST(heap_right(arena), "the heap");
        free(exact);
    }
    printf("words: every mistake in what the server says is found, %ld of 400000 with a changed letter are still good; the terminal; %d of 60000 damaged archives could be read\n", taken, fine);
}

int main(int argc, char **argv)
{
    static uint8_t room[(4 << 20) + 64];
    arena = heap_begin((void *)(((uintptr_t)room + 15) & ~(uintptr_t)15), 4 << 20);
    w.memory = calloc(1, MEMORY), w.size = MEMORY;
    if (argc > 2) seed = strtoull(argv[2], NULL, 0) * 0x9e3779b97f4a7c15u | 1;
    if (argc > 1 && !strcmp(argv[1], "heap")) heap();
    else if (argc > 1 && !strcmp(argv[1], "linux")) side_by_side();
    else if (argc > 1 && !strcmp(argv[1], "wild")) wild();
    else if (argc > 1 && !strcmp(argv[1], "words")) words();
    else return puts("parts heap | linux | wild | words [SEED]"), 2;
    return 0;
}
