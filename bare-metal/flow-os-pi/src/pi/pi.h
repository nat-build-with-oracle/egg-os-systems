// What the files in this directory know of each other: the half of the system that runs on the bare Pi, on top of Circle. The other
// half, which knows nothing of the hardware, is in ../core.
//
// Core 0 takes all interrupts and runs the tasks: USB, both networks, the card, the shells, the web page. A task goes on until it
// waits for something. Cores 1 to 3 make the picture, and core 3 writes down what was said: whatever a task does, the orb moves on.
#pragma once
#include "../core/core.h"
#include "../core/flow.h"
#include "../core/letters.h"
#include "../core/said.h"
#include "../core/sound.h"
#include <circle/spinlock.h>
#include <circle/sysconfig.h>

#define SYSTEM "rpi-flow-baremetal"

// ---- the board. RASPPI is 4 for a Raspberry Pi 4 Model B, 3 for a Raspberry Pi 3 Model A+: half the memory of the smallest Pi 4, one USB
// socket at another controller, and no Ethernet

enum { HAS_ETHERNET = RASPPI >= 4 };                          // a port of its own. The other one can have an adapter in its USB socket
#define BOARD_CPU (RASPPI >= 4 ? "CORTEX-A72" : "CORTEX-A53")
#define BOARD_POWER (RASPPI >= 4 ? "5.1 V and 3 A" : "5.1 V and 2.5 A")

// ---- main.cpp

extern struct settings settings;
uint32_t now(void);                                            // in ms, since the start
uint32_t ago(uint32_t when);                                   // how many ms. 0 if an interrupt or another core writes it at this moment
inline uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }
void let_others(unsigned ms = 0);                              // work, for at least so long. For tasks
[[noreturn]] void restart(void);
void leaves(const char *order);                                // the next start was wanted, and says so: call it just before
extern char started[100];                                      // why this one was: "power", "order: ...", "watchdog ..." or "unknown: ..."
int temperature(void);                                         // of the processor, in degrees; 0: nobody knows
int clock_mhz(void);                                           // its real speed now, whatever it should be; 0: nobody knows
struct processor { int mhz, core, degrees; unsigned weak, hot; };              // core: MHz of what leads to the memory. weak, hot: so often, when
                                                               // somebody asked, the firmware had held it back
struct processor processor(bool ask = false);                  // since the last question: for the voltage, for the heat. ask: now, and not what
                                                               // is known from the last 4 s. For tasks

// While one of these lives, core 0 does not sleep when no task has anything to do: somebody asks the hardware again and again.
struct awake { awake(void); ~awake(void); };

void sleep_start(void);                                        // before a core sleeps for the first time
void sleep_until(uint64_t us);                                 // this core, until that time (clock_us) or any interrupt
uint64_t clock_us(void);

// Interrupts and several cores: whoever holds it has the thing for itself, for a few microseconds
struct alone {
    alone(CSpinLock &l) : lock(l) { lock.Acquire(); }
    ~alone(void) { lock.Release(); }
    CSpinLock &lock;
};

// ---- log.cpp

enum { LOG_LINES = 256, LOG_LENGTH = 200 };
void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));      // a line for the log. From anywhere
unsigned log_count(void);                                      // of lines since the start
bool log_line(unsigned n, char to[LOG_LENGTH]);                // the n-th; false: that is too long ago, or not yet
void log_start(void);                                          // what Circle has to say goes here, too

// ---- card.cpp: the SD card

bool card_start(void);                                         // false: there is none that works
bool card_came_along(void);                                    // with this system, over the network: it lies in the memory
char *card_loader(size_t *n);                                  // and boot.txt of the loader that has fetched it, from the card in the socket. Once, for delete[]; or NULL
enum { CARD_READ = 65535 };                                    // small on purpose: Circle never uses the memory of blocks over 512 KB again
char *card_read(const char *name, size_t *n);                  // a file, or this much of its beginning, for delete[]; NULL: it is not there
size_t card_file(const char *name);                            // how long a file is. 0: it is not there
bool card_load(const char *name, char *to, size_t n);          // all of it, however large. "to" has 64 KB more room than its n bytes
bool card_write(const char *name, const void *from, size_t n);  // all of it or, if something goes wrong, what was there before
bool card_works(void);
void card_size(unsigned *mb, unsigned *free_mb);
bool card_ok(int result);                                      // of FatFs. false: the card did not answer
// A new one instead of a file that the Pi needs for its start. card_new: writes NAME.new, reads it back and compares. card_switch: NAME.new becomes
// NAME.img, and that becomes NAME.old. card_settle: puts in order what a power cut has left in the middle of it, and then
// there is no NAME.new. NULL: well, or what went wrong
const char *card_new(const char *name, const char *from, size_t n);
const char *card_switch(const char *name);
const char *card_settle(const char *name);
bool card_has(const char *name, const char *what, size_t n);   // NAME.img is this already
bool card_rename(const char *from, const char *to);
void card_rest(void);                                          // nobody gets anything from it any more, until the Pi starts again

