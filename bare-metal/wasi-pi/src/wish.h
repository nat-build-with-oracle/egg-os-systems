// What the server says about a program: text that somebody else has written. tools/program.py writes it, and README.md explains the lines
#pragma once
#include "shared.h"
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { WISH_LONGEST = 8192, WISH_NAME = 24, WISH_HOSTS = 4, WISH_HOST = 72 };
struct sum_of { uint32_t size; uint8_t sum[32]; };
struct wish {
    char system[WISH_NAME + 1], name[WISH_NAME + 1];           // for whom it is, and what the program is called
    struct sum_of program, files;
    bool has_files;                                            // it finds a folder /, even an empty one
    struct text_list arguments, environment;                   // the first argument is the name
    unsigned memory, seconds, silence;                         // see program.h
    char host[WISH_HOSTS][WISH_HOST + 1];                      // HOST:PORT that it may ask for something. Nobody else
    int hosts;
    size_t is_signed;                                          // so many bytes of the text are what the signature is for. 0: there is none
    uint8_t signature[64];
};
const char *wish_read(struct wish *w, const char *text, size_t n);             // NULL, or what is wrong with it

// What the program asks the network for: "/path" is for the server that it came from, "http://HOST:PORT/path" for one of those that it may ask
enum ask { ASK_HOME, ASK_OTHER, ASK_NOT_ALLOWED, ASK_NONSENSE };
enum ask wish_ask(const struct wish *w, const char *address, char host[WISH_HOST + 1], unsigned *port, const char **path);
#ifdef __cplusplus
}
#endif
