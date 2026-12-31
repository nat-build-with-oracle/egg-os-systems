/*
 * An audio codec between two microphones, an I2C bus and an I2S block: what
 * the kinds of them have in common
 *
 * The codec puts its data on the wires bit by bit, in the format that its
 * registers say, after the edges of the frame clock: its own as master, that
 * of the Pi as slave. As slave its converters usually still run with its own
 * crystal. Then now and then a sample is lost or comes twice, as on the board.
 *
 * Without a filter: a converter that does not run at 48000 Hz takes what lies
 * between two samples on a straight line. The delay of the filters in the
 * chips (less than half a millisecond) is not here either.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include "qemu/module.h"
#include "qemu/timer.h"
#include "hw/audio/hat_codec.h"

#define REST_NS         (5 * SCALE_MS)
#define REST_MOST       10000000
#define ALMOST          0.0001          /* 100 ppm: this is the same rate */

void hat_codec_complain(HatCodec *codec, const char *format, ...)
{
    g_autofree char *text = NULL;
    va_list arguments;

    va_start(arguments, format);
    text = g_strdup_vprintf(format, arguments);
    va_end(arguments);
    codec->board->complain(codec->board, text);
}

/* The crystal of the board is a little too fast or too slow */
static double hat_codec_drift(HatCodec *codec)
{
    return 1 + codec->board->drift / 1e6;
}

/*
 * Conversion
 */

/* The converters also run while nobody listens: soft steps need that time */
static void hat_codec_rest(HatCodec *codec, int64_t now)
{
    int64_t rested = now - codec->converted;

    if (rested > REST_NS) {
        HAT_CODEC_GET_CLASS(codec)->rest(codec,
            MIN(rested * codec->port.adc_rate / NANOSECONDS_PER_SECOND,
                REST_MOST));
        codec->converted = now;
    }
}

/* The voltages at both inputs, at the time of the next conversion */
static void hat_codec_sample(HatCodec *codec, double in[2])
{
    double step = HAT_SOUND_RATE / codec->port.adc_rate;
    int16_t sound[2];
    int c;

    if (fabs(step - 1) < ALMOST) {
        step = 1;
        codec->position = 1;
    }
    for (codec->position += step; codec->position >= 1; codec->position--) {
        codec->board->listen(codec->board, sound);
        for (c = 0; c < 2; c++) {
            codec->sound[0][c] = codec->sound[1][c];
            codec->sound[1][c] = sound[c] / 32768.0;
        }
        if (step == 1) {
            in[0] = codec->sound[1][0];
            in[1] = codec->sound[1][1];
            return;
        }
    }
    for (c = 0; c < 2; c++) {
        in[c] = codec->sound[0][c] +
                (codec->sound[1][c] - codec->sound[0][c]) * codec->position;
    }
}

/* What the converters have ready when a frame begins */
static void hat_codec_convert(HatCodec *codec, const I2SFrame *frame)
{
    double rate = codec->port.rate, adc_rate = codec->port.adc_rate;
    double in[2] = { 0, 0 };

    if (frame->fresh) {
        hat_codec_rest(codec, frame->end);
    }
    if (!codec->port.master) {
        rate = frame->rate;
        adc_rate *= codec->port.on_bit_clock ? 1 : hat_codec_drift(codec);
    }
    if (fabs(adc_rate - rate) < rate / 1e9) {
        codec->conversions = 1;
    } else {
        codec->conversions += adc_rate / rate;
    }
    for (; codec->conversions >= 1; codec->conversions--) {
        if (frame->heard) {
            hat_codec_sample(codec, in);
        }
        HAT_CODEC_GET_CLASS(codec)->convert(codec, in, codec->data);
    }
    codec->converted = frame->end;
}

/*
 * The wires
 */

static bool hat_codec_clocks(I2SPeer *peer, I2SClocks *clocks)
{
    HatCodec *codec = container_of(peer, HatCodec, peer);
    HatPort *port = &codec->port;

    clocks->bits = port->bit_rate * hat_codec_drift(codec);
    clocks->rate = port->bit_rate ? port->rate * hat_codec_drift(codec) : 0;
    clocks->rising = port->rising;
    return port->master;
}

