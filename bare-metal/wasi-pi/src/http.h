// The head of an answer from a server: text that somebody else has written
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
struct http {
    int status;                                                // 200: good
    int64_t length;                                            // of what comes behind the head; -1: not said
    uint64_t date;                                             // seconds since 1970; 0: not said
};
size_t http_end(const char *from, size_t n);                   // so long is the head, with its empty line. 0: it is not complete yet
bool http_read(struct http *h, const char *head, size_t n);    // false: that is no HTTP
#ifdef __cplusplus
}
#endif
