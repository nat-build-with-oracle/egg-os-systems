/*
 * ReSpeaker 2-Mics Pi HAT: two microphones, a button and three lights on the
 * header of a Raspberry Pi 4
 *
 * After the schematics of Seeed. Both versions of the board exist:
 *
 *   version=1     WM8960 at I2C address 0x1a, crystal 24 MHz. Both of its pins
 *                 for the frame clock hang on GPIO 19
 *   version=2     TLV320AIC3104 at address 0x18, crystal 24.576 MHz. The
 *                 microphones get their power from its pin MICBIAS
 *
 *
 * In version 2 an amplifier (TPA2005D1, 5 V, gain 2) hangs on both line outputs
 * of the codec, left and right added up, and on it the socket for a
 * loudspeaker. Nothing can switch that amplifier off. Property "speaker": a
 * file for the voltage there, signed 16 bit numbers in mV, 48000 a second, for
 * as long as a DAC is not muted.
 *
 * What the microphones hear comes from a character device: signed 16-bit
 * little endian samples, left (MIC1) and right (MIC2), 48000 frames a second,
 * without any header. Full scale is full scale of the codec at 0 dB. The sound
 * waits here until the guest records it.
 *
 *   -chardev socket,id=ear,path=hat.sock,server=on,wait=off
 *   -device respeaker-2mic,id=hat,version=2,chardev=ear
 *
 *   buffer=MS     take no more than this from the character device, the rest
 *                 waits there (default 200). A sound begins when all of it is
 *                 here, or so much of it
 *   latency=MS    for a live source: when more than this is waiting, the
 *                 oldest is dropped, and the sender never has to wait
 *                 (default 0: off). Can be changed at any time
 *   drift=PPM     its crystal is faster than the computer's clock by so many
 *                 millionths, or slower (less than 0). Can be changed at any
 *                 time (default 0)
 *   button        true while it is held down
 *
 * To be read with qom-get:
 *   rate          frames a second on the wires, without the drift; 0: no clock
 *   pushed        frames that came from the character device
 *   delivered     frames that reached the FIFO of the I2S block
 *   silence       how many frames were silence because nothing was waiting
 *   lost          frames that found the FIFO full
 *   dropped       frames that were dropped because of latency
 *   waiting       frames that wait for the guest now
 *   late          so many microseconds are the wires behind the board's since
 *                 the guest has started them, because this computer is busy.
 *                 Those frames still come, unless it is more than 10 seconds
 *   lights        what the three lights show: "RRGGBB/31 ..." with the
 *                 brightness, 0 to 31. The first one is next to the Pi's data
 *   path          for each microphone the gain on its way to the data, or why
 *                 nothing of it arrives
 *   registers     all registers of the codec, by number
 *   loudest       the highest voltage at the loudspeaker so far, in mV
 *   possible      the highest that the registers have allowed at any moment so
 *                 far, whatever the guest might have sent: also between two
 *                 writes. More than 1000 is a complaint: 4 ohm hang there, and
 *                 the sheet of the amplifier wants 6.4
 *   right         the highest voltage that came from the right line output
 *   played        samples in the file
 *   complaints    everything that would not work on the real board, a line for
 *                 each; write "" to forget them
 *
 * The board has no line for a reset. So a restart of the Pi, and system_reset,
 * leave codec and lights as they are; both are new only in a new emulator.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include "qemu/bitops.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "qapi/error.h"
#include "qapi/qapi-builtin-visit.h"
#include "qapi/visitor.h"
#include "chardev/char-fe.h"
#include "hw/arm/bcm2838_peripherals.h"
#include "hw/audio/hat_codec.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/qdev-properties-system.h"
#include "hw/ssi/ssi.h"
#include "migration/vmstate.h"
#include "qom/object.h"

#define TYPE_RESPEAKER_2MIC "respeaker-2mic"
OBJECT_DECLARE_SIMPLE_TYPE(ReSpeaker, RESPEAKER_2MIC)

#define TYPE_RESPEAKER_LIGHTS "respeaker-lights"
OBJECT_DECLARE_SIMPLE_TYPE(ReSpeakerLights, RESPEAKER_LIGHTS)

/* The header */
#define PIN_I2C_DATA    2
#define PIN_I2C_CLOCK   3
#define PIN_LIGHT_DATA  10
#define PIN_LIGHT_CLOCK 11
#define PIN_BUTTON      17

