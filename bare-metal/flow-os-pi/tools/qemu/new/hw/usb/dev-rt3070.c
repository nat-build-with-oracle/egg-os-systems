/*
 * Ralink RT3070: a USB Wi-Fi stick, 2.4 GHz (148f:3070)
 *
 * Only as much of it as a driver can notice that joins a network as a
 * station: the registers behind the USB requests, the memory with the
 * maker's values, the baseband and radio registers behind their windows,
 * the small processor that wants its program first, and frames of 802.11
 * with Ralink's headers in both directions. Written after what the drivers
 * of OpenBSD (run) and FreeBSD say about the chip, not after a real one.
 * A real one may well be stricter, or different.
 *
 * The other side of the air is the access point of the emulated BCM43455
 * (../sd/bcm43455-ap.c), a second one of its own: WPA2 with real keys. The
 * frames are not really encrypted. Whoever has the key gets them.
 *
 *   -netdev tap,id=there,... -device usb-rt3070,netdev=there,mac=...
 *
 *   ssid=, passphrase=, bssid=, channel=, signal=, neighbours=
 *                 as with the BCM43455
 *   efuse=off     the maker's values are in a memory beside the chip
 *
 * To be read with qom-get, "up" also to be written:
 *   up            is the access point there?
 *   online        it lets data through
 *   program       SHA-256 of what was loaded for the small processor
 *   refused       what went wrong the last time
 *   tx-frames, rx-frames
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* The names of the access point's functions exist already: other ones here */
#define wlan_ap_init            rt3070_ap_init
#define wlan_ap_finalize        rt3070_ap_finalize
#define wlan_ap_reset           rt3070_ap_reset
#define wlan_ap_configure       rt3070_ap_configure
#define wlan_ap_elements        rt3070_ap_elements
#define wlan_ap_associate       rt3070_ap_associate
#define wlan_ap_leave           rt3070_ap_leave
#define wlan_ap_from_air        rt3070_ap_from_air
#define wlan_ap_from_wire       rt3070_ap_from_wire
#define wlan_ap_online          rt3070_ap_online
#define wlan_ap_rekey_changed   rt3070_ap_rekey_changed
#define wlan_fw_from_air        rt3070_from_air
#define wlan_fw_deauthenticated rt3070_deauthenticated
#define wlan_fw_air_changed     rt3070_air_changed
#define bcm43455_refuse         rt3070_refuse

#include "../sd/bcm43455-ap.c"

#include "qemu/error-report.h"
#include "qemu/module.h"
#include "qapi/qapi-builtin-type-infos.h"
#include "qapi/qapi-builtin-visit.h"
#include "qapi/visitor.h"
#include "hw/core/qdev-properties.h"
#include "hw/usb/usb.h"
#include "migration/vmstate.h"
#include "net/util.h"
#include "desc.h"

#define TYPE_USB_RT3070 "usb-rt3070"
OBJECT_DECLARE_SIMPLE_TYPE(USBRt3070, USB_RT3070)

#define REGS            0x8000
#define ENTRY           1                   /* the access point's place */
#define QUEUE_MOST      256                 /* frames that wait for the host */
#define BEACON_US       102400
#define AID             1

enum {
    R_WPDMA_GLO_CFG = 0x0208, R_USB_DMA_CFG = 0x02a0, R_SYS_CTRL = 0x0400,
    R_HOST_CMD = 0x0404, R_RF_CSR = 0x0500, R_EFUSE_CTRL = 0x0580,
    R_EFUSE_DATA0 = 0x0590, R_ASIC_VER = 0x1000, R_MAC_SYS_CTRL = 0x1004,
    R_MAC_ADDR = 0x1008, R_MAC_BSSID = 0x1010, R_BBP_CSR = 0x101c,
    R_RX_FILTR = 0x1400, R_WCID_ENTRY = 0x1800, R_PROGRAM = 0x3000,
    R_PKEY = 0x4000, R_IVEIV = 0x6000, R_WCID_ATTR = 0x6800, R_SKEY = 0x6c00,
    R_SKEY_MODE = 0x7000, R_MAILBOX = 0x7010,
};
#define KICK            (1u << 17)          /* the baseband's and the radio's */
#define HALF_BIT        (1u << 16)          /* baseband: read. Radio: write */
#define PROGRAM_SIZE    4096
#define MODE_CCMP       4

#define RXD_DEC         (1u << 16)
#define LNA_GAIN        5

struct USBRt3070 {
    USBDevice dev;
    BCM43455State *ap;                      /* only what is about the air */
    bool efuse;
    uint8_t mem[REGS];
    uint8_t bbp[256];
    uint8_t rf[32];
    uint16_t rom[256];
    bool runs;                              /* the small processor */
    char *program;
    int channel;                            /* 0: tuned to none */
    bool authenticated;

    USBEndpoint *in;
    GQueue heard;                           /* GByteArray, as the host gets it */
    GByteArray *now;                        /* the transfer on its way */
    size_t now_at;
    bool now_empty;                         /* it has to end with an empty one */
    GByteArray *said;                       /* what comes from the host */
    QEMUTimer *beacon;
    uint16_t seq;
};

/* ------------------------------------------------------- what it is */

