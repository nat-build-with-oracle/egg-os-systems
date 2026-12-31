/*
 * The PCM / I2S block of the BCM2711
 *
 * After "BCM2711 ARM Peripherals", chapter 7. The block works on the wires bit
 * by bit: it looks for the beginning of a frame, counts the periods of the bit
 * clock, and takes the bits that stand at the positions in RXC_A. So a wrong
 * position, width or polarity gives the wrong sound, as it does on the board.
 *
 * As a slave it runs only while the codec gives the clocks; as a master with
 * the PCM clock of the clock manager. Pins that are not switched to ALT0 are
 * not connected.
 *
 * Not here: the gray mode and the input for PDM microphones. The sheet leaves
 * open whether an interrupt comes again when its cause is still there after
 * the guest has cleared it: here it does.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include "qemu/bitops.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qapi/error.h"
#include "hw/audio/bcm2838_i2s.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-clock.h"
#include "hw/core/qdev-properties.h"
#include "migration/vmstate.h"

enum {
    CS_A = 0x00,
    FIFO_A = 0x04,
    MODE_A = 0x08,
    RXC_A = 0x0c,
    TXC_A = 0x10,
    DREQ_A = 0x14,
    INTEN_A = 0x18,
    INTSTC_A = 0x1c,
    GRAY = 0x20,
};

#define CS_SYNC         BIT(24)
#define CS_RXSEX        BIT(23)
#define CS_RXF          BIT(22)
#define CS_TXE          BIT(21)
#define CS_RXD          BIT(20)
#define CS_TXD          BIT(19)
#define CS_RXR          BIT(18)
#define CS_TXW          BIT(17)
#define CS_RXERR        BIT(16)
#define CS_TXERR        BIT(15)
#define CS_RXSYNC       BIT(14)
#define CS_TXSYNC       BIT(13)
#define CS_DMAEN        BIT(9)
#define CS_RXTHR(cs)    extract32(cs, 7, 2)
#define CS_TXTHR(cs)    extract32(cs, 5, 2)
#define CS_RXCLR        BIT(4)
#define CS_TXCLR        BIT(3)
#define CS_TXON         BIT(2)
#define CS_RXON         BIT(1)
#define CS_EN           BIT(0)
#define CS_STORED       (CS_RXSEX | CS_DMAEN | 0x1e0 | CS_TXON | CS_RXON | \
                         CS_EN)

#define MODE_CLK_DIS    BIT(28)
#define MODE_PDME       BIT(26)
#define MODE_FRXP       BIT(25)
#define MODE_FTXP       BIT(24)
#define MODE_CLKM       BIT(23)
#define MODE_CLKI       BIT(22)
#define MODE_FSM        BIT(21)
#define MODE_FSI        BIT(20)
#define MODE_FLEN(m)    extract32(m, 10, 10)
#define MODE_FSLEN(m)   extract32(m, 0, 10)

#define DREQ_TX(d)      extract32(d, 8, 7)
#define DREQ_RX(d)      extract32(d, 0, 7)
#define DREQ_RESET      0x10303020

#define INT_RXERR       BIT(3)
#define INT_TXERR       BIT(2)
#define INT_RXR         BIT(1)
#define INT_TXW         BIT(0)

#define GRAY_EN         BIT(0)

/*
 * With DMA the FIFO is emptied while the frames come in, so a millisecond of
 * them can come at once. A guest that reads by itself needs time between them.
 */
#define DMA_CHUNKS      1000    /* a second */
#define CPU_CHUNKS      6000

/*
 * On a busy computer each turn of our timer can come late. Then a turn makes up
 * for it, but only as long as the guest can follow: it may be late, too.
 */
#define AT_ONCE_MS      10      /* no more than this at once */
#define PAUSE           4       /* and then a quarter of it for the guest */
#define VERY_LATE_MS    20      /* several DMA blocks for one interrupt */
#define FORGET_S        10      /* more than that never comes */
#define SPARE           16      /* words of a FIFO, for the next turn */

#define FASTEST         25e6    /* Hz: as master the model takes no more */

static void i2s_complain(BCM2838I2SState *s, const char *text)
{
    if (s->peer) {
        s->peer->complain(s->peer, text);
    } else {
        qemu_log_mask(LOG_GUEST_ERROR, TYPE_BCM2838_I2S ": %s\n", text);
    }
}

/*
 * FIFOs, flags, and the lines that follow from them
 */

static bool i2s_rx_needs_reading(BCM2838I2SState *s)
{
    static const uint8_t level[] = { 1, 16, 48, 64 };

    return s->rx.level >= level[CS_RXTHR(s->cs)];
}

static bool i2s_tx_needs_writing(BCM2838I2SState *s)
{
    static const uint8_t level[] = { 1, 16, 48, 64 };

    return s->tx.level < level[CS_TXTHR(s->cs)];
}

