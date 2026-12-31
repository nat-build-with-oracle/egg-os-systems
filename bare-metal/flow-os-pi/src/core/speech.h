// A phrase for a computer that writes down what was said: the bytes of the request, in the form that OpenAI made common and many servers
// know (POST /v1/audio/transcriptions), and the text out of the answer. There is no network in here: the caller sends and receives. The
// answer comes from a stranger. Whatever it is, the result is a clean text or an error.
#ifndef SPEECH_H
#define SPEECH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct speech_request { char head[800]; const int16_t *sound; size_t head_n, sound_n, n; };            // n: bytes of all of it

// sound: 16000 samples a second, one channel; it stays where it is until everything is sent. model: which one, if the server has several.
// false: one of the names is too long, or has a character that does not belong there
bool speech_ask(struct speech_request *r, const char *host, int port, const char *path, const char *model,
                const int16_t *sound, int samples);
// What comes after the first "sent" bytes: *from is where it lies, the result how much of it lies there in one piece. 0: that was all
size_t speech_bytes(const struct speech_request *r, size_t sent, const void **from);

enum speech_state { SPEECH_WAITS, SPEECH_TEXT, SPEECH_WRONG };
struct speech_answer {
    // UTF-8, with a 0 at its end: what was said. WRONG: why, in the words of the server
    char *text;
    // its length. No control characters, no blanks at its ends, never two in a row
    size_t n;
    int status;                                                // of HTTP. 200 is good, 0: there was none
    const char *wrong;                                         // why there is no text

    // nobody but speech.c looks at the rest
    enum speech_state state;
    char line[64], key[8];
    size_t size, total, left;
    uint64_t lists;
    uint32_t code, high;
    unsigned char part, form, string, taken, depth, digits, bytes, low, top, line_n, key_n, chunked, sized, found, full, blank;
};
// text: room for the result, which is cut to whole characters if it does not fit
void speech_listen(struct speech_answer *a, char *text, size_t size);
// The next bytes that came. Anything but WAITS is the result: hang up. The caller has the clock, and gives up when it takes too long
enum speech_state speech_read(struct speech_answer *a, const void *bytes, size_t n);
// no more will come: the server has hung up, or the time is over. Never WAITS
enum speech_state speech_end(struct speech_answer *a);

#ifdef __cplusplus
}
#endif
#endif
