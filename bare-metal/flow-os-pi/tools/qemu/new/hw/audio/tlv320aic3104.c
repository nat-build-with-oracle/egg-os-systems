/*
 * TLV320AIC3104, an audio codec of Texas Instruments
 *
 * After its data sheet (SLAS510G). Of the way from the inputs LINE1L and
 * LINE1R to the pin DOUT everything is here: each register bit that would
 * keep the sound away on the real chip does it here, too. The same holds for
 * the way from the pin DIN through the DACs to the line outputs. The other
 * inputs are open, and nothing is behind the high-power outputs: their
 * registers can be written and read, and that is all.
 *
 * Simplified: the PLL locks at once, and the automatic gain control only has
 * the times and levels of the sheet, not its exact curve (an attack or decay
 * time is taken as the time for the whole range of 59.5 dB). The sheet leaves
 * open what R101 does with the PLL switched off: here the codec has no clock
 * until the guest chooses the divider. The bit clock can come from the Pi
 * alone, or both clocks; the pins GPIO1 and GPIO2 do not exist on this chip.
 *
 *   mic-on-bias=on   the pin MICBIAS feeds the microphones
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include "qemu/bitops.h"
#include "qemu/module.h"
#include "hw/audio/hat_codec.h"
#include "hw/core/qdev-properties.h"
#include "migration/vmstate.h"

OBJECT_DECLARE_SIMPLE_TYPE(AIC3104State, TLV320AIC3104)

#define PAGES           2
#define REGS            128

/* Page 0. Where there are two of them, the second one is for the right side */
enum {
    R_PAGE = 0,
    R_RESET = 1,
    R_SAMPLE_RATE = 2,
    R_PLL_A = 3,
    R_PLL_J = 4,
    R_PLL_D = 5,                /* and the one after it */
    R_DATA_PATH = 7,
    R_SERIAL_A = 8,
    R_SERIAL_B = 9,
    R_SERIAL_C = 10,
    R_OVERFLOW = 11,
    R_FILTER = 12,
    R_PGA = 15,
    R_MIC2 = 17,
    R_LINE1L_LEFT = 19,
    R_LINE1R_LEFT = 21,
    R_LINE1R_RIGHT = 22,
    R_LINE1L_RIGHT = 24,
    R_MICBIAS = 25,
    R_AGC_LEFT = 26,            /* three of them */
    R_AGC_RIGHT = 29,
    R_AGC_GAIN = 32,
    R_AGC_DEBOUNCE = 34,
    R_ADC_FLAGS = 36,
    R_DAC_POWER = 37,
    R_DAC_VOLUME = 43,          /* two of them */
    R_HPLOUT = 51,
    R_HPLCOM = 58,
    R_HPROUT = 65,
    R_HPRCOM = 72,
    R_DAC_L1_LEFT = 82,
    R_DAC_R1_LEFT = 85,
    R_LEFT_LO = 86,
    R_DAC_L1_RIGHT = 89,
    R_DAC_R1_RIGHT = 92,
    R_RIGHT_LO = 93,
    R_POWER_STATUS = 94,
    R_CLOCK = 101,
    R_CLOCK_SOURCE = 102,
    R_AGC_TIMES = 103,          /* attack and decay, left and right */
    R_ADC_PATH = 107,
};

/* Page 1 */
#define EFFECTS(c)      (1 + (c) * 26)
#define HIGH_PASS(c)    (65 + (c) * 6)

#define SOFT_RESET      BIT(7)

#define ADC_DIVIDER(r)  extract32(r, 4, 4)
#define DAC_DIVIDER(r)  extract32(r, 0, 4)

#define PLL_ON          BIT(7)
#define PLL_Q(r)        extract32(r, 3, 4)
#define PLL_P(r)        extract32(r, 0, 3)
#define PLL_J(r)        extract32(r, 2, 6)
#define PLL_R(r)        extract32(r, 0, 4)

#define ADC_DUAL_RATE   BIT(6)
#define DAC_DUAL_RATE   BIT(5)

#define BCLK_OUT        BIT(7)
#define WCLK_OUT        BIT(6)
#define CLOCKS_ALWAYS   BIT(4)
#define FORMAT(r)       extract32(r, 6, 2)
#define WIDTH(r)        extract32(r, 4, 2)
#define CLOCKS_256      BIT(3)

#define HIGH_PASS_ON(r, c)      extract32(r, (c) ? 4 : 6, 2)
#define EFFECTS_ON(c)           ((c) ? BIT(1) : BIT(3))

#define PGA_MUTE        BIT(7)
#define PGA_GAIN(r)     MIN(extract32(r, 0, 7), PGA_MOST)
#define PGA_MOST        119     /* steps of 0.5 dB */
#define MUTED           (-1)

#define DIFFERENTIAL    BIT(7)
#define LEVEL(r)        extract32(r, 3, 4)
#define ADC_ON          BIT(2)
#define STEPPING(r)     extract32(r, 0, 2)
#define NOT_CONNECTED   15

#define MICBIAS(r)      extract32(r, 6, 2)

#define AGC_ON          BIT(7)

#define DAC_ON          (BIT(7) | BIT(6))
#define DAC_PATH(r, c)  extract32(r, (c) ? 1 : 3, 2)
#define DAC_MUTE        BIT(7)
#define DAC_SILENT      128     /* steps of 0.5 dB, as all of them here */
#define ROUTED          BIT(7)
#define STAGE(r)        extract32(r, 0, 7)
#define STAGE_MUTE      118
#define OUTPUT_LEVEL(r) MIN(extract32(r, 4, 4), 9)
#define OUTPUT_ON       (BIT(3) | BIT(0))       /* not muted, with power */

