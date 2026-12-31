/*
 * Samson Go Mic: a USB microphone with a socket for headphones
 * (USB Audio Class 1.0, full speed)
 *
 * The descriptors are those of the real one, byte for byte.
 *
 * What the microphone hears comes from a character device: signed 16-bit
 * little endian samples, left and right, at the sample rate that the guest
 * has chosen, without any header. It waits here until the guest fetches it.
 * Whoever sends a file through a socket has to say that this was all, with
 * shutdown(), and to wait until QEMU hangs up: when the sender is gone, QEMU
 * forgets what it has not read yet.
 *
 *   -chardev socket,id=ear,path=mic.sock,server=on,wait=off
 *   -device usb-gomic,id=mic,chardev=ear
 *
 *   buffer=MS     take no more than this from the character device, the rest
 *                 waits there: a file arrives complete, however fast it is
 *                 sent (default 200)
 *   latency=MS    for a live source: when more than this is waiting, the
 *                 oldest is dropped, and the sender never has to wait
 *                 (default 0: off). Can be changed at any time
 *   drift=PPM     its clock is faster than the computer's by so many
 *                 millionths, or slower (less than 0): then a packet has one
 *                 frame more or less than usual now and then. A packet has
 *                 room for that (default 0). Can be changed at any time
 *   volume-up, volume-down     the buttons: true while one is held down
 *   channels=1, rates=16000:48000      not the Go Mic but another microphone,
 *                 for tests: one channel, or only some of the seven rates.
 *                 What it plays stays as it is
 *
 * To be read with qom-get:
 *   rate          sample rate of the microphone, in Hz
 *   streaming     the guest has fetched audio in the last half second
 *   frames        given to the guest since plug-in (a frame: left and right)
 *   silence       how many of them were silence because no sound was ready
 *   dropped       frames that were dropped because of latency
 *   waiting       frames that wait for the guest now
 *   cut           packets that were longer than the room the guest gave. Here
 *                 nothing is lost, the rest goes with a later packet, but
 *                 from a real microphone the guest would not get them at all
 *   mute, volume-left, volume-right     what the guest has set, 1/256 dB
 *   played        frames that the guest sent to the headphones
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include "qemu/bswap.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "qapi/error.h"
#include "qapi/qapi-builtin-visit.h"
#include "qapi/visitor.h"
#include "chardev/char-fe.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/qdev-properties-system.h"
#include "hw/usb/usb.h"
#include "hw/usb/hid.h"
#include "migration/vmstate.h"
#include "qom/object.h"
#include "desc.h"

#define TYPE_USB_GOMIC "usb-gomic"
OBJECT_DECLARE_SIMPLE_TYPE(USBGoMic, USB_GOMIC)

/* The interfaces and endpoints of the real one */
enum { IF_CONTROL, IF_PLAYBACK, IF_CAPTURE, IF_BUTTONS };
enum { EP_PLAYBACK = 1, EP_CAPTURE = 2, EP_BUTTONS = 7 };

/* The units of its audio function that answer requests */
enum {
    UNIT_HEADPHONES = 5,        /* mute, volume left and right */
    UNIT_MICROPHONE = 6,        /* the same */
    UNIT_SIDETONE = 7,          /* mute */
    UNIT_SELECTOR = 8,
    UNIT_MIXER = 9,
};

/* USB Audio Class 1.0, A.9 and A.10 */
enum { SET_CUR = 0x01, GET_CUR = 0x81, GET_MIN, GET_MAX, GET_RES };
enum { MUTE_CONTROL = 1, VOLUME_CONTROL = 2 };
#define SAMPLING_FREQ_CONTROL   0x0100
#define ALL_CHANNELS            0xff
#define VOLUME_SILENCE          INT16_MIN

/* Volume in 1/256 dB. The range is ours: that of the real one is not known */
#define VOLUME_MIN              (-60 * 256)
#define VOLUME_MAX              (20 * 256)
#define VOLUME_RES              128
#define FACTOR_ONE              65536

#define PLAYED_FRAME            4                       /* bytes */
#define FRAME                   (2 * s->channels)       /* of the microphone */
#define PACKET                  196                     /* bytes, at most */
#define DEFAULT_RATE            48000
#define MAX_MS                  10000                   /* for the properties */
#define MAX_DRIFT               10000                   /* 49 frames fit */
#define ONE_FRAME               1000000000ULL           /* in "phase" */
#define RING_FRAMES             (48 * MAX_MS + 4096)
#define RING                    (RING_FRAMES * 4)       /* bytes */
#define STREAMING_NS            (500 * SCALE_MS)        /* it may be late */
#define BEGINS_MS               250                     /* QEMU may be, too */

#define REPORT                  16                      /* bytes, with its id */
#define REPORT_ID               1
#define REPORT_INPUT            0x0100
#define REPORT_OUTPUT           0x0200
#define BUTTON_UP               1
#define BUTTON_DOWN             2

struct USBGoMic {
    USBDevice dev;
    CharFrontend chr;
    uint32_t buffer_ms, latency_ms;

    /* What was heard and not fetched yet. The last frame may be incomplete */
    uint8_t *ring;
    uint32_t oldest, used;
    bool sender_waits;
    bool more;                  /* came since QEMU asked for room */
    uint32_t begins;            /* packets until a sound begins, at most */

    /* What the guest has set */
    uint32_t rate, playback_rate;
    struct {
        bool mute;
        int16_t volume[2];
    } unit[3];
    int32_t factor[2];