enum { STR_MAKER = 1, STR_PRODUCT, STR_SERIAL };

static const USBDescStrings desc_strings = {
    [STR_MAKER]     = "Ralink",
    [STR_PRODUCT]   = "802.11 n WLAN",
    [STR_SERIAL]    = "1.0",
};

#define ENDPOINTS(size)                                                     \
    (USBDescEndpoint[]) {                                                   \
        { .bEndpointAddress = USB_DIR_IN | 1, .bmAttributes = 2,            \
          .wMaxPacketSize = size },                                         \
        { .bEndpointAddress = 1, .bmAttributes = 2, .wMaxPacketSize = size }, \
        { .bEndpointAddress = 2, .bmAttributes = 2, .wMaxPacketSize = size }, \
        { .bEndpointAddress = 3, .bmAttributes = 2, .wMaxPacketSize = size }, \
        { .bEndpointAddress = 4, .bmAttributes = 2, .wMaxPacketSize = size }, \
        { .bEndpointAddress = 5, .bmAttributes = 2, .wMaxPacketSize = size }, \
        { .bEndpointAddress = 6, .bmAttributes = 2, .wMaxPacketSize = size }, \
    }

#define DESCRIBE(name, size)                                                \
static const USBDescIface iface_##name = {                                  \
    .bInterfaceNumber = 0, .bNumEndpoints = 7,                              \
    .bInterfaceClass = 0xff, .bInterfaceSubClass = 0xff,                    \
    .bInterfaceProtocol = 0xff, .eps = ENDPOINTS(size),                     \
};                                                                          \
static const USBDescDevice device_##name = {                                \
    .bcdUSB = 0x0200, .bMaxPacketSize0 = 64, .bNumConfigurations = 1,       \
    .confs = (USBDescConfig[]) { {                                          \
        .bNumInterfaces = 1, .bConfigurationValue = 1,                      \
        .bmAttributes = USB_CFG_ATT_ONE, .bMaxPower = 225,                  \
        .nif = 1, .ifs = &iface_##name,                                     \
    } },                                                                    \
}
DESCRIBE(full, 64);
DESCRIBE(high, 512);

static const USBDesc desc_rt3070 = {
    .id = {
        .idVendor = 0x148f, .idProduct = 0x3070, .bcdDevice = 0x0101,
        .iManufacturer = STR_MAKER, .iProduct = STR_PRODUCT,
        .iSerialNumber = STR_SERIAL,
    },
    .full = &device_full, .high = &device_high, .str = desc_strings,
};

/* ------------------------------------------------------- registers */

static uint32_t get(USBRt3070 *r, int reg) { return ldl_le_p(r->mem + reg); }
static void put(USBRt3070 *r, int reg, uint32_t v) { stl_le_p(r->mem + reg, v); }

/* What Ralink's chips have there when they come from the factory */
static void fill_rom(USBRt3070 *r)
{
    const uint8_t *mac = r->ap->conf.macaddr.a;
    int i;

    memset(r->rom, 0xff, sizeof(r->rom));
    r->rom[0x00] = 0x3070;
    r->rom[0x01] = 0x0200;
    for (i = 0; i < 3; i++) {
        r->rom[2 + i] = mac[2 * i] | mac[2 * i + 1] << 8;
    }
    r->rom[0x1a] = 0x0511;                  /* RF3020, one antenna each way */
    r->rom[0x1b] = 0x0000;
    r->rom[0x1d] = 0x0124;                  /* LEDs, frequency offset */
    r->rom[0x1e] = 0x5555;
    r->rom[0x1f] = 0x2221;
    r->rom[0x20] = 0x5627;
    r->rom[0x22] = 0xff00 | LNA_GAIN;
    r->rom[0x23] = 0x0000;                  /* signal offsets */
    r->rom[0x24] = 0xff02;                  /* mixer */
    for (i = 0; i < 7; i++) {
        r->rom[0x29 + i] = 0x0c0c;          /* power of each channel */
        r->rom[0x30 + i] = 0x0c0c;
    }
    for (i = 0; i < 10; i++) {
        r->rom[0x6f + i] = 0x6666;          /* and of each speed */
    }
}

/* Channel 1 is 2412 MHz: n is 0xf1 and k is 2; each step adds 5 to k */
static void tune(USBRt3070 *r)
{
    static const uint8_t n_of[] = { 0xf1, 0xf1, 0xf2, 0xf2, 0xf3, 0xf3, 0xf4,
                                    0xf4, 0xf5, 0xf5, 0xf6, 0xf6, 0xf7, 0xf8 };
    int i;

    r->channel = 0;
    for (i = 0; i < 14; i++) {
        int k = i == 13 ? 4 : i % 2 ? 7 : 2;

        if (r->rf[2] == n_of[i] && (r->rf[3] & 15) == k && (r->rf[6] & 3) == 2) {
            r->channel = i + 1;
        }
    }
}

