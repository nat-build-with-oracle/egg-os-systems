// The upgrade of the card by the loader itself, without a board: what card.c has worked out gets written, and then nobody leaves before the card starts again. test/card.c cuts
// the power at each sector, and spoils what it likes
#pragma once
#include "card.h"
#ifdef __cplusplus
extern "C" {
#endif

struct card_hands {
    void (*whose)(void *with, uint32_t id[4]);                 // the number that the maker has given the card in the slot (CID), as the driver knows it since its last question
    bool (*flush)(void *with);
    void (*tell)(const char *what);
    void (*wait)(bool danger);                                 // between two tries to mend. danger: as it is now, the card may not start
};
// Makes the writes of the plan. Before the first one it reads all of the first partition that is in use, twice, and keeps it. Afterwards each sector of that has to be what it was, or
// what the plan says; what is not gets written again until it is, however long that takes. NULL: done. Else what went wrong; the card starts with the old loader then
const char *card_work(struct card_plan *p, const struct card_wish *wish, const struct card_hands *hands);
const char *card_line(const struct card_plan *p, int i, char *to, size_t size);  // write i, for a person

// The orders for this, as text over UDP like those of door.h:   net-boot-pi upgrade 1 / do WHAT / to ADDRESS / number HEX / signature HEX
// WHAT: look | look PORT SHA256 (with claw.txt, from the port of the one who asks) | try LIST | go LIST
enum card_what { LOOK, TRY, GO };
struct card_order { enum card_what what; bool claw; unsigned port; uint8_t sum[32]; };
bool card_is_order(const char *text, size_t n);
const char *card_order_read(struct order *o, struct card_order *c, const char *text, size_t n);     // as order_read(): the signature still has to be checked
#ifdef __cplusplus
}
#endif
