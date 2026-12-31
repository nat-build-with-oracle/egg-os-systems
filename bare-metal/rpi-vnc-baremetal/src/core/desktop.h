// What the desktop of Cat Lab OS needs: letters, boxes and pictures, its windows, and the words and numbers in them. A program that has its
// own network, keyboard and mouse takes only this header, with desk.c, shell.c, paint.c, shapes.c, cat.c and text.c. That is how
// https://github.com/Soul-Brews-Studio/rpi-vnc-boot puts the same desktop on Raspberry Pi OS. core.h has all the rest.
#pragma once
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct rect { int x, y, w, h; };

// ---- the few words that are not true everywhere. OPENWRT: this desktop on Linux, https://github.com/Soul-Brews-Studio/rpi-vnc-openwrt
// RASPBERRY_PI_OS: on another one, https://github.com/Soul-Brews-Studio/rpi-vnc-boot. That is one program for the cable and the Wi-Fi

#ifdef RASPBERRY_PI_OS
#define ABOUT_US "A viewer for remote screens (VNC) on top of Raspberry Pi OS Lite, a Linux"
#define NO_CABLE "Plug a cable into the Ethernet port, or fill in wifi in vnc.txt"
#define WIFI_REACH ""
#elif defined OPENWRT
#define ABOUT_US "A viewer for remote screens (VNC) on top of OpenWrt, a small Linux"
#define NO_CABLE "Plug a cable into the Ethernet port, or fill in the three lines for the Wi-Fi in vnc.txt"
#define WIFI_REACH ""
#else
#define ABOUT_US "A viewer for remote screens (VNC) that needs no operating system"
#define NO_CABLE "Plug a cable into the Ethernet port"
#define WIFI_REACH "This version looks at 2.4 GHz only"
#endif

// ---- text.c: a small snprintf: %s %d %u %x %c %%, with l and z, a width, 0 and a precision (%05d, %-8s, %.*s)
// Always ends the text with 0; returns how many characters it has now.