#define TAKE_DIVIDER    BIT(0)
#define CLKDIV_SOURCE(r)        extract32(r, 6, 2)
#define PLL_SOURCE(r)           extract32(r, 4, 2)

#define OWN_HIGH_PASS(c)        ((c) ? BIT(6) : BIT(7))
#define EFFECTS_FOR_ADC         BIT(3)

typedef struct AIC3104Channel {
    int pga;                    /* the gain in use, or MUTED */
    bool wait;                  /* with "one step in two samples" */
    double mix[2];              /* of LINE1L and LINE1R */
    double factor;              /* of pga */
    double high_pass_in, high_pass_out;
    double in[2][2], out[2][2]; /* of the two effect filters */

    double level;               /* what the gain control measures */
    double part;                /* of a step, that is left over */
    int agc;                    /* its gain */
    bool quiet;                 /* its noise gate is closed */
    unsigned bounce;
} AIC3104Channel;

struct AIC3104State {
    HatCodec parent_obj;

    bool mic_on_bias;

    uint8_t reg[PAGES][REGS];
    uint8_t page;
    uint8_t at;                 /* the register of the next byte */
    bool started;               /* the next byte says which register */

    AIC3104Channel channel[2];
    int dac[2];                 /* the digital volume in use, or DAC_SILENT */
};

/* Everything that is not here is 0 after a reset */
static const uint8_t aic3104_defaults[PAGES][REGS] = {
    {
        [3] = 0x10, [4] = 0x04, [11] = 0x01, [15] = 0x80, [16] = 0x80,
        [17] = 0xff, [18] = 0xff, [19] = 0x78, [20] = 0x78, [21] = 0x78,
        [22] = 0x78, [23] = 0x78, [24] = 0x78, [27] = 0xfe, [30] = 0xfe,
        [43] = 0x80, [44] = 0x80, [51] = 0x04, [58] = 0x04, [65] = 0x04,
        [72] = 0x04, [79] = 0x02, [102] = 0x02, [107] = 0x30,
    }, {
        /*  0 */ 0, 0x6b, 0xe3, 0x96, 0x66, 0x67, 0x5d, 0x6b,
        /*  8 */ 0xe3, 0x96, 0x66, 0x67, 0x5d, 0x7d, 0x83, 0x84,
        /* 16 */ 0xee, 0x7d, 0x83, 0x84, 0xee, 0x39, 0x55, 0xf3,
        /* 24 */ 0x2d, 0x53, 0x7e, 0x6b, 0xe3, 0x96, 0x66, 0x67,
        /* 32 */ 0x5d, 0x6b, 0xe3, 0x96, 0x66, 0x67, 0x5d, 0x7d,
        /* 40 */ 0x83, 0x84, 0xee, 0x7d, 0x83, 0x84, 0xee, 0x39,
        /* 48 */ 0x55, 0xf3, 0x2d, 0x53, 0x7e, 0x7f, 0xff, 0,
        [65] = 0x39, 0x55, 0xf3, 0x2d, 0x53, 0x7e,
        [71] = 0x39, 0x55, 0xf3, 0x2d, 0x53, 0x7e,
    }
};

/* The bits that cannot be written */
static const uint8_t aic3104_read_only[PAGES][REGS] = {
    {
        [0] = 0xfe, [6] = 0x03, [11] = 0xf0, [13] = 0x60, [14] = 0x37,
        [20] = 0xff, [21] = 0x07, [24] = 0x07, [25] = 0x3f,
        [32 ... 33] = 0xff, [36] = 0xff, [37] = 0x0f, [38] = 0xc1,
        [39] = 0xff, [51] = 0x02, [58] = 0x02, [65] = 0x02, [72] = 0x02,
        [73 ... 80] = 0xff, [86] = 0x06, [93] = 0x06, [94 ... 95] = 0xff,
        [96] = 0xfe, [97 ... 100] = 0xff, [101] = 0xfe, [107] = 0x03,
        [110 ... 127] = 0xff,
    }, {
        [0] = 0xfe, [55 ... 64] = 0xff, [77 ... 127] = 0xff,
    }
};

/* The bits where the sheet says to write nothing but the reset value */
static const uint8_t aic3104_reserved[PAGES][REGS] = {
    {
        [0] = 0xfe, [1] = 0x7f, [4] = 0x03, [6] = 0x03, [7] = 0x01,
        [8] = 0x0b, [14] = 0x27, [20] = 0xff, [21] = 0x07, [23] = 0xff,
        [24] = 0x07, [25] = 0x3f, [27] = 0x01, [30] = 0x01, [37] = 0x0f,
        [38] = 0xc1, [39] = 0xff, [40] = 0x3c, [41] = 0x0c, [42] = 0x01,
        [45] = 0xff, [48] = 0xff, [52] = 0xff, [55] = 0xff, [59] = 0xff,
        [62] = 0xff, [66] = 0xff, [69] = 0xff, [73 ... 80] = 0xff,
        [83] = 0xff, [86] = 0x04, [87] = 0xff, [90] = 0xff, [93] = 0x04,
        [94] = 0x21, [95] = 0x03, [96 ... 97] = 0x08, [98 ... 100] = 0xff,
        [101] = 0xfe, [102] = 0x0f,
        [103 ... 106] = 0x03, [107] = 0x32, [108] = 0xcc, [109] = 0x3f,
        [110 ... 127] = 0xff,
    }, {
        [0] = 0xfe, [55 ... 64] = 0xff, [77 ... 127] = 0xff,
    }
};