#define FRAME           4                       /* bytes */
#define FRAMES_PER_MS   (HAT_SOUND_RATE / 1000)
#define MAX_MS          10000                   /* for the properties */
#define BEGINS_MS       250                     /* QEMU may be late, too */
#define MAX_DRIFT       10000
#define RING            ((FRAMES_PER_MS * MAX_MS + 4096) * FRAME)

#define COMPLAINTS      64

/* A line output gives 1.414 Vrms, and the amplifier doubles it */
#define SPEAKER_MV      4000.0
#define SUPPLY_MV       5000.0
#define ALLOWED_MV      1000.0
/* When the guest has left everything alone for so long, it is done with it */
#define SETTLED_NS      (20 * SCALE_MS)

#define LIGHTS          3

/* SPI: the bits of CS that say how the clock looks */
#define SPI_CPHA        BIT(2)
#define SPI_CPOL        BIT(3)

/* Three APA102 in a row: each one takes the first frame that it sees */
struct ReSpeakerLights {
    SSIPeripheral parent_obj;

    ReSpeaker *board;
    bool clock;                 /* the last level of a clock made by hand */

    unsigned zeros;             /* in a row */
    int light;                  /* whose frame comes; -1: wait for a start */
    unsigned bits;              /* of that frame */
    uint32_t frame;
    struct {
        uint32_t shown, next;
        unsigned clocks;        /* until it is shown; 0: there is no next */
    } lamp[LIGHTS];
};

struct ReSpeaker {
    DeviceState parent_obj;

    uint32_t version;
    CharFrontend chr;
    uint32_t buffer_ms, latency_ms;

    BCMSocPeripheralBaseState *pi;
    BCM2838GpioState *gpio;
    BCM2838I2SState *i2s;
    HatCodec *codec;
    ReSpeakerLights *lights;

    HatBoard on_board;
    Notifier gpio_changed;
    QEMUTimer *settled;
    bool button;

    /* What was heard and not recorded yet. The last frame may be incomplete */
    uint8_t *ring;
    uint32_t oldest, used;
    bool sender_waits;
    bool more;                  /* came since QEMU asked for room */
    uint32_t begins;            /* silence before a sound, so many at most */
    uint64_t taken, silence, dropped;

    /* The loudspeaker, in mV */
    char *speaker;
    FILE *file;
    double loudest, possible, right;
    uint64_t played;

    GPtrArray *complaints;
};

/*
 * Complaints
 */

static void respeaker_complain(ReSpeaker *s, const char *text)
{
    if (s->complaints->len >= COMPLAINTS ||
        g_ptr_array_find_with_equal_func(s->complaints, text, g_str_equal,
                                         NULL)) {
        return;
    }
    g_ptr_array_add(s->complaints, g_strdup(text));
    qemu_log_mask(LOG_GUEST_ERROR, TYPE_RESPEAKER_2MIC ": %s\n", text);
}

static void respeaker_complains(HatBoard *board, const char *text)
{
    respeaker_complain(container_of(board, ReSpeaker, on_board), text);
}