static bool i2s_asks(BCM2838I2SState *s, int line)
{
    if ((s->cs & (CS_EN | CS_DMAEN)) != (CS_EN | CS_DMAEN)) {
        return false;
    }
    return line == BCM2838_I2S_DREQ_TX ? s->tx.level < DREQ_TX(s->dreq_a)
                                       : s->rx.level > DREQ_RX(s->dreq_a);
}

/* A DREQ line that rises makes the DMA use our FIFO before this returns */
static void i2s_update(BCM2838I2SState *s)
{
    bool irq;
    int line;

    if ((s->inten & INT_RXR) && i2s_rx_needs_reading(s)) {
        s->intstc |= INT_RXR;
    }
    if ((s->inten & INT_TXW) && i2s_tx_needs_writing(s)) {
        s->intstc |= INT_TXW;
    }
    irq = s->intstc & s->inten;
    if (irq != s->irq_is) {
        s->irq_is = irq;
        qemu_set_irq(s->irq, irq);
    }
    for (line = 0; line < BCM2838_I2S_DREQS; line++) {
        if (i2s_asks(s, line) != s->dreq_is[line]) {
            s->dreq_is[line] = !s->dreq_is[line];
            qemu_set_irq(s->dreq[line], s->dreq_is[line]);
        }
    }
}

static void i2s_error(BCM2838I2SState *s, uint32_t cs, uint32_t interrupt)
{
    s->cs |= cs;
    s->intstc |= s->inten & interrupt;
}

static bool i2s_push(I2SFifo *fifo, uint32_t word)
{
    if (fifo->level == BCM2838_I2S_FIFO_SIZE) {
        return false;
    }
    fifo->words[(fifo->first + fifo->level++) % BCM2838_I2S_FIFO_SIZE] = word;
    return true;
}

static bool i2s_pop(I2SFifo *fifo, uint32_t *word)
{
    if (!fifo->level) {
        *word = 0;
        return false;
    }
    *word = fifo->words[fifo->first];
    fifo->first = (fifo->first + 1) % BCM2838_I2S_FIFO_SIZE;
    fifo->level--;
    return true;
}

/* Words of a whole frame in a FIFO */
static unsigned i2s_words(const I2SSlot *slot, bool packed)
{
    return packed ? 1 : slot[0].on + slot[1].on;
}

static bool i2s_in_step(unsigned words, unsigned per_frame)
{
    return !per_frame || words % per_frame == 0;
}

/* SYNC, RXCLR and TXCLR, as soon as two periods of the bit clock are over */
static void i2s_settle(BCM2838I2SState *s)
{
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    if (!s->pending || !s->clocks.bits ||
        (now - s->pending_since) * s->clocks.bits < 2e9) {
        return;
    }
    if (s->pending & CS_RXCLR) {
        s->rx.level = 0;
    }
    if (s->pending & CS_TXCLR) {
        s->tx.level = 0;
    }
    if (s->pending & CS_SYNC) {
        s->cs ^= CS_SYNC;
    }
    s->pending = 0;
    i2s_update(s);
}

/*
 * The wires
 */

static void i2s_received(BCM2838I2SState *s, const I2SSlot *slot, uint32_t word)
{
    unsigned expected = s->rx_slot[0].on + s->rx_slot[1].on;

    if (s->mode & MODE_FRXP) {
        /* The channel that comes first goes to the lower half */
        if (s->received++ == 0 && expected == 2) {
            s->rx_half = word & 0xffff;
            return;
        }
        word = expected == 2 ? s->rx_half | word << 16 : word & 0xffff;
    } else {
        s->received++;
        if (s->cs & CS_RXSEX) {
            word = sextract32(word, 0, slot->width);
        }
    }

    if (!i2s_push(&s->rx, word)) {
        s->frame_lost = true;
        i2s_error(s, CS_RXERR, INT_RXERR);
    }
    if (s->received >= expected) {
        s->received = 0;
        if (s->frame_lost) {
            s->lost++;
        } else {
            s->stored++;
        }
        s->frame_lost = false;
    }
    i2s_update(s);
}

static uint32_t i2s_to_send(BCM2838I2SState *s)
{
    uint32_t word;

    if ((s->mode & MODE_FTXP) && s->taken == 1) {
        s->taken = 0;
        return s->tx_half;
    }
    if (!i2s_pop(&s->tx, &word)) {
        i2s_error(s, CS_TXERR, INT_TXERR);
    }
    s->taken = (s->taken + 1) % MAX(s->tx_slot[0].on + s->tx_slot[1].on, 1);
    if (s->mode & MODE_FTXP) {
        s->tx_half = word >> 16;
        word &= 0xffff;
    }
    i2s_update(s);
    return word;
}

