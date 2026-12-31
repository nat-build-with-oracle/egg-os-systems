// The part of the viewer that does not know on what machine it runs: no operating system, no Circle, no hardware. The same files are
// compiled for the bare Pi and for any computer, where test/ runs them under the sanitizers and a fuzzer.
//
// From the outside it uses only: memcpy memmove memset memcmp strlen strcmp strncmp strcasecmp strncasecmp strchr, malloc calloc free,
// and zlib's inflate. No printf (text() below), no files, no clock, no threads, no global state that changes.
#pragma once
#include "desktop.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---- settings.c: vnc.txt from the SD card. The same file works with the version of this project that runs on Linux.

struct settings {
    char server[128];               // name or address; "find" looks for one on the network, "find NAME" for that one: always written like
                                    // this here, however it was typed
    int port;
    bool view_only, stats;
    char user[64], password[64];
    bool fixed;                     // a fixed address for this Pi, and not one from DHCP
    uint8_t address[4], mask[4], gateway[4], dns[4];       // gateway and dns: 0.0.0.0 when they are not given
    int width, height;              // of the monitor; 0: its own choice
    int rotate;                     // the picture on it is turned to the right by 0, 90, 180 or 270 degrees; -1: by 90 if it is higher than wide
    char keyboard[64];              // "us", or two of them like "us,th"
    bool desktop;                   // the desktop stays until somebody asks for the picture
#ifdef WIFI                         // the program for a Pi without a network port. Its other core files are the same
    char wifi[33], wifi_password[65], wifi_country[3];     // empty wifi: nobody has filled it in. The password: 8 to 63 characters, or the
                                    // key itself as 64 hexadecimal digits. The country: two capital letters
    bool start;                     // was filled in, but this version does not have it: the waiting screen and the log say so
#else
    bool wifi, start;               // were filled in, but this version has neither: the waiting screen and the log say so
#endif
    bool idle_dns;                  // dns was filled in, but with DHCP the network names its own: they say that, too
    char error[200];                // the first thing in the file that makes no sense, in words for the screen; empty: all is well
};
void settings_read(struct settings *s, const char *file, size_t size);          // file NULL: there is none on the card

// ---- auth.c: how a VNC server checks a password

void vnc_response(const char *password, const uint8_t challenge[16], uint8_t response[16]);     // security type 2
// Security type 30, the account of a Mac. "size" is the length of the server's numbers in bytes: 128 today; 64 to 512 is taken, but 512
// take a Pi more than a second. secret: "size" random bytes. login: 128 bytes to send, then "size" bytes of our public key; they must
// not overlap what goes in. Names and passwords end after 63 characters. false: these numbers are no key exchange.
bool apple_response(const char *user, const char *password, const uint8_t generator[2], const uint8_t *prime, const uint8_t *server_key,
                    size_t size, const uint8_t *secret, uint8_t login[128], uint8_t *public_key);
// The pieces, for the tests
void md5(const void *data, size_t n, uint8_t digest[16]);
void des_encrypt(const uint8_t key[8], const uint8_t in[8], uint8_t out[8]);
void aes128_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);
bool power_mod(uint8_t *result, const uint8_t *base, const uint8_t *exponent, const uint8_t *modulus, size_t size);    // big-endian

// ---- rfb.c, zrle.c: the client's side of VNC (RFC 6143)

struct rfb_host {                   // what it needs from the program around it
    void *ctx;
    bool (*read)(void *ctx, void *to, size_t n);           // exactly n bytes, however long it takes; false: the connection is over
    bool (*write)(void *ctx, const void *from, size_t n);  // one whole message at a time
    void (*random)(void *ctx, void *to, size_t n);
    uint32_t *(*size)(void *ctx, int w, int h);            // the remote screen has this size, now or from now on: memory for w * h
                                                           // pixels 0x00RRGGBB, all 0; or NULL: too large. The old memory is not used again
    void (*drawn)(void *ctx, struct rect r);               // these pixels are new; at most 64 rows at a time
    void (*updated)(void *ctx);                            // the end of one answer of the server
};
struct rfb {
    const struct rfb_host *host;
    int w, h;                       // of the remote screen
    uint32_t *px;
    char name[80];                  // what the server calls itself: printable, cut when it is long
    bool ready;                     // logged in: keys and the mouse may be sent
    bool refused;                   // it wanted a password, and there was none or it was wrong: do not try again at once
    bool answered;                  // ... and it said so itself: that is no server that only fell silent
    char error[160];                // why it ended, in words for the screen; empty when host->read or write gave up
    struct zrle *zrle;
};
bool rfb_start(struct rfb *r, const struct rfb_host *host, const char *user, const char *password);     // logs in, asks for the whole picture
bool rfb_message(struct rfb *r);                           // the next message of the server; false: it is over, see error
bool rfb_ask(struct rfb *r, bool only_changes, struct rect area);
bool rfb_key(struct rfb *r, uint32_t keysym, bool down);
bool rfb_pointer(struct rfb *r, int x, int y, int buttons);
void rfb_end(struct rfb *r);        // gives its memory back; px belongs to the host