/* Something has changed: look at it when the guest has finished */
static void respeaker_changed(HatBoard *board)
{
    ReSpeaker *s = container_of(board, ReSpeaker, on_board);
    HatCodecClass *hc = HAT_CODEC_GET_CLASS(s->codec);

    if (hc->most) {                             /* at once, not when settled */
        double most = (hc->most(s->codec, 0) + hc->most(s->codec, 1)) *
                      SPEAKER_MV;

        s->possible = MAX(s->possible, MIN(most, SUPPLY_MV));
        if (most > ALLOWED_MV) {
            respeaker_complain(s, "the loudspeaker can get more than 1000 mV: "
                               "too much for 4 ohm at this amplifier");
        }
    }
    timer_mod(s->settled, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + SETTLED_NS);
}

static bool respeaker_is_output(ReSpeaker *s, unsigned pin)
{
    return bcm2838_gpio_function(s->gpio, pin) == BCM2838_FSEL_GPIO_OUT;
}

static void respeaker_settled(void *opaque)
{
    ReSpeaker *s = opaque;

    if (s->codec->port.master && s->codec->port.bit_rate &&
        (respeaker_is_output(s, BCM2838_I2S_PIN_CLK) ||
         respeaker_is_output(s, BCM2838_I2S_PIN_FS))) {
        respeaker_complain(s, "GPIO 18 or 19 is an output, and the codec "
                           "drives the same wire");
    }
    HAT_CODEC_GET_CLASS(s->codec)->check(s->codec,
        bcm2838_i2s_is_on(s->i2s) && bcm2838_i2s_is_receiving(s->i2s));
    bcm2838_i2s_check(s->i2s);
}

/*
 * Sound
 */

static void respeaker_forget(ReSpeaker *s, uint32_t bytes)
{
    s->oldest = (s->oldest + bytes) % RING;
    s->used -= bytes;
}

static void respeaker_keep_latency(ReSpeaker *s)
{
    uint32_t most = FRAMES_PER_MS * s->latency_ms;
    uint32_t waiting = s->used / FRAME;

    if (s->latency_ms && waiting > most) {
        respeaker_forget(s, (waiting - most) * FRAME);
        s->dropped += waiting - most;
    }
}

static uint32_t respeaker_room(ReSpeaker *s)
{
    uint32_t most = s->latency_ms ? RING
                                  : FRAMES_PER_MS * s->buffer_ms * FRAME;

    return most > s->used ? most - s->used : 0;
}

/*
 * QEMU reads what was sent in small pieces, one in each round of its main loop,
 * and asks for room before. On a busy computer much time can go by between two
 * rounds, and a sound would have a hole after its first piece. So what comes
 * after silence begins when nothing more has come since QEMU asked last, or
 * when there is no room for more. A live source (latency) has nothing more: for
 * it that would only make the holes longer.
 */
static int respeaker_can_receive(void *opaque)
{
    ReSpeaker *s = opaque;
    uint32_t room = respeaker_room(s);

    if (!s->more || !room) {
        s->begins = 0;
    }
    s->more = false;
    s->sender_waits = !room;
    return room;
}

static void respeaker_receive(void *opaque, const uint8_t *data, int size)
{
    ReSpeaker *s = opaque;
    uint32_t end = (s->oldest + s->used) % RING;
    uint32_t first = MIN(size, RING - end);

    assert(size <= RING - s->used);
    if (s->used < FRAME && !s->latency_ms) {
        s->begins = BEGINS_MS * FRAMES_PER_MS;
    }
    s->more = true;
    memcpy(s->ring + end, data, first);
    memcpy(s->ring, data + first, size - first);
    s->used += size;
    respeaker_keep_latency(s);
    if (s->begins) {
        qemu_chr_fe_accept_input(&s->chr);      /* the next round at once */
    }
}

static void respeaker_event(void *opaque, QEMUChrEvent event)
{
    ReSpeaker *s = opaque;

    /* Somebody else sends now, and begins with a left sample */
    if (event == CHR_EVENT_OPENED || event == CHR_EVENT_CLOSED) {
        s->used -= s->used % FRAME;
        s->begins = 0;                          /* nothing more will come */
    }
}