/* One frame of the other side: the block counts its own frames in it */
static void i2s_wires(BCM2838I2SState *s, I2SFrame *f)
{
    int length = MODE_FLEN(s->mode);
    bool invert = s->mode & MODE_FSI;
    unsigned i;
    int c;

    for (i = 0; i < f->clocks; i++) {
        bool fs = f->fs[i] ^ invert, out = false;

        if (s->master) {
            s->count = i;
        } else if (fs && !s->fs_was) {
            s->count = 0;
        } else if (s->count >= 0) {
            s->count = length && s->count == length ? 0 : s->count + 1;
        }
        s->fs_was = fs;
        if (s->count == 0) {
            s->receiving = s->cs & CS_RXON;
            s->sending = s->cs & CS_TXON;
        }

        for (c = 0; c < 2; c++) {
            I2SShift *tx = &s->tx_shift[c], *rx = &s->rx_shift[c];

            if (s->sending && s->tx_slot[c].on &&
                s->count == s->tx_slot[c].position) {
                tx->word = i2s_to_send(s);
                tx->left = s->tx_slot[c].width;
            }
            if (tx->left) {
                out |= extract32(tx->word, --tx->left, 1);
            }

            if (s->receiving && s->rx_slot[c].on &&
                s->count == s->rx_slot[c].position) {
                rx->word = 0;
                rx->left = s->rx_slot[c].width;
            }
            if (rx->left) {
                rx->word = rx->word << 1 | f->in[i];
                if (--rx->left == 0) {
                    i2s_received(s, &s->rx_slot[c], rx->word);
                }
            }
        }
        f->out[i] = out;
    }
}

static bool i2s_pin(BCM2838I2SState *s, unsigned pin)
{
    return s->pins & BIT(pin - BCM2838_I2S_PIN_CLK);
}

/* When frame number n since base has gone over the wires */
static int64_t i2s_time_of(BCM2838I2SState *s, uint64_t n)
{
    return s->base + ceil((double)n * NANOSECONDS_PER_SECOND / s->clocks.rate);
}

static void i2s_one_frame(BCM2838I2SState *s)
{
    I2SFrame *f = &s->frame;
    unsigned i;

    f->heard = (s->cs & CS_RXON) && s->seen;
    f->rate = s->clocks.rate;
    f->end = i2s_time_of(s, s->frames + 1);
    f->fresh = s->fresh;
    s->fresh = false;
    if (s->master) {
        f->clocks = MODE_FLEN(s->mode) + 1;
        for (i = 0; i < f->clocks; i++) {
            f->fs[i] = (i < MODE_FSLEN(s->mode)) ^ !!(s->mode & MODE_FSI);
        }
        memset(f->in, 0, f->clocks);
    }
    if (s->peer) {
        s->peer->frame(s->peer, f);
    }
    if (!i2s_pin(s, BCM2838_I2S_PIN_DIN)) {
        memset(f->in, 0, f->clocks);
    }
    i2s_wires(s, f);
    if (!i2s_pin(s, BCM2838_I2S_PIN_DOUT)) {
        memset(f->out, 0, f->clocks);
    }
    if (s->peer && s->peer->sent) {
        s->peer->sent(s->peer, f);
    }
    s->seen = true;
}

/*
 * Time
 */

/* "The interface is running whenever either TXON or RXON is enabled" */
bool bcm2838_i2s_is_on(BCM2838I2SState *s)
{
    return (s->cs & CS_EN) && (s->cs & (CS_RXON | CS_TXON));
}

bool bcm2838_i2s_is_receiving(BCM2838I2SState *s)
{
    return (s->cs & CS_EN) && (s->cs & CS_RXON);
}

/* Something is on the wires that the block sends or takes */
bool bcm2838_i2s_is_running(BCM2838I2SState *s)
{
    return (s->cs & CS_EN) && s->clocks.rate &&
           ((s->cs & (CS_RXON | CS_TXON)) || s->receiving || s->sending ||
            s->rx_shift[0].left || s->rx_shift[1].left ||
            s->tx_shift[0].left || s->tx_shift[1].left);
}

uint64_t bcm2838_i2s_late(BCM2838I2SState *s)
{
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    if (!bcm2838_i2s_is_running(s)) {
        return 0;
    }
    return (s->forgotten + MAX(now - i2s_time_of(s, s->frames + 1), 0)) /
           SCALE_US;
}

static unsigned i2s_chunk(BCM2838I2SState *s)
{
    return MAX(s->clocks.rate / (s->cs & CS_DMAEN ? DMA_CHUNKS : CPU_CHUNKS),
               1);
}

static uint64_t i2s_frames_since(BCM2838I2SState *s, int64_t then)
{
    return (qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - then) * s->clocks.rate /
           NANOSECONDS_PER_SECOND;
}

static bool i2s_is_very_late(BCM2838I2SState *s)
{
    return i2s_frames_since(s, s->base) >
           s->frames + s->clocks.rate * VERY_LATE_MS / 1000;
}

/*
 * How many frames there should have been since base. But while the interrupt of
 * a DMA block is open, no more than on the board, where it would have come in
 * time: the rest that we are late waits for the guest's answer. So it gets an
 * interrupt for each block. Only when we are very late, it can get several
 * blocks for one.
 */