    /*
     * Not the Go Mic but a cheaper microphone, for the tests: one channel, or
     * not all of the rates. What differs in its descriptors is here.
     */
    uint32_t channels;
    char *wanted_rates;
    uint32_t rates[7];
    int nrates;
    USBDesc desc;
    USBDescDevice desc_device;
    USBDescConfig desc_config;
    USBDescIface desc_interface[8];
    USBDescOther desc_control[10], desc_capture[2];
    USBDescEndpoint desc_endpoint;
    uint8_t desc_bytes[5][32];

    int32_t drift;
    uint64_t phase;             /* the part of a frame that is not sent yet */
    uint32_t late;              /* frames that the guest had no room for */
    int64_t fetched;            /* when the guest came last */
    uint64_t frames, silence, dropped, cut, played;

    /* Buttons: what is held down now, and changes the guest has not seen */
    uint8_t held, change[8];
    unsigned int changes;
};

/* ------------------------------------------------------------------ */

static const uint32_t all_rates[] = {
    8000, 11025, 16000, 22050, 32000, 44100, 48000
};

static const uint8_t hid_descriptor[] = {
    0x09, 0x21, 0x00, 0x01, 0x00, 0x01, 0x22, 0x2e, 0x00
};

static const uint8_t report_descriptor[] = {
    0x05, 0x0c,                 /* Usage Page: Consumer */
    0x09, 0x01,                 /* Usage: Consumer Control */
    0xa1, 0x01,                 /* Collection: Application */
    0x85, 0x01,                 /*   Report ID 1 */
    0x15, 0x00, 0x25, 0x01,     /*   0 to 1 */
    0x09, 0xe9, 0x09, 0xea,     /*   Usages: Volume Up, Volume Down */
    0x75, 0x01, 0x95, 0x02,     /*   2 fields of 1 bit */
    0x81, 0x42,                 /*   Input */
    0x09, 0x00, 0x95, 0x06,
    0x81, 0x06,                 /*   Input: 6 bits without a meaning */
    0x06, 0xff, 0x07,           /*   Usage Page of the maker */
    0x09, 0x01, 0x75, 0x08, 0x95, 0x0e,
    0x81, 0x06,                 /*   Input: 14 bytes */
    0x09, 0x00, 0x95, 0x0f,
    0x91, 0x02,                 /*   Output: 15 bytes */
    0xc0
};

#define DESC(...) { .data = (const uint8_t[]) { __VA_ARGS__ } }

/* 7 rates, 2 channels of 16 bits */
#define DESC_FORMAT                                                     \
    DESC(0x1d, 0x24, 0x02, 0x01, 0x02, 0x02, 0x10, 0x07,                \
         0x40, 0x1f, 0x00,  0x11, 0x2b, 0x00,  0x80, 0x3e, 0x00,        \
         0x22, 0x56, 0x00,  0x00, 0x7d, 0x00,  0x44, 0xac, 0x00,        \
         0x80, 0xbb, 0x00)

#define AUDIO_ENDPOINT(address) {                                       \
        .bEndpointAddress = address,                                    \
        .bmAttributes     = 0x0d,       /* isochronous, synchronous */  \
        .wMaxPacketSize   = PACKET,                                     \
        .bInterval        = 1,                                          \
        .is_audio         = 1,                                          \
        /* the sample rate can be set */                                \
        .extra = (uint8_t[]) { 0x07, 0x25, 0x01, 0x01, 0x00, 0x00, 0x00 } \
    }

static const USBDescIface desc_interfaces[] = {
    {
        .bInterfaceNumber   = IF_CONTROL,
        .bInterfaceClass    = USB_CLASS_AUDIO,
        .bInterfaceSubClass = USB_SUBCLASS_AUDIO_CONTROL,
        .ndesc              = 10,
        .descs = (USBDescOther[]) {
            /* Header: 102 bytes, streaming interfaces 1 and 2 */
            DESC(0x0a, 0x24, 0x01, 0x00, 0x01, 0x66, 0x00, 0x02, 0x01, 0x02),
            /* 1: what the computer plays */
            DESC(0x0c, 0x24, 0x02, 0x01, 0x01, 0x01, 0x00, 0x02, 0x03, 0x00,
                 0x00, 0x00),
            /* 2: the microphone */
            DESC(0x0c, 0x24, 0x02, 0x02, 0x01, 0x02, 0x00, 0x02, 0x03, 0x00,
                 0x00, 0x00),
            /* 3: the headphones, from 5 */
            DESC(0x09, 0x24, 0x03, 0x03, 0x01, 0x03, 0x00, 0x05, 0x00),
            /* 4: what the computer records, from 8 */
            DESC(0x09, 0x24, 0x03, 0x04, 0x01, 0x01, 0x00, 0x08, 0x00),
            /* 5: mute and volume of the headphones, from 9 */
            DESC(0x0a, 0x24, 0x06, 0x05, 0x09, 0x01, 0x01, 0x02, 0x02, 0x00),
            /* 6: mute and volume of the microphone, from 2 */
            DESC(0x0a, 0x24, 0x06, 0x06, 0x02, 0x01, 0x01, 0x02, 0x02, 0x00),
            /* 7: mute of the microphone in the headphones, from 2 */
            DESC(0x0a, 0x24, 0x06, 0x07, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00),
            /* 8: a selector with nothing to select, from 6 */
            DESC(0x07, 0x24, 0x05, 0x08, 0x01, 0x06, 0x00),
            /* 9: mixes 1 and 7; it cannot be set */
            DESC(0x0d, 0x24, 0x04, 0x09, 0x02, 0x01, 0x07, 0x02, 0x03, 0x00,
                 0x00, 0x00, 0x00),
        },
    }, {
        .bInterfaceNumber   = IF_PLAYBACK,
        .bInterfaceClass    = USB_CLASS_AUDIO,
        .bInterfaceSubClass = USB_SUBCLASS_AUDIO_STREAMING,
    }, {
        .bInterfaceNumber   = IF_PLAYBACK,
        .bAlternateSetting  = 1,
        .bNumEndpoints      = 1,
        .bInterfaceClass    = USB_CLASS_AUDIO,
        .bInterfaceSubClass = USB_SUBCLASS_AUDIO_STREAMING,
        .ndesc              = 2,
        .descs = (USBDescOther[]) {
            DESC(0x07, 0x24, 0x01, 0x01, 0x01, 0x01, 0x00),
            DESC_FORMAT,
        },
        .eps = (USBDescEndpoint[]) {
            AUDIO_ENDPOINT(USB_DIR_OUT | EP_PLAYBACK),
        },
    }, {
        .bInterfaceNumber   = IF_CAPTURE,
        .bInterfaceClass    = USB_CLASS_AUDIO,
        .bInterfaceSubClass = USB_SUBCLASS_AUDIO_STREAMING,
    }, {
        .bInterfaceNumber   = IF_CAPTURE,
        .bAlternateSetting  = 1,
        .bNumEndpoints      = 1,
        .bInterfaceClass    = USB_CLASS_AUDIO,
        .bInterfaceSubClass = USB_SUBCLASS_AUDIO_STREAMING,
        .ndesc              = 2,
        .descs = (USBDescOther[]) {
            DESC(0x07, 0x24, 0x01, 0x04, 0x01, 0x01, 0x00),
            DESC_FORMAT,
        },
        .eps = (USBDescEndpoint[]) {
            AUDIO_ENDPOINT(USB_DIR_IN | EP_CAPTURE),
        },
    }, {
        .bInterfaceNumber   = IF_BUTTONS,
        .bNumEndpoints      = 1,
        .bInterfaceClass    = USB_CLASS_HID,
        .ndesc              = 1,
        .descs = (USBDescOther[]) {
            { .data = hid_descriptor },
        },
        .eps = (USBDescEndpoint[]) {
            {
                .bEndpointAddress = USB_DIR_IN | EP_BUTTONS,
                .bmAttributes     = USB_ENDPOINT_XFER_INT,
                .wMaxPacketSize   = REPORT,
                .bInterval        = 1,
            },
        },
    },
};