static void baseband(USBRt3070 *r, uint32_t v)
{
    uint8_t reg = v >> 8, value = v;

    if (v & HALF_BIT) {
        put(r, R_BBP_CSR, (v & ~(KICK | 0xff)) | r->bbp[reg]);
        return;
    }
    r->bbp[reg] = value;
    if (reg == 25 && (value & 0x80) && (r->rf[22] & 1)) {
        /* It hears its own tone: the wider the filter, the weaker the second */
        r->bbp[55] = r->bbp[24] ? 0x60 - 2 * (r->rf[24] & 0x3f) : 0x60;
    }
    put(r, R_BBP_CSR, v & ~KICK);
}

static void radio(USBRt3070 *r, uint32_t v)
{
    uint8_t reg = (v >> 8) & 31;

    if (v & HALF_BIT) {
        r->rf[reg] = v;
        if (reg == 7 && (v & 1)) {
            tune(r);
        }
    } else {
        v = (v & ~0xff) | r->rf[reg];
    }
    put(r, R_RF_CSR, v & ~KICK);
}

static void efuse(USBRt3070 *r, uint32_t v)
{
    int word = ((v >> 16) & 0x3ff) / 2, i;
    bool empty = true;

    for (i = 0; i < 8; i++) {
        uint16_t value = r->rom[(word + i) & 255];

        /* The first two bytes are at the end of the last register */
        stw_le_p(r->mem + R_EFUSE_DATA0 + 12 - (i / 2) * 4 + (i % 2) * 2, value);
        empty &= value == 0xffff;
    }
    put(r, R_EFUSE_CTRL, (v & ~((1u << 30) | 0x3f)) | (empty ? 0x3f : 0));
}

static void written(USBRt3070 *r, int reg)  /* four bytes there are complete */
{
    uint32_t v = get(r, reg);

    switch (reg) {
    case R_ASIC_VER:
        put(r, reg, 0x30700201);
        break;
    case R_SYS_CTRL:
        put(r, reg, r->runs ? v | 0x80 : v & ~0x80);
        break;
    case R_EFUSE_CTRL:
        v = r->efuse ? v | (1u << 31) : v & ~(1u << 31);
        put(r, reg, v);
        if (v & (1u << 30)) {
            efuse(r, v);
        }
        break;
    case R_BBP_CSR:
        if (v & KICK) {
            baseband(r, v);
        }
        break;
    case R_RF_CSR:
        if (v & KICK) {
            radio(r, v);
        }
        break;
    case R_HOST_CMD:
        if (r->runs) {                      /* it takes the order */
            put(r, R_MAILBOX, get(r, R_MAILBOX) & ~(1u << 24));
        }
        break;
    }
}

static void write_mem(USBRt3070 *r, int reg, const uint8_t *from, int len)
{
    int i;

    for (i = 0; i < len && reg + i < REGS; i++) {
        r->mem[reg + i] = from[i];
        if ((reg + i) % 4 == 3) {
            written(r, reg + i - 3);
        }
    }
}

static void start_program(USBRt3070 *r)
{
    static const uint8_t none[PROGRAM_SIZE];

    g_free(r->program);
    r->program = g_compute_checksum_for_data(G_CHECKSUM_SHA256,
                                             r->mem + R_PROGRAM, PROGRAM_SIZE);
    r->runs = memcmp(r->mem + R_PROGRAM, none, PROGRAM_SIZE) != 0;
    written(r, R_SYS_CTRL);
}

static void switched_on(USBRt3070 *r)
{
    BCM43455State *s = r->ap;

    memset(r->mem, 0, REGS);
    memset(r->bbp, 0, sizeof(r->bbp));
    memset(r->rf, 0, sizeof(r->rf));
    r->bbp[0] = 0x20;
    r->bbp[1] = r->bbp[3] = r->bbp[4] = 0x18;
    r->runs = r->authenticated = false;
    r->channel = 0;
    put(r, R_MAILBOX, 0);
    written(r, R_ASIC_VER);
    written(r, R_EFUSE_CTRL);
    g_queue_clear_full(&r->heard, (GDestroyNotify)g_byte_array_unref);
    g_clear_pointer(&r->now, g_byte_array_unref);
    r->now_empty = false;
    g_byte_array_set_size(r->said, 0);
    s->joined = NULL;
    rt3070_ap_reset(s);
}

/* ------------------------------------------- from the air to the host */

static bool listens(USBRt3070 *r)
{
    return (get(r, R_MAC_SYS_CTRL) & 8) && (get(r, R_WPDMA_GLO_CFG) & 4) &&
           (get(r, R_USB_DMA_CFG) & (1u << 22));
}

static void hear(USBRt3070 *r, const uint8_t *frame, size_t len, int channel,
                 int signal, uint32_t flags, int wcid)
{
    uint8_t head[4 + 16] = { 0 }, tail[8] = { 0 };
    size_t pad = ROUND_UP(len, 4) - len;
    bool for_all = frame[4] & 1;
    GByteArray *a;

    if (!listens(r) || channel != r->channel ||
        (!for_all && (get(r, R_RX_FILTR) & 4) &&
         memcmp(frame + 4, r->mem + R_MAC_ADDR, ETH_ALEN)) ||
        g_queue_get_length(&r->heard) >= QUEUE_MOST) {
        return;
    }
    stl_le_p(head, 16 + len + pad);
    head[4] = wcid;
    stw_le_p(head + 6, len);
    head[12] = -12 + LNA_GAIN - signal;
    stl_le_p(tail + pad, flags);
    a = g_byte_array_new();
    g_byte_array_append(a, head, sizeof(head));
    g_byte_array_append(a, frame, len);
    g_byte_array_append(a, tail, pad + 4);
    g_queue_push_tail(&r->heard, a);
    r->ap->rx_frames++;
    usb_wakeup(r->in, 0);
}