int text(char *to, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
int text_list(char *to, size_t size, const char *fmt, va_list a) __attribute__((format(printf, 3, 0)));

struct canvas { uint32_t *px; int w, h; };                 // w * h pixels 0x00RRGGBB

// ---- paint.c, shapes.c: smooth letters, icons, boxes and pictures in any size. alpha: 0 (nothing) to 256

struct shape { int at, advance; };                         // shapes.c, made by tools/make-shapes.py: where its points start; its width
extern const struct shape shapes[];
extern const int16_t shape_points[];
extern const int shape_icons, letter_count[2];             // the first icon; how many characters each font has: regular, semibold
extern const uint16_t letters[2][522][2];                  // each character and the number of its shape
extern const uint8_t cat[], cat_head[];                    // cat.c, made by tools/make-cat.py: the kitten of Cat Lab in ink
extern const size_t cat_size, cat_head_size;
enum icon { ICON_PLUG, ICON_PIN, ICON_FIND, ICON_SCREEN, ICON_CHECK, ICON_CROSS };

void paint_icon(struct canvas *c, enum icon icon, int x, int y, int size, uint32_t color, int alpha);
void paint_cat(struct canvas *c, int x, int y, int high);       // black ink, on something bright; its width is 452/700 of its height
void paint_badge(struct canvas *c, int x, int y, int size);    // its head in a small white square, for places where all of it would be too small
void paint_pointer(struct canvas *c, int x, int y, int size);  // the arrow of the mouse: its tip is at x, y, and "size" is its height
int paint_width(const char *t, size_t n, int size, bool bold);                                     // of its first n bytes, in pixels
int paint_text(struct canvas *c, int x, int y, int size, bool bold, uint32_t color, const char *t);        // y: where letters stand; returns the end
void paint_box(struct canvas *c, struct rect r, int radius, uint32_t top, uint32_t bottom, int alpha);
void paint_shadow(struct canvas *c, struct rect r, int radius, int width, int alpha);
void paint_glass(struct canvas *c, struct rect r, int radius, int blur, uint32_t color, int alpha);
bool paint_picture(struct canvas *c, const uint8_t *file, size_t n);                               // made by tools/make-art.py; fills the canvas

// ---- the words while there is no picture: waiting.c makes them, or the program itself

enum wifi { WIFI_STARTS, WIFI_NO_FILES, WIFI_NO_CHIP, WIFI_LOOKS, WIFI_NOT_THERE, WIFI_NOT_WPA2, WIFI_JOINS, WIFI_REFUSED, WIFI_JOINED };
#define WAITING_LINES 5
enum trouble { NO_TROUBLE, AGAIN, STUCK };                 // it did not work, but we try again; or it needs somebody's help
struct waiting {
    const char *title, *lines[WAITING_LINES];              // "": a gap. They may point into the settings and the situation
    int count;
    int step;                       // of the four to a picture, which one goes on: 0 cable or Wi-Fi, 1 address, 2 server, 3 picture; 4: all done
    enum trouble trouble;
};
#ifdef WIFI
const char *wifi_title(const char *network, enum wifi now);        // the state in a few words. network: its name, or empty
#endif

#ifdef RASPBERRY_PI_OS
struct found { char name[64], host[46]; int port; };       // host: its address as text, which may be a long one (IPv6)
#else
struct found { char name[64]; uint8_t address[4]; int port; };                                     // name: UTF-8 as announced
#endif

// ---- shell.c: the desktop of Cat Lab OS under a hand: windows, dock, menu

enum { WINDOW_NETWORK, WINDOW_ADDRESS, WINDOW_SERVER, WINDOW_PICTURE, WINDOW_ABOUT, WINDOWS };       // the first four have an icon in the dock
struct load {
    unsigned cpu, celsius, used, memory, rate;                 // %, degrees (0: this Pi does not say), MB, MB, KB/s
#ifdef RASPBERRY_PI_OS
    int gpu;                        // %; below 0: this Pi does not say
#endif
};
struct desk {                       // what there is to show. It must stay as it is until the desktop has been drawn again
    const struct canvas *wall;      // a picture as large as the monitor, or NULL
    struct waiting words;
    const char *address;            // of this Pi, or empty
    unsigned seconds;               // how long we have been waiting, or connected
#ifdef RASPBERRY_PI_OS
    bool wireless;                  // this Pi uses its Wi-Fi now, and not the cable
    bool online;                    // it is in the Wi-Fi network, or its cable is in
    const char *network[3];         // the words in the window of that: a title and two lines, "" for none
#elif defined WIFI
    enum wifi wifi;
    const char *network;            // the name of the Wi-Fi network; empty: there is none in vnc.txt, or something is wrong in there
#else
    bool port, cable;               // the network port works; its cable is in
#endif
    bool fixed;                     // the address is from vnc.txt
    uint64_t received;              // bytes from the server since the start ...
    unsigned rate;                  // ... and KB/s now
    const struct found *servers;    // that one can click on
    int count, current;             // how many; which of them is connected, or -1
    bool looking, nobody;           // asking for them right now; asked, and nobody has answered
    bool connected, ready;          // logged in; its picture is complete
    bool mistake;                   // in vnc.txt: nobody connects to anything, so there is nothing to look for
    bool view_only;
    const char *name;               // of the remote computer, when connected
    int w, h;                       // of its screen
    const struct load *load;        // for the panel, or NULL: it is off
};
enum part { SPOT_NONE, SPOT_LOGO, SPOT_ITEM, SPOT_TILE, SPOT_CLOSE, SPOT_MINIMISE, SPOT_ENLARGE, SPOT_TITLE, SPOT_BODY, SPOT_ROW, SPOT_LOOK,
            SPOT_SHOW };
struct spot { enum part part; int n; };                    // n: of the item, the icon or the server; of the others, their window
struct shell {
    int w, h;                       // of the monitor
    struct window { int x, y; bool open, docked, large; } windows[WINDOWS];
    int order[WINDOWS];             // from the back to the front, also of those that are not open
    int x, y, buttons;              // of the pointer
    bool pointer;                   // there is one: the caller says so
    bool menu;
    struct spot over, pressed;      // where the pointer is, and where it was when the button went down
    struct spot focus;              // what Enter would press
    struct found held, marked;      // the servers of these two, if they are servers: a new list may have others in the same places
    uint32_t key;                   // that is down
    int grab_x, grab_y;             // where the hand holds the window that it drags
    int row;                        // the server that ASK_SERVER is about
    bool used;                      // somebody has clicked, or gone on with Tab or an arrow. The caller may forget it
    bool changed, all;              // the desktop has to be drawn again; also the windows behind the first one
    bool moved;                     // ... or only the pointer
    struct rect arrow;              // where the pointer was drawn
    const struct canvas *wall;      // the picture that was drawn last
};
enum ask { ASK_NOTHING, ASK_SERVER, ASK_LOOK, ASK_PICTURE, ASK_PANEL };                            // what somebody wants from the program
void shell_start(struct shell *s, int w, int h);
void shell_news(struct shell *s);                          // *d is new
enum ask shell_pointer(struct shell *s, const struct desk *d, int x, int y, int buttons);          // as struct mouse sends them
enum ask shell_key(struct shell *s, const struct desk *d, uint32_t keysym, bool down);             // Tab, arrows, Enter, Esc
void shell_open(struct shell *s, int window);              // ... or brings it to the front

// ---- desk.c: how it looks

void desk_start(struct canvas *c, unsigned ms, bool first);        // the first seconds after power-on; first: all of it, and not only the bar
// All but what moves. behind: a canvas of the same size, which keeps the windows behind the first one: so a drag costs one window only.
// Without memory for it: c itself, but then s->all has to be true each time
void desk_draw(struct canvas *c, struct canvas *behind, const struct desk *d, struct shell *s);
bool desk_busy(const struct desk *d);                      // something goes on, so something moves
// What moves, and the pointer: draws them into c, over what desk_draw has made, which is in "still". Says what is new. ms: any clock
#define DESK_MOVES 4
void desk_move(struct canvas *c, const struct canvas *still, const struct desk *d, struct shell *s, unsigned ms, struct rect new_parts[DESK_MOVES]);
struct rect desk_panel_place(const struct canvas *c);
void desk_panel(struct canvas *c, const struct load *l);   // over what is there: draw that again first

#ifdef __cplusplus
}
#endif