static void hat_codec_find_port(HatCodec *codec)
{
    HatPort port = { };

    HAT_CODEC_GET_CLASS(codec)->find_port(codec, &port);
    assert(port.width >= 8 && port.width <= 32);
    if (port.format != codec->port.format ||
        port.master != codec->port.master ||
        port.invert != codec->port.invert || port.rate != codec->port.rate) {
        /* It begins with a new frame */
        codec->level = port.master && port.format == HAT_I2S;
        codec->play_level = codec->level;
        codec->shift_left = codec->next_left = codec->play_left = 0;
        codec->phase = 0;
    }
    codec->port = port;
    if (!port.adc_rate) {
        codec->data[0] = codec->data[1] = 0;
    }
}

static uint64_t hat_codec_word(HatCodec *codec, int channel)
{
    unsigned width = codec->port.width;
    int64_t data = codec->data[channel];

    data = width < 24 ? data >> (24 - width) : data * (1 << (width - 24));
    return data & MAKE_64BIT_MASK(0, width);
}

/* The frame clock has changed at this bit clock: a word begins */
static void hat_codec_edge(HatCodec *codec, const I2SFrame *f, unsigned at)
{
    HatPort *port = &codec->port;
    bool left = codec->level == (port->format != HAT_I2S);
    unsigned end;

    if (left) {
        hat_codec_convert(codec, f);
    } else if (port->format == HAT_DSP) {
        return;                         /* only one edge counts */
    }
    codec->wait = port->delay;
    if (port->format == HAT_DSP) {
        codec->next = hat_codec_word(codec, 0) << port->width |
                      hat_codec_word(codec, 1);
        codec->next_left = 2 * port->width;
        return;
    }
    if (port->format == HAT_I2S) {
        codec->wait++;
    }
    if (port->format == HAT_RIGHT_JUSTIFIED) {
        /* The last bit comes just before the next edge */
        for (end = at + 1; end < f->clocks && f->fs[end] == f->fs[at]; end++) {
            /* nothing */
        }
        codec->wait += MAX(end - at, port->width) - port->width;
    }
    codec->next = hat_codec_word(codec, !left);
    codec->next_left = port->width;
}

static void hat_codec_frame(I2SPeer *peer, I2SFrame *f)
{
    HatCodec *codec = container_of(peer, HatCodec, peer);
    HatPort *port = &codec->port;
    unsigned i;

    f->clocks *= !port->master;
    if (port->master && port->rate && port->bit_rate) {
        double bits = port->bit_rate / port->rate;
        double end = codec->phase + bits;
        unsigned half = port->format == HAT_DSP ? 1 : codec->phase + bits / 2;
        bool first = (port->format != HAT_I2S) ^ port->invert;

        f->clocks = MIN(end, I2S_FRAME_MAX);
        codec->phase = end - floor(end);
        for (i = 0; i < f->clocks; i++) {
            f->fs[i] = first ^ (i >= half);
        }
    }
    for (i = 0; i < f->clocks; i++) {
        if ((f->fs[i] ^ port->invert) != codec->level) {
            codec->level = !codec->level;
            hat_codec_edge(codec, f, i);
        }
        if (codec->next_left && codec->wait-- == 0) {
            codec->shift = codec->next;
            codec->shift_left = codec->next_left;
            codec->next_left = 0;
        }
        f->in[i] = codec->shift_left && !port->off ?
                   extract64(codec->shift, codec->shift_left - 1, 1) : 0;
        codec->shift_left -= !!codec->shift_left;
    }
    if (codec->port_is_old) {
        hat_codec_after_change(codec);
    }
}

/*
 * What the Pi has sent. The format is the same for both directions. Only those
 * are here where a word begins at an edge of the frame clock
 */
static void hat_codec_sent(I2SPeer *peer, const I2SFrame *f)
{
    HatCodec *codec = container_of(peer, HatCodec, peer);
    HatCodecClass *hc = HAT_CODEC_GET_CLASS(codec);
    HatPort *port = &codec->port;
    unsigned i, bits = MIN(port->width, 24);
    double out[2];

    if (!hc->play || !codec->board->speak ||
        (port->format != HAT_I2S && port->format != HAT_LEFT_JUSTIFIED)) {
        return;
    }
    for (i = 0; i < f->clocks; i++) {
        if ((f->fs[i] ^ port->invert) != codec->play_level) {
            codec->play_level = !codec->play_level;
            codec->play_channel =
                codec->play_level != (port->format != HAT_I2S);
            codec->play_wait = port->delay + (port->format == HAT_I2S);
            codec->play_left = bits;
            codec->play_word = 0;
        }
        if (!codec->play_left) {
            continue;
        }
        if (codec->play_wait) {
            codec->play_wait--;
            continue;
        }
        codec->play_word = codec->play_word << 1 | f->out[i];
        if (--codec->play_left) {
            continue;
        }
        codec->play_data[codec->play_channel] =
            sextract32(codec->play_word, 0, bits) * (1 << (24 - bits));
        if (codec->play_channel && hc->play(codec, codec->play_data, out)) {
            codec->board->speak(codec->board, out);
        }
    }
}