static uint64_t i2s_due(BCM2838I2SState *s)
{
    uint64_t due = i2s_frames_since(s, s->base);

    if (s->answer != BCM2835_DMA_ANSWERED && !i2s_is_very_late(s)) {
        due = MIN(due, s->asked_frame + i2s_frames_since(s, s->asked_at));
    }
    return due;
}

/* A turn of the timer that comes in time has one chunk to do */
static bool i2s_is_late(BCM2838I2SState *s)
{
    return i2s_due(s) > s->frames + 2 * i2s_chunk(s);
}

static void i2s_count_from_now(BCM2838I2SState *s)
{
    s->base = s->asked_at = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->frames = s->asked_frame = 0;
}

/* The time until now is lost */
static void i2s_forget(BCM2838I2SState *s)
{
    s->forgotten += MAX(qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) -
                        i2s_time_of(s, s->frames), 0);
    i2s_count_from_now(s);
}

/*
 * Has the guest answered the interrupts of its DMA? For both directions, what
 * is worse. left: so many frames, and it loses sound for certain.
 */
static BCM2835DMAAnswer i2s_guest(BCM2838I2SState *s, uint64_t *left)
{
    BCM2835DMAGuest rx = { BCM2835_DMA_ANSWERED }, tx = rx;

    /* Without DMA, or with patience=0, we do not ask */
    if ((s->cs & CS_DMAEN) && s->clocks.rate && s->patience) {
        bcm2835_dma_look_at_guest(s->dma, BCM2835_DREQ_PCM_RX, &rx);
        bcm2835_dma_look_at_guest(s->dma, BCM2835_DREQ_PCM_TX, &tx);
        rx.left /= 4 * MAX(i2s_words(s->rx_slot, s->mode & MODE_FRXP), 1);
        tx.left /= 4 * MAX(i2s_words(s->tx_slot, s->mode & MODE_FTXP), 1);
    }
    *left = tx.answer > rx.answer ? tx.left : rx.left;
    return MAX(rx.answer, tx.answer);
}

/* On the board the guest would have lost sound for so long */
static void i2s_stop_waiting(BCM2838I2SState *s)
{
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    if (s->waiting && now > s->too_late) {
        s->waited += (now - s->too_late) / SCALE_US;
    }
    s->waiting = false;
}

/*
 * In an emulator on a busy computer the guest's processor can stand still for
 * much longer than on the board. So before the DMA destroys sound that the
 * guest has not taken yet, the wires stand still, too, and what they miss comes
 * later. "waited" counts for how long, all in all: with 0 the board would not
 * have lost anything either. A guest that takes longer than "patience" does not
 * look at its interrupts at all: from then on we go on without it. With
 * patience=0 the wires never wait.
 */
static bool i2s_has_to_wait(BCM2838I2SState *s, bool late)
{
    BCM2835DMAAnswer before = s->answer;
    uint64_t left;
    int64_t now;

    s->answer = i2s_guest(s, &left);
    if (s->answer == BCM2835_DMA_ANSWERED) {
        i2s_stop_waiting(s);
        s->gave_up = false;
        return false;
    }
    now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    if (before == BCM2835_DMA_ANSWERED) {
        s->asked_at = late ? now : i2s_time_of(s, s->frames);
        s->asked_frame = s->frames;
    }
    if (s->answer != BCM2835_DMA_FULL || s->gave_up || !bcm2838_i2s_is_on(s)) {
        i2s_stop_waiting(s);
        return false;
    }
    if (!s->waiting) {
        s->waiting = true;
        s->too_late = s->asked_at +
                      (double)(s->frames - s->asked_frame + left) *
                      NANOSECONDS_PER_SECOND / s->clocks.rate;
    }
    if (now > s->too_late + (int64_t)s->patience * SCALE_MS) {
        i2s_stop_waiting(s);
        s->gave_up = true;
        i2s_forget(s);
    }
    return true;
}

/* The guest has to do something before it can take more than its usual chunk */
static bool i2s_guest_is_behind(BCM2838I2SState *s)
{
    return ((s->cs & CS_RXON) &&
            s->rx.level > BCM2838_I2S_FIFO_SIZE - SPARE) ||
           ((s->cs & CS_TXON) && s->tx.level < SPARE);
}

/*
 * The frames up to now. If we are late, a guest that can take them gets more
 * than a chunk, and the rest a little later. So the sound as a whole does not
 * get slower, and a guest that does its work in time loses nothing. After the
 * interrupt of its DMA it always gets the time to do something.
 */