static double decibel(double gain)
{
    return pow(10, gain / 20);                  /* 0 dB is exactly 1 */
}

/*
 * Clocks (figure 10-8, page 26)
 */

/* Which pin the converters live on */
enum { FROM_MCLK, FROM_GPIO2, FROM_BCLK };

static unsigned aic3104_clock_pin(AIC3104State *s)
{
    uint8_t source = s->reg[0][R_CLOCK_SOURCE];

    return s->reg[0][R_CLOCK] & TAKE_DIVIDER ? CLKDIV_SOURCE(source)
                                             : PLL_SOURCE(source);
}

/* What stands there */
static double aic3104_source(AIC3104State *s, unsigned pin)
{
    HatCodec *codec = HAT_CODEC(s);

    switch (pin) {
    case FROM_MCLK:
        return codec->board->crystal;
    case FROM_BCLK:     /* it has only one if somebody else gives it */
        return s->reg[0][R_SERIAL_A] & BCLK_OUT ? 0 : codec->i2s->clocks.bits;
    default:
        return 0;
    }
}

static unsigned aic3104_pll_p(AIC3104State *s)
{
    unsigned p = PLL_P(s->reg[0][R_PLL_A]);

    return p ? p : 8;
}

static unsigned aic3104_pll_r(AIC3104State *s)
{
    unsigned r = PLL_R(s->reg[0][R_OVERFLOW]);

    return r ? r : 16;
}

static unsigned aic3104_q(AIC3104State *s)
{
    unsigned q = PLL_Q(s->reg[0][R_PLL_A]);

    return q < 2 ? 16 + q : q;
}

static unsigned aic3104_pll_d(AIC3104State *s)
{
    return s->reg[0][R_PLL_D] << 6 | s->reg[0][R_PLL_D + 1] >> 2;
}

/* The PLL. For those that ask only while R101 takes it */
static double aic3104_pll_in(AIC3104State *s)
{
    return aic3104_source(s, aic3104_clock_pin(s)) / aic3104_pll_p(s);
}

static double aic3104_pll_out(AIC3104State *s)
{
    if (!(s->reg[0][R_PLL_A] & PLL_ON)) {
        return 0;
    }
    return aic3104_pll_in(s) *
           (PLL_J(s->reg[0][R_PLL_J]) + aic3104_pll_d(s) / 10000.0) *
           aic3104_pll_r(s);
}

/* fS(ref) */
static double aic3104_reference(AIC3104State *s)
{
    if (s->reg[0][R_CLOCK] & TAKE_DIVIDER) {
        return aic3104_source(s, aic3104_clock_pin(s)) / 128 / aic3104_q(s);
    }
    return aic3104_pll_out(s) / 2048;
}

static double aic3104_sample_rate(AIC3104State *s)
{
    unsigned divider = ADC_DIVIDER(s->reg[0][R_SAMPLE_RATE]);
    double rate = aic3104_reference(s);

    if (s->reg[0][R_DATA_PATH] & ADC_DUAL_RATE) {
        rate *= 2;
    }
    return divider <= 10 ? rate * 2 / (2 + divider) : 0;
}

/* The register with the power bit and the stepping of an ADC */
static uint8_t aic3104_adc_control(AIC3104State *s, int c)
{
    return s->reg[0][c ? R_LINE1R_RIGHT : R_LINE1L_LEFT];
}

/* An ADC that is switched off runs on until its amplifier is muted */
static bool aic3104_adc_runs(AIC3104State *s, int c)
{
    return (aic3104_adc_control(s, c) & ADC_ON) || s->channel[c].pga != MUTED;
}

static bool aic3104_dac_on(AIC3104State *s)
{
    return s->reg[0][R_DAC_POWER] & DAC_ON;
}

static void aic3104_find_port(HatCodec *codec, HatPort *port)
{
    static const HatFormat format[] = {
        HAT_I2S, HAT_DSP, HAT_RIGHT_JUSTIFIED, HAT_LEFT_JUSTIFIED
    };
    static const uint8_t width[] = { 16, 20, 24, 32 };
    AIC3104State *s = TLV320AIC3104(codec);
    uint8_t a = s->reg[0][R_SERIAL_A], b = s->reg[0][R_SERIAL_B];
    bool adc = aic3104_adc_runs(s, 0) || aic3104_adc_runs(s, 1);
    double rate = aic3104_sample_rate(s);

    port->master = a & (BCLK_OUT | WCLK_OUT);
    port->format = format[FORMAT(b)];
    port->width = width[WIDTH(b)];
    port->delay = s->reg[0][R_SERIAL_C];
    port->rising = port->format == HAT_DSP;
    port->adc_rate = adc ? rate : 0;
    port->on_bit_clock = aic3104_clock_pin(s) == FROM_BCLK;
    if (adc || aic3104_dac_on(s) || (a & CLOCKS_ALWAYS)) {
        if (a & WCLK_OUT) {
            port->rate = rate;
        }
        if (a & BCLK_OUT) {
            port->bit_rate = rate * (b & CLOCKS_256 ? 256 : 2 * port->width);
        }
    }
}

/*
 * Gains
 */

static int aic3104_pga_target(AIC3104State *s, int c)
{
    uint8_t gain = s->reg[0][R_PGA + c];

    if (!(aic3104_adc_control(s, c) & ADC_ON) || (gain & PGA_MUTE)) {
        return MUTED;
    }
    return s->reg[0][c ? R_AGC_RIGHT : R_AGC_LEFT] & AGC_ON
           ? s->channel[c].agc : PGA_GAIN(gain);
}

