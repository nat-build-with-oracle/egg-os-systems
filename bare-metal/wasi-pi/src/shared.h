// What the kernel (core 0) and the program's side (core 1) have together. The program's side can write all of it: the kernel believes nothing that stands here
#pragma once
#include <stdint.h>

// Where the program's side finds things. Everything else is not there. Core 1 with privileges sees the kernel (0x80000 to 0x280000) and the registers of its mailbox
// (0x40000000) through the same tables, so nothing of this may lie there: program.cpp checks it
#define SHARED_AT  0x00010000ul
#define SIDE_AT    0x00400000ul                                // the engine and WASI: side.ld
#define STACK_AT   0x08000000ul                                // the end of the stack. Below it nothing for a long way: who needs more, runs against a wall
#define STACK_ROOM (8ul << 20)
#define PROGRAM_AT 0x10000000ul                                // the .wasm, as it came
#define FILES_AT   0x20000000ul                                // the archive with its files
#define PIXELS_AT  0x50000000ul                                // the pages of the monitor
#define HEAP_AT    0x80000000ul

enum { OUT_ROOM = 1 << 16, IN_ROOM = 1 << 10, WORDS_ROOM = 4096, PATH_ROOM = 512, GET_ROOM = 1 << 16 };
enum { ERRORS = 14, OUTPUT = 15 };                             // in "out": what comes now belongs to the errors, or to the output again. A program that writes these gets a ?
enum end { END_CODE = 1, END_TRAP, END_REFUSED, END_ITSELF };  // it ended with a code; a trap; the engine does not take it; something in the runner itself

struct text_list { uint32_t n, count; char all[WORDS_ROOM]; }; // each with a 0 at its end

struct shared {
    // The kernel, before the start
    uint64_t heap_size, program_size, files_size;
    uint64_t memory_most;                                      // so many bytes of linear memory may it have
    uint8_t chance[32];                                        // from the generator of the chip
    uint32_t has_files;
    uint32_t width, height, pitch, pages;                      // of the monitor. No pages: there is none
    struct text_list arguments, environment;

    // The kernel, at any time. Each piece on lines of the cache of its own
    __attribute__((aligned(64))) volatile uint64_t date;                       // ns from 1970 to the start of the counter. 0: nobody knows
    volatile uint32_t in_put, in_ended;
    volatile uint32_t out_got;
    volatile uint32_t button;                                  // bit 0: it is down. Above: how often it was pressed since the start of the board
    volatile uint64_t turn_from, turn_length;                  // of the monitor, in ns: when a turn began, and how long each takes
    volatile uint64_t shown_at;                                // the last picture is on the monitor from this moment on
    volatile uint32_t shown;                                   // and this is what "show" said of it
    volatile uint32_t get_done;                                // the number of the last request that has its answer
    volatile uint32_t get_error, get_status, get_size;         // an error by its number in WASI; that of HTTP; bytes in get_bytes
    char in[IN_ROOM];

    // The program's side
    __attribute__((aligned(64))) volatile uint64_t calls;                      // for the outside, so far. Nothing new for a long time: it may hang
    volatile uint32_t in_got, out_put;
    volatile uint32_t show;                                    // this page, please; above bit 8 the number of the picture
    volatile uint32_t get;                                     // the number of the request: another one than get_done is a new one
    char get_path[PATH_ROOM];
    volatile uint32_t end, code;
    volatile uint64_t memory, heap_most;                       // for the report: linear memory, and all together
    char why[200];
    char out[OUT_ROOM];
    char get_bytes[GET_ROOM];                                  // the kernel writes here, too: the answer
};
