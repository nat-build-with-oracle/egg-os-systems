/*
 * WM8960, an audio codec of Wolfson (now Cirrus Logic)
 *
 * After its data sheet (Production Data, rev 4.2). Of the way from the inputs
 * LINPUT1 and RINPUT1 to the pin ADCDAT everything is here: each register bit
 * that would keep the sound away on the real chip does it here, too. The other
 * inputs are open, and nothing is behind the outputs: their registers can be
 * written, and that is all.
 *
 * Simplified: the reference voltage is there at once, the PLL locks at once,
 * and the automatic level control only has the times of the sheet, not its
 * exact curve. The corner of the high pass is not in the sheet, 3.7 Hz at
 * 48000 Hz is usual; like the other digital filters (page 82) it moves with the
 * sample rate. The sheet does not say either whether the amplifier for
 * microphones turns the sound around (INPUT1 is its inverting input): here it
 * does not.
 * The companding modes (A-law, u-law) are refused.
 *
 *   lrc-tied=on   both pins ADCLRC and DACLRC hang on one wire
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

OBJECT_DECLARE_SIMPLE_TYPE(WM8960State, WM8960)

#define REGS            56

enum {
    R_PGA_LEFT = 0,
    R_PGA_RIGHT = 1,
    R_CLOCKING_1 = 4,
    R_CONTROL_1 = 5,
    R_INTERFACE_1 = 7,
    R_CLOCKING_2 = 8,
    R_INTERFACE_2 = 9,
    R_RESET = 15,
    R_ALC_1 = 17,
    R_ALC_2 = 18,
    R_ALC_3 = 19,
    R_NOISE_GATE = 20,
    R_ADC_LEFT = 21,
    R_ADC_RIGHT = 22,
    R_ADDITIONAL_1 = 23,
    R_ADDITIONAL_2 = 24,
    R_POWER_1 = 25,
    R_POWER_2 = 26,
    R_PATH_LEFT = 32,
    R_PATH_RIGHT = 33,
    R_POWER_3 = 47,
    R_ADDITIONAL_4 = 48,
    R_PLL_N = 52,
    R_PLL_K = 53,               /* and the two after it */
};

/* PGA volume */
#define IPVU            BIT(8)
#define INMUTE          BIT(7)
#define IZC             BIT(6)
#define INVOL_0_DB      0x17

/* Clocking (1) */
#define ADCDIV(r)       extract32(r, 6, 3)
#define DACDIV(r)       extract32(r, 3, 3)
#define SYSCLKDIV(r)    extract32(r, 1, 2)
#define CLKSEL          BIT(0)

/* ADC and DAC control (1) */
#define ADCPOL(r)       extract32(r, 5, 2)
#define ADCHPD          BIT(0)

/* Audio interface */
#define ALRSWAP         BIT(8)
#define BCLKINV         BIT(7)
#define MS              BIT(6)
#define LRP             BIT(4)
#define WL(r)           extract32(r, 2, 2)
#define FORMAT(r)       extract32(r, 0, 2)
#define ALRCGPIO        BIT(6)
#define WL8             BIT(5)
#define ADCCOMP(r)      extract32(r, 1, 2)

/* Automatic level control */
#define ALCSEL(r)       extract32(r, 7, 2)      /* bit 0: right, 1: left */
#define MAXGAIN(r)      extract32(r, 4, 3)
#define ALCL(r)         extract32(r, 0, 4)
#define MINGAIN(r)      extract32(r, 4, 3)
#define HLD(r)          extract32(r, 0, 4)
#define ALCMODE         BIT(8)
#define DCY(r)          extract32(r, 4, 4)
#define ATK(r)          extract32(r, 0, 4)
#define NGTH(r)         extract32(r, 3, 5)
#define NGAT            BIT(0)

/* ADC volume */
#define ADCVU           BIT(8)
#define ADCVOL_0_DB     0xc3