static void respeaker_listen(HatBoard *board, int16_t sound[2])
{
    ReSpeaker *s = container_of(board, ReSpeaker, on_board);

    if (s->used < FRAME || s->begins) {
        sound[0] = sound[1] = 0;
        s->silence++;
        s->begins -= !!s->begins;
        return;
    }
    sound[0] = lduw_le_p(s->ring + s->oldest);  /* RING has whole frames */
    sound[1] = lduw_le_p(s->ring + s->oldest + 2);
    respeaker_forget(s, FRAME);
    s->taken++;
    if (s->sender_waits && respeaker_room(s) >= FRAMES_PER_MS * FRAME) {
        s->sender_waits = false;
        qemu_chr_fe_accept_input(&s->chr);
    }
}

static void respeaker_speak(HatBoard *board, const double sound[2])
{
    ReSpeaker *s = container_of(board, ReSpeaker, on_board);
    double mv = (sound[0] + sound[1]) * SPEAKER_MV;
    int16_t sample = rint(MAX(-SUPPLY_MV, MIN(SUPPLY_MV, mv)));

    s->loudest = MAX(s->loudest, fabs(mv));
    s->right = MAX(s->right, fabs(sound[1]) * SPEAKER_MV);
    s->played++;
    if (s->speaker && !s->file) {
        s->file = fopen(s->speaker, "wb");
        if (!s->file) {
            qemu_log("%s: cannot write %s\n", TYPE_RESPEAKER_2MIC, s->speaker);
            g_free(s->speaker);
            s->speaker = NULL;
        }
    }
    if (s->file) {
        fwrite(&sample, sizeof(sample), 1, s->file);
        if (s->played % HAT_SOUND_RATE == 0) {
            fflush(s->file);
        }
    }
}

/*
 * Lights
 */

/* A rising edge of their clock */
static void respeaker_light_bit(ReSpeakerLights *s, bool bit)
{
    int i;

    for (i = 0; i < LIGHTS; i++) {
        if (s->lamp[i].clocks && --s->lamp[i].clocks == 0) {
            s->lamp[i].shown = s->lamp[i].next;
        }
    }

    s->zeros = bit ? 0 : s->zeros + 1;
    if (s->zeros == 32) {
        s->light = s->bits = 0;                 /* a start frame */
    }
    if (s->light < 0 || s->light >= LIGHTS || (!s->bits && !bit)) {
        return;                                 /* a frame begins with a 1 */
    }
    s->frame = s->frame << 1 | bit;
    if (++s->bits < 32) {
        return;
    }
    if (s->frame >> 29 != 7) {
        respeaker_complain(s->board, "the frame of a light does not begin "
                           "with three ones");
    }
    /*
     * Each light passes the data on half a clock later. The falling edge
     * after the last bit is enough for the second one, but the third needs
     * one more clock: this is what the ones at the end are good for.
     */
    s->lamp[s->light].next = s->frame & 0x1fffffff;
    s->lamp[s->light].clocks = s->light / 2;
    if (!s->lamp[s->light].clocks) {
        s->lamp[s->light].shown = s->lamp[s->light].next;
    }
    s->bits = 0;
    s->light++;
}

static uint32_t respeaker_lights_transfer(SSIPeripheral *dev, uint32_t byte)
{
    ReSpeakerLights *s = RESPEAKER_LIGHTS(dev);
    ReSpeaker *board = s->board;
    uint32_t mode = board->pi->spi[0].cs & (SPI_CPHA | SPI_CPOL);
    int i;

    if (bcm2838_gpio_function(board->gpio, PIN_LIGHT_DATA) !=
        BCM2838_FSEL_ALT0 ||
        bcm2838_gpio_function(board->gpio, PIN_LIGHT_CLOCK) !=
        BCM2838_FSEL_ALT0) {
        respeaker_complain(board, "SPI0 sends, but GPIO 10 and 11 are not "
                           "switched to it (ALT0)");
        return 0;
    }
    if (mode != 0 && mode != (SPI_CPHA | SPI_CPOL)) {
        respeaker_complain(board, "SPI0 is not in mode 0 or 3: the data "
                           "changes when the lights look at it");
        return 0;
    }
    for (i = 7; i >= 0; i--) {
        respeaker_light_bit(s, extract32(byte, i, 1));
    }
    return 0;                                   /* nothing is on MISO */
}

