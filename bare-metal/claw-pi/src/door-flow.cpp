// Orders over the network for the boot loader: restart, and factory reset (../../net-boot-pi/src/door.h). patches/door.patch puts this at the end of card.cpp, because it needs
// the card in the socket, which belongs to the loader: of that one only the mark "forgotten" gets written, one sector in the loader's own partition.
// Without a note of the loader in the memory there is no door: then this system came from its own card.
#include "door-task.h"
#include "door.c"
#include <circle/synchronize.h>

static struct note door_note;
static struct keep_card door_place;

static int door_state(char *to, size_t size)
{
    const uint8_t *s = door_note.sum;
    return text(to, size, "state running\nsystem %s\nversion %s\nfrom %s\nkept %s\nchecksum %02x%02x%02x%02x\n", door_note.system, *door_note.version ? door_note.version : "-",
                door_note.from_card ? "card" : "server", door_note.kept ? "yes" : "no", s[0], s[1], s[2], s[3]);
}

static const char *door_forget(void)
{
    if (!door_note.first) return NULL;                         // nothing is ever kept there: a restart asks the server anyway
    door_place = { card, door_card_read, door_card_write, 0 };
    if (!keep_find(&door_place, card->GetSize() / SECTOR) || door_place.first != door_note.first) return "the card in the socket is not the one of the start";
    struct keep_mark m;
    if (!door_note.kept && !keep_mark_read(&door_place, &m)) return NULL;
    return keep_forget(&door_place, door_note.number) ? NULL : "the card does not take it, nothing is forgotten";
}

void door_start(CNetSubSystem *net)
{
    static struct door_host host;
    static bool looked;
    if (!looked) {
        looked = true;
        memcpy(&door_note, (const void *)NOTE_AT, sizeof door_note);
        memset((void *)NOTE_AT, 0, sizeof door_note);          // memory can outlive a restart, and then it may be wrong
        CleanAndInvalidateDataCacheRange(NOTE_AT, sizeof door_note);
        if (!note_good(&door_note) || !card_along || !card) memset(&door_note, 0, sizeof door_note);
        else say("door: the loader has started this system from the %s", door_note.from_card ? "card" : "server");
        host = { (bool)door_note.has_key, { }, door_state, door_forget, restart };
        memcpy(host.key, door_note.key, sizeof host.key);
    }
    if (*door_note.system) new Door(net, &host);
}