/* Additional control */
#define DATSEL(r)       extract32(r, 2, 2)
#define TOCLKSEL        BIT(1)
#define TOEN            BIT(0)
#define TRIS            BIT(3)
#define LRCM            BIT(2)
#define GPIOSEL(r)      extract32(r, 4, 3)

/* Power management. Those of the right side are one bit lower */
#define VMIDSEL(r)      extract32(r, 7, 2)
#define VREF            BIT(6)
#define AINL            BIT(5)
#define ADCL            BIT(3)
#define ADCR            BIT(2)
#define DIGENB          BIT(0)
#define DACL            BIT(8)
#define DACR            BIT(7)
#define PLL_EN          BIT(0)
#define LMIC            BIT(5)

/* ADC signal path */
#define MN1             BIT(8)
#define MP3             BIT(7)
#define MP2             BIT(6)
#define MICBOOST(r)     extract32(r, 4, 2)
#define MIC2B           BIT(3)

/* PLL */
#define SDM             BIT(5)
#define PLLRESCALE      BIT(4)
#define PLLN(r)         extract32(r, 0, 4)

/* A digital filter only knows its numbers, and not how fast the clock is */
#define HIGH_PASS       (1 - 2 * M_PI * 3.7 / 48000)

typedef struct WM8960Channel {
    uint16_t pga;               /* the volume in use; the register can wait */
    bool pga_waits;             /* for the sound to cross zero */
    unsigned waited;
    double last;
    uint8_t volume;             /* the digital one in use */
    double amplify, volume_factor;
    double high_pass_in, high_pass_out;
} WM8960Channel;

struct WM8960State {
    HatCodec parent_obj;

    bool lrc_tied;

    uint16_t reg[REGS];
    uint8_t received[2];
    unsigned bytes;

    WM8960Channel channel[2];
    double alc_db, alc_peak;
    unsigned alc_hold;
};

static const uint16_t wm8960_defaults[REGS] = {
    [0] = 0x097, [1] = 0x097, [5] = 0x008, [7] = 0x00a, [8] = 0x1c0,
    [10] = 0x0ff, [11] = 0x0ff, [17] = 0x07b, [18] = 0x100, [19] = 0x032,
    [21] = 0x0c3, [22] = 0x0c3, [23] = 0x1c0, [32] = 0x100, [33] = 0x100,
    [34] = 0x050, [35] = 0x050, [36] = 0x050, [37] = 0x050, [42] = 0x040,
    [45] = 0x050, [46] = 0x050, [48] = 0x002, [49] = 0x037, [50] = 0x04d,
    [51] = 0x080, [52] = 0x008, [53] = 0x031, [54] = 0x026, [55] = 0x0e9,
};

/* The bits that have a meaning (register map, page 67) */
static const uint16_t wm8960_bits[REGS] = {
    [0] = 0x1ff, [1] = 0x1ff, [2] = 0x1ff, [3] = 0x1ff, [4] = 0x1ff,
    [5] = 0x0ef, [6] = 0x06e, [7] = 0x1ff, [8] = 0x1cf, [9] = 0x07f,
    [10] = 0x1ff, [11] = 0x1ff, [16] = 0x07f, [17] = 0x1ff, [18] = 0x07f,
    [19] = 0x1ff, [20] = 0x0f9, [21] = 0x1ff, [22] = 0x1ff, [23] = 0x1df,
    [24] = 0x06c, [25] = 0x1ff, [26] = 0x1fb, [27] = 0x04f, [28] = 0x09d,
    [29] = 0x070, [32] = 0x1f8, [33] = 0x1f8, [34] = 0x1f0, [37] = 0x1f0,
    [38] = 0x080, [39] = 0x080, [40] = 0x1ff, [41] = 0x1ff, [42] = 0x040,
    [43] = 0x07e, [44] = 0x07e, [45] = 0x0f0, [46] = 0x0f0, [47] = 0x03c,
    [48] = 0x0ff, [49] = 0x0c0, [51] = 0x03f, [52] = 0x1ff, [53] = 0x0ff,
    [54] = 0x0ff, [55] = 0x0ff,
};