/* The amplifier after so many samples: it goes in steps of 0.5 dB */
static void aic3104_step(AIC3104State *s, int c, unsigned samples)
{
    AIC3104Channel *ch = &s->channel[c];
    int target = aic3104_pga_target(s, c), before = ch->pga;
    unsigned steps = samples;

    if (ch->pga == target) {
        return;
    }
    switch (STEPPING(aic3104_adc_control(s, c))) {
    case 0:
        break;
    case 1:
        steps = (samples + ch->wait) / 2;
        ch->wait ^= samples & 1;
        break;
    default:
        steps = PGA_MOST + 1;
        break;
    }
    ch->pga = target > ch->pga ? MIN(ch->pga + (int)MIN(steps, 200), target)
                               : MAX(ch->pga - (int)MIN(steps, 200), target);
    if (ch->pga != before) {
        ch->factor = ch->pga == MUTED ? 0 : decibel(ch->pga * 0.5);
        if (ch->pga == MUTED && !(aic3104_adc_control(s, c) & ADC_ON)) {
            HAT_CODEC(s)->port_is_old = true;   /* now the ADC is off */
        }
    }
}

static double aic3104_level(uint8_t reg)
{
    if (LEVEL(reg) > 8) {
        return 0;
    }
    /* The other input of the pair stands at ground: half of the voltage */
    return decibel(LEVEL(reg) * -1.5) * (reg & DIFFERENTIAL ? 0.5 : 1);
}

/* After every change of a register */
static void aic3104_find_gains(AIC3104State *s)
{
    bool fed = !s->mic_on_bias || MICBIAS(s->reg[0][R_MICBIAS]);
    int c;

    for (c = 0; c < 2; c++) {
        AIC3104Channel *ch = &s->channel[c];

        ch->mix[0] = ch->mix[1] = 0;
        if (fed && aic3104_adc_runs(s, c)) {
            ch->mix[0] = aic3104_level(s->reg[0][c ? R_LINE1L_RIGHT
                                                   : R_LINE1L_LEFT]);
            ch->mix[1] = aic3104_level(s->reg[0][c ? R_LINE1R_RIGHT
                                                   : R_LINE1R_LEFT]);
        }
        if (STEPPING(aic3104_adc_control(s, c)) > 1) {
            aic3104_step(s, c, 1);
        }
    }
}

static const char *aic3104_path(HatCodec *codec, int c, double *gain)
{
    AIC3104State *s = TLV320AIC3104(codec);
    AIC3104Channel *ch = &s->channel[c];

#define WHY(left, right) (c ? right : left)
    if (!aic3104_adc_runs(s, c)) {
        return WHY("the left ADC (R19 bit 2) is off",
                   "the right ADC (R22 bit 2) is off");
    }
    if (!aic3104_sample_rate(s)) {
        return "the codec has no clock (R101, R102, R3, R2)";
    }
    if (s->mic_on_bias && !MICBIAS(s->reg[0][R_MICBIAS])) {
        return "MICBIAS (R25) is off: the microphones have no power";
    }
    if (!ch->mix[c]) {
        return WHY("LINE1L (R19 bits 6 to 3) is not connected",
                   "LINE1R (R22 bits 6 to 3) is not connected");
    }
    if (ch->pga == MUTED) {
        return WHY("the left amplifier is muted (R15 bit 7), or did not "
                   "start yet", "the right amplifier is muted (R16 bit 7), or "
                   "did not start yet");
    }
#undef WHY
    *gain = ch->pga * 0.5 + 20 * log10(ch->mix[c]);
    return NULL;
}

/*
 * The automatic gain control, simplified
 */

static double aic3104_attack_ms(AIC3104State *s, int c)
{
    static const uint8_t times[] = { 8, 11, 16, 20 }, base[] = { 7, 8, 10, 11 };
    uint8_t r = s->reg[0][R_AGC_TIMES + 2 * c];

    return r & BIT(7) ? base[extract32(r, 5, 2)] << extract32(r, 2, 3)
                      : times[extract32(s->reg[0][R_AGC_LEFT + 3 * c], 2, 2)];
}

static double aic3104_decay_ms(AIC3104State *s, int c)
{
    static const uint16_t times[] = { 100, 200, 400, 500 };
    static const uint16_t base[] = { 50, 150, 250, 350 };
    uint8_t r = s->reg[0][R_AGC_TIMES + 1 + 2 * c];

    return r & BIT(7) ? base[extract32(r, 5, 2)] << extract32(r, 2, 3)
                      : times[extract32(s->reg[0][R_AGC_LEFT + 3 * c], 0, 2)];
}

/* Samples until the noise gate believes that it is quiet, or loud again */
static unsigned aic3104_debounce(AIC3104State *s, int c, bool quiet)
{
    uint8_t r = s->reg[0][R_AGC_DEBOUNCE + c];
    unsigned code = quiet ? extract32(r, 3, 5) : extract32(r, 0, 3);
    double ms = !code ? 0 : code < 8 ? 0.25 * (1 << code) : 64 * (code - 7);

    return ms * HAT_CODEC(s)->port.adc_rate / 1000;
}