static const USBDescDevice desc_device = {
    .bcdUSB             = 0x0110,
    .bMaxPacketSize0    = 16,
    .bNumConfigurations = 1,
    .confs = (USBDescConfig[]) {
        {
            .bNumInterfaces      = 4,
            .bConfigurationValue = 1,
            .bmAttributes        = USB_CFG_ATT_ONE,
            .bMaxPower           = 50,
            .nif = ARRAY_SIZE(desc_interfaces),
            .ifs = desc_interfaces,
        },
    },
};

enum { STR_MAKER = 1, STR_PRODUCT, STR_END };

static const USBDescStrings desc_strings = {
    [STR_MAKER]   = "Samson Technologies",
    [STR_PRODUCT] = "Samson Go Mic",
};

static const USBDesc desc_gomic = {
    .id = {
        .idVendor      = 0x17a0,
        .idProduct     = 0x0305,
        .bcdDevice     = 0x0209,
        .iManufacturer = STR_MAKER,
        .iProduct      = STR_PRODUCT,
    },
    .full = &desc_device,
    .str  = desc_strings,
};

/* ------------------------------------------------------------------ */

static void gomic_forget(USBGoMic *s, uint32_t bytes)
{
    s->oldest = (s->oldest + bytes) % RING;
    s->used -= bytes;
}

/* Rounded up: at 44100 Hz one packet in ten has 45 frames, not 44 */
static uint32_t gomic_frames_in(USBGoMic *s, uint32_t ms)
{
    return DIV_ROUND_UP(s->rate * ms, 1000);
}

static void gomic_keep_latency(USBGoMic *s)
{
    uint32_t most = gomic_frames_in(s, s->latency_ms);
    uint32_t waiting = s->used / FRAME;

    if (s->latency_ms && waiting > most) {
        gomic_forget(s, (waiting - most) * FRAME);
        s->dropped += waiting - most;
    }
}

/*
 * QEMU reads what was sent in small pieces, one in each round of its main
 * loop. On a busy computer the guest may fetch a hundred packets between two
 * of them, and a sound would have a hole after its first piece. So what comes
 * after silence begins when all of it that is there has been read, or as much
 * as there is room for. QEMU asks for room before each look at the sender: if
 * nothing has come since it asked last, that was all.
 *
 * Not with latency: a live source has no more than what it has just heard, and
 * waiting for the rest would make each of its holes longer.
 */
static int gomic_can_receive(void *opaque)
{
    USBGoMic *s = opaque;
    uint32_t most = s->latency_ms ? RING
                                  : gomic_frames_in(s, s->buffer_ms) * FRAME;
    uint32_t room = most > s->used ? most - s->used : 0;

    if (!s->more) {
        s->begins = 0;
    }
    s->more = false;
    s->sender_waits = !room;
    return room;
}

static void gomic_receive(void *opaque, const uint8_t *data, int size)
{
    USBGoMic *s = opaque;
    uint32_t end = (s->oldest + s->used) % RING;
    uint32_t first = MIN(size, RING - end);

    assert(size <= RING - s->used);
    if (s->used < FRAME && !s->latency_ms) {
        s->begins = BEGINS_MS;
    }
    memcpy(s->ring + end, data, first);
    memcpy(s->ring, data + first, size - first);
    s->used += size;
    gomic_keep_latency(s);
    s->more = true;
    if (s->begins) {
        qemu_chr_fe_accept_input(&s->chr);      /* the next round at once */
    }
}

