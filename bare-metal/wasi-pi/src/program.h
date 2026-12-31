// The life of a program, as the kernel sees it: gives it memory, starts it on core 1, takes its text, and ends it if it has to be
#pragma once
#include "shared.h"
#include <stdbool.h>
#include <stddef.h>

struct program {                                               // what somebody wants to run
    char name[25];
    const uint8_t *wasm, *files;
    size_t wasm_size, files_size;                              // files NULL: it gets no folder at all
    struct text_list arguments, environment;
    unsigned memory;                                           // MB of linear memory, at most
    unsigned seconds, silence;                                 // it may run so long, in all; and so long without a call to the outside. 0: for ever
};

struct result {
    bool good;                                                 // it ended by itself: with this code
    unsigned code;
    char why[200];                                             // if not: for a person
    unsigned ms, waited;                                       // from its start to its end
    uint64_t memory, most;                                     // bytes: of its linear memory; and all that it and the engine had at one moment
};

bool program_make(void);                                       // once: memory for all programs, and core 1. false: core 1 does not answer
char *program_room(int which, size_t *n);                      // 0 or 1: two places for a program and its files. One of them runs while the other one is loaded
size_t program_heap(void);                                     // so many bytes are there for one program and its engine
void program_start(const struct program *p);
bool program_runs(void);
uint32_t program_since(void);                                  // ms since its start
unsigned program_number(void);                                 // of the one that was started last. So somebody who has waited sees whether it is still the same
bool program_serve(struct result *r);                          // has to be called all the time. true: it has just ended, and this is how
void program_stop(const char *why);
void program_input(const char *from, size_t n);                // for its standard input. What does not fit is lost
void program_input_ends(void);
extern struct shared *program_page;

void program_says(bool errors, const char *from, size_t n);    // the monitor and the serial port have it
