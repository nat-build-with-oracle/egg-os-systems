// What the core (door.c, monitor.c) wants from the system below it: src/linux with Linux, src/bare without
#ifndef HOST_H
#define HOST_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct wire;                                                   // a TCP connection
struct wire *wire_to_browser(void);                            // NULL: nobody listens there
long wire_read(struct wire *w, void *to, size_t most, int ms); // bytes; 0: the other side is done; -1: broken; -2: nothing came in ms
bool wire_write(struct wire *w, const void *from, size_t n);   // all of it
bool wire_gone(struct wire *w);                                // the other side has closed it. Does not wait
void wire_close(struct wire *w);

int64_t now_ms(void);
void pause_ms(int ms);                                         // lets the others work
int free_mb(void);                                             // memory that a program could still get
void say(const char *format, ...) __attribute__((format(printf, 1, 2)));       // a line for the log

#ifdef __cplusplus
}
#endif
#endif
