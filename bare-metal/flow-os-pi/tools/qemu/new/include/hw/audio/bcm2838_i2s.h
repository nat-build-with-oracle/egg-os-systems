/*
 * The PCM / I2S block of the BCM2711, and what hangs on its wires
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_AUDIO_BCM2838_I2S_H
#define HW_AUDIO_BCM2838_I2S_H

#include "hw/core/clock.h"
#include "hw/core/sysbus.h"
#include "hw/dma/bcm2835_dma.h"
#include "hw/gpio/bcm2838_gpio.h"
#include "qemu/timer.h"
#include "qom/object.h"

#define TYPE_BCM2838_I2S "bcm2838-i2s"
OBJECT_DECLARE_SIMPLE_TYPE(BCM2838I2SState, BCM2838_I2S)

#define BCM2838_I2S_FIFO_SIZE   64
#define I2S_FRAME_MAX           1536    /* periods of the bit clock */

/* The pins of the block on the header of the board, all with ALT0 */
enum {
    BCM2838_I2S_PIN_CLK = 18,
    BCM2838_I2S_PIN_FS,
    BCM2838_I2S_PIN_DIN,
    BCM2838_I2S_PIN_DOUT,
};

/* The output lines "dreq" */
enum {
    BCM2838_I2S_DREQ_TX,
    BCM2838_I2S_DREQ_RX,
    BCM2838_I2S_DREQS
};

/*
 * One frame on the wires: for each period of the bit clock, what stands there
 * at the edge where the receiver looks.
 */
typedef struct I2SFrame {
    unsigned clocks;
    double rate;                /* such frames a second */
    int64_t end;                /* when it is over on the board; ns */
    bool fresh;                 /* the first one since the block was started */
    bool heard;                 /* the block takes the sound of this one */
    uint8_t fs[I2S_FRAME_MAX];
    uint8_t in[I2S_FRAME_MAX];  /* to the block */
    uint8_t out[I2S_FRAME_MAX]; /* from the block */
} I2SFrame;

typedef struct I2SClocks {
    double rate;                /* frames a second; 0: there is no clock */
    double bits;                /* periods of the bit clock a second */
    bool rising;                /* fs and data change with the rising edge */
} I2SClocks;

/* A codec at the other end of the wires */
typedef struct I2SPeer I2SPeer;
struct I2SPeer {
    /* The clocks that it drives. False: it drives none, and waits for ours */
    bool (*clocks)(I2SPeer *peer, I2SClocks *clocks);
    /* Fills in[]; and if it drives the clocks, also clocks and fs[] */
    void (*frame)(I2SPeer *peer, I2SFrame *frame);
    /* May be missing: the frame has gone over the wires, out[] is known now */
    void (*sent)(I2SPeer *peer, const I2SFrame *frame);
    /* Something that would go wrong on the board */
    void (*complain)(I2SPeer *peer, const char *text);
    /* The block was started or stopped, or has other clocks now */
    void (*changed)(I2SPeer *peer);
};

typedef struct I2SSlot {
    bool on;
    unsigned position, width;
} I2SSlot;

typedef struct I2SShift {
    uint32_t word;
    unsigned left;              /* bits still to come */
} I2SShift;

typedef struct I2SFifo {
    uint32_t words[BCM2838_I2S_FIFO_SIZE];
    unsigned first, level;
} I2SFifo;

struct BCM2838I2SState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq irq;
    qemu_irq dreq[BCM2838_I2S_DREQS];
    Clock *pcm_clk;             /* from the clock manager */
    BCM2835DMAState *dma;
    Notifier dma_looked, dma_answered;
    BCM2838GpioState *gpio;
    Notifier gpio_changed;
    unsigned pins;              /* those that are switched to the block */
    I2SPeer *peer;

    /* Registers */
    uint32_t cs, mode, rxc, txc, dreq_a, inten, intstc, gray;

    I2SFifo rx, tx;
    bool irq_is, dreq_is[BCM2838_I2S_DREQS];

    /* SYNC, RXCLR and TXCLR take effect after two periods of the bit clock */
    uint32_t pending;
    int64_t pending_since;

    /* The clocks as they are now, and the time that they have run */
    I2SClocks clocks;
    bool master, was_on;
    const char *trouble;        /* why there are none, or bad ones */
    QEMUTimer *timer;
    int64_t base;
    uint64_t frames;            /* since base */
    int64_t pause_until;
    int64_t forgotten;          /* ns of these clocks that never come */
    bool fresh;                 /* no frame yet with these clocks */
    bool busy;

    /* A guest that is late with the interrupts of its DMA */
    uint32_t patience;          /* ms */
    BCM2835DMAAnswer answer;
    int64_t asked_at, too_late;
    uint64_t asked_frame;
    bool waiting, gave_up;
    uint64_t waited;            /* us */

    /* Where the block is in its frame */
    I2SSlot rx_slot[2], tx_slot[2];
    I2SShift rx_shift[2], tx_shift[2];
    int count;                  /* -1: it has not seen a frame begin */
    bool fs_was, seen;
    bool receiving, sending;
    unsigned received, taken;   /* words of this frame */
    bool frame_lost;
    uint32_t rx_half, tx_half;

    /* For the board: frames in the FIFO, and those that found it full */
    uint64_t stored, lost;

    I2SFrame frame;
};

/* Connects a codec with the wires; NULL takes it off */
void bcm2838_i2s_attach(BCM2838I2SState *s, I2SPeer *peer);

/* Before the codec changes anything: the frames up to now */
void bcm2838_i2s_catch_up(BCM2838I2SState *s);

/* And after it: the clocks may be others now */
void bcm2838_i2s_changed(BCM2838I2SState *s);

/* The block has been started and shall take or send something */
bool bcm2838_i2s_is_on(BCM2838I2SState *s);
bool bcm2838_i2s_is_receiving(BCM2838I2SState *s);
bool bcm2838_i2s_is_running(BCM2838I2SState *s);
/*
 * So many microseconds are the wires behind those of the board, since they have
 * these clocks. The last 10 seconds of that still come.
 */
uint64_t bcm2838_i2s_late(BCM2838I2SState *s);

/* Complains about settings that cannot work, once the guest is done */
void bcm2838_i2s_check(BCM2838I2SState *s);

#endif