static uint8_t *header(USBRt3070 *r, uint8_t *f, int kind, const uint8_t *to,
                       const uint8_t *from, const uint8_t *third)
{
    memset(f, 0, 24);
    f[0] = kind;
    memcpy(f + 4, to, ETH_ALEN);
    memcpy(f + 10, from, ETH_ALEN);
    memcpy(f + 16, third, ETH_ALEN);
    stw_le_p(f + 22, r->seq++ << 4);
    return f + 24;
}

static bool on_air(BCM43455State *s, const WlanNetwork *n)
{
    return n != &s->network[0] || s->up;
}

static void announce(USBRt3070 *r, const WlanNetwork *n, int kind,
                     const uint8_t *to)
{
    uint8_t f[24 + 12 + 300], *p = header(r, f, kind, to, n->bssid, n->bssid);

    stq_le_p(p, qemu_clock_get_us(QEMU_CLOCK_VIRTUAL));
    stw_le_p(p + 8, 100);
    stw_le_p(p + 10, 0x0401 | (n->wpa2 ? 0x10 : 0));
    p += 12;
    p += rt3070_ap_elements(n, p, 300);
    hear(r, f, p - f, n->channel, n->signal, 0, 0xff);
}

static void beacons(void *opaque)
{
    static const uint8_t all[ETH_ALEN] = { 255, 255, 255, 255, 255, 255 };
    USBRt3070 *r = opaque;
    BCM43455State *s = r->ap;
    int i;

    timer_mod(r->beacon, qemu_clock_get_us(QEMU_CLOCK_VIRTUAL) + BEACON_US);
    for (i = 0; i < s->networks; i++) {
        if (s->network[i].channel == r->channel && on_air(s, &s->network[i])) {
            announce(r, &s->network[i], 0x80, all);
        }
    }
}

/* The access point has an Ethernet frame for the station */
bool rt3070_from_air(BCM43455State *s, const uint8_t *frame, size_t len,
                     const WlanSeal *seal)
{
    static const uint8_t snap[] = { 0xaa, 0xaa, 3, 0, 0, 0 };
    USBRt3070 *r = USB_RT3070((void *)s->vars);
    uint8_t f[24 + 6 + 1600], *p;
    uint32_t flags = 0;
    bool fits = false;

    if (!s->joined || len < ETH_HLEN || len > 1600) {
        return false;
    }
    p = header(r, f, 0x08, frame, s->joined->bssid, frame + ETH_ALEN);
    f[1] = 2;
    memcpy(p, snap, 6);
    memcpy(p + 6, frame + 12, len - 12);
    if (seal) {
        f[1] |= 0x40;
        if (seal->group) {
            uint32_t mode = get(r, R_SKEY_MODE) >> (seal->group * 4) & 7;

            fits = mode == MODE_CCMP &&
                   !memcmp(r->mem + R_SKEY + seal->group * 32, seal->tk, 16);
        } else {
            uint32_t attr = get(r, R_WCID_ATTR + ENTRY * 4);

            fits = (attr & 15) == (MODE_CCMP << 1 | 1) &&
                   !memcmp(r->mem + R_PKEY + ENTRY * 32, seal->tk, 16);
        }
        if (fits) {
            flags |= RXD_DEC;
        } else {
            memset(p, 0x5a, len - 6);       /* nobody can read that */
        }
    }
    hear(r, f, 24 + 6 + len - 12, s->joined->channel, s->joined->signal, flags,
         ENTRY);
    return !seal || fits;
}

void rt3070_deauthenticated(BCM43455State *s, uint16_t reason)
{
    USBRt3070 *r = USB_RT3070((void *)s->vars);
    uint8_t f[26];

    if (s->joined) {
        stw_le_p(header(r, f, 0xc0, s->ap.station, s->joined->bssid,
                        s->joined->bssid), reason);
        hear(r, f, sizeof(f), s->joined->channel, s->joined->signal, 0, ENTRY);
    }
    s->joined = NULL;
    r->authenticated = false;
}

void rt3070_air_changed(BCM43455State *s)
{
}

void rt3070_refuse(BCM43455State *s, const char *fmt, ...)
{
    va_list v;

    g_free(s->refused);
    va_start(v, fmt);
    s->refused = g_strdup_vprintf(fmt, v);
    va_end(v);
    warn_report("usb-rt3070: %s", s->refused);
}

/* ------------------------------------------- from the host to the air */

static const uint8_t *element(const uint8_t *p, const uint8_t *end, int kind)
{
    for (; end - p >= 2 && end - p >= 2 + p[1]; p += 2 + p[1]) {
        if (p[0] == kind) {
            return p;
        }
    }
    return NULL;
}

