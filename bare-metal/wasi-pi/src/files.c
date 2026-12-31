#include "files.h"
#include <string.h>

int files_begin(struct files *f, struct heap *heap, uint64_t (*date)(void))
{
    *f = (struct files){ .heap = heap, .date = date };
    struct node *o = heap_get(heap, sizeof *o);
    if (!o) return E_NOSPC;
    const uint64_t now = date();
    *o = (struct node){ .type = FOLDER, .names = 1, .number = ++f->numbers, .read = now, .written = now, .changed = now, .next = 3, .up = o };     // 1 and 2 are . and ..
    f->root = o;
    return 0;
}

// ---- what a name stands for

static struct entry **find(struct node *folder, const char *name, size_t n)     // where the pointer to it is, for taking it out. *it is NULL: it is not there
{
    struct entry **e = &folder->first;
    while (*e && ((*e)->n != n || memcmp((*e)->name, name, n))) e = &(*e)->next;
    return e;
}

static int text_is_right(const char *s, size_t n)              // UTF-8, and no 0 in it
{
    for (size_t i = 0; i < n; ) {
        const uint8_t c = (uint8_t)s[i++];
        if (!c) return E_INVAL;
        if (c < 0x80) continue;
        const int more = c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : 0;
        if (!more || n - i < (size_t)more) return E_ILSEQ;
        uint32_t v = c & (0x3fu >> more);
        for (int k = 0; k < more; k++) {
            if (((uint8_t)s[i] & 0xc0) != 0x80) return E_ILSEQ;
            v = v << 6 | ((uint8_t)s[i++] & 0x3f);
        }
        if (v < (more == 1 ? 0x80u : more == 2 ? 0x800u : 0x10000u) || v > 0x10ffff || (v >= 0xd800 && v < 0xe000)) return E_ILSEQ;
    }
    return 0;
}

int files_walk(struct files *f, struct node *from, const char *path, size_t n, enum follow follow, struct place *p)
{
    char text[PATH_MOST];                                      // what is still to go stands at its end, so that a link can put more in front of it
    size_t at = PATH_MOST - n;
    unsigned depth = 0, links = 0;                             // depth: so many folders below "from"
    struct node *here = from;
    int wrong;
    (void)f;
    if (!n) return E_NOENT;
    if (n > PATH_MOST) return E_NAMETOOLONG;
    if ((wrong = text_is_right(path, n))) return wrong;
    if (*path == '/') return E_NOTCAPABLE;
    memcpy(text + at, path, n);
    for (;;) {
        while (at < PATH_MOST && text[at] == '/') at++;
        const char *word = text + at;
        while (at < PATH_MOST && text[at] != '/') at++;
        const size_t length = (size_t)(text + at - word);
        size_t behind = at;
        while (behind < PATH_MOST && text[behind] == '/') behind++;
        const bool last = behind == PATH_MOST, slash = behind > at;
        const bool up = length == 2 && !memcmp(word, "..", 2);
        if (!length || up || (length == 1 && *word == '.')) {
            if (up && !depth--) return E_NOTCAPABLE;
            if (up) here = here->up;
            if (!last) continue;
            p->folder = p->node = here, p->slash = true, p->n = 0;
            return 0;
        }
        if (length > NAME_MOST) return E_NAMETOOLONG;
        if (last && slash && follow == MAKE) return E_ISDIR;
        const struct entry *e = *find(here, word, length);
        if (e && e->node->type == LINK && (!last || follow >= FOLLOW || (follow == KEEP_NO_SLASH && slash))) {
            const size_t more = e->node->size;
            if (++links > LINKS_MOST) return E_LOOP;
            if (more > at) return E_NAMETOOLONG;
            if (e->node->bytes[0] == '/') return E_NOTCAPABLE;
            memcpy(text + at - more, e->node->bytes, more);
            at -= more;
            continue;
        }
        if (last) {
            p->folder = here, p->node = e ? e->node : NULL, p->slash = slash, p->n = length;
            memcpy(p->name, word, length);
            return 0;
        }
        if (!e) return E_NOENT;
        if (e->node->type != FOLDER) return E_NOTDIR;
        here = e->node, depth++;
    }
}

// ---- making and taking away

static void gone(struct files *f, struct node *o)              // if nobody needs it any more
{
    if (o->names || o->users) return;
    if (o->room) heap_free(f->heap, o->bytes);
    heap_free(f->heap, o);
}