// ---- screen.cpp

struct screen { int w, h, pages; size_t pitch; unsigned turn; };               // turn: us that the monitor shows one picture; 0: nobody knows
extern struct screen screen;
bool screen_open(int w, int h);
uint32_t *screen_page(int page);                               // slow memory, only for writing
bool screen_flip(int page);                                    // shows this one. false: the firmware does not do it
uint64_t turn_time(uint64_t n);                                // when the n-th turn of the monitor begins (clock_us). A page changes only then
uint64_t turn_number(uint64_t us);                             // which one that is
void turn_look(void);                                          // where is the monitor now? Only for core 1, some times for each picture

// ---- cores.cpp: the picture

struct look { bool voice, outward, words, console, power, bar; int late; };              // what the keys change. bar, late: for tests, see "bar"
extern volatile struct look look;
extern struct pointer pointer;                                 // written by usb.cpp
extern volatile uint32_t pointer_seen;                         // when it moved, in ms
struct drawn { float fps, ms; int cell; unsigned frames; struct sound_frame sound; int turns; unsigned odd; uint32_t since; };
// turns: of the monitor, for each picture. odd: so many came at another one. since: the first picture (now())
struct drawn picture(void);                                    // how it goes
void picture_status(const char *line);                         // the second line of text
void cores_start(void);
void cores_call(void);                                         // speech_thinks() is true from now on
typedef void cores_errand(struct flow *flow, uint32_t *page);   // something else for core 1 to do, between two pictures. page: nobody sees it
bool cores_ask(cores_errand *what);                            // false: there is no picture, or the errand before is not done yet
bool cores_asked(void);                                        // it is not done yet
void cores_step(int step, int cores);                          // for an errand: a step of a picture, on so many cores
bool cores_write(void);                                        // and this: writes down speech together with all others. false: just now there is none
void cores_panic(void);                                        // the last lines of the log instead of the picture; then nothing more
void cores_leave(void (*way)(void));                           // cores 1 to 3 stop drawing, and each goes this way, from which nobody comes back. Again if one does not hear
extern struct console console;                                 // the shell on the screen
extern struct editor typed;
extern CSpinLock console_lock;                                 // for both

// ---- times.cpp: how fast everything really is. All of it since the start or "times new", in us if nothing else is said

struct spent { unsigned n; uint64_t us; uint32_t most; };      // how often, together, the longest one
enum { TIMES_HELD = 6 };
struct times {
    struct spent draw[CORES][FLOW_STEPS];                      // pieces of the picture, for each core and step
    struct spent hear[CORES];                                  // pieces of speech to text, for each core
    struct spent flip;                                         // how long the firmware takes to show a page
    unsigned held[TIMES_HELD];                                 // so many pictures stayed on the monitor for 0, 1, 2, 3, 4, or 5 and more of its turns
    unsigned odd;                                              // and so many came at another turn than planned
    unsigned phrases;                                          // that the model on the card has written down. Of the last one, in ms:
    uint32_t waited_ms, worked_ms;                             // from its last word until the writing began, and the writing
    unsigned phrase_pieces[CORES];                             // and the pieces of it that each core has done
    unsigned guesses_right, guesses_wrong;                     // begun in the pause, before the phrase was over; wrong: somebody went on speaking
    struct spent picture, step[FLOW_STEPS];                    // whole pictures without waiting and flip, and their steps, as core 1 sees them
};
enum { TIMES_QUIET, TIMES_WRITING, TIMES_KINDS, TIMES_ALL = -1 };                      // writing: while the model on the card works
struct times times(int kind = TIMES_ALL);
void times_new(void);                                          // counts from now on
uint32_t times_since(void);                                    // for so many ms
void times_pause(bool on);                                     // what is done now does not count
void times_draw(int step, uint32_t us);                        // each core counts its own work
void times_hear(uint32_t us);
void times_begin_picture(bool writes);                         // while text is written: from here to the next one all counts so. This and the next two: only core 1
void times_flip(uint32_t us);
void times_held(unsigned turns, bool odd);
void times_begin(void);                                        // the writing of a phrase, or of a guess, begins. Only core 0
void times_phrase(uint32_t waited_ms, uint32_t worked_ms);     // only core 0
void times_guess(bool right);                                  // only core 0
void times_step(int step, uint32_t us);                        // these two: core 1
void times_picture(uint32_t us);

