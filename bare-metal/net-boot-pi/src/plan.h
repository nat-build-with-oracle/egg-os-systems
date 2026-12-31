// What stands in boot.txt and in a plan: text that somebody else has written. It knows no board, so test/plan.c tries it on any computer.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { PLAN_LONGEST = 4096, WORDS_LONGEST = 1024, NAME_LONGEST = 24, HOST_LONGEST = 64, VERSION_LONGEST = 32, WIFI_NAME_LONGEST = 32, WIFI_PASSWORD_LONGEST = 63, PORT = 6480 };

struct settings {                                              // boot.txt
    char host[HOST_LONGEST + 1];                               // an address, or a name that the network knows
    unsigned port;
    char system[NAME_LONGEST + 1];
    bool keep;                                                 // on the card, if it has a place for that
    bool slow_usb;                                             // 12 Mbit/s, for an adapter that does not work at 480
    bool has_key;
    uint8_t key[32];                                           // Ed25519: who may sign a plan
    char wifi_name[WIFI_NAME_LONGEST + 1];                     // any characters. Empty: not said
    char wifi_password[WIFI_PASSWORD_LONGEST + 1];             // empty: an open network
    char wifi_country[3];
    char wrong[100];                                           // the first line that cannot be meant so, or "". Never a word of what stands behind the =
};
void settings_read(struct settings *s, const char *text, size_t n);

enum { KERNEL, TREE, ROOT, PIECES };
extern const char *const piece_name[PIECES];
struct piece { uint32_t size; uint8_t sum[32]; };              // size 0: there is none

struct plan {
    char system[NAME_LONGEST + 1];
    char version[VERSION_LONGEST + 1];                         // "": not said
    bool linux_system;                                         // or a program of its own, as Circle makes them
    bool watchdog;                                             // the system stops it or feeds it, so it may run from the start on
    struct piece piece[PIECES];
    char words[WORDS_LONGEST + 1];                             // for the kernel of Linux
    size_t is_signed;                                          // so many bytes of the text are what the signature is for. 0: there is none
    uint8_t signature[64];
};
const char *plan_read(struct plan *p, const char *text, size_t n);             // NULL, or what is wrong with it
bool plan_on_trial(const struct plan *p);                      // a Linux with claw.try=SECONDS among its words restarts by itself after that time

bool hex_read(uint8_t *to, size_t n, const char *from, size_t length);

// The device tree of a Linux: puts values into places that tools/pack.py has made for them. NULL, or what is wrong
struct tree_values { uint32_t memory, root_from, root_to; const char *words; };
const char *tree_fill(uint8_t *tree, size_t n, const struct tree_values *v);

#ifdef __cplusplus
}
#endif