static void gomic_event(void *opaque, QEMUChrEvent event)
{
    USBGoMic *s = opaque;

    /*
     * Somebody else sends now, and begins with a left sample. If the last
     * one stopped in the middle of a frame, this would turn left and right
     * around from here on.
     */
    if (event == CHR_EVENT_OPENED || event == CHR_EVENT_CLOSED) {
        s->used -= s->used % FRAME;
        s->begins = 0;                          /* nothing more will come */
    }
}

static int16_t gomic_louder(int16_t sample, int32_t factor)
{
    int64_t v = ((int64_t)sample * factor + FACTOR_ONE / 2) >> 16;

    return MIN(MAX(v, INT16_MIN), INT16_MAX);
}

static void gomic_capture(USBGoMic *s, USBPacket *p)
{
    uint32_t room = MIN(usb_packet_size(p), 49 * FRAME) / FRAME;
    uint32_t frames, bytes, first, i;
    uint8_t packet[PACKET];

    /*
     * One packet per millisecond: at 44100 Hz nine have 44 frames and the
     * tenth has 45. If the guest has no room for the 45th, it goes with the
     * next packet that has.
     */
    s->phase += (uint64_t)s->rate * (1000000 + s->drift);
    frames = s->phase / ONE_FRAME;
    s->phase %= ONE_FRAME;
    if (frames > room) {
        s->cut++;
    }
    frames += s->late;
    s->late = frames > room;
    frames = MIN(frames, room);

    bytes = MIN(frames * FRAME, s->used - s->used % FRAME);
    if (s->begins) {
        s->begins--;
        bytes = 0;
    }
    first = MIN(bytes, RING - s->oldest);
    memcpy(packet, s->ring + s->oldest, first);
    memcpy(packet + first, s->ring, bytes - first);
    memset(packet + bytes, 0, frames * FRAME - bytes);
    gomic_forget(s, bytes);

    if (s->unit[UNIT_MICROPHONE - UNIT_HEADPHONES].mute) {
        memset(packet, 0, bytes);
    }
    for (i = 0; i < bytes; i += 2) {
        int32_t factor = s->factor[i / 2 % s->channels];

        if (factor != FACTOR_ONE) {
            stw_le_p(packet + i,
                     gomic_louder(lduw_le_p(packet + i), factor));
        }
    }

    usb_packet_copy(p, packet, frames * FRAME);
    s->frames += frames;
    s->silence += frames - bytes / FRAME;
    s->fetched = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    if (s->sender_waits) {
        qemu_chr_fe_accept_input(&s->chr);
    }
}

/* ------------------------------------------------------------------ */

static int gomic_report(uint8_t held, uint8_t *report)
{
    memset(report, 0, REPORT);
    report[0] = REPORT_ID;
    report[1] = held;
    return REPORT;
}

static void gomic_buttons(USBGoMic *s, USBPacket *p)
{
    uint8_t report[REPORT];

    if (!s->changes) {
        p->status = USB_RET_NAK;
        return;
    }
    gomic_report(s->change[0], report);
    usb_packet_copy(p, report, MIN(usb_packet_size(p), REPORT));
    memmove(s->change, s->change + 1, --s->changes);
}

static void gomic_press(USBGoMic *s, uint8_t button, bool down)
{
    uint8_t held = down ? s->held | button : s->held & ~button;

    if (held == s->held) {
        return;
    }
    s->held = held;
    if (!DEVICE(s)->realized || !s->dev.configuration) {
        return;                                 /* nobody listens */
    }
    if (s->changes < ARRAY_SIZE(s->change)) {
        s->changes++;
    }
    s->change[s->changes - 1] = held;
    usb_wakeup(usb_ep_get(&s->dev, USB_TOKEN_IN, EP_BUTTONS), 0);
}

/* ------------------------------------------------------------------ */

/* These return the number of bytes in the answer, or -1 for a stall */

static int gomic_get_feature(USBGoMic *s, int unit, int attribute, int value,
                             uint8_t *data)
{
    int control = value >> 8, channel = value & 0xff, i, n = 0;

    if (control == MUTE_CONTROL && attribute == GET_CUR &&
        (channel == 0 || channel == ALL_CHANNELS)) {
        data[0] = s->unit[unit - UNIT_HEADPHONES].mute;
        return 1;
    }
    if (control != VOLUME_CONTROL || unit == UNIT_SIDETONE) {
        return -1;
    }
    if (unit == UNIT_MICROPHONE && s->channels == 1) {
        channel = channel ? -1 : 1;
    }
    for (i = 1; i <= 2; i++) {
        if (channel == i || channel == ALL_CHANNELS) {
            stw_le_p(data + n,
                     attribute == GET_MIN ? VOLUME_MIN :
                     attribute == GET_MAX ? VOLUME_MAX :
                     attribute == GET_RES ? VOLUME_RES :
                     s->unit[unit - UNIT_HEADPHONES].volume[i - 1]);
            n += 2;
        }
    }
    return n ? n : -1;
}

