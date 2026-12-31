// WASI preview 1: what an ordinary program for wasm32-wasip1 asks of the system around it. It knows no board and no engine: test/ tries it on any computer
#pragma once
#include "files.h"
#ifdef __cplusplus
extern "C" {
#endif

struct words { const char *all; size_t n; unsigned count; };   // texts one behind the other, each with a 0 at its end

struct wasi {
    struct heap *heap;
    struct files files;
    struct words arguments, environment;                       // the first argument is the name of the program
    uint8_t *memory;                                           // of the program, during a call
    size_t size;
    struct open *open;                                         // by their numbers
    unsigned opens;
    uint32_t code;                                             // from proc_exit
    uint64_t began, waited;                                    // ns
};
int wasi_begin(struct wasi *w, struct heap *heap);             // standard input, output and errors. 0, or an error. Leaves only memory and size as they are
int wasi_folder(struct wasi *w, struct node *folder, const char *name);         // the program finds it open, under this name

// All functions of preview 1. The type: what comes back, and the arguments. i 32 bits, I 64 bits, v nothing
#define WASI_MODULE "wasi_snapshot_preview1"
#define WASI_FUNCTIONS(F) \
    F(args_get, "i(ii)") F(args_sizes_get, "i(ii)") F(environ_get, "i(ii)") F(environ_sizes_get, "i(ii)") F(clock_res_get, "i(ii)") F(clock_time_get, "i(iIi)") \
    F(fd_advise, "i(iIIi)") F(fd_allocate, "i(iII)") F(fd_close, "i(i)") F(fd_datasync, "i(i)") F(fd_fdstat_get, "i(ii)") F(fd_fdstat_set_flags, "i(ii)") \
    F(fd_fdstat_set_rights, "i(iII)") F(fd_filestat_get, "i(ii)") F(fd_filestat_set_size, "i(iI)") F(fd_filestat_set_times, "i(iIIi)") F(fd_pread, "i(iiiIi)") \
    F(fd_prestat_get, "i(ii)") F(fd_prestat_dir_name, "i(iii)") F(fd_pwrite, "i(iiiIi)") F(fd_read, "i(iiii)") F(fd_readdir, "i(iiiIi)") F(fd_renumber, "i(ii)") \
    F(fd_seek, "i(iIii)") F(fd_sync, "i(i)") F(fd_tell, "i(ii)") F(fd_write, "i(iiii)") F(path_create_directory, "i(iii)") F(path_filestat_get, "i(iiiii)") \
    F(path_filestat_set_times, "i(iiiiIIi)") F(path_link, "i(iiiiiii)") F(path_open, "i(iiiiiIIii)") F(path_readlink, "i(iiiiii)") F(path_remove_directory, "i(iii)") \
    F(path_rename, "i(iiiiii)") F(path_symlink, "i(iiiii)") F(path_unlink_file, "i(iii)") F(poll_oneoff, "i(iiii)") F(proc_exit, "v(i)") F(proc_raise, "i(i)") \
    F(random_get, "i(ii)") F(sched_yield, "i()") F(sock_accept, "i(iii)") F(sock_recv, "i(iiiiii)") F(sock_send, "i(iiiii)") F(sock_shutdown, "i(ii)")
struct function { const char *type; int (*call)(struct wasi *w, const uint64_t *a); };
extern const struct function wasi_functions[];                 // in this order
enum { WASI_EXIT = -1 };                                       // instead of an error: the program wants to end, with w->code

// What the board does for it, or a test
void outside_write(int stream, const char *from, size_t n);    // 1: output, 2: errors
size_t outside_read(char *to, size_t n);                       // of the input, what is there now
int64_t outside_waiting(void);                                 // so many bytes of input are there. -1: it is at its end
void outside_wait(uint64_t until);                             // for new input, but not longer than this moment. It may come back too early
uint64_t outside_now(void);                                    // ns since the start of the board
uint64_t outside_date(void);                                   // ns since 1970
uint64_t outside_tick(void);                                   // ns from one value of outside_now to the next one
void outside_random(void *to, size_t n);

#ifdef __cplusplus
}
#endif