static double db(double gain)
{
    return gain ? pow(10, gain / 20) : 1;       /* 0 dB is exactly 1 */
}

/*
 * Clocks (figure 36, page 56)
 */

/* f2: 90 to 100 MHz; behind it the frequency is divided by 4 */
static double wm8960_pll_f2(WM8960State *s)
{
    uint32_t k = (s->reg[R_PLL_K] & 0xff) << 16 |
                 (s->reg[R_PLL_K + 1] & 0xff) << 8 |
                 (s->reg[R_PLL_K + 2] & 0xff);
    uint32_t r = s->reg[R_PLL_N];

    return HAT_CODEC(s)->board->crystal / (r & PLLRESCALE ? 2 : 1) *
           (PLLN(r) + (r & SDM ? k / 16777216.0 : 0));
}

static double wm8960_sysclk(WM8960State *s)
{
    static const uint8_t divider[] = { 1, 0, 2, 0 };
    uint32_t clocking = s->reg[R_CLOCKING_1];
    double clock = HAT_CODEC(s)->board->crystal;

    if ((s->reg[R_POWER_1] & DIGENB) || !divider[SYSCLKDIV(clocking)]) {
        return 0;
    }
    if (clocking & CLKSEL) {
        /* VREF is "necessary for all other functions" (page 64) */
        clock = (s->reg[R_POWER_1] & VREF) && (s->reg[R_POWER_2] & PLL_EN) ?
                wm8960_pll_f2(s) / 4 : 0;
    }
    return clock / divider[SYSCLKDIV(clocking)];
}

static double wm8960_sample_rate(WM8960State *s, unsigned code)
{
    static const double divider[] = { 1, 1.5, 2, 3, 4, 5.5, 6, 0 };

    return divider[code] ? wm8960_sysclk(s) / 256 / divider[code] : 0;
}

static bool wm8960_adc_on(WM8960State *s)
{
    return s->reg[R_POWER_1] & (ADCL | ADCR);
}

static bool wm8960_dac_on(WM8960State *s)
{
    return s->reg[R_POWER_2] & (DACL | DACR);
}

/* The pins for the frame clock as master (figure 33, page 53) */
static void wm8960_frame_clocks(WM8960State *s, bool *adclrc, bool *daclrc)
{
    bool adc = wm8960_adc_on(s), dac = wm8960_dac_on(s), both = adc || dac;

    if (s->reg[R_INTERFACE_2] & ALRCGPIO) {
        *adclrc = false;
        *daclrc = both;
    } else if (s->reg[R_ADDITIONAL_2] & LRCM) {
        *adclrc = *daclrc = both;
    } else {
        *adclrc = adc;
        *daclrc = dac;
    }
}

static void wm8960_find_port(HatCodec *codec, HatPort *port)
{
    static const double bclk_divider[] = {
        1, 1.5, 2, 3, 4, 5.5, 6, 8, 11, 12, 16, 22, 24, 32, 32, 32
    };
    static const uint8_t width[] = { 16, 20, 24, 32 };
    WM8960State *s = WM8960(codec);
    uint32_t interface = s->reg[R_INTERFACE_1];
    double adc_rate = wm8960_sample_rate(s, ADCDIV(s->reg[R_CLOCKING_1]));
    double dac_rate = wm8960_sample_rate(s, DACDIV(s->reg[R_CLOCKING_1]));
    bool gpio = s->reg[R_INTERFACE_2] & ALRCGPIO;
    bool adclrc, daclrc;

    port->off = s->reg[R_ADDITIONAL_2] & TRIS;
    port->master = (interface & MS) && !port->off;
    port->format = FORMAT(interface);
    port->width = s->reg[R_INTERFACE_2] & WL8 ? 8 : width[WL(interface)];
    port->rising = interface & BCLKINV;
    if (port->format == HAT_DSP) {
        port->delay = interface & LRP ? 0 : 1;          /* mode B or A */
    } else {
        port->invert = interface & LRP;
    }
    port->adc_rate = wm8960_adc_on(s) ? adc_rate : 0;

    wm8960_frame_clocks(s, &adclrc, &daclrc);
    if (gpio) {
        port->rate = daclrc ? dac_rate : 0;
    } else if (s->lrc_tied) {
        /* If only one of them runs, the other one holds the wire at 0 */
        port->rate = adclrc && daclrc && adc_rate == dac_rate ? adc_rate : 0;
    } else {
        port->rate = adclrc ? adc_rate : 0;
    }
    if (wm8960_adc_on(s) || wm8960_dac_on(s)) {
        port->bit_rate = wm8960_sysclk(s) /
                         bclk_divider[extract32(s->reg[R_CLOCKING_2], 0, 4)];
    }
}