static void i2s_run(BCM2838I2SState *s)
{
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    unsigned chunk = i2s_chunk(s), n = 0;
    uint64_t most = MAX(chunk, s->clocks.rate * AT_ONCE_MS / 1000), due;
    bool wait = i2s_has_to_wait(s, i2s_is_late(s));
    bool late = i2s_is_late(s);         /* the guest's answer can change it */
    BCM2835DMAAnswer before = s->answer;

    s->busy = true;             /* the DMA may write our registers meanwhile */
    if (!s->patience || (before == BCM2835_DMA_ASKS && i2s_is_very_late(s))) {
        most = UINT64_MAX;      /* the ring of the DMA is the limit, or none */
    }
    due = i2s_due(s);
    if (due > s->frames + s->clocks.rate * FORGET_S) {
        i2s_forget(s);
        due = chunk;
    }
    while (!wait && s->frames < due && n < most && bcm2838_i2s_is_running(s) &&
           !(n >= chunk && i2s_guest_is_behind(s))) {
        i2s_one_frame(s);
        s->frames++;
        n++;
        wait = i2s_has_to_wait(s, late);
        if (s->answer > before) {
            n = MAX(n, chunk);
            break;
        }
    }
    s->busy = false;
    if (n && late && s->patience && bcm2838_i2s_is_running(s)) {
        s->pause_until = MAX(s->pause_until, now) +
                         n * (NANOSECONDS_PER_SECOND / PAUSE) / s->clocks.rate;
    }
}

static void i2s_schedule(BCM2838I2SState *s)
{
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), soonest;
    unsigned chunk;

    if (!bcm2838_i2s_is_running(s)) {
        timer_del(s->timer);
        return;
    }
    /* When the block is off, only the last frame goes to its end */
    chunk = bcm2838_i2s_is_on(s) ? i2s_chunk(s) : 1;
    soonest = now + chunk * (NANOSECONDS_PER_SECOND / PAUSE) / s->clocks.rate;
    timer_mod(s->timer, MAX(i2s_time_of(s, s->frames + chunk),
                            MAX(soonest, s->pause_until)));
}

static void i2s_begin(BCM2838I2SState *s)
{
    s->answer = BCM2835_DMA_ANSWERED;
    s->waiting = s->gave_up = false;
    s->base = s->pause_until = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->frames = 0;
    s->forgotten = 0;
    s->fresh = true;
    s->count = -1;
    s->fs_was = true;           /* a frame begins with an edge that we see */
    s->seen = false;
    s->receiving = s->sending = false;
    s->received = s->taken = 0;
    s->frame_lost = false;
    memset(s->rx_shift, 0, sizeof(s->rx_shift));
    memset(s->tx_shift, 0, sizeof(s->tx_shift));
}

/*
 * After a change of anything that the clocks depend on. The frames up to now
 * have gone over the wires already.
 */
static void i2s_find_clocks(BCM2838I2SState *s)
{
    I2SClocks theirs = { }, ours = { };
    bool codec = s->peer && s->peer->clocks(s->peer, &theirs);
    bool clkm = s->mode & MODE_CLKM, fsm = s->mode & MODE_FSM;
    bool on = bcm2838_i2s_is_on(s), others;
    const char *trouble = NULL;

    s->master = false;
    if (!(s->cs & CS_EN) || (s->mode & MODE_CLK_DIS)) {
        /* no clock */
    } else if ((s->mode & MODE_PDME) || (s->gray & GRAY_EN)) {
        trouble = "this model of the I2S block has neither the gray mode nor "
                  "the input for PDM microphones";
    } else if (!i2s_pin(s, BCM2838_I2S_PIN_CLK) ||
               !i2s_pin(s, BCM2838_I2S_PIN_FS)) {
        trouble = "the I2S block runs, but GPIO 18 and 19 are not both "
                  "switched to it (ALT0)";
    } else if (clkm != fsm) {
        trouble = "MODE_A: one of bit clock and frame clock comes from the "
                  "I2S block and the other one does not; the model cannot do "
                  "that";
    } else if (clkm) {
        if (codec) {
            ours = theirs;
        }
        if (ours.rate && ours.rising == !!(s->mode & MODE_CLKI)) {
            trouble = "MODE_A: CLKI makes the I2S block sample at the edge "
                      "where the codec changes its outputs";
        }
    } else if (codec) {
        trouble = "MODE_A: the I2S block drives the clocks, and the codec "
                  "does it, too";
    } else {
        s->master = true;
        ours.bits = clock_get_hz(s->pcm_clk);
        ours.rate = ours.bits / (MODE_FLEN(s->mode) + 1);
        ours.rising = !(s->mode & MODE_CLKI);
        if (ours.bits > FASTEST) {
            trouble = "the PCM clock is faster than 25 MHz";
            ours.bits = ours.rate = 0;
        } else if (!ours.bits) {
            trouble = "the I2S block shall drive the clocks, but the clock "
                      "manager gives it no PCM clock";
        }
    }

    others = ours.rate != s->clocks.rate || ours.bits != s->clocks.bits;
    s->clocks = ours;
    if (!others && on == s->was_on && trouble == s->trouble) {
        return;
    }
    i2s_stop_waiting(s);
    if (others) {
        i2s_count_from_now(s);
        s->forgotten = 0;
        s->fresh = true;
        s->pending_since = s->base;
    }
    s->was_on = on;
    s->trouble = trouble;
    if (s->peer) {
        s->peer->changed(s->peer);
    }
}

