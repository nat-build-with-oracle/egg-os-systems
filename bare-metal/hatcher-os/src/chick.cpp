// The chick: an egg that hatches when the button of the HAT is pressed. The second app, so that one order over MQTT can bring another one. What is said to pi/ID/say, the chick says
#include "base.h"
#include <string.h>

#if LAB == 2                                                   // for ./prove: it never finds the broker
APP("deaf")
#elif LAB == 3                                                 // it falls over a few seconds after it has reported
APP("falls")
#else
APP("chick")
#endif

static bool out;
static unsigned hatched;
static char word[COLUMNS - 11 + 1];

void app_start(void) { }

void app_turn(void)
{
#if LAB == 3
    if (broker.times && ago(broker.since) > 5000) *(volatile u32 *)~7ul = 0;
#endif
}

void app_button(bool down)
{
    if (!down) return;
    out = !out, hatched += out;
    char words[40];
    const size_t n = (size_t)text(words, sizeof words, "%s, %u so far", out ? "it has hatched" : "a new egg", hatched);
    broker_event("egg", true, words, n);
    say("%s", words);
}

bool app_heard(const char *topic, const char *text_of, size_t n, size_t whole)
{
    if (strcmp(topic, "say")) return false;
    letters(word, sizeof word, text_of, n);
    broker_event("echo", true, text_of, n);
    return true;
}

void app_picture(void)
{
    static const char *const egg[APP_ROWS] = { "   .--.", "  /    \\", " |      |", "  `.__.'" }, *const chick[APP_ROWS] = { "    __", "  <(o )___", "   ( ._> /", "    `---'" };
    for (int i = 0; i < APP_ROWS; i++) screen(APP_ROW + i, 0, 11, out ? TITLE : WHITE, "%s", (out ? chick : egg)[i]);
    screen(APP_ROW, 11, COLUMNS, WHITE, "%s", out ? "It has hatched" : "An egg. Press the button");
    screen(APP_ROW + 1, 11, COLUMNS, GREY, "%u so far", hatched);
    screen(APP_ROW + 2, 11, COLUMNS, WHITE, "%s", "");
    screen(APP_ROW + 3, 11, COLUMNS, BLUE, "%s", word);
}