/*
 * Sound
 */

static const char *wm8960_path(HatCodec *codec, int c, double *gain)
{
    WM8960State *s = WM8960(codec);
    WM8960Channel *ch = &s->channel[c];
    uint32_t power = s->reg[R_POWER_1], path = s->reg[R_PATH_LEFT + c];
    bool alc = ALCSEL(s->reg[R_ALC_1]) & (c ? 1 : 2);
    static const uint8_t boost[] = { 0, 13, 20, 29 };

#define WHY(left, right) (c ? right : left)
    if (!VMIDSEL(power)) {
        return "VMIDSEL (R25) is 0: there is no reference voltage";
    }
    if (!(power & VREF)) {
        return "VREF (R25 bit 6) is off";
    }
    if (!(power & (AINL >> c))) {
        return WHY("AINL (R25 bit 5) is off", "AINR (R25 bit 4) is off");
    }
    if (!(s->reg[R_POWER_3] & (LMIC >> c))) {
        return WHY("LMIC (R47 bit 5) is off", "RMIC (R47 bit 4) is off");
    }
    if (!(path & MN1)) {
        return WHY("LMN1 (R32 bit 8) is off: LINPUT1 is not connected",
                   "RMN1 (R33 bit 8) is off: RINPUT1 is not connected");
    }
    if (!alc && (ch->pga & INMUTE)) {
        return WHY("LINMUTE (R0 bit 7) is on, or was not taken over with IPVU",
                   "RINMUTE (R1 bit 7) is on, or was not taken over with "
                   "IPVU");
    }
    if (!(path & MIC2B)) {
        return WHY("LMIC2B (R32 bit 3) is off: the amplifier does not reach "
                   "the mixer",
                   "RMIC2B (R33 bit 3) is off: the amplifier does not reach "
                   "the mixer");
    }
    if (!(power & (ADCL >> c))) {
        return WHY("ADCL (R25 bit 3) is off", "ADCR (R25 bit 2) is off");
    }
    if (!wm8960_sysclk(s)) {
        return "SYSCLK does not run (DIGENB, CLKSEL, SYSCLKDIV, PLL_EN)";
    }
    if (!ch->volume) {
        return WHY("LADCVOL (R21) is 0, or was not taken over with ADCVU",
                   "RADCVOL (R22) is 0, or was not taken over with ADCVU");
    }
#undef WHY
    *gain = (alc ? s->alc_db
                 : ((int)(ch->pga & 0x3f) - INVOL_0_DB) * 0.75) +
            boost[MICBOOST(path)] + ((int)ch->volume - ADCVOL_0_DB) * 0.5;
    return NULL;
}

/* The factors of both channels, after every change */
static void wm8960_find_gains(WM8960State *s)
{
    int c;

    for (c = 0; c < 2; c++) {
        WM8960Channel *ch = &s->channel[c];
        double gain;
        double volume = ((int)ch->volume - ADCVOL_0_DB) * 0.5;

        if (wm8960_path(HAT_CODEC(s), c, &gain)) {
            ch->amplify = ch->volume_factor = 0;
        } else {
            ch->amplify = db(gain - volume);
            ch->volume_factor = db(volume);
        }
    }
}