static void aic3104_gain_control(AIC3104State *s, int c, double sound)
{
    static const double targets[] = {
        -5.5, -8, -10, -12, -14, -17, -20, -24
    };
    static const double hysteresis[] = { 1, 2, 3, 0 };
    AIC3104Channel *ch = &s->channel[c];
    const uint8_t *r = &s->reg[0][c ? R_AGC_RIGHT : R_AGC_LEFT];
    double target = targets[extract32(r[0], 4, 3)], level, input;
    double rate = HAT_CODEC(s)->port.adc_rate, ms;
    unsigned gate = extract32(r[2], 1, 5);
    int most = MIN(r[1] >> 1, PGA_MOST);

    /* The average of a sine at full scale is 2 / pi: call that 0 dB */
    ch->level += (fabs(sound) * M_PI / 2 - ch->level) / (0.01 * rate);
    level = 20 * log10(MAX(ch->level, 1 / 1e10));
    input = level - ch->agc * 0.5;

    if (gate) {
        double threshold = -(28 + 2.0 * gate);

        if (ch->quiet) {
            threshold += hysteresis[extract32(r[2], 6, 2)];
        }
        if (ch->quiet == (input < threshold)) {
            ch->bounce = 0;
        } else if (++ch->bounce > aic3104_debounce(s, c, !ch->quiet)) {
            ch->quiet = !ch->quiet;
            ch->bounce = 0;
        }
    } else {
        ch->quiet = false;
    }

    if (ch->quiet) {
        ch->agc -= ch->agc > 0;
        return;
    }
    if (level > target) {
        ms = aic3104_attack_ms(s, c);
    } else if (level < target - 1) {
        ms = aic3104_decay_ms(s, c);
    } else {
        return;
    }
    for (ch->part += PGA_MOST / (ms / 1000 * rate); ch->part >= 1; ch->part--) {
        ch->agc += level > target ? -1 : 1;
    }
    ch->agc = MAX(MIN(ch->agc, most), 0);
}

/*
 * Conversion
 */

static double aic3104_coefficient(AIC3104State *s, unsigned r)
{
    return (int16_t)lduw_be_p(&s->reg[1][r]) / 32768.0;
}

static double aic3104_high_pass(AIC3104State *s, int c, double v)
{
    static const double corner[] = { 0, 0.0045, 0.0125, 0.025 };
    AIC3104Channel *ch = &s->channel[c];
    unsigned mode = HIGH_PASS_ON(s->reg[0][R_FILTER], c);
    double n0, n1, d1, out;

    if (!mode) {
        return v;
    }
    if (s->reg[0][R_ADC_PATH] & OWN_HIGH_PASS(c)) {
        n0 = aic3104_coefficient(s, HIGH_PASS(c));
        n1 = aic3104_coefficient(s, HIGH_PASS(c) + 2);
        d1 = aic3104_coefficient(s, HIGH_PASS(c) + 4);
    } else {
        d1 = 1 - tan(M_PI * corner[mode]);
        d1 /= 1 + tan(M_PI * corner[mode]);
        n0 = (1 + d1) / 2;
        n1 = -n0;
    }
    out = n0 * v + n1 * ch->high_pass_in + d1 * ch->high_pass_out;
    ch->high_pass_in = v;
    ch->high_pass_out = out;
    return out;
}

/* The filters of the DAC work for the ADC while the DACs are off (page 44) */
static double aic3104_effects(AIC3104State *s, int c, double v)
{
    /* Page 1: N0 to N5, D1, D2, D4, D5, two bytes each */
    static const uint8_t numerator[2] = { 0, 6 }, denominator[2] = { 12, 16 };
    AIC3104Channel *ch = &s->channel[c];
    int f;

    if (!(s->reg[0][R_ADC_PATH] & EFFECTS_FOR_ADC) || aic3104_dac_on(s) ||
        !(s->reg[0][R_FILTER] & EFFECTS_ON(c))) {
        return v;
    }
    for (f = 0; f < 2; f++) {
        unsigned n = EFFECTS(c) + numerator[f], d = EFFECTS(c) + denominator[f];
        double out = aic3104_coefficient(s, n) * v +
                     aic3104_coefficient(s, n + 2) * 2 * ch->in[f][0] +
                     aic3104_coefficient(s, n + 4) * ch->in[f][1] +
                     aic3104_coefficient(s, d) * 2 * ch->out[f][0] +
                     aic3104_coefficient(s, d + 2) * ch->out[f][1];

        out = MAX(MIN(out, 256), -256);         /* bad coefficients */
        ch->in[f][1] = ch->in[f][0];
        ch->in[f][0] = v;
        ch->out[f][1] = ch->out[f][0];
        ch->out[f][0] = out;
        v = out;
    }
    return v;
}

static void aic3104_convert(HatCodec *codec, const double in[2], int32_t out[2])
{
    AIC3104State *s = TLV320AIC3104(codec);
    int c;

    for (c = 0; c < 2; c++) {
        AIC3104Channel *ch = &s->channel[c];
        double v;

        aic3104_step(s, c, 1);
        v = (in[0] * ch->mix[0] + in[1] * ch->mix[1]) * ch->factor;
        if (v >= 1 || v < -1) {
            s->reg[0][R_OVERFLOW] |= c ? BIT(6) : BIT(7);
        }
        v = hat_codec_24_bits(v) / 8388608.0;
        if (s->reg[0][c ? R_AGC_RIGHT : R_AGC_LEFT] & AGC_ON) {
            aic3104_gain_control(s, c, v);
        }
        v = aic3104_high_pass(s, c, v);
        out[c] = hat_codec_24_bits(aic3104_effects(s, c, v));
    }
}

/*
 * The other way: DAC, volume, line output. Simplified: the volume takes one step
 * in each sample, and the steps of the analog volume are 0.5 dB all the way
 */
