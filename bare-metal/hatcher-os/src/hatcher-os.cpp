// Hatcher OS: what is said to pi/ID/say stands on the monitor, and goes back as pi/ID/echo. The button of the HAT goes to pi/ID/button
#include "base.h"
#include <string.h>

APP("hatcher-os")

static char said[2 * COLUMNS + 1], out[COLUMNS + 1];           // the last ones
static unsigned messages, pressed;
static uint32_t at;

void app_start(void) { }
void app_turn(void) { }

bool app_heard(const char *topic, const char *text_of, size_t n, size_t whole)
{
    if (strcmp(topic, "say")) return false;
    messages++, at = now() | 1;
    letters(said, sizeof said, text_of, n);
    text(out, sizeof out, "%s", broker_event("echo", true, text_of, n) ? "the same back, to echo" : "NOTHING: too much waits");
    return true;
}

void app_button(bool down)
{
    char words[20];
    pressed += down;
    const size_t n = (size_t)text(words, sizeof words, "%s %u", down ? "down" : "up", pressed);
    const bool sent = broker_event("button", true, words, n);
    text(out, sizeof out, "button %s%s", words, sent ? "" : ": NOT SENT, no connection");
    say("button %s%s", words, sent ? "" : ", not sent");
}

void app_picture(void)
{
    screen(APP_ROW, 0, 11, messages ? BLUE : GREY, "IN");
    if (messages) screen(APP_ROW, 11, COLUMNS, GREY, "message %u, %u s ago", messages, ago(at) / 1000);
    else screen(APP_ROW, 11, COLUMNS, GREY, "nothing yet");
    screen(APP_ROW + 1, 0, COLUMNS, WHITE, "%s", said);
    screen(APP_ROW + 2, 0, COLUMNS, WHITE, "%s", strlen(said) > COLUMNS ? said + COLUMNS : "");
    screen(APP_ROW + 3, 0, 11, *out ? BLUE : GREY, "OUT");
    screen(APP_ROW + 3, 11, COLUMNS, *out ? WHITE : GREY, "%s", *out ? out : "nothing yet: press the button");
}
