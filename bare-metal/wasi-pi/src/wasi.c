// The rules: https://github.com/WebAssembly/WASI/blob/wasi-0.1/preview1/docs.md. Where they leave it open, it is as in Linux.
// Every number that comes from the program may be wrong or meant badly. So nothing of its memory is touched but through at(), and nothing is reserved for a number of its own
#include "wasi.h"
#include <string.h>

enum {                                                         // rights: what may be done with an open file or folder
    FD_DATASYNC = 1 << 0, FD_READ = 1 << 1, FD_SEEK = 1 << 2, FD_SET_FLAGS = 1 << 3, FD_SYNC = 1 << 4, FD_TELL = 1 << 5, FD_WRITE = 1 << 6, FD_ADVISE = 1 << 7,
    FD_ALLOCATE = 1 << 8, PATH_CREATE_DIRECTORY = 1 << 9, PATH_CREATE_FILE = 1 << 10, PATH_LINK_SOURCE = 1 << 11, PATH_LINK_TARGET = 1 << 12, PATH_OPEN = 1 << 13,
    FD_READDIR = 1 << 14, PATH_READLINK = 1 << 15, PATH_RENAME_SOURCE = 1 << 16, PATH_RENAME_TARGET = 1 << 17, PATH_STAT_GET = 1 << 18, PATH_STAT_SET_SIZE = 1 << 19,
    PATH_STAT_SET_TIMES = 1 << 20, FD_STAT_GET = 1 << 21, FD_STAT_SET_SIZE = 1 << 22, FD_STAT_SET_TIMES = 1 << 23, PATH_SYMLINK = 1 << 24, PATH_REMOVE_DIRECTORY = 1 << 25,
    PATH_UNLINK_FILE = 1 << 26, POLL_READWRITE = 1 << 27, SOCK_SHUTDOWN = 1 << 28, SOCK_ACCEPT = 1 << 29,
    ALL = (1 << 30) - 1,
    OF_FILES = FD_DATASYNC | FD_READ | FD_SEEK | FD_SET_FLAGS | FD_SYNC | FD_TELL | FD_WRITE | FD_ADVISE | FD_ALLOCATE | FD_STAT_GET | FD_STAT_SET_SIZE | FD_STAT_SET_TIMES
        | POLL_READWRITE | PATH_STAT_GET,                      // the last one has no meaning for a file, but there are programs that look whether they got it
    OF_FOLDERS = PATH_CREATE_DIRECTORY | PATH_CREATE_FILE | PATH_LINK_SOURCE | PATH_LINK_TARGET | PATH_OPEN | FD_READDIR | PATH_READLINK | PATH_RENAME_SOURCE
        | PATH_RENAME_TARGET | PATH_STAT_GET | PATH_STAT_SET_SIZE | PATH_STAT_SET_TIMES | FD_STAT_GET | FD_STAT_SET_TIMES | PATH_SYMLINK | PATH_REMOVE_DIRECTORY
        | PATH_UNLINK_FILE | FD_SET_FLAGS | FD_SYNC | FD_DATASYNC,
    OF_STREAMS = FD_SET_FLAGS | FD_STAT_GET | POLL_READWRITE
};
enum { APPEND = 1, FLAGS = 31, NONBLOCK = 4, O_CREATE = 1, O_FOLDER = 2, O_NEW = 4, O_EMPTY = 8, OPENS_MOST = 1024 };

struct open {
    enum type type;                                            // 0: this number is free
    struct node *node;                                         // none for a stream
    int stream;                                                // 0 input, 1 output, 2 errors
    uint16_t flags;
    uint64_t rights, inherits;                                 // inherits: what one that is opened through this folder may have
    uint64_t at;                                               // the place in a file
    const char *name;                                          // of a folder that was open from the beginning
};

// ---- the memory of the program