static void respeaker_gpio_changed(Notifier *notifier, void *data)
{
    ReSpeaker *s = container_of(notifier, ReSpeaker, gpio_changed);
    bool clock = respeaker_is_output(s, PIN_LIGHT_CLOCK) &&
                 bcm2838_gpio_level(s->gpio, PIN_LIGHT_CLOCK);

    if (clock && !s->lights->clock) {
        respeaker_light_bit(s->lights,
                            respeaker_is_output(s, PIN_LIGHT_DATA) &&
                            bcm2838_gpio_level(s->gpio, PIN_LIGHT_DATA));
    }
    s->lights->clock = clock;
    if (s->button && respeaker_is_output(s, PIN_BUTTON)) {
        respeaker_complain(s, "GPIO 17 is an output while the button connects "
                           "it with ground");
    }
}

static void respeaker_lights_realize(SSIPeripheral *dev, Error **errp)
{
    RESPEAKER_LIGHTS(dev)->light = -1;          /* no start frame yet */
}

static void respeaker_lights_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    SSIPeripheralClass *sc = SSI_PERIPHERAL_CLASS(klass);

    dc->desc = "Lights of the ReSpeaker 2-Mics Pi HAT";
    dc->user_creatable = false;
    sc->realize = respeaker_lights_realize;
    /* There is no chip select: they see everything */
    sc->transfer_raw = respeaker_lights_transfer;
    sc->cs_polarity = SSI_CS_NONE;
}

/*
 * The board
 */

static double respeaker_i2c_clock(HatBoard *board)
{
    ReSpeaker *s = container_of(board, ReSpeaker, on_board);

    if (bcm2838_gpio_function(s->gpio, PIN_I2C_DATA) != BCM2838_FSEL_ALT0 ||
        bcm2838_gpio_function(s->gpio, PIN_I2C_CLOCK) != BCM2838_FSEL_ALT0) {
        return 0;
    }
    return bcm2835_i2c_scl_hz(&s->pi->i2c[1]);
}

static void respeaker_hold_button(ReSpeaker *s)
{
    bcm2838_gpio_drive(s->gpio, PIN_BUTTON, !s->button);
}