static void wm8960_pga_now(WM8960State *s, int c)
{
    s->channel[c].pga = s->reg[R_PGA_LEFT + c];
    s->channel[c].pga_waits = false;
    wm8960_find_gains(s);
}

/* So many conversions, and the volume changes without crossing zero */
static unsigned wm8960_timeout(WM8960State *s)
{
    uint32_t r = s->reg[R_ADDITIONAL_1];

    return r & TOEN ? (r & TOCLKSEL ? BIT(19) : BIT(21)) / 256 : UINT_MAX;
}

static void wm8960_level_control(WM8960State *s, const double adc[2])
{
    uint32_t alc1 = s->reg[R_ALC_1], alc2 = s->reg[R_ALC_2];
    uint32_t alc3 = s->reg[R_ALC_3], gate = s->reg[R_NOISE_GATE];
    double rate = HAT_CODEC(s)->port.adc_rate;
    double most = -12 + MAXGAIN(alc1) * 6;
    double least = -17.25 + MINGAIN(alc2) * 6;
    double target = MIN(-22.5 + ALCL(alc1) * 1.5, -1.5);
    double range = 0.9 * (30 + 17.25), level, hold;
    int c;

    s->alc_peak *= 1 - 1 / (0.01 * rate);
    for (c = 0; c < 2; c++) {
        if (ALCSEL(alc1) & (c ? 1 : 2)) {
            s->alc_peak = MAX(s->alc_peak, fabs(adc[c]));
        }
    }
    level = s->alc_peak ? 20 * log10(s->alc_peak) : -200;
    if (alc3 & ALCMODE) {                       /* it only limits */
        most = MIN(most, ((int)(s->channel[0].pga & 0x3f) - INVOL_0_DB) *
                         0.75);
    }

    if (level > target) {
        int attack = level > -1.16 ? 0 : MIN(ATK(alc3), 10);

        s->alc_db -= range / (0.006 * (1 << attack) * rate);
        s->alc_hold = 0;
    } else if (!(gate & NGAT) ||
               level - s->alc_db >= -76.5 + NGTH(gate) * 1.5) {
        hold = HLD(alc2) ? 0.00267 * (1 << (HLD(alc2) - 1)) * rate : 0;
        if (s->alc_hold < hold) {
            s->alc_hold++;
        } else {
            s->alc_db += range / (0.024 * (1 << MIN(DCY(alc3), 10)) * rate);
        }
    }
    s->alc_db = MAX(MIN(s->alc_db, most), least);
    wm8960_find_gains(s);
}

static void wm8960_convert(HatCodec *codec, const double in[2], int32_t out[2])
{
    WM8960State *s = WM8960(codec);
    double adc[2];
    int32_t data[2];
    int c;

    for (c = 0; c < 2; c++) {
        WM8960Channel *ch = &s->channel[c];
        double v;

        if (ch->pga_waits && (in[c] * ch->last <= 0 ||
                              ++ch->waited >= wm8960_timeout(s))) {
            wm8960_pga_now(s, c);
        }
        ch->last = in[c];

        /* The converter cuts what is louder than full scale */
        v = hat_codec_24_bits(in[c] * ch->amplify);
        adc[c] = v / 0x800000;
        if (!(s->reg[R_CONTROL_1] & ADCHPD)) {
            ch->high_pass_out = HIGH_PASS * (ch->high_pass_out + v -
                                             ch->high_pass_in);
            ch->high_pass_in = v;
            v = rint(ch->high_pass_out);
        }
        v *= ch->volume_factor;
        if (ADCPOL(s->reg[R_CONTROL_1]) & BIT(c)) {
            v = -v;
        }
        data[c] = hat_codec_24_bits(v / 0x800000);
    }
    if (ALCSEL(s->reg[R_ALC_1])) {
        wm8960_level_control(s, adc);
    }

    /* Which converter gives the left and which the right word */
    for (c = 0; c < 2; c++) {
        bool other = DATSEL(s->reg[R_ADDITIONAL_1]) & (c ? 1 : 2);
        bool swap = s->reg[R_INTERFACE_1] & ALRSWAP;

        out[c ^ swap] = ADCCOMP(s->reg[R_INTERFACE_2]) ? 0 : data[c ^ other];
    }
}