static void management(USBRt3070 *r, const uint8_t *f, size_t len)
{
    BCM43455State *s = r->ap;
    const uint8_t *body = f + 24, *end = f + len, *name, *rsn;
    const WlanNetwork *n = NULL;
    uint8_t answer[60], *p;
    int i;

    for (i = 0; i < s->networks; i++) {
        const WlanNetwork *w = &s->network[i];

        if (w->channel != r->channel || !on_air(s, w)) {
            continue;
        }
        name = f[0] == 0x40 ? element(body, end, 0) : NULL;
        if (f[0] == 0x40) {                 /* who is there? */
            if (name && (!name[1] || (name[1] == strlen(w->ssid) &&
                                      !memcmp(name + 2, w->ssid, name[1])))) {
                announce(r, w, 0x50, f + 10);
            }
        } else if (!memcmp(f + 4, w->bssid, ETH_ALEN)) {
            n = w;
        }
    }
    if (!n) {
        return;
    }
    switch (f[0]) {
    case 0xb0:                              /* good morning */
        if (len < 30 || lduw_le_p(body) || lduw_le_p(body + 2) != 1) {
            rt3070_refuse(s, "a wrong authentication frame");
            return;
        }
        r->authenticated = true;
        p = header(r, answer, 0xb0, f + 10, n->bssid, n->bssid);
        memcpy(p, "\0\0\2\0\0\0", 6);
        hear(r, answer, 30, n->channel, n->signal, 0, 0xff);
        break;
    case 0x00:                              /* may I come in? */
        p = header(r, answer, 0x10, f + 10, n->bssid, n->bssid);
        stw_le_p(p, 0x0401 | (n->wpa2 ? 0x10 : 0));
        name = element(body + 4, end, 0);
        rsn = element(body + 4, end, 0x30);
        g_byte_array_set_size(s->wpa_ie, 0);
        if (rsn) {
            g_byte_array_append(s->wpa_ie, rsn, rsn[1] + 2);
        }
        s->wsec = rsn ? 4 : 0;
        s->wpa_auth = rsn ? 0x80 : 0;
        memcpy(s->mac, f + 10, ETH_ALEN);
        if (!r->authenticated) {
            rt3070_refuse(s, "association before authentication");
        } else if (!name || name[1] != strlen(n->ssid) ||
                   memcmp(name + 2, n->ssid, name[1])) {
            rt3070_refuse(s, "association with another name");
        } else if (!element(body + 4, end, 1)) {
            rt3070_refuse(s, "association without rates");
        } else {
            s->joined = n;
            if (!rt3070_ap_associate(s, n)) {
                s->joined = NULL;
            }
        }
        stw_le_p(p + 2, s->joined ? 0 : 40);
        stw_le_p(p + 4, AID | 0xc000);
        memcpy(p + 6, "\x01\x04\x82\x84\x8b\x96", 6);
        hear(r, answer, 24 + 12, n->channel, n->signal, 0, 0xff);
        break;
    case 0xc0:
    case 0xa0:                              /* it goes */
        if (s->joined == n) {
            rt3070_ap_leave(s);
            s->joined = NULL;
        }
        r->authenticated = false;
        break;
    }
}

static void to_the_air(USBRt3070 *r, const uint8_t *txwi, const uint8_t *f,
                       size_t len)
{
    BCM43455State *s = r->ap;
    int wcid = txwi[5];
    uint8_t eth[1700];
    uint64_t pn;
    WlanSeal seal = { 0 };
    bool sealed = f[1] & 0x40;

    if (len < 24 || (f[0] & 3) || memcmp(f + 10, r->mem + R_MAC_ADDR, ETH_ALEN)) {
        rt3070_refuse(s, "sent: no frame of this station");
        return;
    }
    s->tx_frames++;
    if (!(f[0] & 0x0c)) {
        management(r, f, len);
        return;
    }
    if ((f[0] & 0xfc) != 0x08 || (f[1] & 3) != 1 || len < 24 + 8 ||
        memcmp(f + 24, "\xaa\xaa\x03\0\0\0", 6) || len > sizeof(eth)) {
        rt3070_refuse(s, "sent: data of a kind that nobody expects");
        return;
    }
    if (!s->joined || s->joined->channel != r->channel ||
        memcmp(f + 4, s->joined->bssid, ETH_ALEN)) {
        return;                             /* nobody hears it */
    }
    if (sealed) {
        uint8_t *iv = r->mem + R_IVEIV + wcid * 8;

        if (wcid != ENTRY || (get(r, R_WCID_ATTR + wcid * 4) >> 1 & 7) != MODE_CCMP ||
            memcmp(r->mem + R_WCID_ENTRY + wcid * 8, f + 4, ETH_ALEN) ||
            !(iv[3] & 0x20)) {
            rt3070_refuse(s, "sent: to be encrypted, but there is no key");
            return;
        }
        pn = iv[0] | iv[1] << 8 | (uint64_t)ldl_le_p(iv + 4) << 16;
        pn++;
        iv[0] = pn;
        iv[1] = pn >> 8;
        stl_le_p(iv + 4, pn >> 16);
        seal.tk = r->mem + R_PKEY + wcid * 32;
        seal.pn = pn;
    }
    memcpy(eth, f + 16, ETH_ALEN);
    memcpy(eth + ETH_ALEN, f + 10, ETH_ALEN);
    memcpy(eth + 12, f + 24 + 6, len - 24 - 6);
    rt3070_ap_from_air(s, eth, len - 24 - 6 + 12, sealed ? &seal : NULL);
}