static void hat_codec_i2s_complains(I2SPeer *peer, const char *text)
{
    hat_codec_complain(container_of(peer, HatCodec, peer), "%s", text);
}

static void hat_codec_i2s_changed(I2SPeer *peer)
{
    HatCodec *codec = container_of(peer, HatCodec, peer);

    if (!codec->port.master) {          /* it may live on our bit clock */
        hat_codec_find_port(codec);
    }
    codec->board->changed(codec->board);
}

double hat_codec_frame_bits(HatCodec *codec)
{
    const I2SClocks *theirs = &codec->i2s->clocks;

    if (codec->port.master) {
        return codec->port.rate ? codec->port.bit_rate / codec->port.rate : 0;
    }
    return theirs->rate ? theirs->bits / theirs->rate : 0;
}

/*
 * Set-up
 */

void hat_codec_before_change(HatCodec *codec)
{
    bcm2838_i2s_catch_up(codec->i2s);
    /* While frames go over the wires, those that are late still come */
    if (!bcm2838_i2s_is_running(codec->i2s)) {
        hat_codec_rest(codec, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    }
}

void hat_codec_after_change(HatCodec *codec)
{
    codec->port_is_old = false;
    hat_codec_find_port(codec);
    bcm2838_i2s_changed(codec->i2s);
    codec->board->changed(codec->board);
}

void hat_codec_catch_up(HatCodec *codec)
{
    hat_codec_before_change(codec);
    if (codec->port_is_old) {
        hat_codec_after_change(codec);
    }
}

void hat_codec_connect(HatCodec *codec, HatBoard *board, BCM2838I2SState *i2s)
{
    codec->board = board;
    codec->i2s = i2s;
}

static bool hat_codec_match(I2CSlave *slave, uint8_t address, bool broadcast,
                            I2CNodeList *devices)
{
    HatCodec *codec = HAT_CODEC(slave);
    HatCodecClass *hc = HAT_CODEC_GET_CLASS(codec);
    double clock = codec->board->i2c_clock(codec->board);
    I2CNode *node;

    if (!clock || !(slave->address == address ||
                    (broadcast && hc->general_call))) {
        return false;
    }
    if (clock > hc->i2c_most * (1 + ALMOST)) {
        hat_codec_complain(codec, "the I2C bus runs at %.0f kHz, the codec "
                           "takes no more than %.0f", clock / 1000,
                           hc->i2c_most / 1000);
    }
    node = g_new(I2CNode, 1);
    node->elt = slave;
    QLIST_INSERT_HEAD(devices, node, next);
    return true;
}

static void hat_codec_realize(DeviceState *dev, Error **errp)
{
    HatCodec *codec = HAT_CODEC(dev);

    assert(codec->board && codec->i2s);
    codec->peer = (I2SPeer) {
        .clocks = hat_codec_clocks,
        .frame = hat_codec_frame,
        .sent = hat_codec_sent,
        .complain = hat_codec_i2s_complains,
        .changed = hat_codec_i2s_changed,
    };
    hat_codec_find_port(codec);
    bcm2838_i2s_attach(codec->i2s, &codec->peer);
}

static void hat_codec_unrealize(DeviceState *dev)
{
    bcm2838_i2s_attach(HAT_CODEC(dev)->i2s, NULL);
}

static void hat_codec_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    I2CSlaveClass *ic = I2C_SLAVE_CLASS(klass);

    dc->realize = hat_codec_realize;
    dc->unrealize = hat_codec_unrealize;
    dc->user_creatable = false;                 /* a board has to hold it */
    ic->match_and_add = hat_codec_match;
}

static const TypeInfo hat_codec_info = {
    .name = TYPE_HAT_CODEC,
    .parent = TYPE_I2C_SLAVE,
    .instance_size = sizeof(HatCodec),
    .class_size = sizeof(HatCodecClass),
    .class_init = hat_codec_class_init,
    .abstract = true,
};

static void hat_codec_register_types(void)
{
    type_register_static(&hat_codec_info);
}

type_init(hat_codec_register_types)