// ---- bench.cpp: the same work again and again, to compare two versions (its commands: shell.h); and the counters inside of the processor

enum { PMU_HEAR = FLOW_STEPS, PMU_SLOTS = PMU_HEAR + 5 };      // the steps of a picture, then what ears_kind() tells apart
void pmu_from(void);                                           // before a piece of work, and after it. Does nothing until somebody types "pmu"
void pmu_to(int slot);

// ---- mic.cpp

struct mic { bool there, silent, hat; char name[64]; unsigned rate, channels; uint64_t frames; };
struct mic mic(void);                                          // the one that counts: from USB, else the two of the HAT
struct hat { bool there, button; char name[100]; };            // name: or why there is none
struct hat hat(void);
void mic_start(void);                                          // looks for the HAT. The USB task looks for the others
void mic_look(bool changed);                                   // is one there? is it gone? For the USB task. changed: something was plugged in or out
void mic_newest(float *to, int n);                             // the last n samples of both channels, times gain. For any core
uint64_t mic_frames(void);                                     // that came since the start
bool mic_copy(uint64_t from, int16_t (*to)[2], unsigned n);    // false: they are not there yet, or not any more
struct noise { bool known; float left, right, tone; int hz; };   // the quietest second of the last five, each 10 s: dB below the loudest there is
struct noise mic_noise(void);                                  // before gain. tone: the strongest one in it, of both together
void mic_gain(int db);
int mic_gain(void);

// ---- hat.cpp: the ReSpeaker 2-Mics Pi HAT: two microphones, a button, three lights

bool hat_find(char *name, size_t size);                        // asks the bus. false: there is none, and name says why. For a task: up to
                                                               // 1 s, and 4.5 s if the chip has another crystal
typedef void hat_put(const int16_t (*from)[2], unsigned n);    // frames; from an interrupt
bool hat_listen(hat_put *put);                                 // 48000 Hz, both channels, after 1.4 s. false: it does not start. For a task
void hat_stop(void);                                           // put comes no more after it. For a task
typedef void hat_get(int16_t *to, unsigned n);                 // n samples for the loudspeaker, always all of them; from an interrupt
void hat_speaks(hat_get *get);                                 // before hat_listen: the loudspeaker socket of version 2 works, too. It is muted
bool hat_voice(void), hat_open(void);                          // it can speak just now; and it is not muted
bool hat_mute(bool on);                                        // false: it cannot. What get gives is only heard between hat_mute(false) and (true). For a task
bool hat_button(void);                                         // pressed, without bouncing. Look at it at least 20 times a second
void hat_lights(const uint32_t colour[3]);                     // 0x00RRGGBB, linear; from a task, 60 times a second if need be

// ---- speaker.cpp: the 3.5 mm socket, or with "voice = hat" the loudspeaker at the HAT. For tasks, one at a time

int speaker_put(const int16_t *from, unsigned n);              // 48000 Hz, one channel -> so many it has taken: there is room for 2.7 s. -1: it does not work
bool speaker_plays(void);                                      // there is still something to hear
unsigned speaker_left(void);                                   // so many samples of what it has taken were not heard yet
void speaker_stop(void);                                       // what is still to come is thrown away
void speaker_start(void), speaker_rest(void);                  // for the task of the HAT: before it listens, and 50 times a second
bool speaker_near(void);                                       // the loudspeaker beside the microphones makes a sound, or has made one in the last half second