static void said(USBRt3070 *r)              /* one transfer is complete */
{
    BCM43455State *s = r->ap;
    const uint8_t *p = r->said->data;
    size_t have = r->said->len, all, len;

    if (!(get(r, R_MAC_SYS_CTRL) & 4) || !(get(r, R_WPDMA_GLO_CFG) & 1) ||
        !(get(r, R_USB_DMA_CFG) & (1u << 23)) || !r->channel) {
        rt3070_refuse(s, "sent: it is not switched on for that");
        return;
    }
    if (have < 4 + 16 + 4) {
        rt3070_refuse(s, "sent: %zu bytes only", have);
        return;
    }
    all = lduw_le_p(p);
    len = lduw_le_p(p + 4 + 6) & 0xfff;
    if (all % 4 || (have != all + 8 && have != all + 12) || (p[3] & 6) != 4 ||
        all != 16 + ROUND_UP(len, 4)) {
        rt3070_refuse(s, "sent: lengths that do not fit: %zu, %zu, %zu", have,
                      all, len);
        return;
    }
    to_the_air(r, p + 4, p + 20, len);
}

/* ------------------------------------------------------------- USB */

static void handle_control(USBDevice *dev, USBPacket *p, int request,
                           int value, int index, int length, uint8_t *data)
{
    USBRt3070 *r = USB_RT3070(dev);
    uint8_t two[2];

    if (usb_desc_handle_control(dev, p, request, value, index, length, data) >= 0) {
        return;
    }
    switch (request) {
    case VendorDeviceOutRequest | 1:
        if (value == 8) {
            start_program(r);
        }
        break;
    case VendorDeviceOutRequest | 2:
        stw_le_p(two, value);
        write_mem(r, index, two, 2);
        break;
    case VendorDeviceOutRequest | 6:
        write_mem(r, index, data, length);
        break;
    case VendorDeviceRequest | 7:
        if (index + length > REGS) {
            p->status = USB_RET_STALL;
            break;
        }
        memcpy(data, r->mem + index, length);
        p->actual_length = length;
        break;
    case VendorDeviceRequest | 9:
        memset(data, 0xff, length);
        if (!r->efuse && index + length <= sizeof(r->rom)) {
            int i;

            for (i = 0; i + 1 < length; i += 2) {
                stw_le_p(data + i, r->rom[(index + i) / 2]);
            }
        }
        p->actual_length = length;
        break;
    default:
        p->status = USB_RET_STALL;
        break;
    }
}

static void to_the_host(USBRt3070 *r, USBPacket *p)
{
    size_t n;

    if (r->now_empty) {
        r->now_empty = false;
        return;
    }
    if (!r->now) {
        GByteArray *a = g_queue_pop_head(&r->heard);

        if (!a) {
            p->status = USB_RET_NAK;
            return;
        }
        r->now = a;                         /* up to 2 KB go together */
        r->now_at = 0;
        while ((a = g_queue_peek_head(&r->heard)) && r->now->len + a->len <= 2048) {
            g_byte_array_append(r->now, a->data, a->len);
            g_byte_array_unref(g_queue_pop_head(&r->heard));
        }
    }
    n = MIN(p->iov.size, r->now->len - r->now_at);
    usb_packet_copy(p, r->now->data + r->now_at, n);
    r->now_at += n;
    if (r->now_at == r->now->len) {
        r->now_empty = n == p->iov.size && n % r->in->max_packet_size == 0;
        g_clear_pointer(&r->now, g_byte_array_unref);
        if (r->ap->nic) {
            qemu_flush_queued_packets(qemu_get_queue(r->ap->nic));
        }
    }
}

static void handle_data(USBDevice *dev, USBPacket *p)
{
    USBRt3070 *r = USB_RT3070(dev);
    size_t n = p->iov.size, at = r->said->len;

    if (p->pid == USB_TOKEN_IN && p->ep->nr == 1) {
        to_the_host(r, p);
    } else if (p->pid == USB_TOKEN_OUT && p->ep->nr >= 1 && p->ep->nr <= 6) {
        if (at + n > 4096) {
            rt3070_refuse(r->ap, "sent: a transfer without an end");
            g_byte_array_set_size(r->said, 0);
            p->status = USB_RET_STALL;
            return;
        }
        g_byte_array_set_size(r->said, at + n);
        usb_packet_copy(p, r->said->data + at, n);
        if (n % p->ep->max_packet_size || !n) {
            if (r->said->len) {
                said(r);
            }
            g_byte_array_set_size(r->said, 0);
        }
    } else {
        p->status = USB_RET_STALL;
    }
}

static void handle_reset(USBDevice *dev)
{
    switched_on(USB_RT3070(dev));
}

/* -------------------------------------------------- the wire behind it */

static bool can_receive(NetClientState *nc)
{
    USBRt3070 *r = qemu_get_nic_opaque(nc);

    return g_queue_get_length(&r->heard) < QUEUE_MOST / 4;
}