static bool aic3104_play(HatCodec *codec, const int32_t in[2], double out[2])
{
    static const uint8_t mixer[2][2] = {
        { R_DAC_L1_LEFT, R_DAC_R1_LEFT }, { R_DAC_L1_RIGHT, R_DAC_R1_RIGHT },
    };
    AIC3104State *s = TLV320AIC3104(codec);
    const uint8_t *r = s->reg[0];
    double dac[2];
    bool sounds = false;
    int c, i;

    for (c = 0; c < 2; c++) {
        unsigned volume = r[R_DAC_VOLUME + c];
        int target = volume & DAC_MUTE ? DAC_SILENT : STAGE(volume);
        double v = 0;

        if (!(r[R_DAC_POWER] & BIT(7 - c))) {
            s->dac[c] = DAC_SILENT;
        } else if (s->dac[c] != target) {
            s->dac[c] += s->dac[c] < target ? 1 : -1;
        }
        switch (DAC_PATH(r[R_DATA_PATH], c)) {
        case 1:
            v = in[c];
            break;
        case 2:
            v = in[!c];
            break;
        case 3:
            v = (in[0] + (double)in[1]) / 2;
            break;
        }
        dac[c] = s->dac[c] == DAC_SILENT ? 0 :
                 v / 0x800000 * decibel(-s->dac[c] / 2.0);
        sounds |= s->dac[c] != DAC_SILENT;
    }
    for (c = 0; c < 2; c++) {
        uint8_t output = r[c ? R_RIGHT_LO : R_LEFT_LO];

        out[c] = 0;
        for (i = 0; i < 2; i++) {
            uint8_t route = r[mixer[c][i]];

            if ((route & ROUTED) && STAGE(route) < STAGE_MUTE) {
                out[c] += dac[i] * decibel(-(int)STAGE(route) / 2.0);
            }
        }
        out[c] = (output & OUTPUT_ON) != OUTPUT_ON ? 0 :
                 MAX(-1, MIN(1, out[c] * decibel(OUTPUT_LEVEL(output))));
    }
    return sounds;
}

static double aic3104_most(HatCodec *codec, int c)
{
    static const uint8_t mixer[2][2] = {
        { R_DAC_L1_LEFT, R_DAC_R1_LEFT }, { R_DAC_L1_RIGHT, R_DAC_R1_RIGHT },
    };
    const uint8_t *r = TLV320AIC3104(codec)->reg[0];
    uint8_t output = r[c ? R_RIGHT_LO : R_LEFT_LO];
    double most = 0;
    int i;

    for (i = 0; i < 2; i++) {
        uint8_t route = r[mixer[c][i]];

        if ((route & ROUTED) && STAGE(route) < STAGE_MUTE) {
            most += decibel(-(int)STAGE(route) / 2.0);
        }
    }
    return (output & OUTPUT_ON) != OUTPUT_ON ? 0 :
           MIN(1, most * decibel(OUTPUT_LEVEL(output)));
}

static void aic3104_rest(HatCodec *codec, unsigned conversions)
{
    AIC3104State *s = TLV320AIC3104(codec);
    int c;

    for (c = 0; c < 2; c++) {
        AIC3104Channel *ch = &s->channel[c];

        aic3104_step(s, c, conversions);
        ch->high_pass_in = ch->high_pass_out = ch->level = 0;
        memset(ch->in, 0, sizeof(ch->in));
        memset(ch->out, 0, sizeof(ch->out));
    }
}

/*
 * What cannot work
 */

static void aic3104_check_pll(AIC3104State *s)
{
    HatCodec *codec = HAT_CODEC(s);
    double in = aic3104_pll_in(s);
    unsigned j = PLL_J(s->reg[0][R_PLL_J]), d = aic3104_pll_d(s);

    if (!(s->reg[0][R_PLL_A] & PLL_ON)) {
        hat_codec_complain(codec, "the codec has no clock: R101 bit 0 takes "
                           "the PLL, and the PLL (R3 bit 7) is off");
        return;
    }
    if (!in) {
        hat_codec_complain(codec, "the PLL has no clock (R102 bits 5 and 4)");
        return;
    }
    if (d > 9999 || !j) {
        hat_codec_complain(codec, "the PLL has a reserved value: J %u, D %u",
                           j, d);
    }
    if (d ? in < 10e6 || in > 20e6 || j < 4 || j > 11 || aic3104_pll_r(s) != 1
          : in < 512e3 || in > 20e6 || j < 4 || j > 55) {
        hat_codec_complain(codec, "the PLL cannot do that: %.3f MHz after P, "
                           "J %u, D %u, R %u", in / 1e6, j, d,
                           aic3104_pll_r(s));
    }
    if (aic3104_pll_out(s) < 80e6 || aic3104_pll_out(s) > 110e6) {
        hat_codec_complain(codec, "the PLL runs at %.3f MHz, it wants 80 to "
                           "110", aic3104_pll_out(s) / 1e6);
    }
}

static void aic3104_check_inputs(AIC3104State *s)
{
    static const uint8_t inputs[] = {
        R_LINE1L_LEFT, R_LINE1R_LEFT, R_LINE1R_RIGHT, R_LINE1L_RIGHT
    };
    HatCodec *codec = HAT_CODEC(s);
    const uint8_t *r = s->reg[0];
    int c, i;

    for (i = 0; i < ARRAY_SIZE(inputs); i++) {
        if (LEVEL(r[inputs[i]]) > 8 && LEVEL(r[inputs[i]]) != NOT_CONNECTED) {
            hat_codec_complain(codec, "R%d: the input level %u is reserved",
                               inputs[i], LEVEL(r[inputs[i]]));
        }
    }
    for (c = 0; c < 2; c++) {
        uint8_t left = r[c ? R_LINE1R_LEFT : R_LINE1L_LEFT];
        uint8_t right = r[c ? R_LINE1R_RIGHT : R_LINE1L_RIGHT];

        if (LEVEL(left) <= 8 && LEVEL(right) <= 8 &&
            ((left ^ right) & DIFFERENTIAL)) {
            hat_codec_complain(codec, "LINE1%c goes to both amplifiers, but "
                               "only one of them takes it as differential",
                               c ? 'R' : 'L');
        }
        if ((aic3104_adc_control(s, c) & ADC_ON) && r[R_MIC2 + c] != 0xff) {
            hat_codec_complain(codec, "R%d connects MIC2, and nothing is on it",
                               R_MIC2 + c);
        }
        if (extract32(r[R_PGA + c], 0, 7) > PGA_MOST) {
            hat_codec_complain(codec, "R%d asks for more than 59.5 dB",
                               R_PGA + c);
        }
    }
}