// ---- usb.cpp: the ports, keyboards and pointers

void usb_start(void);
int usb_list(char (*to)[100], int max);                        // what is plugged in, one line for each
void flip_look(void);                                          // the key V, the middle button, and the button of the HAT

// ---- net.cpp: the cable. wifi.cpp: the air

struct link { bool there, up; char address[16], mac[18]; };    // there: also if it was an adapter that is gone again
class CNetSubSystem;
void net_start(void);
struct link net_link(CNetSubSystem *net);
struct link net_cable(void);
CNetSubSystem *cable_net(void);                                // NULL: it has no address
void wifi_start(void);
struct air { struct link link; bool wanted; const char *state; int mhz, dbm, refused; };
struct air wifi_air(void);
CNetSubSystem *wifi_net(void);

// ---- listen.cpp: speech to text

struct writing { enum said_state state; int part, ms; char text[1600]; };              // ms: from the last word until it was there
struct spoken { unsigned number; uint32_t ended; float seconds; struct writing by[SAID_ROWS]; };
struct speech {                                                // how it goes, in numbers
    bool on;
    unsigned phrases;
    uint32_t seen;                                             // ears_seen() of all phrases that the model on the card has written down, added up
    int writers;
    struct { char name[16]; bool busy; unsigned written, failed, lost; int ms; } by[SAID_ROWS];
};
void speech_start(void);
struct speech speech(void);
const struct spoken *speech_spoken(unsigned number);           // what was said: only for the shell. NULL: that was too long ago
void speech_turn(bool on);
// A WAV file instead of the microphone. For a shell: show gets the number of each phrase as soon as it is written down, and gone says that
// nobody waits for them any more. NULL: all went well
const char *speech_hear(const char *path, void (*show)(class Shell *, unsigned number), bool (*gone)(class Shell *), class Shell *);
// The phrase that the microphone hears just now is over, and this comes back when nobody writes any more. false: that takes longer than a minute
bool speech_finish(bool (*gone)(class Shell *), class Shell *);
bool speech_thinks(void);                                      // the model on the card has work, for any core
enum { SPEECH_PIECE = 2500 };                                  // us: no piece of it takes longer on a real Pi. In the emulator 50 ms
bool speech_piece(void);                                       // does one. false: just now the others have all of them
const struct said *speech_page(int *strength);                 // for core 1, between two pictures. NULL: there is nothing to show

// ---- web.cpp, state.cpp, shell.cpp (and shell.h)

void web_start(CNetSubSystem *net);
int state(char *to, size_t size);                              // one line of JSON: the shell and the web page show it
class CSerialDevice;
void shell_start(CSerialDevice *port);                         // NULL: on the screen, with a USB keyboard
void shell_key(const char *keys);                              // from a keyboard, for the shell on the screen. From an interrupt, too

// ---- remote.cpp: the shell for other computers, with ssh

void remote_start(CNetSubSystem *net);                         // only if flow.txt names a key that may come in
int remote_inside(char *who, size_t size);                     // how many are logged in, and the names of their keys
void remote_end(void);                                         // the Pi starts again: says goodbye to everybody

// ---- loops.cpp: some loops exist twice or three times, ../core/loops.h

void loops_start(void);                                        // finds out which ones are faster here. Before the other cores start
void loops_take(int way);                                      // 0: all as always. 1: all for a Cortex-A53. 2: also the halves eight deep. -1: what was faster
const struct race *loops_race(int n);                          // NULL: there are no more
int loops_way(int n);                                          // which one of them runs now
const char *loops_name(int way);

// ---- update.cpp: a new system from another computer, first only into the memory and then onto the card

void update_start(void);                                       // was this one started that way?
void update_state(bool *tried, bool *kept);
void update_came(void);                                        // somebody with the key of update_key is here: so this system can be reached

// ---- ralink.cpp and ralink-air.cpp: a Wi-Fi stick at the USB socket

bool usb_looked(void);                                         // usb.cpp: what was plugged in at the start is found
class CBcm4343Device;
void stick_make(void);                                         // before the chip on the board is made
CBcm4343Device *stick_look(void);                              // starts it, and it takes the place of the chip on the board. NULL: there is none, or it does not start