void files_open(struct node *o) { o->users++; }
void files_close(struct files *f, struct node *o) { o->users--; gone(f, o); }

static int add(struct files *f, struct place *p, struct node *o)                // gives it a name
{
    if (!p->folder->names) return E_NOENT;                     // somebody has this folder open, but it was removed
    struct entry *e = heap_get(f->heap, sizeof *e + p->n), **end = &p->folder->first;
    if (!e) return E_NOSPC;
    *e = (struct entry){ .node = o, .number = p->folder->next++, .n = (uint16_t)p->n };
    memcpy(e->name, p->name, p->n);
    while (*end) end = &(*end)->next;
    *end = e;
    o->names++;
    if (o->type == FOLDER) o->up = p->folder;
    p->folder->written = p->folder->changed = o->changed = f->date();
    p->node = o;
    return 0;
}

static void drop(struct files *f, struct place *p)             // takes the name away
{
    struct entry **at = find(p->folder, p->name, p->n), *e = *at;
    struct node *o = e->node;
    *at = e->next;
    heap_free(f->heap, e);
    p->folder->written = p->folder->changed = o->changed = f->date();
    p->node = NULL;
    if (!--o->names) o->up = o;                                // somebody may have it open, and the folder above may go
    gone(f, o);
}

int files_make(struct files *f, struct place *p, enum type type, const char *target, size_t n)
{
    if (p->node) return E_EXIST;
    if (p->slash && type != FOLDER) return E_NOENT;
    struct node *o = heap_get(f->heap, sizeof *o);
    if (!o) return E_NOSPC;
    const uint64_t now = f->date();
    *o = (struct node){ .type = type, .number = ++f->numbers, .read = now, .written = now, .changed = now, .next = 3 };
    int wrong = type == LINK ? files_write(f, o, 0, target, n) : 0;
    if (!wrong) wrong = add(f, p, o);
    if (wrong) gone(f, o);
    return wrong;
}

int files_link(struct files *f, struct node *node, struct place *p)
{
    return p->node ? E_EXIST : p->slash ? E_NOENT : node->type == FOLDER ? E_PERM : add(f, p, node);
}

int files_unlink(struct files *f, struct place *p)
{
    if (!p->node) return E_NOENT;
    if (p->node->type == FOLDER) return E_ISDIR;
    if (p->slash) return E_NOTDIR;
    drop(f, p);
    return 0;
}

int files_remove(struct files *f, struct place *p)
{
    if (!p->node) return E_NOENT;
    if (p->node->type != FOLDER) return E_NOTDIR;
    if (!p->n) return E_INVAL;                                 // "." or ".."
    if (p->node->first) return E_NOTEMPTY;
    drop(f, p);
    return 0;
}

static bool below(const struct node *folder, const struct node *top)            // or the same one
{
    while (folder != top && folder != folder->up) folder = folder->up;
    return folder == top;
}

int files_rename(struct files *f, struct place *from, struct place *to)         // in the order in which Linux looks at it
{
    struct node *const o = from->node;
    if (!from->n || !to->n) return E_BUSY;
    if (!o) return E_NOENT;
    if (o->type == FOLDER && below(to->folder, o)) return E_INVAL;              // into itself
    if (to->node && below(from->folder, to->node)) return E_NOTEMPTY;
    if (o->type != FOLDER && (from->slash || to->slash)) return E_NOTDIR;
    if (to->node == o) return 0;
    if (to->node && o->type == FOLDER && to->node->type != FOLDER) return E_NOTDIR;
    if (to->node && o->type != FOLDER && to->node->type == FOLDER) return E_ISDIR;
    if (to->node && to->node->first) return E_NOTEMPTY;
    // The new name first: if there is no memory for it, nothing has happened. For a moment there are two of them, the older one in front
    struct node *const old = to->node;
    const int wrong = add(f, to, o);
    if (wrong) return wrong;
    if (old) drop(f, to);
    drop(f, from);
    to->node = o;
    return 0;
}

// ---- what is in a file

static int grow(struct files *f, struct node *o, size_t size)
{
    if (size > o->room) {                                      // half as much more, if there is so much
        size_t room = size > o->size + o->size / 2 ? size : o->size + o->size / 2;
        uint8_t *own = o->room ? o->bytes : NULL, *more = heap_change(f->heap, own, room);
        if (!more) more = heap_change(f->heap, own, room = size);
        if (!more) return E_NOSPC;
        if (!own && o->size) memcpy(more, o->bytes, o->size);  // out of the archive
        o->bytes = more, o->room = room;
    }
    if (size > o->size) memset(o->bytes + o->size, 0, size - o->size), o->size = size;
    return 0;
}