static void aic3104_check(HatCodec *codec, bool listening)
{
    AIC3104State *s = TLV320AIC3104(codec);
    const uint8_t *r = s->reg[0];
    HatPort *port = &codec->port;
    double reference = aic3104_reference(s);
    double bits = hat_codec_frame_bits(codec);
    unsigned n = ADC_DIVIDER(r[R_SAMPLE_RATE]), offset, most;

    if (n != DAC_DIVIDER(r[R_SAMPLE_RATE]) || n > 10) {
        hat_codec_complain(codec, "R2 is 0x%02x: both halves have to be equal "
                           "and not more than 10", r[R_SAMPLE_RATE]);
    }
    if (!!(r[R_DATA_PATH] & ADC_DUAL_RATE) !=
        !!(r[R_DATA_PATH] & DAC_DUAL_RATE)) {
        hat_codec_complain(codec, "R7: ADC and DAC have to agree about dual "
                           "rate");
    }
    if (!(r[R_SERIAL_A] & BCLK_OUT) != !(r[R_SERIAL_A] & WCLK_OUT)) {
        hat_codec_complain(codec, "R8: only one of BCLK and WCLK is an output; "
                           "the I2S block of this model cannot do that");
    }
    if (!listening) {
        return;
    }

    if (!(r[R_CLOCK] & TAKE_DIVIDER)) {
        aic3104_check_pll(s);
    } else if (!reference) {
        hat_codec_complain(codec, "the divider has no clock (R102 bits 7 and "
                           "6)");
    } else if ((n & 1) && (aic3104_q(s) & 1)) {
        hat_codec_complain(codec, "Q (R3) is odd, and R2 divides by a half");
    }
    if (reference && (reference < 39e3 || reference > 53e3)) {
        hat_codec_complain(codec, "fS(ref) is %.0f Hz, allowed are 39000 to "
                           "53000", reference);
    }
    if (!port->master && port->adc_rate && codec->i2s->clocks.rate &&
        (!port->on_bit_clock ||
         fabs(port->adc_rate / codec->i2s->clocks.rate - 1) > 1 / 1e9)) {
        hat_codec_complain(codec, "the ADC runs at %.0f Hz, the frame clock "
                           "comes from the Pi at %.0f: samples get lost or "
                           "come twice", port->adc_rate,
                           codec->i2s->clocks.rate);
    }
    if (!port->master && codec->i2s->clocks.rate &&
        codec->i2s->clocks.rising != port->rising) {
        hat_codec_complain(codec, "the I2S block changes the frame clock at "
                           "the edge where the codec looks at it (CLKI)");
    }
    if (bits && 2 * port->width > bits) {
        hat_codec_complain(codec, "a frame has %.4g bit clocks, two words of "
                           "%u bits need more", bits, port->width);
    }
    offset = r[R_SERIAL_C];
    most = r[R_SERIAL_B] & CLOCKS_256 ? (port->format == HAT_DSP ? 241 : 242)
                                      : (port->format == HAT_DSP ? 16 : 17);
    if (offset > most) {
        hat_codec_complain(codec, "the offset (R10) is %u, allowed are %u",
                           offset, most);
    }
    aic3104_check_inputs(s);
}

/*
 * Registers
 */

static void aic3104_defaults_all(AIC3104State *s)
{
    int c;

    memcpy(s->reg, aic3104_defaults, sizeof(s->reg));
    s->page = 0;
    for (c = 0; c < 2; c++) {
        s->channel[c] = (AIC3104Channel) { .pga = MUTED };
        s->dac[c] = DAC_SILENT;
    }
}

static void aic3104_write(AIC3104State *s, unsigned r, uint8_t value)
{
    HatCodec *codec = HAT_CODEC(s);
    uint8_t *reg = &s->reg[s->page][r];
    uint8_t fixed = aic3104_read_only[s->page][r];

    if ((value ^ aic3104_defaults[s->page][r]) &
        aic3104_reserved[s->page][r]) {
        hat_codec_complain(codec, "reserved bits of R%u on page %u were "
                           "written (0x%02x)", r, s->page, value);
    }
    if (r == R_PAGE) {
        s->page = value & 1;
        return;
    }

    hat_codec_before_change(codec);
    if (s->page == 0 && r == R_RESET) {
        if (value & SOFT_RESET) {
            aic3104_defaults_all(s);
        }
    } else {
        *reg = (*reg & fixed) | (value & ~fixed);
        if (s->page == 0 && (r == R_AGC_LEFT || r == R_AGC_RIGHT)) {
            int c = r == R_AGC_RIGHT;

            s->channel[c].agc = MAX(s->channel[c].pga, 0);
        }
    }
    aic3104_find_gains(s);
    hat_codec_after_change(codec);
}