static ssize_t receive(NetClientState *nc, const uint8_t *buf, size_t size)
{
    USBRt3070 *r = qemu_get_nic_opaque(nc);

    if (size >= ETH_HLEN) {
        rt3070_ap_from_wire(r->ap, buf, size);
    }
    return size;
}

static void wire_gone(NetClientState *nc)
{
    USBRt3070 *r = qemu_get_nic_opaque(nc);

    r->ap->nic = NULL;
}

static NetClientInfo net_rt3070 = {
    .type = NET_CLIENT_DRIVER_NIC,
    .size = sizeof(NICState),
    .can_receive = can_receive,
    .receive = receive,
    .cleanup = wire_gone,
};

/* --------------------------------------------------- birth and settings */

static void rt3070_realize(USBDevice *dev, Error **errp)
{
    USBRt3070 *r = USB_RT3070(dev);
    BCM43455State *s = r->ap;

    qemu_macaddr_default_if_unset(&s->conf.macaddr);
    if (!rt3070_ap_configure(s, errp)) {
        return;
    }
    fill_rom(r);
    usb_desc_create_serial(dev);
    usb_desc_init(dev);
    r->in = usb_ep_get(dev, USB_TOKEN_IN, 1);
    s->nic = qemu_new_nic(&net_rt3070, &s->conf, object_get_typename(OBJECT(dev)),
                          dev->qdev.id, &dev->qdev.mem_reentrancy_guard, r);
    qemu_format_nic_info_str(qemu_get_queue(s->nic), s->conf.macaddr.a);
    timer_mod(r->beacon, qemu_clock_get_us(QEMU_CLOCK_VIRTUAL) + BEACON_US);
}

static void rt3070_unrealize(USBDevice *dev)
{
    USBRt3070 *r = USB_RT3070(dev);

    timer_del(r->beacon);
    timer_del(r->ap->ap.timer);
    timer_del(r->ap->ap.rekey_timer);
    if (r->ap->nic) {
        qemu_del_nic(r->ap->nic);
    }
}

static void rt3070_init(Object *obj)
{
    USBRt3070 *r = USB_RT3070(obj);
    BCM43455State *s = g_new0(BCM43455State, 1);

    r->ap = s;
    s->vars = (void *)r;                    /* the way back; it has no variables */
    s->ssid = g_strdup("flow-lab");
    s->passphrase = g_strdup("starry-night");
    s->neighbours = g_strdup("");
    memcpy(s->bssid, "\x00\x00\x5e\x00\x53\xa1", ETH_ALEN);
    s->channel = 11;
    s->signal = -52;
    s->up = true;
    s->rekey = 3600;
    s->wpa_ie = g_byte_array_new();
    r->said = g_byte_array_new();
    g_queue_init(&r->heard);
    r->beacon = timer_new_us(QEMU_CLOCK_VIRTUAL, beacons, r);
    rt3070_ap_init(s);
}

static void rt3070_finalize(Object *obj)
{
    USBRt3070 *r = USB_RT3070(obj);
    BCM43455State *s = r->ap;

    rt3070_ap_finalize(s);
    timer_free(r->beacon);
    g_queue_clear_full(&r->heard, (GDestroyNotify)g_byte_array_unref);
    g_clear_pointer(&r->now, g_byte_array_unref);
    g_byte_array_unref(r->said);
    g_byte_array_unref(s->wpa_ie);
    g_free(r->program);
    g_free(s->refused);
    g_free(s->ssid);
    g_free(s->passphrase);
    g_free(s->neighbours);
    g_free(s);
}

#define TEXT(name, field)                                                   \
static char *get_##field(Object *obj, Error **errp)                         \
{                                                                           \
    return g_strdup(USB_RT3070(obj)->ap->field);                            \
}                                                                           \
static void set_##field(Object *obj, const char *value, Error **errp)       \
{                                                                           \
    BCM43455State *s = USB_RT3070(obj)->ap;                                 \
                                                                            \
    g_free(s->field);                                                       \
    s->field = g_strdup(value);                                             \
    if (DEVICE(obj)->realized) {                                            \
        rt3070_ap_configure(s, errp);                                       \
    }                                                                       \
}
TEXT("ssid", ssid)
TEXT("passphrase", passphrase)
TEXT("neighbours", neighbours)

static char *get_mac(Object *obj, Error **errp)
{
    const uint8_t *a = USB_RT3070(obj)->ap->conf.macaddr.a;

    return g_strdup_printf("%02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2],
                           a[3], a[4], a[5]);
}

static void set_mac(Object *obj, const char *value, Error **errp)
{
    if (net_parse_macaddr(USB_RT3070(obj)->ap->conf.macaddr.a, value) < 0) {
        error_setg(errp, "mac: six bytes with : between them");
    }
}

static char *get_netdev(Object *obj, Error **errp)
{
    NetClientState *nc = USB_RT3070(obj)->ap->conf.peers.ncs[0];

    return g_strdup(nc ? nc->name : "");
}