void bcm2838_i2s_check(BCM2838I2SState *s)
{
    if (bcm2838_i2s_is_on(s) && s->trouble) {
        i2s_complain(s, s->trouble);
    }
    if (bcm2838_i2s_is_receiving(s) && !i2s_pin(s, BCM2838_I2S_PIN_DIN)) {
        i2s_complain(s, "the I2S block receives, but GPIO 20 is not switched "
                     "to it (ALT0)");
    }
}

/* Before a change: what has been until now, still happens the old way */
void bcm2838_i2s_catch_up(BCM2838I2SState *s)
{
    if (!s->busy) {
        i2s_settle(s);
        if (bcm2838_i2s_is_running(s)) {
            i2s_run(s);
        }
    }
}

/*
 * The guest looks at the flags or at the DMA, or it takes or gives a word: it
 * finds the frames up to now. If we are late, it gets some of them, if it can
 * take them and has had the time for those before.
 */
static void i2s_look_at(BCM2838I2SState *s, int64_t when)
{
    if (s->busy) {
        return;
    }
    i2s_settle(s);
    if (bcm2838_i2s_is_running(s) && when >= s->pause_until &&
        !(i2s_is_late(s) && i2s_guest_is_behind(s))) {
        i2s_run(s);
    }
}

static void i2s_look(BCM2838I2SState *s)
{
    i2s_look_at(s, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
}

static void i2s_dma_looked(Notifier *n, void *data)
{
    i2s_look(container_of(n, BCM2838I2SState, dma_looked));
}

/*
 * It has answered an interrupt. If we are late, it gets the next block now:
 * this thread is awake, and that of our timer may be not. Only a few in a row,
 * so that the rest of the guest has a chance to use them.
 */
static void i2s_dma_answered(Notifier *n, void *data)
{
    BCM2838I2SState *s = container_of(n, BCM2838I2SState, dma_answered);

    i2s_look_at(s, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                   AT_ONCE_MS * SCALE_MS / PAUSE);
}

static void i2s_tick(void *opaque)
{
    BCM2838I2SState *s = opaque;

    if (qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) >= s->pause_until) {
        bcm2838_i2s_catch_up(s);
    }
    i2s_schedule(s);
}

void bcm2838_i2s_changed(BCM2838I2SState *s)
{
    i2s_find_clocks(s);
    i2s_schedule(s);
}

void bcm2838_i2s_attach(BCM2838I2SState *s, I2SPeer *peer)
{
    bcm2838_i2s_catch_up(s);
    s->peer = peer;
    bcm2838_i2s_changed(s);
}

static void i2s_gpio_changed(Notifier *notifier, void *data)
{
    BCM2838I2SState *s = container_of(notifier, BCM2838I2SState, gpio_changed);
    unsigned pins = 0, pin;

    for (pin = BCM2838_I2S_PIN_CLK; pin <= BCM2838_I2S_PIN_DOUT; pin++) {
        if (bcm2838_gpio_function(s->gpio, pin) == BCM2838_FSEL_ALT0) {
            pins |= BIT(pin - BCM2838_I2S_PIN_CLK);
        }
    }
    if (pins != s->pins) {
        bcm2838_i2s_catch_up(s);
        s->pins = pins;
        bcm2838_i2s_changed(s);
    }
}

static void i2s_pcm_clk_changed(void *opaque, ClockEvent event)
{
    bcm2838_i2s_catch_up(opaque);       /* it still knows the old one */
    bcm2838_i2s_changed(opaque);
}

/*
 * Registers
 */

static void i2s_find_slots(I2SSlot *slot, uint32_t reg)
{
    int c;

    for (c = 0; c < 2; c++) {
        uint32_t half = extract32(reg, c ? 0 : 16, 16);

        slot[c].on = half & BIT(14);
        slot[c].position = extract32(half, 4, 10);
        slot[c].width = MIN(extract32(half, 15, 1) * 16 +
                            extract32(half, 0, 4) + 8, 32);
    }
}

static void i2s_check_slots(BCM2838I2SState *s, const I2SSlot *slot,
                            bool packed)
{
    if (!slot[0].on && !slot[1].on) {
        i2s_complain(s, "started with both channels off (RXC_A or TXC_A)");
    }
    if (slot[0].on && slot[1].on &&
        slot[0].position < slot[1].position + slot[1].width &&
        slot[1].position < slot[0].position + slot[0].width) {
        i2s_complain(s, "the two channels of a frame overlap (RXC_A or "
                     "TXC_A)");
    }
    if (packed && (slot[0].width > 16 || slot[1].width > 16)) {
        i2s_complain(s, "packed mode (FRXP or FTXP) with channels of more "
                     "than 16 bits");
    }
}