/* A real microphone is never quite silent: its sound crosses zero soon */
static void wm8960_rest(HatCodec *codec, unsigned conversions)
{
    WM8960State *s = WM8960(codec);
    int c;

    for (c = 0; c < 2; c++) {
        if (s->channel[c].pga_waits && wm8960_sysclk(s)) {
            wm8960_pga_now(s, c);
        }
        s->channel[c].high_pass_in = s->channel[c].high_pass_out = 0;
    }
}

/*
 * What cannot work
 */

static void wm8960_check(HatCodec *codec, bool listening)
{
    WM8960State *s = WM8960(codec);
    HatPort *port = &codec->port;
    uint32_t clocking = s->reg[R_CLOCKING_1], power = s->reg[R_POWER_1];
    double f2 = wm8960_pll_f2(s), bits = hat_codec_frame_bits(codec);
    bool adclrc, daclrc;
    int c;

    wm8960_frame_clocks(s, &adclrc, &daclrc);
    if (port->master && s->lrc_tied) {
        if (s->reg[R_INTERFACE_2] & ALRCGPIO) {
            if (GPIOSEL(s->reg[R_ADDITIONAL_4]) > 1) {
                hat_codec_complain(codec, "GPIOSEL (R48) makes ADCLRC an "
                                   "output that fights with DACLRC: both "
                                   "hang on one wire");
            }
        } else if (adclrc != daclrc) {
            hat_codec_complain(codec, "%s gives the frame clock and %s holds "
                               "the same wire at 0: set LRCM (R24 bit 2) or "
                               "ALRCGPIO (R9 bit 6)",
                               adclrc ? "ADCLRC" : "DACLRC",
                               adclrc ? "DACLRC" : "ADCLRC");
        } else if (adclrc && ADCDIV(clocking) != DACDIV(clocking)) {
            hat_codec_complain(codec, "ADCDIV and DACDIV (R4) differ: ADCLRC "
                               "and DACLRC fight on one wire");
        }
    }
    if (!listening) {
        return;
    }

    if ((clocking & CLKSEL) && !(s->reg[R_POWER_2] & PLL_EN)) {
        hat_codec_complain(codec, "CLKSEL (R4 bit 0) takes the PLL, but "
                           "PLL_EN (R26 bit 0) is off");
    }
    if ((clocking & CLKSEL) && !(power & VREF)) {
        hat_codec_complain(codec, "CLKSEL (R4 bit 0) takes the PLL, but "
                           "VREF (R25 bit 6) is off");
    }
    if ((clocking & CLKSEL) && (PLLN(s->reg[R_PLL_N]) < 6 ||
                                PLLN(s->reg[R_PLL_N]) > 12)) {
        hat_codec_complain(codec, "PLLN (R52) is %u, allowed are 6 to 12",
                           PLLN(s->reg[R_PLL_N]));
    } else if ((clocking & CLKSEL) && (f2 < 90e6 || f2 > 100e6)) {
        hat_codec_complain(codec, "the PLL runs at %.3f MHz, it wants 90 to "
                           "100", f2 / 1e6);
    }
    if (clocking & BIT(1)) {
        hat_codec_complain(codec, "SYSCLKDIV (R4) has a reserved value");
    }
    if (wm8960_adc_on(s) && wm8960_sysclk(s) && ADCDIV(clocking) == 7) {
        hat_codec_complain(codec, "ADCDIV (R4) has a reserved value");
    }
    if (port->adc_rate > 48000 * 1.001) {
        hat_codec_complain(codec, "the ADC runs at %.0f Hz, it can do 48000",
                           port->adc_rate);
    }
    if (port->master && port->rate && port->adc_rate &&
        port->rate != port->adc_rate) {
        hat_codec_complain(codec, "the ADC runs at %.0f Hz and the frame "
                           "clock at %.0f (ADCDIV, DACDIV)", port->adc_rate,
                           port->rate);
    }
    if (!port->master && port->adc_rate && codec->i2s->clocks.rate) {
        hat_codec_complain(codec, "the ADC runs with the crystal at %.0f Hz, "
                           "the frame clock comes from the Pi at %.0f: "
                           "samples get lost or come twice", port->adc_rate,
                           codec->i2s->clocks.rate);
        if (codec->i2s->clocks.rising != port->rising) {
            hat_codec_complain(codec, "the I2S block changes the frame clock "
                               "at the edge where the codec looks at it "
                               "(BCLKINV, CLKI)");
        }
    }
    if (port->off) {
        hat_codec_complain(codec, "TRIS (R24 bit 3) is on: ADCDAT and the "
                           "clocks are no outputs");
    }
    if (port->format == HAT_RIGHT_JUSTIFIED && port->width == 32) {
        hat_codec_complain(codec, "right justified words of 32 bits do not "
                           "exist (R7)");
    }
    if (bits && 2 * port->width > bits) {
        hat_codec_complain(codec, "a frame has %.4g bit clocks, two words of "
                           "%u bits need more", bits, port->width);
    }
    if (ADCCOMP(s->reg[R_INTERFACE_2])) {
        hat_codec_complain(codec, "ADCCOMP (R9): this model has no companding");
    }
    if (wm8960_adc_on(s) && VMIDSEL(power) > 1) {
        hat_codec_complain(codec, "VMIDSEL (R25) is %s, recording wants "
                           "2 x 50k", VMIDSEL(power) == 2 ?
                           "2 x 250k, for standby" : "2 x 5k, for the start");
    }
    for (c = 0; c < 2; c++) {
        if ((power & (AINL >> c)) &&
            (s->reg[R_PATH_LEFT + c] & (MP2 | MP3))) {
            hat_codec_complain(codec, "R%d connects an input with nothing on "
                               "it (%s)", R_PATH_LEFT + c,
                               c ? "RMP2, RMP3" : "LMP2, LMP3");
        }
    }
}