static void set_netdev(Object *obj, const char *value, Error **errp)
{
    BCM43455State *s = USB_RT3070(obj)->ap;
    NetClientState *nc = qemu_find_netdev(value);

    if (!nc || nc->peer) {
        error_setg(errp, "netdev: '%s' is not there, or taken", value);
        return;
    }
    s->conf.peers.ncs[0] = nc;
    s->conf.peers.queues = 1;
}

static bool get_up(Object *obj, Error **errp)
{
    return USB_RT3070(obj)->ap->up;
}

static void set_up(Object *obj, bool value, Error **errp)
{
    BCM43455State *s = USB_RT3070(obj)->ap;

    s->up = value;
    if (DEVICE(obj)->realized) {
        rt3070_ap_configure(s, errp);
    }
}

static bool get_online(Object *obj, Error **errp)
{
    BCM43455State *s = USB_RT3070(obj)->ap;

    return s->joined && s->up && s->ap.phase >= AP_OPEN;
}

static char *get_program(Object *obj, Error **errp)
{
    return g_strdup(USB_RT3070(obj)->program ?: "");
}

static char *get_refused(Object *obj, Error **errp)
{
    return g_strdup(USB_RT3070(obj)->ap->refused ?: "");
}

static void number(Object *obj, Visitor *v, const char *name, void *opaque,
                   Error **errp)
{
    BCM43455State *s = USB_RT3070(obj)->ap;
    uint64_t value = opaque ? s->tx_frames : s->rx_frames;

    visit_type_uint64(v, name, &value, errp);
}

static void get_small(Object *obj, Visitor *v, const char *name, void *opaque,
                      Error **errp)
{
    BCM43455State *s = USB_RT3070(obj)->ap;
    int64_t value = !strcmp(name, "channel") ? s->channel :
                    !strcmp(name, "signal") ? s->signal : s->rekey;

    visit_type_int(v, name, &value, errp);
}

static void set_small(Object *obj, Visitor *v, const char *name, void *opaque,
                      Error **errp)
{
    BCM43455State *s = USB_RT3070(obj)->ap;
    int64_t value;

    if (!visit_type_int(v, name, &value, errp)) {
        return;
    }
    if (!strcmp(name, "channel")) {
        s->channel = MIN(MAX(value, 1), 14);
    } else if (!strcmp(name, "signal")) {
        s->signal = MIN(MAX(value, -100), 0);
    } else {
        s->rekey = MAX(value, 0);
        if (DEVICE(obj)->realized) {
            rt3070_ap_rekey_changed(s);
        }
        return;
    }
    if (DEVICE(obj)->realized) {
        rt3070_ap_configure(s, errp);
    }
}

static const VMStateDescription vmstate_rt3070 = {
    .name = TYPE_USB_RT3070,
    .unmigratable = 1,
};

static const Property rt3070_properties[] = {
    DEFINE_PROP_BOOL("efuse", USBRt3070, efuse, true),
};

static void rt3070_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    USBDeviceClass *uc = USB_DEVICE_CLASS(klass);
    static const char *const small[] = { "channel", "signal", "rekey" };
    int i;

    uc->product_desc   = "Ralink RT3070";
    uc->usb_desc       = &desc_rt3070;
    uc->realize        = rt3070_realize;
    uc->unrealize      = rt3070_unrealize;
    uc->handle_reset   = handle_reset;
    uc->handle_control = handle_control;
    uc->handle_data    = handle_data;
    dc->desc           = "Ralink RT3070, a USB Wi-Fi stick";
    dc->vmsd           = &vmstate_rt3070;
    device_class_set_props(dc, rt3070_properties);
    set_bit(DEVICE_CATEGORY_NETWORK, dc->categories);

    object_class_property_add_str(klass, "ssid", get_ssid, set_ssid);
    object_class_property_add_str(klass, "passphrase", get_passphrase,
                                  set_passphrase);
    object_class_property_add_str(klass, "neighbours", get_neighbours,
                                  set_neighbours);
    object_class_property_add_str(klass, "mac", get_mac, set_mac);
    object_class_property_add_str(klass, "netdev", get_netdev, set_netdev);
    object_class_property_add_str(klass, "program", get_program, NULL);
    object_class_property_add_str(klass, "refused", get_refused, NULL);
    object_class_property_add_bool(klass, "up", get_up, set_up);
    object_class_property_add_bool(klass, "online", get_online, NULL);
    object_class_property_add(klass, "tx-frames", "uint64", &uint64_type_info,
                              number, NULL, NULL, (void *)1);
    object_class_property_add(klass, "rx-frames", "uint64", &uint64_type_info,
                              number, NULL, NULL, NULL);
    for (i = 0; i < ARRAY_SIZE(small); i++) {
        object_class_property_add(klass, small[i], "int", &int_type_info,
                                  get_small, set_small, NULL, NULL);
    }
}

static const TypeInfo rt3070_info = {
    .name              = TYPE_USB_RT3070,
    .parent            = TYPE_USB_DEVICE,
    .instance_size     = sizeof(USBRt3070),
    .instance_init     = rt3070_init,
    .instance_finalize = rt3070_finalize,
    .class_init        = rt3070_class_init,
};

static void rt3070_register_types(void)
{
    type_register_static(&rt3070_info);
}

type_init(rt3070_register_types)