static uint32_t i2s_status(BCM2838I2SState *s)
{
    uint32_t cs = s->cs;

    cs |= s->rx.level == BCM2838_I2S_FIFO_SIZE ? CS_RXF : 0;
    cs |= s->rx.level ? CS_RXD : 0;
    cs |= i2s_rx_needs_reading(s) ? CS_RXR : 0;
    cs |= s->tx.level ? 0 : CS_TXE;
    cs |= s->tx.level < BCM2838_I2S_FIFO_SIZE ? CS_TXD : 0;
    cs |= i2s_tx_needs_writing(s) ? CS_TXW : 0;
    if (cs & CS_EN) {
        unsigned rx = i2s_words(s->rx_slot, s->mode & MODE_FRXP);
        unsigned tx = i2s_words(s->tx_slot, s->mode & MODE_FTXP);

        if (i2s_in_step(s->rx.level + rx - (rx > 1 ? s->received : 0), rx)) {
            cs |= CS_RXSYNC;
        }
        if (i2s_in_step(s->tx.level + (tx > 1 ? s->taken : 0), tx)) {
            cs |= CS_TXSYNC;
        }
    }
    return cs;
}

static void i2s_write_cs(BCM2838I2SState *s, uint32_t value)
{
    uint32_t old = s->cs;
    bool ran = bcm2838_i2s_is_on(s);

    if (ran && (value & CS_EN) && (value & (CS_RXON | CS_TXON)) &&
        (((value ^ old) & CS_STORED & ~(CS_TXON | CS_RXON | CS_EN)) ||
         (value & (CS_RXCLR | CS_TXCLR)))) {
        i2s_complain(s, "CS_A: only EN, RXON and TXON may change while the "
                     "I2S block runs");
    }

    s->cs = (old & ~CS_STORED & ~(value & (CS_RXERR | CS_TXERR))) |
            (value & CS_STORED);

    s->pending |= value & (CS_RXCLR | CS_TXCLR);
    if ((value ^ old) & CS_SYNC) {
        s->pending |= CS_SYNC;
    } else {
        s->pending &= ~CS_SYNC;
    }
    if ((value & (CS_RXCLR | CS_TXCLR)) || ((value ^ old) & CS_SYNC)) {
        s->pending_since = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    }

    if (!(value & CS_EN)) {
        s->receiving = s->sending = false;
    }
    if (bcm2838_i2s_is_on(s) && !ran && !s->receiving && !s->sending) {
        i2s_begin(s);
    }
    if (value & ~old & CS_RXON) {
        i2s_check_slots(s, s->rx_slot, s->mode & MODE_FRXP);
    }
    if (value & ~old & CS_TXON) {
        i2s_check_slots(s, s->tx_slot, s->mode & MODE_FTXP);
    }
}

static uint64_t i2s_read(void *opaque, hwaddr offset, unsigned size)
{
    BCM2838I2SState *s = opaque;
    uint32_t value = 0;

    i2s_look(s);
    switch (offset) {
    case CS_A:
        value = i2s_status(s);
        break;
    case FIFO_A:
        if (!i2s_pop(&s->rx, &value)) {
            i2s_error(s, CS_RXERR, INT_RXERR);
        }
        i2s_update(s);
        break;
    case MODE_A:
        value = s->mode;
        break;
    case RXC_A:
        value = s->rxc;
        break;
    case TXC_A:
        value = s->txc;
        break;
    case DREQ_A:
        value = s->dreq_a;
        break;
    case INTEN_A:
        value = s->inten;
        break;
    case INTSTC_A:
        value = s->intstc;
        break;
    case GRAY:
        value = s->gray | MIN(s->rx.level, 63) << 16;
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: no register at 0x%"HWADDR_PRIx"\n",
                      __func__, offset);
        break;
    }
    return value;
}

static void i2s_write(void *opaque, hwaddr offset, uint64_t value,
                      unsigned size)
{
    BCM2838I2SState *s = opaque;
    uint32_t *reg = NULL;

    if (offset == FIFO_A) {
        i2s_look(s);
        if (!i2s_push(&s->tx, value)) {
            i2s_error(s, CS_TXERR, INT_TXERR);
        }
        i2s_update(s);
        return;
    }

    switch (offset) {
    case CS_A:
        bcm2838_i2s_catch_up(s);
        i2s_write_cs(s, value);
        i2s_find_clocks(s);
        break;
    case MODE_A:
        reg = &s->mode;
        value &= MAKE_64BIT_MASK(0, 29);
        break;
    case RXC_A:
        reg = &s->rxc;
        break;
    case TXC_A:
        reg = &s->txc;
        break;
    case DREQ_A:
        reg = &s->dreq_a;
        value &= 0x7f7f7f7f;
        break;
    case INTEN_A:
        reg = &s->inten;
        value &= 0xf;
        break;
    case INTSTC_A:
        s->intstc &= ~value;
        break;
    case GRAY:
        reg = &s->gray;
        value &= 0x3;
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: no register at 0x%"HWADDR_PRIx"\n",
                      __func__, offset);
        break;
    }
    if (reg && *reg != value) {
        bcm2838_i2s_catch_up(s);
        if (bcm2838_i2s_is_on(s)) {
            i2s_complain(s, "a register other than CS_A was changed while the "
                         "I2S block runs");
        }
        *reg = value;
        i2s_find_slots(s->rx_slot, s->rxc);
        i2s_find_slots(s->tx_slot, s->txc);
        i2s_find_clocks(s);
    }
    i2s_update(s);
    if (!s->busy) {
        i2s_schedule(s);
    }
}

