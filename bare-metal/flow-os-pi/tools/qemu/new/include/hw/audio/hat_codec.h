/*
 * An audio codec between two microphones, an I2C bus and an I2S block: what
 * the kinds of them have in common
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_AUDIO_HAT_CODEC_H
#define HW_AUDIO_HAT_CODEC_H

#include "hw/audio/bcm2838_i2s.h"
#include "hw/i2c/i2c.h"
#include "qom/object.h"

#define TYPE_WM8960 "wm8960"
#define TYPE_TLV320AIC3104 "tlv320aic3104"

#define TYPE_HAT_CODEC "hat-codec"
OBJECT_DECLARE_TYPE(HatCodec, HatCodecClass, HAT_CODEC)

#define HAT_SOUND_RATE  48000   /* of the sound that the board gets */

/* The board that the codec sits on */
typedef struct HatBoard HatBoard;
struct HatBoard {
    double crystal;             /* Hz, at the pin MCLK */
    int32_t drift;              /* ppm that the crystal is too fast */

    /* The frequency of the I2C bus; 0: the pins are not switched to it */
    double (*i2c_clock)(HatBoard *board);
    /* The next frame at the inputs, at 48000 Hz */
    void (*listen)(HatBoard *board, int16_t sound[2]);
    /*
     * May be missing: a frame at the line outputs, left and right. 1 is what
     * they give at most, with all volumes at 0 dB
     */
    void (*speak)(HatBoard *board, const double sound[2]);
    void (*complain)(HatBoard *board, const char *text);
    /* Something that sound or clocks depend on is different now */
    void (*changed)(HatBoard *board);
};

typedef enum HatFormat {
    HAT_RIGHT_JUSTIFIED,
    HAT_LEFT_JUSTIFIED,
    HAT_I2S,
    HAT_DSP,
} HatFormat;

/* The serial port of the codec, as its registers set it */
typedef struct HatPort {
    bool master;                /* drives the bit clock and the frame clock */
    double rate;                /* as master: frames a second */
    double bit_rate;            /* as master: bit clocks a second */
    double adc_rate;            /* conversions a second, 0: it is off */
    bool on_bit_clock;          /* as slave: the ADC runs with the Pi's clock */
    HatFormat format;
    unsigned width;             /* bits of a word */
    unsigned delay;             /* bit clocks that the first bit comes later */
    bool invert;                /* the frame clock is the other way round */
    bool rising;                /* outputs change with the rising edge */
    bool off;                   /* no data goes out */
} HatPort;

struct HatCodec {
    I2CSlave parent_obj;

    I2SPeer peer;
    BCM2838I2SState *i2s;
    HatBoard *board;

    HatPort port;
    bool port_is_old;           /* a converter has just come to its end */

    /* From 48000 Hz to another rate */
    double sound[2][2];         /* older and newer */
    double position;            /* between them */
    double conversions;         /* the part of one that is left over */
    int64_t converted;          /* until when the ADC has worked */
    int32_t data[2];            /* what it gave, 24 bits */

    /* On the wires */
    double phase;               /* the part of a bit clock that is left over */
    bool level;                 /* of the frame clock */
    uint64_t shift, next;
    unsigned shift_left, next_left, wait;

    /* The same for what comes from the Pi */
    bool play_level;
    int play_channel;
    unsigned play_wait, play_left;
    uint32_t play_word;
    int32_t play_data[2];       /* 24 bits */
};

struct HatCodecClass {
    I2CSlaveClass parent_class;

    bool general_call;          /* it listens to I2C address 0, too */
    double i2c_most;            /* Hz */

    /* What the registers make of the serial port */
    void (*find_port)(HatCodec *codec, HatPort *port);
    /* One conversion: 1 is full scale at the input, the result has 24 bits */
    void (*convert)(HatCodec *codec, const double in[2], int32_t out[2]);
    /* So many conversions that nobody has listened to */
    void (*rest)(HatCodec *codec, unsigned conversions);
    /*
     * May be missing: a frame for the DACs, 24 bits, and what the line outputs
     * make of it. False: they are off, or silent
     */
    bool (*play)(HatCodec *codec, const int32_t in[2], double out[2]);
    /*
     * May be missing: the most that a line output can give as the registers are
     * now, whatever the guest sends, and with the digital volume at 0 dB
     */
    double (*most)(HatCodec *codec, int channel);
    /* Complains about what cannot work, once the guest has set up all */
    void (*check)(HatCodec *codec, bool listening);
    /* The gain from an input to the data in dB; or why there is silence */
    const char *(*path)(HatCodec *codec, int channel, double *db);
    /* All registers, for people */
    char *(*registers)(HatCodec *codec);
};

/* The board does this before it realizes the codec */
void hat_codec_connect(HatCodec *codec, HatBoard *board, BCM2838I2SState *i2s);

/* How many bit clocks a frame has, whoever makes them; 0: no clock */
double hat_codec_frame_bits(HatCodec *codec);

/* Before the state is read: what the codec has done up to now */
void hat_codec_catch_up(HatCodec *codec);

/* Around each change of a register */
void hat_codec_before_change(HatCodec *codec);
void hat_codec_after_change(HatCodec *codec);

void hat_codec_complain(HatCodec *codec, const char *format, ...)
    G_GNUC_PRINTF(2, 3);

/* For the converters: -1 to 1 becomes 24 bits, more than that is cut */
static inline int32_t hat_codec_24_bits(double v)
{
    return v >= 1 ? 0x7fffff : v < -1 ? -0x800000 : floor(v * 0x800000);
}

#endif