static void respeaker_realize(DeviceState *dev, Error **errp)
{
    static const struct {
        const char *codec, *wiring;
        double crystal;
    } versions[] = {
        { TYPE_WM8960, "lrc-tied", 24000000 },
        { TYPE_TLV320AIC3104, "mic-on-bias", 24576000 },
    };
    ReSpeaker *s = RESPEAKER_2MIC(dev);
    Object *pi = object_resolve_path_type("", TYPE_BCM_SOC_PERIPHERALS_BASE,
                                          NULL);
    DeviceState *codec, *lights;

    if (!pi) {
        error_setg(errp, "this board needs the header of a Raspberry Pi "
                   "(machine raspi4b or raspi3ap)");
        return;
    }
    if (s->version < 1 || s->version > ARRAY_SIZE(versions)) {
        error_setg(errp, "version must be 1 (WM8960) or 2 (TLV320AIC3104)");
        return;
    }
    if (!s->buffer_ms || s->buffer_ms > MAX_MS) {
        error_setg(errp, "buffer must be 1 to %d ms", MAX_MS);
        return;
    }
    s->pi = BCM_SOC_PERIPHERALS_BASE(pi);
    s->gpio = BCM2838_GPIO(object_resolve_path_component(pi, "gpio"));
    s->i2s = BCM2838_I2S(object_resolve_path_component(pi, "i2s"));
    if (s->i2s->peer) {
        error_setg(errp, "there is another board on the header already");
        return;
    }
    s->ring = g_malloc(RING);
    s->settled = timer_new_ns(QEMU_CLOCK_VIRTUAL, respeaker_settled, s);

    s->on_board.crystal = versions[s->version - 1].crystal;
    s->on_board.i2c_clock = respeaker_i2c_clock;
    s->on_board.listen = respeaker_listen;
    s->on_board.speak = respeaker_speak;
    s->on_board.complain = respeaker_complains;
    s->on_board.changed = respeaker_changed;
    codec = qdev_new(versions[s->version - 1].codec);
    s->codec = HAT_CODEC(codec);
    object_property_add_child(OBJECT(s), "codec", OBJECT(codec));
    qdev_prop_set_bit(codec, versions[s->version - 1].wiring, true);
    hat_codec_connect(s->codec, &s->on_board, s->i2s);
    if (!qdev_realize_and_unref(codec, BUS(s->pi->i2c[1].bus), errp)) {
        return;
    }

    lights = qdev_new(TYPE_RESPEAKER_LIGHTS);
    s->lights = RESPEAKER_LIGHTS(lights);
    s->lights->board = s;
    object_property_add_child(OBJECT(s), "lamps", OBJECT(lights));
    if (!ssi_realize_and_unref(lights, s->pi->spi[0].bus, errp)) {
        return;
    }

    s->gpio_changed.notify = respeaker_gpio_changed;
    bcm2838_gpio_add_notifier(s->gpio, &s->gpio_changed);
    respeaker_hold_button(s);

    qemu_chr_fe_set_handlers(&s->chr, respeaker_can_receive, respeaker_receive,
                             respeaker_event, NULL, s, NULL, true);
}

/*
 * Properties
 */

static bool respeaker_get_button(Object *obj, Error **errp)
{
    return RESPEAKER_2MIC(obj)->button;
}

static void respeaker_set_button(Object *obj, bool down, Error **errp)
{
    ReSpeaker *s = RESPEAKER_2MIC(obj);

    s->button = down;
    if (DEVICE(s)->realized) {
        respeaker_hold_button(s);
    }
}

static char *respeaker_get_lights(Object *obj, Error **errp)
{
    ReSpeaker *s = RESPEAKER_2MIC(obj);
    GString *text = g_string_new("");
    int i;

    for (i = 0; i < LIGHTS; i++) {
        /* On the wire: 5 bits of brightness, blue, green, red */
        uint32_t c = s->lights ? s->lights->lamp[i].shown : 0;

        g_string_append_printf(text, "%s%02x%02x%02x/%u", i ? " " : "",
                               c & 0xff, extract32(c, 8, 8),
                               extract32(c, 16, 8), extract32(c, 24, 5));
    }
    return g_string_free(text, false);
}

static char *respeaker_get_path(Object *obj, Error **errp)
{
    ReSpeaker *s = RESPEAKER_2MIC(obj);
    GString *text = g_string_new("");
    int c;

    for (c = 0; c < 2 && s->codec; c++) {
        double gain = 0;
        const char *why;

        hat_codec_catch_up(s->codec);
        why = HAT_CODEC_GET_CLASS(s->codec)->path(s->codec, c, &gain);
        g_string_append_printf(text, "%sMIC%d: ", c ? "\n" : "", c + 1);
        if (why) {
            g_string_append(text, why);
        } else {
            g_string_append_printf(text, "%+.2f dB", gain);
        }
    }
    return g_string_free(text, false);
}

static char *respeaker_get_registers(Object *obj, Error **errp)
{
    ReSpeaker *s = RESPEAKER_2MIC(obj);

    return s->codec ? HAT_CODEC_GET_CLASS(s->codec)->registers(s->codec)
                    : g_strdup("");
}

