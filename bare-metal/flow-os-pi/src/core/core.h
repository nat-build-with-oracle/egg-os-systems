// What the parts of the system that know nothing of the hardware offer: the picture is in flow.h, sound.h and letters.h, the rest here.
// All of it runs on any computer, and is tested there.
#ifndef CORE_H
#define CORE_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// ---- text.c: a small snprintf. Knows %% %c %s %d %u %x %f, l and z, "-", "0", width and precision; both may be "*"
int text(char *to, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));       // returns the length of what is in "to"
int text_fold(char *line, int most, const char *gap);          // more than "most" letters go on in a new line, which takes the place of a gap. Returns the lines
int text_list(char *to, size_t size, const char *fmt, va_list a);

// ---- settings.c: flow.txt on the SD card
struct recipient { char name[16], host[64], path[100]; int port; };             // a computer that writes down what we send it. No name: none
struct ssh_key { char name[32]; uint8_t key[32]; bool update; };                // whoever has the other half of it may come in. update: and bring a new system
#define SSH_KEY_HEAD "\0\0\0\x0bssh-ed25519\0\0\0 "              // what stands before the 32 bytes of such a key, with a length before each part: RFC 8709 section 4
struct settings {
    char wifi_name[33], wifi_password[65], wifi_country[3];    // no name: Wi-Fi stays off
    char name[31];                                             // of this Pi in the network: Circle takes no longer one
    int width, height, fps;                                    // of the picture; fps: at most, up to 60
    int gain;                                                  // dB
    bool voice, outward, words;                                // the look, the bars, the lines of text
    char keyboard[3];                                          // its layout, one of those that Circle has
    enum { MICROPHONE_AUTO, MICROPHONE_USB, MICROPHONE_HAT } microphone;       // auto: one in a USB socket, else the one on the pins
    enum { VOICE_OFF, VOICE_JACK, VOICE_HOME, VOICE_HAT } says;    // are answers heard, too? If it says nothing: jack, at the 3.5 mm socket; or from a loudspeaker of the home, or at the HAT. For ../claw-pi
    bool speech;                                               // write down what is said, if the card has a model for it
    struct recipient send_to[3];                               // these get every phrase, too
    struct ssh_key ssh_key[4 + 1];                             // the last one: for update_key
    int ssh_keys;                                              // so many of them. 0: no ssh
    bool usb_fast;                                             // the socket of a 3 A+: 480 Mbit/s instead of 12
    char error[120];                                           // the first thing that is wrong in the file, in words. "": nothing
};
void settings_read(struct settings *s, const char *file, size_t n);        // file NULL: there is none
bool settings_wifi(struct settings *s, const char *name, const char *file, size_t n);      // the Wi-Fi alone, from the file of somebody else. false: it names none
size_t settings_shown(const char *line, size_t n);             // how much of a line may be seen on a screen: a password not
size_t line_end(const char *at, size_t n, size_t *next);       // length of the first line, and where the next begins. LF, CR LF or CR ends it
bool number_read(const char *s, int low, int high, int *to);   // false: it is something else, or too low or high; then *to stays

// ---- console.c: the last lines that somebody wrote, and one that is being typed
enum { CONSOLE_LINES = 256, CONSOLE_COLUMNS = 160, PAGE_ROWS = 64 };
struct console {
    char line[CONSOLE_LINES][CONSOLE_COLUMNS + 1];
    uint8_t kind[CONSOLE_LINES];                               // whatever console_put got: for colours
    unsigned count;                                            // of all lines since the start, with the one that is not finished
    int column, columns;
};
void console_start(struct console *c, int columns);
void console_put(struct console *c, int kind, const char *s, size_t n);

struct editor { char line[200], old[200]; int n, escape; };    // old: the line before, for the "up" key
enum edit { EDIT_NOTHING, EDIT_CHANGED, EDIT_DONE, EDIT_STOP };
enum edit editor_key(struct editor *e, char c);                // DONE: the line is complete; the next key begins a new one

struct page { int rows; char line[PAGE_ROWS][CONSOLE_COLUMNS + 1]; uint8_t kind[PAGE_ROWS]; };
void console_page(const struct console *c, struct page *p, int rows);      // the last ones

// ---- hid.c, pointer.c: mice, tablets, touch screens and their reports
struct pointer { int w, h, x, y, buttons, wheel; unsigned moves; };        // buttons: 1 left, 2 middle, 4 right. wheel: all its steps so far
void pointer_moved(struct pointer *m, int dx, int dy, int buttons, int wheel);
void pointer_placed(struct pointer *m, int x, int max_x, int y, int max_y, int buttons, int wheel);        // x from 0 to max_x

struct hid_field { int bit, bits, count; int32_t low, high; };             // bits 0: the report has none; count: of buttons in a row
struct hid_pointer {                                           // one kind of report. A device may have several
    int report, bytes;                                         // the number in its first byte, 0: none; length of the longest of all
    enum { HID_MOUSE, HID_PEN, HID_FINGER } kind;              // a pen has a place before it touches, a finger has not
    bool absolute;                                             // it points at a place, like a tablet or a touch screen
    bool null;                                                 // a value outside of its range means "nowhere"
    struct hid_field buttons, x, y, wheel, sideways;
    struct hid_field touch;                                    // a finger or pen on the surface: counts as the left button
};
// Fills the list, and returns how many reports of this device point, click or scroll. hid_read() takes nothing with an empty one
int hid_parse(struct hid_pointer *list, int max, const uint8_t *descriptor, size_t n);
int hid_longest(const uint8_t *descriptor, size_t n);          // of all its reports, in bytes. For a device that does not point
// The volume buttons of a microphone or a keyboard: which bits of which report they are. Returns its number + 1; 0: it has none
int hid_volume(const uint8_t *descriptor, size_t n, int *up, int *down);
bool hid_read(const struct hid_pointer *p, const uint8_t *report, size_t n, struct pointer *m);            // false: not one of its reports

#ifdef __cplusplus
}
#endif
#endif