struct zrle *zrle_new(void);        // one for each connection: its zlib stream goes on from picture to picture
void zrle_free(struct zrle *z);
// Reads one rectangle: 4 bytes of length and the data. px: the whole remote screen, w pixels wide; r lies inside it.
// false: host->read gave up (*why stays empty), or the data make no sense
bool zrle_draw(struct zrle *z, const struct rfb_host *host, uint32_t *px, int w, struct rect r, const char **why);

// ---- scale.c: the remote picture in the size of the monitor

struct axis { int src, dst, taps; int *first; uint8_t *weight; };
struct scale { int sw, sh, dw, dh, left, top; struct axis x, y; uint32_t *row; };                  // left, top: of the picture on the monitor
bool scale_init(struct scale *s, int sw, int sh, int monitor_w, int monitor_h);                    // false: no memory. *s starts as all 0
void scale_free(struct scale *s);
// Draws what the source rectangle changes into px, a monitor of monitor_w pixels in each row. Says where that is on the monitor.
struct rect scale_draw(struct scale *s, const uint32_t *src, uint32_t *px, int monitor_w, struct rect r);
void scale_back(const struct scale *s, int x, int y, int *sx, int *sy);                            // a place on the monitor: which remote pixel?

// ---- waiting.c: the words while there is no picture

struct situation {
#ifdef WIFI
    enum wifi wifi;
#else
    bool port, cable;               // the network port works; there is something at the other end of its cable
#endif
    char address[16];               // of this Pi, or empty
    char server[160];               // whom we show, or try to; empty: still looking for one
    char reason[200];               // why there is no picture; empty: nothing went wrong yet
    bool connected;                 // logged in, the first picture is on its way
    bool complete;                  // ... and it is there
    unsigned seconds;               // how long we have been waiting
};
// said: the same words in one line for the log, without this Pi's address and the time
void waiting_words(struct waiting *w, const struct settings *s, const struct situation *now, char *said, size_t size);

// ---- turn.c: a monitor on its side or upside down. turn: by how much the picture is turned to the right: 0, 90, 180 or 270 degrees

struct rect turn_rect(struct rect r, int turn, int w, int h);      // where a part of the picture, which is w x h, lies on the monitor
// The pixels of one row of the monitor, from its place x, y on: where the first one is in the picture, and how far it is to the next
const uint32_t *turn_row(const struct canvas *picture, int turn, int x, int y, int *step);
void turn_place(int turn, int *x, int *max_x, int *y, int *max_y); // a finger on the monitor: where it is in the picture
void turn_fit(int *w, int *h);                         // a monitor of this size gets at most 1920x1080 pixels from us, or 1080x1920

// ---- find.c: names on the local network (mDNS, RFC 6762): VNC servers that announce themselves as "_rfb._tcp", and NAME.local

#define FIND_PORT 5353              // and the address 224.0.0.251; asked from any other port, the answers come straight back to us
struct finder;                      // collects what comes in, in any order and in several packets
// host: "NAME.local" or NULL for VNC servers. name: the one of them that has to get in, however many there are; or NULL
struct finder *find_new(const char *host, const char *name);
void find_free(struct finder *f);
// What to send now: it asks for what is still missing. Never more than 272 bytes; 0: there is nothing to ask
size_t find_question(const struct finder *f, uint8_t *packet, size_t size);
void find_answer(struct finder *f, const uint8_t *packet, size_t n, const uint8_t from[4]);
int find_result(const struct finder *f, struct found *list, int max);                              // sorted by name; only complete ones
bool find_same_name(const char *a, const char *b);         // a Mac calls itself "Anna’s Mac"; people type "anna's mac"

// ---- keys.c, keymaps.c: from what a USB keyboard says to what VNC wants (keysyms of X11)

