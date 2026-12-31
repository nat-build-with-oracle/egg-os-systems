// A file system in the memory: folders, files, symbolic links and hard links. It begins empty or with what came in an archive, and is gone with the program.
// Numbers that a function gives back are errors as WASI has them. 0: it worked
#pragma once
#include "heap.h"
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum error {                                                   // of WASI preview 1: those that are used here
    E_AGAIN = 6, E_BADF = 8, E_BUSY = 10, E_EXIST = 20, E_FAULT = 21, E_FBIG = 22, E_ILSEQ = 25, E_INVAL = 28, E_ISDIR = 31, E_LOOP = 32, E_MFILE = 33, E_NAMETOOLONG = 37,
    E_NOENT = 44, E_NOMEM = 48, E_NOSPC = 51, E_NOSYS = 52, E_NOTDIR = 54, E_NOTEMPTY = 55, E_NOTSOCK = 57, E_PERM = 63, E_SPIPE = 70, E_NOTCAPABLE = 76
};
enum type { STREAM = 2, FOLDER = 3, PLAIN = 4, LINK = 7 };     // also WASI's
enum { NAME_MOST = 255, PATH_MOST = 4096, LINKS_MOST = 40 };

struct entry;
struct node {
    enum type type;
    uint32_t names, users;                                     // hard links; and who has it open. It goes when there is neither
    uint64_t number, read, written, changed;                   // times in ns since 1970
    uint8_t *bytes;                                            // of a file, or where a link leads to
    size_t size, room;                                         // room 0: the bytes belong to the archive, and are only for reading
    struct entry *first;                                       // of a folder, in the order in which they came
    uint64_t next;                                             // the number for the next entry. They never come again: who reads a folder goes on behind the last one he has
    struct node *up;                                           // of a folder
};
struct entry { struct entry *next; struct node *node; uint64_t number; uint16_t n; char name[]; };

struct files {
    struct heap *heap;
    struct node *root;
    uint64_t numbers;
    uint64_t (*date)(void);
};
int files_begin(struct files *f, struct heap *heap, uint64_t (*date)(void));
const char *files_unpack(struct files *f, const uint8_t *tar, size_t n);        // NULL, or what is wrong with it. The archive has to stay where it is

struct place {                                                 // where a path leads to
    struct node *folder, *node;                                // node: what is there, or NULL
    bool slash;                                                // there was a / at the end: it has to be a folder
    size_t n;                                                  // of the name in this folder. 0: the path means the folder itself, like "." or "a/.."
    char name[NAME_MOST];
};
// A link at the end of the path is meant itself; only if no / stands behind it; or stands for where it leads to. MAKE: the same, but a file is wanted, so no / may stand there
enum follow { KEEP, KEEP_NO_SLASH, FOLLOW, MAKE };
// Never leaves "from", neither by .. nor through a link
int files_walk(struct files *f, struct node *from, const char *path, size_t n, enum follow follow, struct place *p);

int files_make(struct files *f, struct place *p, enum type type, const char *target, size_t n);     // where nothing is. target: only for a link
int files_link(struct files *f, struct node *node, struct place *p);
int files_unlink(struct files *f, struct place *p);            // anything but a folder
int files_remove(struct files *f, struct place *p);            // a folder that is empty
int files_rename(struct files *f, struct place *from, struct place *to);
int files_write(struct files *f, struct node *o, uint64_t at, const void *from, size_t n);
size_t files_read(const struct node *o, uint64_t at, void *to, size_t n);
int files_size(struct files *f, struct node *o, uint64_t size);
void files_open(struct node *o);
void files_close(struct files *f, struct node *o);

#ifdef __cplusplus
}
#endif