static int gomic_set_feature(USBGoMic *s, int unit, int value, int length,
                             const uint8_t *data)
{
    int control = value >> 8, channel = value & 0xff, i, n = 0;

    if (control == MUTE_CONTROL && length == 1 &&
        (channel == 0 || channel == ALL_CHANNELS)) {
        s->unit[unit - UNIT_HEADPHONES].mute = data[0];
        return 0;
    }
    if (unit == UNIT_MICROPHONE && s->channels == 1) {
        channel = channel ? -1 : 1;
    }
    if (control != VOLUME_CONTROL || unit == UNIT_SIDETONE ||
        !(channel == ALL_CHANNELS ? length == 4 :
          (channel == 1 || channel == 2) && length == 2)) {
        return -1;
    }
    for (i = 1; i <= 2; i++) {
        if (channel == i || channel == ALL_CHANNELS) {
            int volume = (int16_t)lduw_le_p(data + n);

            if (volume != VOLUME_SILENCE) {     /* the closest that we have */
                volume = MIN(MAX(volume, VOLUME_MIN), VOLUME_MAX) - VOLUME_MIN;
                volume = (volume + VOLUME_RES / 2) / VOLUME_RES * VOLUME_RES
                         + VOLUME_MIN;
            }
            s->unit[unit - UNIT_HEADPHONES].volume[i - 1] = volume;
            if (unit == UNIT_MICROPHONE) {
                s->factor[i - 1] = volume == VOLUME_SILENCE ? 0 :
                    lrint(FACTOR_ONE * pow(10, volume / 256.0 / 20));
            }
            n += 2;
        }
    }
    return 0;
}

/*
 * The mixer has 4 inputs, left and right of two sources, and 2 outputs. Which
 * of them are connected is fixed, but may be asked: one, or all with 0 and 0.
 */
static int gomic_get_mixer(int attribute, int value, uint8_t *data)
{
    int in = value >> 8, out = value & 0xff, i, n = 0;

    if (attribute != GET_CUR) {
        return -1;
    }
    for (i = 0; i < 8; i++) {
        if (!value || (in == i / 2 + 1 && out == i % 2 + 1)) {
            stw_le_p(data + n, i / 2 % 2 == i % 2 ? 0 : VOLUME_SILENCE);
            n += 2;
        }
    }
    return n ? n : -1;
}

static int gomic_get_unit(USBGoMic *s, int unit, int attribute, int value,
                          uint8_t *data)
{
    switch (unit) {
    case UNIT_HEADPHONES:
    case UNIT_MICROPHONE:
    case UNIT_SIDETONE:
        return gomic_get_feature(s, unit, attribute, value, data);
    case UNIT_SELECTOR:
        data[0] = 1;            /* also the least, the most and the step */
        return value ? -1 : 1;
    case UNIT_MIXER:
        return gomic_get_mixer(attribute, value, data);
    default:
        return -1;
    }
}

static int gomic_set_unit(USBGoMic *s, int unit, int value, int length,
                          const uint8_t *data)
{
    switch (unit) {
    case UNIT_HEADPHONES:
    case UNIT_MICROPHONE:
    case UNIT_SIDETONE:
        return gomic_set_feature(s, unit, value, length, data);
    case UNIT_SELECTOR:         /* only 1 is there, so it stays that */
        return value || length != 1 ? -1 : 0;
    default:
        return -1;
    }
}

static uint32_t *gomic_rate_of(USBGoMic *s, int endpoint)
{
    return endpoint == (USB_DIR_IN | EP_CAPTURE) ? &s->rate :
           endpoint == (USB_DIR_OUT | EP_PLAYBACK) ? &s->playback_rate : NULL;
}

/* The headphones have all rates, whatever the microphone has */
static const uint32_t *gomic_rates_of(USBGoMic *s, uint32_t *rate, int *n)
{
    bool all = rate == &s->playback_rate;

    *n = all ? ARRAY_SIZE(all_rates) : s->nrates;
    return all ? all_rates : s->rates;
}

static int gomic_get_rate(USBGoMic *s, int endpoint, int attribute, int value,
                          uint8_t *data)
{
    uint32_t *rate = gomic_rate_of(s, endpoint);
    const uint32_t *rates;
    int n;

    if (!rate || value != SAMPLING_FREQ_CONTROL || attribute == GET_RES) {
        return -1;
    }
    rates = gomic_rates_of(s, rate, &n);
    st24_le_p(data, attribute == GET_MIN ? rates[0] :
                    attribute == GET_MAX ? rates[n - 1] : *rate);
    return 3;
}

static int gomic_set_rate(USBGoMic *s, int endpoint, int value, int length,
                          const uint8_t *data)
{
    uint32_t *rate = gomic_rate_of(s, endpoint);
    int wanted = ldl_le_p(data) & 0xffffff, i, n;
    const uint32_t *rates;

    if (!rate || value != SAMPLING_FREQ_CONTROL || length != 3) {
        return -1;
    }
    rates = gomic_rates_of(s, rate, &n);
    *rate = rates[0];
    for (i = 1; i < n; i++) {
        if (abs((int)rates[i] - wanted) < abs((int)*rate - wanted)) {
            *rate = rates[i];
        }
    }
    if (rate == &s->rate) {
        s->phase = s->late = 0;
        gomic_keep_latency(s);
        qemu_chr_fe_accept_input(&s->chr);      /* the limit has changed */
    }
    return 0;
}

static int gomic_get_descriptor(int value, int index, uint8_t *data)
{
    if (index != IF_BUTTONS) {
        return -1;
    }
    switch (value) {
    case USB_DT_HID << 8:
        memcpy(data, hid_descriptor, sizeof(hid_descriptor));
        return sizeof(hid_descriptor);
    case USB_DT_REPORT << 8:
        memcpy(data, report_descriptor, sizeof(report_descriptor));
        return sizeof(report_descriptor);
    default:
        return -1;
    }
}