int files_write(struct files *f, struct node *o, uint64_t at, const void *from, size_t n)
{
    if (!n) return 0;
    if (at > SIZE_MAX / 4 || n > SIZE_MAX / 4) return E_FBIG;
    const size_t end = (size_t)at + n;
    const int wrong = grow(f, o, end > o->size ? end : o->size);
    if (wrong) return wrong;
    memcpy(o->bytes + at, from, n);
    o->written = o->changed = f->date();
    return 0;
}

size_t files_read(const struct node *o, uint64_t at, void *to, size_t n)
{
    if (at >= o->size) return 0;
    if (n > o->size - at) n = o->size - (size_t)at;
    if (n) memcpy(to, o->bytes + at, n);
    return n;
}

int files_size(struct files *f, struct node *o, uint64_t size)
{
    if (size > SIZE_MAX / 4) return E_FBIG;
    if (size > o->size) {
        const int wrong = grow(f, o, (size_t)size);
        if (wrong) return wrong;
    } else if (o->room && !size) {
        heap_free(f->heap, o->bytes);
        o->bytes = NULL, o->room = 0;
    }
    o->size = (size_t)size;
    o->written = o->changed = f->date();
    return 0;
}

// ---- the archive: tar, as POSIX.1-1988 has it (ustar)

static bool octal(const uint8_t *from, size_t n, uint64_t *v)
{
    size_t i = 0;
    *v = 0;
    while (i < n && from[i] == ' ') i++;
    const size_t begin = i;
    for (; i < n && from[i] >= '0' && from[i] <= '7'; i++) *v = *v << 3 | (from[i] - '0');
    return i > begin && (i == n || !from[i] || from[i] == ' ');
}

const char *files_unpack(struct files *f, const uint8_t *tar, size_t n)
{
    static const char bad[] = "the archive with the files is damaged", full[] = "there is not enough memory for the files";
    for (size_t at = 0; n - at >= 512; ) {
        const uint8_t *const h = tar + at;
        uint64_t size, sum, date;
        uint32_t adds = 0;
        for (int i = 0; i < 512; i++) adds += i >= 148 && i < 156 ? ' ' : h[i];
        if (adds == 8 * ' ') return NULL;                      // 512 zeros: the end
        if (memcmp(h + 257, "ustar", 5) || !octal(h + 148, 8, &sum) || sum != adds || !octal(h + 124, 12, &size) || !octal(h + 136, 12, &date)) return bad;
        at += 512;
        if (size > n - at) return bad;

        char path[156 + 101];
        size_t length = strnlen((const char *)h + 345, 155);
        memcpy(path, h + 345, length);
        if (length) path[length++] = '/';
        const size_t name = strnlen((const char *)h, 100);
        memcpy(path + length, h, name);
        length += name;

        const enum type type = h[156] == '5' ? FOLDER : h[156] == '2' ? LINK : PLAIN;
        if (type == PLAIN && h[156] != '0' && h[156]) return "the archive has something in it that is no file, folder or symbolic link";
        struct place p;
        for (size_t i = 1; i < length; i++)                    // the folders on the way, if they have no line of their own
            if (path[i] == '/' && !files_walk(f, f->root, path, i, KEEP, &p) && !p.node && files_make(f, &p, FOLDER, NULL, 0)) return full;
        const char *const target = (const char *)h + 157;
        if (files_walk(f, f->root, path, length, KEEP, &p) || (type != PLAIN && size) || (type == LINK && !*target)) return bad;
        if (p.node && (p.node->type != FOLDER || type != FOLDER)) return "the archive has two files with the same name";
        if (!p.node && files_make(f, &p, type, target, strnlen(target, 100))) return full;
        p.node->read = p.node->written = p.node->changed = date * 1000000000u;
        if (type == PLAIN) p.node->bytes = (uint8_t *)(uintptr_t)(tar + at), p.node->size = (size_t)size;
        const uint64_t blocks = (size + 511) & ~(uint64_t)511;
        at = blocks > n - at ? n : at + (size_t)blocks;
    }
    return NULL;
}