/*
 * Registers
 */

static void wm8960_defaults_all(WM8960State *s)
{
    int c;

    memcpy(s->reg, wm8960_defaults, sizeof(s->reg));
    for (c = 0; c < 2; c++) {
        s->channel[c] = (WM8960Channel) {
            .pga = s->reg[R_PGA_LEFT + c],
            .volume = s->reg[R_ADC_LEFT + c],
        };
    }
    s->alc_db = s->alc_peak = s->alc_hold = 0;
}

static void wm8960_write(WM8960State *s, unsigned r, uint16_t value)
{
    HatCodec *codec = HAT_CODEC(s);
    int c;

    if (r >= REGS) {
        hat_codec_complain(codec, "register R%u was written: there is none", r);
        return;
    }
    if (r != R_RESET &&
        ((value ^ wm8960_defaults[r]) & ~wm8960_bits[r] & 0x1ff)) {
        hat_codec_complain(codec, "reserved bits of R%u were written (0x%03x)",
                           r, value);
    }
    if (r == R_POWER_1 && (value & DIGENB) &&
        (wm8960_adc_on(s) || wm8960_dac_on(s))) {
        hat_codec_complain(codec, "DIGENB (R25 bit 0) was set while a "
                           "converter was on: it may not start again");
    }

    hat_codec_before_change(codec);
    if (r == R_RESET) {
        wm8960_defaults_all(s);
    } else {
        s->reg[r] = value;
    }
    for (c = 0; c < 2; c++) {
        WM8960Channel *ch = &s->channel[c];

        if ((r == R_PGA_LEFT || r == R_PGA_RIGHT) && (value & IPVU)) {
            if (s->reg[R_PGA_LEFT + c] & IZC) {
                ch->pga_waits = true;
                ch->waited = 0;
            } else {
                wm8960_pga_now(s, c);
            }
        }
        if ((r == R_ADC_LEFT || r == R_ADC_RIGHT) && (value & ADCVU)) {
            ch->volume = s->reg[R_ADC_LEFT + c];
        }
    }
    if (r == R_ALC_1 && ALCSEL(value)) {
        /* It begins with the gain that is set */
        s->alc_db = ((int)(s->channel[0].pga & 0x3f) - INVOL_0_DB) * 0.75;
    }
    wm8960_find_gains(s);
    hat_codec_after_change(codec);
}

