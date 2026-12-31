// The card of net-boot-pi gets a newer loader and the place where it keeps a system: the part that knows the card. Nothing of Linux is in it, so a test can cut the power at each write.
// First all writes are worked out in the memory, card_plan(). Then card_do() makes these and no others
#pragma once
#include "door.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { CARD_PART = 8192, CARD_PART_N = 122880, CARD_KEEP = 131072, CARD_KEEP_N = 548864, CARD_EMPTY = 4096 };       // sectors
enum card_step { FILES = 1, CHAINS, EMPTY, MBR, SWITCH };
struct card_write { enum card_step step; uint32_t at, n; const uint8_t *data; };
struct card_plan {
    struct keep_card *card;
    struct card_write write[12];
    const struct card_write *broken;                           // MBR or SWITCH: neither the new nor the old sector holds. Nobody may restart now
    int n;                                                     // 0: nothing to do
    bool tried;                                                // kernel8.new is there, whole: what "once" has written
    bool has_loader, has_place, wrote;                         // the new loader, the partition; anything was written
    uint8_t sum[32], old_mbr[SECTOR], old_root[SECTOR];        // sum: of the whole list, with what gets written
    struct { uint32_t line, first, size; uint8_t sum[32]; bool closed; } file[64];       // what is there now, and has to be the same afterwards. closed: boot.txt, whose content nobody reads
    int files;
};
struct card_wish {
    const uint8_t *loader, *claw;                              // claw: NULL, or claw.txt
    uint32_t loader_n, claw_n, sectors;                        // sectors: of the whole card
    bool once;                                                 // only kernel8.new and tryboot.txt, for one start by the firmware (tryboot). kernel8.img and the MBR stay
    uint8_t loader_sum[32], old_sum[32];                       // the only two that kernel8.img may be
};
const char *card_plan(struct card_plan *p, struct keep_card *c, const struct card_wish *wish);     // NULL, or why not. It only reads
bool card_mend(struct card_plan *p, bool (*flush)(void *with));                   // the old sector once more. true: it stands on the card, and the card starts
const char *card_do(struct card_plan *p, const struct card_wish *wish, bool (*flush)(void *with), void (*tell)(const char *done));
#ifdef __cplusplus
}
#endif