#define KEYBOARDS 4
struct keys {
    void (*key)(void *ctx, uint32_t keysym, bool down);
    void (*stats)(void *ctx);                              // Ctrl+Alt+S; it is not sent as a key
    void (*desk)(void *ctx);                               // Ctrl+Alt+D, the same; all keys have been let go before
    void *ctx;
    const struct keymap *map[2];
    int group;                                             // which of the two; Alt+Shift changes
    bool caps, num;
    uint8_t modifiers[KEYBOARDS], down[KEYBOARDS][6];      // the last report of each keyboard
    uint32_t sent[256];                                    // for each key: the keysym that went out, so that its release is the same one
    uint8_t held;                                          // the key that repeats, or 0
    uint32_t next;                                         // ... and when, in ms
    bool early;                                            // keys do not count yet, see keys_go_on() ...
    uint32_t from;                                         // ... and from when on they do, in ms
};
bool keys_init(struct keys *k, const char *layout);        // fills in map; key, stats and ctx are the caller's. false: there is no such layout
void keys_report(struct keys *k, int keyboard, uint8_t modifiers, const uint8_t usages[6], uint32_t ms);
void keys_repeat(struct keys *k, uint32_t ms);             // again and again: sends a key that stays down once more, and ends the pause
void keys_unplugged(struct keys *k, int keyboard);         // lets go of what it held
void keys_let_go(struct keys *k);                          // of all that are down: the next ones are for somebody else ...
// ... who is there now, and learns which of Shift, Ctrl and Alt are down. Keys that go down within the next ms ("pause") count for nobody:
// they were meant for the one before
void keys_go_on(struct keys *k, uint32_t ms, unsigned pause);
uint8_t keys_lights(const struct keys *k);                 // bit 0 Num Lock, bit 1 Caps Lock: as USB wants it

// ---- mouse.c, hid.c: mice, tablets and touch screens

#define POINTERS 8
struct mouse {
    void (*send)(void *ctx, int x, int y, int buttons);    // on the monitor; buttons as VNC counts them: 1 left, 2 middle, 4 right,
    void *ctx;                                             // 8 and 16 the wheel (away from the hand, and back), 32 and 64 sideways
    int w, h, x, y, buttons;                               // buttons: all that are down, on whichever device
    int turn;                                              // how the picture is turned on the monitor: a finger on the glass does not know
    bool moved;                                            // since the last send
    bool there;                                            // it has moved, and was not unplugged since: somebody wants to see a pointer.
                                                           // false in send(): the buttons go up because it was unplugged
    int device;                                            // whose report comes next, 0 to POINTERS - 1: set it before each of them
    struct held {
        uint8_t buttons, others;                           // others: how many reports in a row were of other fingers
        bool touches;                                      // a finger of a screen that tells of one finger in each report ...
        uint32_t finger;                                   // ... and which one
    } held[POINTERS];                                      // by each device
};
void mouse_monitor(struct mouse *m, int w, int h);         // a new monitor: the pointer is in its middle
void mouse_moved(struct mouse *m, int dx, int dy, int buttons, int wheel, int sideways);
void mouse_placed(struct mouse *m, int x, int max_x, int y, int max_y, int buttons, int wheel, int sideways);    // x from 0 to max_x
void mouse_unplugged(struct mouse *m, int device);         // lets go of what it held
void mouse_flush(struct mouse *m);                         // sends a move that waits: a good mouse tells 1000 of them each second

struct hid_field { int bit, bits, count; int32_t low, high; };                 // bits 0: the report has none; count: of buttons in a row
struct hid_pointer {                                       // one kind of report. A device may have several
    int report, bytes;                                     // the number in its first byte, 0: none; length of the longest of all
    enum { HID_MOUSE, HID_PEN, HID_FINGER } kind;          // a pen has a place before it touches, a finger has not
    bool absolute;                                         // it points at a place, like a tablet or a touch screen
    bool null;                                             // a value outside of its range means "nowhere"
    struct hid_field buttons, x, y, wheel, sideways;
    struct hid_field touch;                                // a finger or pen on the surface: counts as the left button
    struct hid_field contact;                              // which finger this is, if a report has only one
};
// Fills the list, and returns how many reports of this device point, click or scroll. hid_read() takes nothing with an empty one
int hid_parse(struct hid_pointer *list, int max, const uint8_t *descriptor, size_t n);
bool hid_read(const struct hid_pointer *p, const uint8_t *report, size_t n, struct mouse *m);      // false: not one of its reports

#ifdef __cplusplus
}
#endif