static const MemoryRegionOps i2s_ops = {
    .read = i2s_read,
    .write = i2s_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

/*
 * The device
 */

/* For people: the last frame, a line for each wire */
static char *i2s_get_wires(Object *obj, Error **errp)
{
    BCM2838I2SState *s = BCM2838_I2S(obj);
    GString *text = g_string_new("fs   ");
    unsigned i;

    i2s_look(s);
    for (i = 0; i < s->frame.clocks; i++) {
        g_string_append_c(text, '0' + s->frame.fs[i]);
    }
    g_string_append(text, "\nin   ");
    for (i = 0; i < s->frame.clocks; i++) {
        g_string_append_c(text, '0' + s->frame.in[i]);
    }
    g_string_append(text, "\nout  ");
    for (i = 0; i < s->frame.clocks; i++) {
        g_string_append_c(text, '0' + s->frame.out[i]);
    }
    return g_string_free(text, false);
}

static void i2s_reset(DeviceState *dev)
{
    BCM2838I2SState *s = BCM2838_I2S(dev);

    s->cs = s->mode = s->rxc = s->txc = 0;
    s->inten = s->intstc = s->gray = 0;
    s->dreq_a = DREQ_RESET;
    s->rx.level = s->tx.level = 0;
    s->pending = 0;
    i2s_find_slots(s->rx_slot, 0);
    i2s_find_slots(s->tx_slot, 0);
    i2s_begin(s);
    i2s_find_clocks(s);
    i2s_update(s);
    i2s_schedule(s);
}

static void i2s_init(Object *obj)
{
    BCM2838I2SState *s = BCM2838_I2S(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &i2s_ops, s, TYPE_BCM2838_I2S, 0x24);
    /* The DMA uses the FIFO while the guest writes a register: see update */
    s->iomem.disable_reentrancy_guard = true;
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
    qdev_init_gpio_out_named(DEVICE(obj), s->dreq, "dreq", BCM2838_I2S_DREQS);
    s->pcm_clk = qdev_init_clock_in(DEVICE(obj), "pcm-clk",
                                    i2s_pcm_clk_changed, s, ClockUpdate);
    object_property_add_uint64_ptr(obj, "waited", &s->waited,
                                   OBJ_PROP_FLAG_READ);
    object_property_set_description(obj, "waited", "microseconds by which the "
        "guest was too late with the interrupts of its DMA");
}

static void i2s_realize(DeviceState *dev, Error **errp)
{
    BCM2838I2SState *s = BCM2838_I2S(dev);

    if (!s->gpio || !s->dma) {
        error_setg(errp, "the properties \"gpio\" and \"dma\" have to be set");
        return;
    }
    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, i2s_tick, s);
    s->gpio_changed.notify = i2s_gpio_changed;
    bcm2838_gpio_add_notifier(s->gpio, &s->gpio_changed);
    s->dma_looked.notify = i2s_dma_looked;
    notifier_list_add(&s->dma->looked, &s->dma_looked);
    s->dma_answered.notify = i2s_dma_answered;
    notifier_list_add(&s->dma->answered, &s->dma_answered);
}

static const Property i2s_properties[] = {
    DEFINE_PROP_LINK("gpio", BCM2838I2SState, gpio, TYPE_BCM2838_GPIO,
                     BCM2838GpioState *),
    DEFINE_PROP_LINK("dma", BCM2838I2SState, dma, TYPE_BCM2835_DMA,
                     BCM2835DMAState *),
    DEFINE_PROP_UINT32("patience", BCM2838I2SState, patience, 1000),
};

static const VMStateDescription vmstate_i2s = {
    .name = TYPE_BCM2838_I2S,
    .unmigratable = 1,
};

static void i2s_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = i2s_realize;
    dc->vmsd = &vmstate_i2s;
    dc->desc = "PCM / I2S block of the BCM2711";
    device_class_set_legacy_reset(dc, i2s_reset);
    device_class_set_props(dc, i2s_properties);
    object_class_property_add_str(klass, "wires", i2s_get_wires, NULL);
    object_class_property_set_description(klass, "wires",
        "the last frame on the wires, one figure for each bit clock");
}

static const TypeInfo i2s_info = {
    .name = TYPE_BCM2838_I2S,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(BCM2838I2SState),
    .instance_init = i2s_init,
    .class_init = i2s_class_init,
};

static void i2s_register_types(void)
{
    type_register_static(&i2s_info);
}

type_init(i2s_register_types)