static char *respeaker_get_complaints(Object *obj, Error **errp)
{
    ReSpeaker *s = RESPEAKER_2MIC(obj);
    GString *text = g_string_new("");
    unsigned i;

    for (i = 0; i < s->complaints->len; i++) {
        g_string_append_printf(text, "%s%s", i ? "\n" : "",
                               (char *)g_ptr_array_index(s->complaints, i));
    }
    return g_string_free(text, false);
}

static void respeaker_set_complaints(Object *obj, const char *text,
                                     Error **errp)
{
    if (*text) {
        error_setg(errp, "complaints can only be set to \"\"");
        return;
    }
    g_ptr_array_set_size(RESPEAKER_2MIC(obj)->complaints, 0);
}

enum { RATE, PUSHED, DELIVERED, SILENCE, LOST, DROPPED, WAITING, LATE, LOUDEST,
       POSSIBLE, RIGHT, PLAYED };

static const char *const respeaker_numbers[] = {
    [RATE] = "rate",
    [PUSHED] = "pushed",
    [DELIVERED] = "delivered",
    [SILENCE] = "silence",
    [LOST] = "lost",
    [DROPPED] = "dropped",
    [WAITING] = "waiting",
    [LATE] = "late",
    [LOUDEST] = "loudest",
    [POSSIBLE] = "possible",
    [RIGHT] = "right",
    [PLAYED] = "played",
};

static uint64_t respeaker_rate(ReSpeaker *s)
{
    if (!s->codec) {
        return 0;
    }
    hat_codec_catch_up(s->codec);
    if (s->codec->port.master) {
        return s->codec->port.bit_rate ? rint(s->codec->port.rate) : 0;
    }
    return rint(s->i2s->clocks.rate);
}

static void respeaker_get_number(Object *obj, Visitor *v, const char *name,
                                 void *opaque, Error **errp)
{
    ReSpeaker *s = RESPEAKER_2MIC(obj);
    uint64_t value = 0;

    if (s->codec) {
        bcm2838_i2s_catch_up(s->i2s);
    }
    switch ((uintptr_t)opaque) {
    case RATE:
        value = respeaker_rate(s);
        break;
    case PUSHED:
        value = s->taken + s->dropped + s->used / FRAME;
        break;
    case DELIVERED:
        value = s->i2s ? s->i2s->stored : 0;
        break;
    case SILENCE:
        value = s->silence;
        break;
    case LOST:
        value = s->i2s ? s->i2s->lost : 0;
        break;
    case DROPPED:
        value = s->dropped;
        break;
    case WAITING:
        value = s->used / FRAME;
        break;
    case LATE:
        value = s->i2s ? bcm2838_i2s_late(s->i2s) : 0;
        break;
    case LOUDEST:
        value = ceil(s->loudest);
        break;
    case POSSIBLE:
        value = ceil(s->possible);
        break;
    case RIGHT:
        value = ceil(s->right);
        break;
    case PLAYED:
        value = s->played;
        if (s->file) {
            fflush(s->file);
        }
        break;
    }
    visit_type_uint64(v, name, &value, errp);
}

static void respeaker_get_latency(Object *obj, Visitor *v, const char *name,
                                  void *opaque, Error **errp)
{
    visit_type_uint32(v, name, &RESPEAKER_2MIC(obj)->latency_ms, errp);
}

static void respeaker_set_latency(Object *obj, Visitor *v, const char *name,
                                  void *opaque, Error **errp)
{
    ReSpeaker *s = RESPEAKER_2MIC(obj);
    uint32_t ms;

    if (!visit_type_uint32(v, name, &ms, errp)) {
        return;
    }
    if (ms > MAX_MS) {
        error_setg(errp, "latency must be 0 to %d ms", MAX_MS);
        return;
    }
    s->latency_ms = ms;
    if (DEVICE(s)->realized) {
        respeaker_keep_latency(s);
        qemu_chr_fe_accept_input(&s->chr);
    }
}