static void *at(const struct wasi *w, uint64_t p, uint64_t n) { p = (uint32_t)p; return p <= w->size && n <= w->size - p ? w->memory + p : NULL; }
static uint32_t get32(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t get64(const void *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static int put32(struct wasi *w, uint64_t p, uint32_t v) { void *to = at(w, p, 4); return to ? memcpy(to, &v, 4), 0 : E_FAULT; }
static int put64(struct wasi *w, uint64_t p, uint64_t v) { void *to = at(w, p, 8); return to ? memcpy(to, &v, 8), 0 : E_FAULT; }

// ---- open files

static struct open *look(const struct wasi *w, uint64_t fd) { fd = (uint32_t)fd; return fd < w->opens && w->open[fd].type ? &w->open[fd] : NULL; }

static int want(const struct wasi *w, uint64_t fd, enum type type, uint64_t rights, struct open **o)     // an open one of this type, that may do this
{
    if (!(*o = look(w, fd))) return E_BADF;
    if ((*o)->type != type) return type == FOLDER ? E_NOTDIR : (*o)->type == FOLDER ? E_ISDIR : E_SPIPE;
    return (*o)->rights & rights || !rights ? 0 : E_NOTCAPABLE;
}

static int number(struct wasi *w, uint32_t *fd)                // the lowest one that is free
{
    unsigned i = 0;
    while (i < w->opens && w->open[i].type) i++;
    if (i == w->opens) {
        const unsigned more = w->opens ? 2 * w->opens : 16;
        struct open *all = more <= OPENS_MOST ? heap_change(w->heap, w->open, more * sizeof *all) : NULL;
        if (!all) return E_MFILE;
        memset(all + w->opens, 0, (more - w->opens) * sizeof *all);
        w->open = all, w->opens = more;
    }
    *fd = i;
    return 0;
}

static void shut(struct wasi *w, struct open *o)
{
    if (o->node) files_close(&w->files, o->node);
    memset(o, 0, sizeof *o);
}

int wasi_begin(struct wasi *w, struct heap *heap)
{
    *w = (struct wasi){ .heap = heap, .memory = w->memory, .size = w->size, .began = outside_now() };
    int wrong = files_begin(&w->files, heap, outside_date);
    for (int i = 0; i < 3 && !wrong; i++) {
        uint32_t fd;
        if (!(wrong = number(w, &fd))) w->open[fd] = (struct open){ .type = STREAM, .stream = i, .rights = OF_STREAMS | (i ? FD_WRITE : FD_READ) };
    }
    return wrong;
}

int wasi_folder(struct wasi *w, struct node *folder, const char *name)
{
    uint32_t fd;
    const int wrong = number(w, &fd);
    if (wrong) return wrong;
    w->open[fd] = (struct open){ .type = FOLDER, .node = folder, .rights = OF_FOLDERS, .inherits = ALL, .name = name };
    files_open(folder);
    return 0;
}

// ---- arguments, environment, clocks, chance

static int sizes(struct wasi *w, const uint64_t *a, const struct words *s)
{
    const int wrong = put32(w, a[0], s->count);
    return wrong ? wrong : put32(w, a[1], (uint32_t)s->n);
}

static int texts(struct wasi *w, const uint64_t *a, const struct words *s)      // the texts to a[1], and where each of them begins to a[0]
{
    char *to = at(w, a[1], s->n), *places = at(w, a[0], 4 * (uint64_t)s->count);
    if (!to || !places) return E_FAULT;
    for (size_t i = 0, n = 0; i < s->count; i++, n += strlen(s->all + n) + 1) {
        const uint32_t place = (uint32_t)a[1] + (uint32_t)n;
        memcpy(places + 4 * i, &place, 4);
    }
    if (s->n) memcpy(to, s->all, s->n);
    return 0;
}

static int args_get(struct wasi *w, const uint64_t *a) { return texts(w, a, &w->arguments); }
static int args_sizes_get(struct wasi *w, const uint64_t *a) { return sizes(w, a, &w->arguments); }
static int environ_get(struct wasi *w, const uint64_t *a) { return texts(w, a, &w->environment); }
static int environ_sizes_get(struct wasi *w, const uint64_t *a) { return sizes(w, a, &w->environment); }

enum { DATE, SINCE_START, PROCESS, THREAD, CLOCKS };

static uint64_t clock_now(const struct wasi *w, uint32_t clock)
{
    return clock == DATE ? outside_date() : clock == SINCE_START ? outside_now() : outside_now() - w->began - w->waited;       // the program has a processor for itself
}

static int clock_res_get(struct wasi *w, const uint64_t *a) { return (uint32_t)a[0] < CLOCKS ? put64(w, a[1], outside_tick()) : E_INVAL; }
static int clock_time_get(struct wasi *w, const uint64_t *a) { return (uint32_t)a[0] < CLOCKS ? put64(w, a[2], clock_now(w, (uint32_t)a[0])) : E_INVAL; }

static int random_get(struct wasi *w, const uint64_t *a)
{
    void *to = at(w, a[0], (uint32_t)a[1]);
    if (!to) return E_FAULT;
    outside_random(to, (uint32_t)a[1]);
    return 0;
}

static void wait(struct wasi *w, uint64_t until)
{
    const uint64_t from = outside_now();
    outside_wait(until);
    w->waited += outside_now() - from;
}

static int sched_yield(struct wasi *w, const uint64_t *a) { (void)w, (void)a; return 0; }        // there is nobody else who waits for this processor
static int proc_exit(struct wasi *w, const uint64_t *a) { w->code = (uint32_t)a[0]; return WASI_EXIT; }
static int proc_raise(struct wasi *w, const uint64_t *a) { (void)w, (void)a; return E_NOSYS; }

// ---- reading and writing. The pieces are a list of place and length in the memory of the program

static void *piece(const struct wasi *w, const uint8_t *list, uint32_t i, uint32_t *n)                  // NULL: it is not in the memory
{
    *n = get32(list + 8 * (size_t)i + 4);
    return at(w, get32(list + 8 * (size_t)i), *n);
}

// All of them are there, before anything is done. But whoever writes into them has to look again at each one: a program may let a piece lie over the list itself
static int pieces(const struct wasi *w, const uint64_t *a, const uint8_t **list, uint32_t *count)
{
    uint64_t all = 0;
    *count = (uint32_t)a[1];
    if (!(*list = at(w, a[0], 8 * (uint64_t)*count))) return E_FAULT;
    for (uint32_t i = 0, n; i < *count; i++) {
        if (!piece(w, *list, i, &n)) return E_FAULT;
        if ((all += n) > UINT32_MAX) return E_INVAL;
    }
    return 0;
}

static int read_file(struct wasi *w, const struct node *o, uint64_t from, const uint64_t *a, uint32_t *n)
{
    const uint8_t *list;
    uint32_t count;
    const int wrong = pieces(w, a, &list, &count);
    *n = 0;
    for (uint32_t i = 0, length; i < count && !wrong; i++) {
        void *to = piece(w, list, i, &length);
        const size_t got = to ? files_read(o, from + *n, to, length) : 0;
        *n += (uint32_t)got;
        if (got < length) break;
    }
    return wrong;
}

static int write_file(struct wasi *w, struct node *o, uint64_t to, const uint64_t *a, uint32_t *n)
{
    const uint8_t *list;
    uint32_t count;
    int wrong = pieces(w, a, &list, &count);
    *n = 0;
    for (uint32_t i = 0, length; i < count && !wrong; i++) {
        const void *from = piece(w, list, i, &length);
        wrong = files_write(&w->files, o, to + *n, from, length);
        if (!wrong) *n += length;
    }
    return *n ? 0 : wrong;                                     // what fitted is written, and the next try says why there is no more
}

static int read_stream(struct wasi *w, const struct open *o, const uint64_t *a, uint32_t *n)
{
    const uint8_t *list;
    uint32_t count, i = 0, length = 0;
    const int wrong = pieces(w, a, &list, &count);
    *n = 0;
    if (wrong) return wrong;
    while (i < count && piece(w, list, i, &length) && !length) i++;
    if (i == count) return 0;                                  // no room for anything
    for (int64_t there; (there = outside_waiting()) <= 0; wait(w, UINT64_MAX)) {
        if (there < 0) return 0;                               // the end
        if (o->flags & NONBLOCK) return E_AGAIN;
    }
    for (; i < count; i++) {
        void *to = piece(w, list, i, &length);
        const size_t got = to ? outside_read(to, length) : 0;
        *n += (uint32_t)got;
        if (got < length) break;
    }
    return 0;
}

static int fd_read(struct wasi *w, const uint64_t *a)
{
    struct open *o = look(w, a[0]);
    uint32_t n;
    if (!o) return E_BADF;
    if (o->type == FOLDER) return E_ISDIR;
    if (!(o->rights & FD_READ)) return E_NOTCAPABLE;
    if (!at(w, a[3], 4)) return E_FAULT;
    const int wrong = o->type == STREAM ? read_stream(w, o, a + 1, &n) : read_file(w, o->node, o->at, a + 1, &n);
    if (wrong) return wrong;
    if (o->type == PLAIN) o->at += n;
    return put32(w, a[3], n);
}

static int fd_pread(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    uint32_t n;
    int wrong = want(w, a[0], PLAIN, FD_READ, &o);
    if (!wrong && !(o->rights & FD_SEEK)) wrong = E_NOTCAPABLE;
    if (!wrong && !at(w, a[4], 4)) wrong = E_FAULT;
    if (!wrong) wrong = read_file(w, o->node, a[3], a + 1, &n);
    return wrong ? wrong : put32(w, a[4], n);
}

static int fd_write(struct wasi *w, const uint64_t *a)
{
    struct open *o = look(w, a[0]);
    uint32_t n = 0;
    int wrong;
    if (!o) return E_BADF;
    if (o->type == FOLDER) return E_ISDIR;
    if (!(o->rights & FD_WRITE)) return E_NOTCAPABLE;
    if (!at(w, a[3], 4)) return E_FAULT;
    if (o->type == STREAM) {
        const uint8_t *list;
        uint32_t count;
        if ((wrong = pieces(w, a + 1, &list, &count))) return wrong;
        for (uint32_t i = 0, length; i < count; i++, n += length) {
            const char *from = piece(w, list, i, &length);
            if (length) outside_write(o->stream, from, length);
        }
    } else {
        if (o->flags & APPEND) o->at = o->node->size;
        if ((wrong = write_file(w, o->node, o->at, a + 1, &n))) return wrong;
        o->at += n;
    }
    return put32(w, a[3], n);
}

static int fd_pwrite(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    uint32_t n;
    int wrong = want(w, a[0], PLAIN, FD_WRITE, &o);
    if (!wrong && !(o->rights & FD_SEEK)) wrong = E_NOTCAPABLE;
    if (!wrong && !at(w, a[4], 4)) wrong = E_FAULT;
    if (!wrong) wrong = write_file(w, o->node, a[3], a + 1, &n);
    return wrong ? wrong : put32(w, a[4], n);
}

static int fd_seek(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    const int wrong = want(w, a[0], PLAIN, FD_SEEK, &o);
    int64_t to = (int64_t)a[1];
    if (wrong) return wrong;
    const uint32_t from = (uint32_t)a[2];
    if (from > 2) return E_INVAL;
    if (from && __builtin_add_overflow(to, (int64_t)(from == 1 ? o->at : o->node->size), &to)) return E_INVAL;
    if (to < 0) return E_INVAL;
    if (!at(w, a[3], 8)) return E_FAULT;
    o->at = (uint64_t)to;
    return put64(w, a[3], o->at);
}

static int fd_tell(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    const int wrong = want(w, a[0], PLAIN, FD_TELL | FD_SEEK, &o);
    return wrong ? wrong : put64(w, a[1], o->at);
}

static int fd_advise(struct wasi *w, const uint64_t *a)        // whatever the program is going to do with it: it is in the memory anyway
{
    struct open *o;
    const int wrong = want(w, a[0], PLAIN, FD_ADVISE, &o);
    return wrong ? wrong : (uint32_t)a[3] > 5 ? E_INVAL : 0;
}

static int fd_allocate(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    const int wrong = want(w, a[0], PLAIN, FD_ALLOCATE, &o);
    uint64_t end;
    if (wrong) return wrong;
    if (!a[2]) return E_INVAL;
    if (__builtin_add_overflow(a[1], a[2], &end)) return E_FBIG;
    return end > o->node->size ? files_size(&w->files, o->node, end) : 0;
}

// ---- what is known of an open one

static int fd_close(struct wasi *w, const uint64_t *a)
{
    struct open *o = look(w, a[0]);
    if (!o) return E_BADF;
    shut(w, o);
    return 0;
}

static int fd_renumber(struct wasi *w, const uint64_t *a)
{
    struct open *from = look(w, a[0]), *to = look(w, a[1]);
    if (!from || !to) return E_BADF;
    if (from == to) return 0;
    shut(w, to);
    *to = *from;
    memset(from, 0, sizeof *from);
    return 0;
}

static int synced(struct wasi *w, const uint64_t *a, uint64_t right)            // there is no disk behind it
{
    const struct open *o = look(w, a[0]);
    return !o ? E_BADF : o->type != STREAM && !(o->rights & right) ? E_NOTCAPABLE : 0;
}
static int fd_datasync(struct wasi *w, const uint64_t *a) { return synced(w, a, FD_DATASYNC | FD_SYNC); }
static int fd_sync(struct wasi *w, const uint64_t *a) { return synced(w, a, FD_SYNC); }

static int fd_fdstat_get(struct wasi *w, const uint64_t *a)
{
    const struct open *o = look(w, a[0]);
    uint8_t *to = at(w, a[1], 24);
    if (!o) return E_BADF;
    if (!to) return E_FAULT;
    memset(to, 0, 24);
    to[0] = (uint8_t)o->type;
    memcpy(to + 2, &o->flags, 2);
    memcpy(to + 8, &o->rights, 8);
    memcpy(to + 16, &o->inherits, 8);
    return 0;
}

static int fd_fdstat_set_flags(struct wasi *w, const uint64_t *a)
{
    struct open *o = look(w, a[0]);
    if (!o) return E_BADF;
    if (!(o->rights & FD_SET_FLAGS)) return E_NOTCAPABLE;
    if ((uint32_t)a[1] & ~(uint32_t)FLAGS) return E_INVAL;
    o->flags = (uint16_t)a[1];
    return 0;
}

static int fd_fdstat_set_rights(struct wasi *w, const uint64_t *a)              // only fewer
{
    struct open *o = look(w, a[0]);
    if (!o) return E_BADF;
    if (a[1] & ~o->rights || a[2] & ~o->inherits) return E_NOTCAPABLE;
    o->rights = a[1], o->inherits = a[2];
    return 0;
}

static int stat_of(struct wasi *w, enum type type, const struct node *o, uint64_t p)
{
    uint8_t *to = at(w, p, 64);
    if (!to) return E_FAULT;
    memset(to, 0, 64);
    to[16] = (uint8_t)type;
    if (!o) return 0;                                          // a stream: device 0
    const uint64_t all[] = { 1, o->number }, more[] = { o->names, o->size, o->read, o->written, o->changed };
    memcpy(to, all, 16);
    memcpy(to + 24, more, 40);
    return 0;
}

static int fd_filestat_get(struct wasi *w, const uint64_t *a)
{
    const struct open *o = look(w, a[0]);
    return !o ? E_BADF : !(o->rights & FD_STAT_GET) ? E_NOTCAPABLE : stat_of(w, o->type, o->node, a[1]);
}

static int fd_filestat_set_size(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    const int wrong = want(w, a[0], PLAIN, FD_STAT_SET_SIZE, &o);
    return wrong ? wrong : files_size(&w->files, o->node, a[1]);
}

static int set_times(struct node *o, uint64_t read, uint64_t written, uint32_t which)
{
    enum { READ = 1, READ_NOW = 2, WRITTEN = 4, WRITTEN_NOW = 8 };
    if (which > 15 || (which & 3) == 3 || (which & 12) == 12) return E_INVAL;
    const uint64_t now = outside_date();
    if (which & (READ | READ_NOW)) o->read = which & READ ? read : now;
    if (which & (WRITTEN | WRITTEN_NOW)) o->written = which & WRITTEN ? written : now;
    o->changed = now;
    return 0;
}

static int fd_filestat_set_times(struct wasi *w, const uint64_t *a)
{
    const struct open *o = look(w, a[0]);
    if (!o) return E_BADF;
    if (!(o->rights & FD_STAT_SET_TIMES) || !o->node) return E_NOTCAPABLE;
    return set_times(o->node, a[1], a[2], (uint32_t)a[3]);
}

static int fd_prestat_get(struct wasi *w, const uint64_t *a)
{
    const struct open *o = look(w, a[0]);
    if (!o || !o->name) return E_BADF;
    const int wrong = put32(w, a[1], 0);                       // 0: a folder. There is nothing else
    return wrong ? wrong : put32(w, a[1] + 4, (uint32_t)strlen(o->name));
}

static int fd_prestat_dir_name(struct wasi *w, const uint64_t *a)
{
    const struct open *o = look(w, a[0]);
    if (!o || !o->name) return E_BADF;
    const size_t n = strlen(o->name);
    void *to = at(w, a[1], (uint32_t)a[2]);
    if (n > (uint32_t)a[2]) return E_NAMETOOLONG;
    if (!to) return E_FAULT;
    memcpy(to, o->name, n);
    return 0;
}

static int fd_readdir(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    int wrong = want(w, a[0], FOLDER, FD_READDIR, &o);
    const uint32_t most = (uint32_t)a[2];
    uint8_t *to = at(w, a[1], most);
    uint32_t n = 0;
    if (wrong) return wrong;
    if (!to || !at(w, a[4], 4)) return E_FAULT;
    const struct entry *e = o->node->first;
    const uint64_t behind = a[3];                              // the number of the last one that the program has
    while (e && e->number <= behind) e = e->next;
    for (int dots = behind > 2 ? 2 : (int)behind; (dots < 2 || e) && n < most; ) {
        const struct node *node = dots >= 2 ? e->node : dots && !o->name ? o->node->up : o->node;       // what is above the first folder is nobody's business
        const char *name = dots >= 2 ? e->name : "..";
        const uint32_t length = dots >= 2 ? e->n : (uint32_t)dots + 1;
        const uint64_t next = dots >= 2 ? e->number : (uint64_t)dots + 1;
        uint8_t head[24] = { 0 };
        memcpy(head, &next, 8);
        memcpy(head + 8, &node->number, 8);
        memcpy(head + 16, &length, 4);
        head[20] = (uint8_t)node->type;
        const uint32_t first = most - n < 24 ? most - n : 24;
        memcpy(to + n, head, first);
        n += first;
        const uint32_t second = most - n < length ? most - n : length;
        memcpy(to + n, name, second);
        n += second;
        if (dots < 2) dots++;
        else e = e->next;
    }
    return put32(w, a[4], n);
}

// ---- paths

static int walk(struct wasi *w, uint64_t fd, uint64_t right, uint64_t path, uint64_t n, enum follow follow, struct open **o, struct place *p)
{
    const int wrong = want(w, fd, FOLDER, right, o);
    if (wrong) return wrong;
    const char *text = at(w, path, (uint32_t)n);
    return text ? files_walk(&w->files, (*o)->node, text, (uint32_t)n, follow, p) : E_FAULT;
}

static int there(struct wasi *w, uint64_t fd, uint64_t right, uint64_t flags, uint64_t path, uint64_t n, struct place *p)         // something that has to be there
{
    struct open *o;
    const int wrong = walk(w, fd, right, path, n, flags & 1 ? FOLLOW : KEEP_NO_SLASH, &o, p);
    return wrong ? wrong : !p->node ? E_NOENT : p->slash && p->node->type != FOLDER ? E_NOTDIR : 0;
}

static int path_open(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    struct place p;
    const uint32_t how = (uint32_t)a[4], flags = (uint32_t)a[7];
    const bool make = how & O_CREATE, fresh = make && how & O_NEW;
    const uint64_t rights = a[5], inherits = a[6];
    const enum follow follow = !(a[1] & 1) ? make ? KEEP : KEEP_NO_SLASH : fresh ? KEEP : make ? MAKE : FOLLOW;            // a new file is never made through a link
    int wrong = walk(w, a[0], PATH_OPEN, a[2], a[3], follow, &o, &p);
    if (wrong) return wrong;
    if (how > 15 || flags & ~(uint32_t)FLAGS) return E_INVAL;
    if (!at(w, a[8], 4)) return E_FAULT;
    if ((rights | inherits) & ~o->inherits) return E_NOTCAPABLE;
    if ((make && !(o->rights & PATH_CREATE_FILE)) || (how & O_EMPTY && !(o->rights & PATH_STAT_SET_SIZE))) return E_NOTCAPABLE;
    uint32_t fd;
    if ((wrong = number(w, &fd))) return wrong;                // before anything gets made or emptied. The list may have moved: o is no longer right
    if (make && p.slash && p.n) return E_ISDIR;
    if (p.node && fresh) return E_EXIST;
    if (!p.node) {
        if (!make) return E_NOENT;
        if (how & O_FOLDER) return E_INVAL;
        if ((wrong = files_make(&w->files, &p, PLAIN, NULL, 0))) return wrong;
    }
    const enum type type = p.node->type;
    if (type == FOLDER && make) return E_ISDIR;
    if (type != FOLDER && (how & O_FOLDER || p.slash)) return E_NOTDIR;
    if (type == LINK) return E_LOOP;
    if (type == FOLDER && (rights & FD_WRITE || how & O_EMPTY)) return E_ISDIR;
    if (how & O_EMPTY && (wrong = files_size(&w->files, p.node, 0))) return wrong;
    w->open[fd] = (struct open){ .type = type, .node = p.node, .flags = (uint16_t)flags, .rights = rights & (type == FOLDER ? OF_FOLDERS : OF_FILES), .inherits = inherits };
    files_open(p.node);
    return put32(w, a[8], fd);
}

static int path_create_directory(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    struct place p;
    const int wrong = walk(w, a[0], PATH_CREATE_DIRECTORY, a[1], a[2], KEEP, &o, &p);
    return wrong ? wrong : files_make(&w->files, &p, FOLDER, NULL, 0);
}

static int path_filestat_get(struct wasi *w, const uint64_t *a)
{
    struct place p;
    const int wrong = there(w, a[0], PATH_STAT_GET, a[1], a[2], a[3], &p);
    return wrong ? wrong : stat_of(w, p.node->type, p.node, a[4]);
}

static int path_filestat_set_times(struct wasi *w, const uint64_t *a)
{
    struct place p;
    const int wrong = there(w, a[0], PATH_STAT_SET_TIMES, a[1], a[2], a[3], &p);
    return wrong ? wrong : set_times(p.node, a[4], a[5], (uint32_t)a[6]);
}

static int path_link(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    struct place from, to;
    int wrong = there(w, a[0], PATH_LINK_SOURCE, a[1], a[2], a[3], &from);
    if (!wrong) wrong = walk(w, a[4], PATH_LINK_TARGET, a[5], a[6], KEEP, &o, &to);
    return wrong ? wrong : files_link(&w->files, from.node, &to);
}

static int path_readlink(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    struct place p;
    const int wrong = walk(w, a[0], PATH_READLINK, a[1], a[2], KEEP_NO_SLASH, &o, &p);
    void *to = at(w, a[3], (uint32_t)a[4]);
    if (wrong) return wrong;
    if (!p.node) return E_NOENT;
    if (p.node->type != LINK) return E_INVAL;
    if (!to || !at(w, a[5], 4)) return E_FAULT;
    return put32(w, a[5], (uint32_t)files_read(p.node, 0, to, (uint32_t)a[4]));
}

static int path_remove_directory(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    struct place p;
    const int wrong = walk(w, a[0], PATH_REMOVE_DIRECTORY, a[1], a[2], KEEP, &o, &p);
    return wrong ? wrong : files_remove(&w->files, &p);
}

static int path_unlink_file(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    struct place p;
    const int wrong = walk(w, a[0], PATH_UNLINK_FILE, a[1], a[2], KEEP, &o, &p);
    return wrong ? wrong : files_unlink(&w->files, &p);
}

static int path_rename(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    struct place from, to;
    int wrong = walk(w, a[0], PATH_RENAME_SOURCE, a[1], a[2], KEEP, &o, &from);
    if (!wrong) wrong = walk(w, a[3], PATH_RENAME_TARGET, a[4], a[5], KEEP, &o, &to);
    return wrong ? wrong : files_rename(&w->files, &from, &to);
}

static int path_symlink(struct wasi *w, const uint64_t *a)
{
    struct open *o;
    struct place p;
    const uint32_t n = (uint32_t)a[1];
    const char *target = at(w, a[0], n);
    const int wrong = walk(w, a[2], PATH_SYMLINK, a[3], a[4], KEEP, &o, &p);
    if (wrong) return wrong;
    if (!target) return E_FAULT;
    if (!n) return E_NOENT;
    if (n > PATH_MOST) return E_NAMETOOLONG;
    if (*target == '/') return E_NOTCAPABLE;                   // nothing is reached from the root on
    if (memchr(target, 0, n)) return E_INVAL;
    return files_make(&w->files, &p, LINK, target, n);
}

// ---- waiting for several things at once. No list is made of them: the program says how many there are, and that may be any number

enum { ON_CLOCK, ON_READ, ON_WRITE, WISH = 48, EVENT = 32 };

static uint64_t rings(const uint8_t *wish, const uint64_t now[CLOCKS])          // on the clock since the start of the board. All of them run at the same speed
{
    const uint32_t clock = get32(wish + 16);
    uint64_t left = get64(wish + 24), until;
    if (clock >= CLOCKS) return 0;                             // that is an answer, too
    if (wish[40] & 1) left = left > now[clock] ? left - now[clock] : 0;         // it says when, and not how long
    return __builtin_add_overflow(now[SINCE_START], left, &until) ? UINT64_MAX : until;
}

static bool ready(const struct wasi *w, const uint8_t *wish, uint64_t until, uint8_t event[EVENT])
{
    const uint8_t what = wish[8];
    uint16_t wrong = 0;
    uint64_t bytes = 0;
    if (what == ON_CLOCK) {
        if (get32(wish + 16) >= CLOCKS) wrong = E_INVAL;
        else if (outside_now() < until) return false;
    } else {
        const struct open *o = look(w, get32(wish + 16));
        if (!o) wrong = E_BADF;
        else if (!(o->rights & POLL_READWRITE) && o->type != FOLDER) wrong = E_NOTCAPABLE;
        else if (o->type == PLAIN) bytes = what == ON_READ && o->node->size > o->at ? o->node->size - o->at : 0;
        else if (o->type == STREAM && !o->stream && what == ON_READ) {
            const int64_t there = outside_waiting();
            if (!there) return false;
            if (there > 0) bytes = (uint64_t)there;
        }
    }
    memset(event, 0, EVENT);
    memcpy(event, wish, 8);                                    // what the program knows it by
    memcpy(event + 8, &wrong, 2);
    event[10] = what;
    memcpy(event + 16, &bytes, 8);
    return true;
}

static int poll_oneoff(struct wasi *w, const uint64_t *a)
{
    const uint32_t count = (uint32_t)a[2];
    const uint8_t *in = at(w, a[0], (uint64_t)count * WISH);
    uint8_t *out = at(w, a[1], (uint64_t)count * EVENT), event[EVENT];
    if (!count) return E_INVAL;
    if (!in || !out || !at(w, a[3], 4)) return E_FAULT;
    uint64_t now[CLOCKS];
    for (uint32_t i = 0; i < CLOCKS; i++) now[i] = clock_now(w, i);
    for (uint32_t n = 0;;) {
        uint64_t first = UINT64_MAX;                           // when the first clock rings
        for (uint32_t i = 0; i < count; i++) {
            const uint8_t *wish = in + (size_t)i * WISH;
            if (wish[8] > ON_WRITE) return E_INVAL;
            const uint64_t until = wish[8] == ON_CLOCK ? rings(wish, now) : UINT64_MAX;
            if (until < first) first = until;
            if (ready(w, wish, until, event)) memcpy(out + (size_t)n++ * EVENT, event, EVENT);
        }
        if (n) return put32(w, a[3], n);
        wait(w, first);
    }
}

// ---- sockets: there are none, and no way to get one. So whatever is asked of them is asked of something else

static int no_socket(struct wasi *w, const uint64_t *a) { return look(w, a[0]) ? E_NOTSOCK : E_BADF; }

#define sock_accept no_socket
#define sock_recv no_socket
#define sock_send no_socket
#define sock_shutdown no_socket
#define F(name, type) { type, name },
const struct function wasi_functions[] = { WASI_FUNCTIONS(F) };