static char *wm8960_registers(HatCodec *codec)
{
    GString *text = g_string_new("");
    int r;

    for (r = 0; r < REGS; r++) {
        g_string_append_printf(text, "%s%d=%03x", r ? " " : "", r,
                               WM8960(codec)->reg[r]);
    }
    return g_string_free(text, false);
}

static int wm8960_event(I2CSlave *slave, enum i2c_event event)
{
    WM8960State *s = WM8960(slave);

    switch (event) {
    case I2C_START_SEND:
        s->bytes = 0;
        return 0;
    case I2C_FINISH:
        if (s->bytes == 1) {
            hat_codec_complain(HAT_CODEC(s), "an I2C message ended after one "
                               "byte: a register takes two");
        }
        s->bytes = 0;
        return 0;
    default:
        return -1;              /* it cannot be read (page 63) */
    }
}

static int wm8960_send(I2CSlave *slave, uint8_t byte)
{
    WM8960State *s = WM8960(slave);

    if (s->bytes >= 2) {
        if (s->bytes++ == 2) {
            hat_codec_complain(HAT_CODEC(s), "an I2C message had more than two "
                               "bytes: the third is not acknowledged");
        }
        return -1;
    }
    s->received[s->bytes++] = byte;
    if (s->bytes == 2) {
        wm8960_write(s, s->received[0] >> 1, (s->received[0] & 1) << 8 | byte);
    }
    return 0;
}

static uint8_t wm8960_recv(I2CSlave *slave)
{
    return 0xff;                /* nobody pulls the wire down */
}

/*
 * Only the power resets the chip, a restart of the Pi does not: its registers
 * stay as they are until somebody writes to R15.
 */
static void wm8960_init(Object *obj)
{
    I2C_SLAVE(obj)->address = 0x1a;
    wm8960_defaults_all(WM8960(obj));
}

static const Property wm8960_properties[] = {
    DEFINE_PROP_BOOL("lrc-tied", WM8960State, lrc_tied, false),
};

static const VMStateDescription vmstate_wm8960 = {
    .name = TYPE_WM8960,
    .unmigratable = 1,
};

static void wm8960_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    I2CSlaveClass *ic = I2C_SLAVE_CLASS(klass);
    HatCodecClass *hc = HAT_CODEC_CLASS(klass);

    dc->desc = "WM8960 audio codec";
    dc->vmsd = &vmstate_wm8960;
    device_class_set_props(dc, wm8960_properties);
    ic->event = wm8960_event;
    ic->send = wm8960_send;
    ic->recv = wm8960_recv;
    hc->i2c_most = 526e3;
    hc->find_port = wm8960_find_port;
    hc->convert = wm8960_convert;
    hc->rest = wm8960_rest;
    hc->check = wm8960_check;
    hc->path = wm8960_path;
    hc->registers = wm8960_registers;
}

static const TypeInfo wm8960_info = {
    .name = TYPE_WM8960,
    .parent = TYPE_HAT_CODEC,
    .instance_size = sizeof(WM8960State),
    .instance_init = wm8960_init,
    .class_init = wm8960_class_init,
};

static void wm8960_register_types(void)
{
    type_register_static(&wm8960_info);
}

type_init(wm8960_register_types)