static void respeaker_get_drift(Object *obj, Visitor *v, const char *name,
                                void *opaque, Error **errp)
{
    visit_type_int32(v, name, &RESPEAKER_2MIC(obj)->on_board.drift, errp);
}

static void respeaker_set_drift(Object *obj, Visitor *v, const char *name,
                                void *opaque, Error **errp)
{
    ReSpeaker *s = RESPEAKER_2MIC(obj);
    int32_t ppm;

    if (!visit_type_int32(v, name, &ppm, errp)) {
        return;
    }
    if (ppm < -MAX_DRIFT || ppm > MAX_DRIFT) {
        error_setg(errp, "drift must be -%d to %d", MAX_DRIFT, MAX_DRIFT);
        return;
    }
    if (DEVICE(s)->realized) {
        hat_codec_before_change(s->codec);
    }
    s->on_board.drift = ppm;
    if (DEVICE(s)->realized) {
        hat_codec_after_change(s->codec);
    }
}

static void respeaker_init(Object *obj)
{
    RESPEAKER_2MIC(obj)->complaints = g_ptr_array_new_with_free_func(g_free);
}

static void respeaker_finalize(Object *obj)
{
    g_ptr_array_unref(RESPEAKER_2MIC(obj)->complaints);
    g_free(RESPEAKER_2MIC(obj)->ring);
}

static const VMStateDescription vmstate_respeaker = {
    .name = TYPE_RESPEAKER_2MIC,
    .unmigratable = 1,
};

static const Property respeaker_properties[] = {
    DEFINE_PROP_UINT32("version", ReSpeaker, version, 0),
    DEFINE_PROP_CHR("chardev", ReSpeaker, chr),
    DEFINE_PROP_UINT32("buffer", ReSpeaker, buffer_ms, 200),
    DEFINE_PROP_STRING("speaker", ReSpeaker, speaker),
};

static void respeaker_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    uintptr_t i;

    dc->realize = respeaker_realize;
    dc->desc = "ReSpeaker 2-Mics Pi HAT";
    dc->vmsd = &vmstate_respeaker;
    dc->hotpluggable = false;
    device_class_set_props(dc, respeaker_properties);
    set_bit(DEVICE_CATEGORY_SOUND, dc->categories);

    for (i = 0; i < ARRAY_SIZE(respeaker_numbers); i++) {
        object_class_property_add(klass, respeaker_numbers[i], "uint64",
                                  &uint64_type_info, respeaker_get_number,
                                  NULL, NULL, (void *)i);
    }
    object_class_property_add(klass, "latency", "uint32", &uint32_type_info,
                              respeaker_get_latency, respeaker_set_latency,
                              NULL, NULL);
    object_class_property_add(klass, "drift", "int32", &int32_type_info,
                              respeaker_get_drift, respeaker_set_drift, NULL,
                              NULL);
    object_class_property_add_bool(klass, "button", respeaker_get_button,
                                   respeaker_set_button);
    object_class_property_add_str(klass, "lights", respeaker_get_lights, NULL);
    object_class_property_add_str(klass, "path", respeaker_get_path, NULL);
    object_class_property_add_str(klass, "registers", respeaker_get_registers,
                                  NULL);
    object_class_property_add_str(klass, "complaints",
                                  respeaker_get_complaints,
                                  respeaker_set_complaints);
}

static const TypeInfo respeaker_types[] = {
    {
        .name = TYPE_RESPEAKER_2MIC,
        .parent = TYPE_DEVICE,
        .instance_size = sizeof(ReSpeaker),
        .instance_init = respeaker_init,
        .instance_finalize = respeaker_finalize,
        .class_init = respeaker_class_init,
    }, {
        .name = TYPE_RESPEAKER_LIGHTS,
        .parent = TYPE_SSI_PERIPHERAL,
        .instance_size = sizeof(ReSpeakerLights),
        .class_init = respeaker_lights_class_init,
    }
};

DEFINE_TYPES(respeaker_types)
