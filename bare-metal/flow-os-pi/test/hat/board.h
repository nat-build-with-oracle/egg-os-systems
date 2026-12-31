// A Raspberry Pi 4 with something on its pins, as far as the driver of the HAT can see it: the registers of the pins, of the I2C, SPI and
// sound blocks and of the DMA controller, the cache, interrupts, tasks, and the two codecs. It has a time of its own: each look at a register
// takes 100 ns, everything else nothing. Written from the data sheets, whose pages are given: WM8960 Rev 4.2, TLV320AIC3104 SLAS510G, BCM2711.
#pragma once
#include <initializer_list>
#include <stddef.h>
#include <stdint.h>

enum plug { NOTHING, V1, V2, ACCELEROMETER, WM8731, READABLE_1A, SILENT_1A, DEAF_18 };    // what is plugged in

struct written { uint8_t address; int n; uint8_t byte[2]; uint64_t us; };      // to a chip on the I2C bus, at once; us: since the one before
struct path {                                                  // what the registers of the codec make of the microphones
    unsigned rate;                                             // frames a second at the pins; 0: no clock
    unsigned bits, slot;                                       // of a sample, and clocks for it
    bool master, i2s, outputs_off;
    int gain[2];                                               // from the pin to the converter, in 1/100 dB; -10000: nothing gets through
    double highpass;                                           // corner frequency, in Hz; 0: none
    const char *trouble;                                       // what a real one would not like; NULL: nothing
};

struct board {                                                 // what the tests may set
    bool data_down, clock_down;                                // the I2C bus: a chip holds a line. The data line is let go after 9 clocks
    int refuse;                                                // this transfer from now on is not acknowledged; -1: none
    int hang;                                                  // from this one on, none ends; -1: none
    double crystal;                                            // of the codec, in Hz
    bool stops;                                                // it does (board_look)
    uint64_t begins;                                           // the clocks come so many ns after the registers, with half a frame at first
    bool spi_stops;                                            // the SPI block sends nothing
    bool button;                                               // pressed. Without a HAT: nothing holds this pin up
    double core;                                               // Hz: the clock of the I2C and SPI blocks. The firmware changes it at will
    uint64_t interrupt_at, interrupt_for;                      // another interrupt comes at this register access, and takes so many ns
    bool frozen;                                               // no interrupt, but the whole processor stands still, as an emulated one may
    uint64_t late;                                             // each interrupt of the DMA comes so many ns late
    uint64_t write_time;                                       // how long the DMA controller needs to write a word into the memory, in ns
    unsigned stall;                                            // DMA requests of the sound block are not served for so many frames from now
};
extern struct board board;

void board_on(enum plug hat);                                   // the power comes: everything is as after a reset
void board_restart(void);                                      // only the Pi starts again. The HAT has the same power as before
void board_plug(enum plug hat);                                 // while everything runs: what nobody should do. NOTHING: pulled off
void board_look(void);                                         // the codec notices what a test has changed
void board_interrupt(void);                                    // of the DMA channels, for no reason
uint64_t board_ns(void);
void board_time(uint64_t ns);                                  // passes
uint64_t board_accesses(void);                                 // to registers so far
void board_task(void (*run)(void));                            // another task, until run returns
bool board_task_runs(void);

int board_written(const struct written **list);                // since the last call of board_forget
void board_forget(void);
struct path board_sound(void);
void board_sample(uint64_t frame, int32_t to[2]);              // the 24 bits that the codec sends as this frame. No number comes twice
uint64_t board_frame(void);                                    // the number of the next one
unsigned board_pins(int pin);                                  // its function: 0 input, 1 output, 4 ALT0
unsigned board_pull(int pin);                                  // its resistor: 0 none, 1 up, 2 down
bool board_lights(uint32_t to[3], int brightness[3]);          // what they show. false: they never got anything
unsigned board_light_bytes(void);                              // sent so far
const char *board_dma(void);                                   // NULL: no channel works, and no buffer is in use
uint64_t board_piece(void);                                    // when the last buffer was full, in board_ns
int board_objects(void);                                       // how many the program has at the moment
extern int board_failures;                                     // things that must never happen; they are printed