/* An output is up at once, and its volume, too */
static uint8_t aic3104_output(AIC3104State *s, unsigned r)
{
    uint8_t value = s->reg[0][r];

    return value & BIT(0) ? value | BIT(1) : value;
}

static uint8_t aic3104_adc_flags(AIC3104State *s, int c)
{
    AIC3104Channel *ch = &s->channel[c];
    bool on = aic3104_adc_runs(s, c) && aic3104_sample_rate(s);
    bool agc = s->reg[0][c ? R_AGC_RIGHT : R_AGC_LEFT] & AGC_ON;
    int most = s->reg[0][(c ? R_AGC_RIGHT : R_AGC_LEFT) + 1] >> 1;

    return (on && ch->pga == aic3104_pga_target(s, c)) << 3 |
           on << 2 | (agc && ch->quiet) << 1 | (agc && ch->agc >= most);
}

static uint8_t aic3104_read(AIC3104State *s, unsigned r)
{
    uint8_t value = s->reg[s->page][r];

    if (r == R_PAGE) {
        return s->page;
    }
    if (s->page) {
        return value;
    }
    hat_codec_catch_up(HAT_CODEC(s));
    switch (r) {
    case R_OVERFLOW:                    /* its flags go away by reading */
        value = s->reg[0][r];
        s->reg[0][r] = value & 0x0f;
        break;
    case R_AGC_GAIN:
    case R_AGC_GAIN + 1:
        value = MAX(s->channel[r - R_AGC_GAIN].pga, 0);
        break;
    case R_ADC_FLAGS:
        value = aic3104_adc_flags(s, 0) << 4 | aic3104_adc_flags(s, 1);
        break;
    case R_HPLOUT:
    case R_HPLCOM:
    case R_HPROUT:
    case R_HPRCOM:
    case R_LEFT_LO:
    case R_RIGHT_LO:
        value = aic3104_output(s, r);
        break;
    case R_POWER_STATUS:
        value = (s->reg[0][R_DAC_POWER] & DAC_ON) |
                (s->reg[0][R_LEFT_LO] & 1) << 4 |
                (s->reg[0][R_RIGHT_LO] & 1) << 3 |
                (s->reg[0][R_HPLOUT] & 1) << 2 |
                (s->reg[0][R_HPROUT] & 1) << 1;
        break;
    default:
        break;
    }
    return value;
}

/* Page 0, then page 1, as they were written: without the flags */
static char *aic3104_registers(HatCodec *codec)
{
    GString *text = g_string_new("");
    int page, r;

    for (page = 0; page < PAGES; page++) {
        for (r = 0; r < REGS; r++) {
            g_string_append_printf(text, "%s%d.%d=%02x",
                                   page || r ? " " : "", page, r,
                                   TLV320AIC3104(codec)->reg[page][r]);
        }
    }
    return g_string_free(text, false);
}

/*
 * I2C: the first byte that is written says which register, then it counts up
 */

static int aic3104_event(I2CSlave *slave, enum i2c_event event)
{
    TLV320AIC3104(slave)->started = event == I2C_START_SEND;
    return 0;
}

static int aic3104_send(I2CSlave *slave, uint8_t byte)
{
    AIC3104State *s = TLV320AIC3104(slave);

    if (s->started) {
        s->started = false;
        s->at = byte % REGS;
        if (byte >= REGS) {
            hat_codec_complain(HAT_CODEC(s), "register R%u was asked for, a "
                               "page has 128 of them", byte);
        }
        return 0;
    }
    aic3104_write(s, s->at, byte);
    s->at = (s->at + 1) % REGS;
    return 0;
}

static uint8_t aic3104_recv(I2CSlave *slave)
{
    AIC3104State *s = TLV320AIC3104(slave);
    uint8_t value = aic3104_read(s, s->at);

    s->at = (s->at + 1) % REGS;
    return value;
}

/*
 * Only the power and the pin RESET reset the chip, a restart of the Pi does
 * not: its registers stay as they are until somebody writes to R1.
 */
static void aic3104_init(Object *obj)
{
    I2C_SLAVE(obj)->address = 0x18;
    aic3104_defaults_all(TLV320AIC3104(obj));
}

static const Property aic3104_properties[] = {
    DEFINE_PROP_BOOL("mic-on-bias", AIC3104State, mic_on_bias, false),
};

static const VMStateDescription vmstate_aic3104 = {
    .name = TYPE_TLV320AIC3104,
    .unmigratable = 1,
};

static void aic3104_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    I2CSlaveClass *ic = I2C_SLAVE_CLASS(klass);
    HatCodecClass *hc = HAT_CODEC_CLASS(klass);

    dc->desc = "TLV320AIC3104 audio codec";
    dc->vmsd = &vmstate_aic3104;
    device_class_set_props(dc, aic3104_properties);
    ic->event = aic3104_event;
    ic->send = aic3104_send;
    ic->recv = aic3104_recv;
    hc->general_call = true;
    hc->i2c_most = 400e3;
    hc->find_port = aic3104_find_port;
    hc->convert = aic3104_convert;
    hc->rest = aic3104_rest;
    hc->play = aic3104_play;
    hc->most = aic3104_most;
    hc->check = aic3104_check;
    hc->path = aic3104_path;
    hc->registers = aic3104_registers;
}

static const TypeInfo aic3104_info = {
    .name = TYPE_TLV320AIC3104,
    .parent = TYPE_HAT_CODEC,
    .instance_size = sizeof(AIC3104State),
    .instance_init = aic3104_init,
    .class_init = aic3104_class_init,
};

static void aic3104_register_types(void)
{
    type_register_static(&aic3104_info);
}

type_init(aic3104_register_types)
