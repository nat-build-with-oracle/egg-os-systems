// What the loader and a system that it has started share: the note that the loader leaves in the memory, the mark "forgotten" on the card, and the orders that come over the
// network. It knows no board, so test/kept.c tries it on any computer. A system takes door.h, door.c and door-task.h along, as ../../claw-pi does.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// ---- the place on the card: a partition of its own, of the type for data without a file system. Nothing is ever written outside of it.
//   0 and 1 MB: the mark, twice. From 4 MB on two slots of 132 MB, see kept.h

enum { SECTOR = 512, KEEP_TYPE = 0xda, MARK_AT = 0, MARK_AGAIN = 2048, KEEP_SECTORS = 268 * 2048 };

struct keep_card {
    void *with;
    bool (*read)(void *with, uint32_t sector, void *to, uint32_t n);             // of the whole card. n: sectors
    bool (*write)(void *with, uint32_t sector, const void *from, uint32_t n);
    uint32_t first;                                            // where the partition begins. 0: there is none
};
bool keep_find(struct keep_card *c, uint64_t card_sectors);    // looks into the MBR
bool keep_read(const struct keep_card *c, uint32_t sector, void *to, uint32_t n);                  // these two count from the partition, and never leave it
bool keep_write(const struct keep_card *c, uint32_t sector, const void *from, uint32_t n);

struct keep_mark {
    uint8_t id[8];                                             // what is in a slot counts only with the same one: a card that was written anew has nothing in it
    uint32_t forgotten;                                        // everything up to this number
    uint32_t times;                                            // so many marks were written
};
bool keep_mark_read(const struct keep_card *c, struct keep_mark *m);              // false: there is none
bool keep_mark_new(const struct keep_card *c, const uint8_t id[8]);
bool keep_forget(const struct keep_card *c, uint32_t number);  // true: it is on the card, and was read back. A power cut leaves the mark before it

// ---- the note, for the system that starts: beside the mark of arrived.h

#define NOTE_AT 0x61100
struct note {
    char what[8];                                              // "NETNOTE"
    uint32_t first, number;                                    // the partition, or 0; the newest number on it: what a factory reset forgets
    uint8_t key[32], sum[32];                                  // who may give orders; SHA-256 of the kernel
    uint8_t has_key, from_card, kept;
    char system[25], version[33];
    uint32_t check;
};
void note_close(struct note *n);
bool note_good(const struct note *n);                          // false: nobody has left one. A memory without power has anything in it

// ---- the orders: UDP, text

enum { DOOR_PORT = 6481, ORDER_LONGEST = 400, NUMBER = 16 };
enum what { STATUS, REBOOT, FACTORY_RESET };
struct order {
    enum what what;
    uint8_t to[4], number[NUMBER];                             // the address that the sender means; the number that the Pi has given out
    size_t is_signed;                                          // so many bytes are what the signature is for
    uint8_t signature[64];
};
const char *order_read(struct order *o, const char *text, size_t n);              // NULL, or what is wrong. The signature still has to be checked

// The numbers that are out. Each counts once, and for 30 s
struct numbers { struct { uint8_t number[NUMBER]; uint32_t since; bool out; } all[8]; unsigned next; };
void number_out(struct numbers *all, const uint8_t number[NUMBER], uint32_t now);
bool number_known(const struct numbers *all, const uint8_t number[NUMBER], uint32_t now);
void number_used(struct numbers *all, const uint8_t number[NUMBER]);

#ifdef __cplusplus
}
#endif