static int gomic_status(USBGoMic *s, bool of_endpoint, int index, uint8_t *data)
{
    USBDevice *dev = &s->dev;

    if (of_endpoint ? (index & 0x7f) &&
                      !(index == (USB_DIR_OUT | EP_PLAYBACK) &&
                        dev->altsetting[IF_PLAYBACK]) &&
                      !(index == (USB_DIR_IN | EP_CAPTURE) &&
                        dev->altsetting[IF_CAPTURE]) &&
                      !(index == (USB_DIR_IN | EP_BUTTONS) &&
                        dev->configuration)
                    : index >= dev->ninterfaces) {
        return -1;
    }
    data[0] = data[1] = 0;
    return 2;
}

/* desc.c says yes to more than a device like this one has */
static bool gomic_lacks(int request, int value)
{
    switch (request) {
    case DeviceRequest | USB_REQ_GET_DESCRIPTOR:        /* USB 1.1, 2 strings */
        return value >> 8 == USB_DT_BOS ||
               (value >> 8 == USB_DT_STRING && (value & 0xff) >= STR_END);
    case DeviceOutRequest | USB_REQ_SET_CONFIGURATION:  /* 1, or 0 for none */
        return value > 1;
    case DeviceOutRequest | USB_REQ_SET_FEATURE:        /* no remote wakeup */
    case DeviceOutRequest | USB_REQ_CLEAR_FEATURE:
        return true;
    default:
        return false;
    }
}

static void gomic_handle_control(USBDevice *dev, USBPacket *p, int request,
                                 int value, int index, int length,
                                 uint8_t *data)
{
    USBGoMic *s = USB_GOMIC(dev);
    int unit = index >> 8, interface = index & 0xff;
    int answer = -1;

    switch (request) {
    default:
        if (gomic_lacks(request, value)) {
            break;
        }
        answer = usb_desc_handle_control(dev, p, request, value, index,
                                         length, data);
        if (answer >= 0) {
            return;             /* p->actual_length is there already */
        }
        break;

    case InterfaceRequest | USB_REQ_GET_DESCRIPTOR:
        answer = gomic_get_descriptor(value, index, data);
        break;
    case InterfaceRequest | USB_REQ_GET_STATUS:
    case EndpointRequest | USB_REQ_GET_STATUS:
        answer = gomic_status(s, request & (USB_RECIP_ENDPOINT << 8), index,
                              data);
        break;
    case EndpointOutRequest | USB_REQ_CLEAR_FEATURE:
        /* An endpoint never halts here, but this also starts it again */
        answer = !value && gomic_status(s, true, index, data) > 0 ? 0 : -1;
        break;

    case ClassInterfaceRequest | GET_CUR:
    case ClassInterfaceRequest | GET_MIN:
    case ClassInterfaceRequest | GET_MAX:
    case ClassInterfaceRequest | GET_RES:
        if (interface == IF_CONTROL) {
            answer = gomic_get_unit(s, unit, request & 0xff, value, data);
        }
        break;
    case ClassInterfaceOutRequest | SET_CUR:
        if (interface == IF_CONTROL) {
            answer = gomic_set_unit(s, unit, value, length, data);
        }
        break;
    case ((USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_ENDPOINT) << 8) | GET_CUR:
    case ((USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_ENDPOINT) << 8) | GET_MIN:
    case ((USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_ENDPOINT) << 8) | GET_MAX:
        answer = gomic_get_rate(s, index, request & 0xff, value, data);
        break;
    case ((USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_ENDPOINT) << 8) | SET_CUR:
        answer = gomic_set_rate(s, index, value, length, data);
        break;

    case HID_GET_REPORT:
        if (index == IF_BUTTONS && value == (REPORT_INPUT | REPORT_ID)) {
            answer = gomic_report(s->held, data);
        }
        break;
    case HID_SET_REPORT:        /* 15 bytes with a meaning nobody told us */
        if (index == IF_BUTTONS && value == (REPORT_OUTPUT | REPORT_ID)) {
            answer = 0;
        }
        break;
    case HID_GET_IDLE:
    case HID_SET_IDLE:          /* 0: reports only when something changed */
        if (index == IF_BUTTONS && value <= REPORT_ID) {
            data[0] = 0;
            answer = request == HID_GET_IDLE;
        }
        break;
    }

    if (answer < 0) {
        p->status = USB_RET_STALL;
    } else if (request & (USB_DIR_IN << 8)) {
        p->actual_length = MIN(answer, length);
    }
}

static void gomic_handle_data(USBDevice *dev, USBPacket *p)
{
    USBGoMic *s = USB_GOMIC(dev);
    int endpoint = p->ep->nr | (p->pid == USB_TOKEN_IN ? USB_DIR_IN : 0);

    if (endpoint == (USB_DIR_IN | EP_CAPTURE) && dev->altsetting[IF_CAPTURE]) {
        gomic_capture(s, p);
    } else if (endpoint == (USB_DIR_OUT | EP_PLAYBACK) &&
               dev->altsetting[IF_PLAYBACK]) {
        s->played += usb_packet_size(p) / PLAYED_FRAME;
        usb_packet_skip(p, usb_packet_size(p));
    } else if (endpoint == (USB_DIR_IN | EP_BUTTONS) && dev->configuration) {
        gomic_buttons(s, p);
    } else {
        p->status = USB_RET_IOERROR;            /* nobody is there */
    }
}

static void gomic_set_interface(USBDevice *dev, int interface, int old,
                                int new)
{
    USBGoMic *s = USB_GOMIC(dev);

    if (interface == IF_CAPTURE) {              /* a stream begins or ends */
        s->phase = s->late = 0;
    }
}

static void gomic_handle_reset(USBDevice *dev)
{
    USBGoMic *s = USB_GOMIC(dev);

    usb_desc_attach(dev);                       /* not configured any more */
    memset(s->unit, 0, sizeof(s->unit));
    s->factor[0] = s->factor[1] = FACTOR_ONE;
    s->rate = s->rates[s->nrates - 1];
    s->playback_rate = DEFAULT_RATE;
    s->phase = s->late = 0;
    s->changes = 0;
}

static bool gomic_read_rates(USBGoMic *s, Error **errp)
{
    g_auto(GStrv) words = g_strsplit(s->wanted_rates ?: "", ":", 0);
    int i, k;

    s->nrates = 0;
    for (i = 0; i < ARRAY_SIZE(all_rates); i++) {
        g_autofree char *name = g_strdup_printf("%u", all_rates[i]);

        if (!words[0] || g_strv_contains((const char *const *)words, name)) {
            s->rates[s->nrates++] = all_rates[i];
        }
    }
    for (k = 0; words[k]; k++) {
        /* counts them */
    }
    if (k && k != s->nrates) {
        error_setg(errp, "rates: some of 8000, 11025, 16000, 22050, 32000, "
                   "44100 and 48000, each once, with a : between them");
        return false;
    }
    return true;
}

/* The descriptors of a cheaper microphone. The headphones stay as they are */
static void gomic_describe_other(USBGoMic *s)
{
    uint8_t *format = s->desc_bytes[0], *header = s->desc_bytes[1];
    uint8_t *terminal = s->desc_bytes[2];
    USBDescIface *control = &s->desc_interface[0], *capture = NULL;
    int i;

    s->desc = desc_gomic;
    s->desc_device = desc_device;
    s->desc_config = desc_device.confs[0];
    memcpy(s->desc_interface, desc_interfaces, sizeof(desc_interfaces));
    s->desc.full = &s->desc_device;
    s->desc_device.confs = &s->desc_config;
    s->desc_config.ifs = s->desc_interface;
    for (i = 0; i < ARRAY_SIZE(desc_interfaces); i++) {
        if (s->desc_interface[i].bInterfaceNumber == IF_CAPTURE &&
            s->desc_interface[i].bNumEndpoints) {
            capture = &s->desc_interface[i];
        }
    }

    memcpy(s->desc_capture, capture->descs, sizeof(s->desc_capture));
    format[0] = 8 + 3 * s->nrates;
    format[1] = 0x24;
    format[2] = 0x02;
    format[3] = 0x01;
    format[4] = s->channels;
    format[5] = 2;                      /* bytes */
    format[6] = 16;                     /* bits */
    format[7] = s->nrates;
    for (i = 0; i < s->nrates; i++) {
        st24_le_p(format + 8 + 3 * i, s->rates[i]);
    }
    s->desc_capture[1].data = format;
    capture->descs = s->desc_capture;
    s->desc_endpoint = capture->eps[0];
    s->desc_endpoint.wMaxPacketSize = 49 * FRAME;
    capture->eps = &s->desc_endpoint;

    if (s->channels == 1) {
        memcpy(s->desc_control, control->descs, sizeof(s->desc_control));
        memcpy(header, control->descs[0].data, 10);
        header[5] -= 2;                 /* two units are a byte shorter */
        s->desc_control[0].data = header;
        memcpy(terminal, control->descs[2].data, 12);
        terminal[7] = 1;                /* a channel without a place */
        terminal[8] = 0;
        s->desc_control[2].data = terminal;
        for (i = 6; i <= 7; i++) {
            uint8_t *unit = s->desc_bytes[i - 3];

            memcpy(unit, control->descs[i].data, 7);
            unit[0] = 9;
            unit[6] = i == 6 ? 3 : 1;   /* mute and volume, or mute */
            unit[7] = unit[8] = 0;
            s->desc_control[i].data = unit;
        }
        control->descs = s->desc_control;
    }
    s->dev.usb_desc = &s->desc;
}

static void gomic_realize(USBDevice *dev, Error **errp)
{
    USBGoMic *s = USB_GOMIC(dev);

    if (s->channels != 1 && s->channels != 2) {
        error_setg(errp, "channels must be 1 or 2");
        return;
    }
    if (!gomic_read_rates(s, errp)) {
        return;
    }
    if (s->channels == 1 || s->nrates < ARRAY_SIZE(all_rates)) {
        gomic_describe_other(s);
    }
    if (!s->buffer_ms || s->buffer_ms > MAX_MS) {
        error_setg(errp, "buffer must be 1 to %d ms", MAX_MS);
        return;
    }
    usb_desc_init(dev);
    gomic_handle_reset(dev);
    s->fetched = INT64_MIN / 2;
    s->ring = g_malloc(RING);
    qemu_chr_fe_set_handlers(&s->chr, gomic_can_receive, gomic_receive,
                             gomic_event, NULL, s, NULL, true);
}

static void gomic_unrealize(USBDevice *dev)
{
    USBGoMic *s = USB_GOMIC(dev);

    qemu_chr_fe_deinit(&s->chr, false);         /* for the next one */
    g_free(s->ring);
}

/* ------------------------------------------------------------------ */

static bool gomic_get_streaming(Object *obj, Error **errp)
{
    USBGoMic *s = USB_GOMIC(obj);

    return DEVICE(s)->realized && qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)
                                  - s->fetched < STREAMING_NS;
}

static bool gomic_get_up(Object *obj, Error **errp)
{
    return USB_GOMIC(obj)->held & BUTTON_UP;
}

static void gomic_set_up(Object *obj, bool down, Error **errp)
{
    gomic_press(USB_GOMIC(obj), BUTTON_UP, down);
}

static bool gomic_get_down(Object *obj, Error **errp)
{
    return USB_GOMIC(obj)->held & BUTTON_DOWN;
}

static void gomic_set_down(Object *obj, bool down, Error **errp)
{
    gomic_press(USB_GOMIC(obj), BUTTON_DOWN, down);
}

static void gomic_get_waiting(Object *obj, Visitor *v, const char *name,
                              void *opaque, Error **errp)
{
    USBGoMic *s = USB_GOMIC(obj);
    uint32_t waiting = s->used / FRAME;

    visit_type_uint32(v, name, &waiting, errp);
}

static void gomic_get_volume(Object *obj, Visitor *v, const char *name,
                             void *opaque, Error **errp)
{
    USBGoMic *s = USB_GOMIC(obj);

    visit_type_int16(v, name,
                     &s->unit[UNIT_MICROPHONE - UNIT_HEADPHONES]
                          .volume[(uintptr_t)opaque], errp);
}

static void gomic_get_latency(Object *obj, Visitor *v, const char *name,
                              void *opaque, Error **errp)
{
    visit_type_uint32(v, name, &USB_GOMIC(obj)->latency_ms, errp);
}

static void gomic_set_latency(Object *obj, Visitor *v, const char *name,
                              void *opaque, Error **errp)
{
    USBGoMic *s = USB_GOMIC(obj);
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
        gomic_keep_latency(s);
        qemu_chr_fe_accept_input(&s->chr);
    }
}

static void gomic_get_drift(Object *obj, Visitor *v, const char *name,
                            void *opaque, Error **errp)
{
    visit_type_int32(v, name, &USB_GOMIC(obj)->drift, errp);
}

static void gomic_set_drift(Object *obj, Visitor *v, const char *name,
                            void *opaque, Error **errp)
{
    int32_t ppm;

    if (!visit_type_int32(v, name, &ppm, errp)) {
        return;
    }
    if (ppm < -MAX_DRIFT || ppm > MAX_DRIFT) {
        error_setg(errp, "drift must be -%d to %d", MAX_DRIFT, MAX_DRIFT);
        return;
    }
    USB_GOMIC(obj)->drift = ppm;
}

static const VMStateDescription vmstate_gomic = {
    .name = TYPE_USB_GOMIC,
    .unmigratable = 1,
};

static const Property gomic_properties[] = {
    DEFINE_PROP_CHR("chardev", USBGoMic, chr),
    DEFINE_PROP_UINT32("buffer", USBGoMic, buffer_ms, 200),
    DEFINE_PROP_UINT32("channels", USBGoMic, channels, 2),
    DEFINE_PROP_STRING("rates", USBGoMic, wanted_rates),
};

static void gomic_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    USBDeviceClass *uc = USB_DEVICE_CLASS(klass);
    static const struct {
        const char *name;
        ptrdiff_t offset;
    } counters[] = {
        { "frames",  offsetof(USBGoMic, frames) },
        { "silence", offsetof(USBGoMic, silence) },
        { "dropped", offsetof(USBGoMic, dropped) },
        { "cut",     offsetof(USBGoMic, cut) },
        { "played",  offsetof(USBGoMic, played) },
    };
    int i;

    uc->product_desc   = "Samson Go Mic";
    uc->usb_desc       = &desc_gomic;
    uc->realize        = gomic_realize;
    uc->unrealize      = gomic_unrealize;
    uc->handle_reset   = gomic_handle_reset;
    uc->handle_control = gomic_handle_control;
    uc->handle_data    = gomic_handle_data;
    uc->set_interface  = gomic_set_interface;
    dc->desc           = "Samson Go Mic, a USB microphone";
    dc->vmsd           = &vmstate_gomic;
    device_class_set_props(dc, gomic_properties);
    set_bit(DEVICE_CATEGORY_SOUND, dc->categories);

    for (i = 0; i < ARRAY_SIZE(counters); i++) {
        object_class_property_add_uint64_ptr(klass, counters[i].name,
                                             counters[i].offset,
                                             OBJ_PROP_FLAG_READ);
    }
    object_class_property_add_uint32_ptr(klass, "rate",
                                         offsetof(USBGoMic, rate),
                                         OBJ_PROP_FLAG_READ);
    object_class_property_add(klass, "waiting", "uint32", &uint32_type_info,
                              gomic_get_waiting, NULL, NULL, NULL);
    object_class_property_add(klass, "latency", "uint32", &uint32_type_info,
                              gomic_get_latency, gomic_set_latency, NULL,
                              NULL);
    object_class_property_add(klass, "drift", "int32", &int32_type_info,
                              gomic_get_drift, gomic_set_drift, NULL, NULL);
    object_class_property_add_bool(klass, "streaming", gomic_get_streaming,
                                   NULL);
    object_class_property_add_bool(klass, "volume-up", gomic_get_up,
                                   gomic_set_up);
    object_class_property_add_bool(klass, "volume-down", gomic_get_down,
                                   gomic_set_down);
    object_class_property_add_bool_ptr(klass, "mute",
        offsetof(USBGoMic, unit[UNIT_MICROPHONE - UNIT_HEADPHONES].mute),
        OBJ_PROP_FLAG_READ);
    object_class_property_add(klass, "volume-left", "int16", &int16_type_info,
                              gomic_get_volume, NULL, NULL, (void *)0);
    object_class_property_add(klass, "volume-right", "int16", &int16_type_info,
                              gomic_get_volume, NULL, NULL, (void *)1);
}

static const TypeInfo gomic_info = {
    .name          = TYPE_USB_GOMIC,
    .parent        = TYPE_USB_DEVICE,
    .instance_size = sizeof(USBGoMic),
    .class_init    = gomic_class_init,
};

static void gomic_register_types(void)
{
    type_register_static(&gomic_info);
}

type_init(gomic_register_types)
