/*
 * Broadcom BCM43455: what its firmware does
 *
 * Packets go through function 2 of the card ("SDPCM"): commands and their
 * answers, events, and Ethernet frames. The firmware scans, joins and keeps
 * the keys; the WPA handshake is the business of the host.
 *
 * Commands and variables that are not known here are refused with
 * "unsupported", as a firmware without them would do. The features that this
 * leaves out: a handshake by the firmware itself, several packets in one
 * transfer, scheduled scans, Wi-Fi direct, TDLS, wake on wireless, access
 * point mode, 40 and 80 MHz channels.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "net/eth.h"
#include "qemu/cutils.h"
#include "qemu/log.h"
#include "bcm43455-internal.h"
#include "trace.h"

/*
 * SDPCM header: length, its complement, sequence number, channel, length of
 * the next packet, offset of the data, flow control, credits, version.
 */
#define SDPCM_HEADER        12
#define SDPCM_VERSION       4
#define COMMAND_HEADER      16
#define DATA_HEADER         4

/* The air takes 2304 bytes, 8 of them tell the protocol */
#define PAYLOAD_MAX         (2304 - 8)

enum { CHANNEL_COMMAND, CHANNEL_EVENT, CHANNEL_DATA };

/*
 * So many packets the host may send ahead. Linux takes no more than 64 for
 * serious; what the real firmware gives is not known.
 */
#define CREDITS             32

/* Frames for the host that wait here, before the network has to wait */
#define QUEUE_LIMIT         64

/* A host that never reads what it has asked for gets no more than this */
#define QUEUE_FULL          (4 * QUEUE_LIMIT)
#define CLM_MAX             (1 << 20)

/* The first words of the message that the firmware is up */
#define TO_HOST_READY       ((1 << 3) | (SDPCM_VERSION << 16))

#define ETH_P_EAPOL         0x888e
#define ETH_P_LINK_CTL      0x886c

/* Results of commands */
enum {
    OK                  = 0,
    E_BADARG            = -2,
    E_NOTUP             = -4,
    E_BADKEYIDX         = -8,
    E_BUFTOOSHORT       = -14,
    E_BUFTOOLONG        = -15,
    E_NOTASSOCIATED     = -17,
    E_BADSSIDLEN        = -18,
    E_BADCHAN           = -20,
    E_BADADDR           = -21,
    E_UNSUPPORTED       = -23,
};

enum {
    EVENT_SET_SSID      = 0,
    EVENT_AUTH          = 3,
    EVENT_DEAUTH_IND    = 6,
    EVENT_ASSOC         = 7,
    EVENT_LINK          = 16,
    EVENT_ESCAN_RESULT  = 69,
};

enum {
    STATUS_SUCCESS      = 0,
    STATUS_FAIL         = 1,
    STATUS_NO_NETWORKS  = 3,
    STATUS_ABORT        = 4,
    STATUS_PARTIAL      = 8,
};

enum {
    LINK_LOST_BEACONS   = 1,
    LINK_DISASSOCIATED  = 2,
};

/* ------------------------------------------------------ packets, down */

/* Room for a packet of a channel with so much in it, all zero */
static GByteArray *packet_new(unsigned channel, size_t len)
{
    GByteArray *p = g_byte_array_new();

    g_byte_array_set_size(p, SDPCM_HEADER + len);
    memset(p->data, 0, p->len);
    stw_le_p(p->data, p->len);
    stw_le_p(p->data + 2, ~p->len);
    p->data[5] = channel;
    p->data[7] = SDPCM_HEADER;
    p->data[10] = SDPCM_VERSION;
    return p;
}

static void packet_send(BCM43455State *s, GByteArray *p)
{
    if (g_queue_get_length(&s->to_host) >= QUEUE_FULL) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: the host does not read its "
                      "packets, one is lost\n");
        g_byte_array_unref(p);
        return;
    }
    g_queue_push_tail(&s->to_host, p);
    bcm43455_raise(s, SDIO_INT_FRAME);
}

/* The network may have had to wait until the host has read some packets */
static void wire_goes_on(BCM43455State *s)
{
    if (s->wire_waits && g_queue_get_length(&s->to_host) <= QUEUE_LIMIT / 2) {
        s->wire_waits = false;
        qemu_flush_queued_packets(qemu_get_queue(s->nic));
    }
}

/*
 * How far the host may count its packets: there is room for CREDITS frames
 * until they are on the air.
 */
static uint8_t window_now(BCM43455State *s)
{
    return s->rx_seq + CREDITS - g_queue_get_length(&s->to_air);
}

/* The host hears it with each packet. If none is on its way, an empty one */
static void tell_window(BCM43455State *s)
{
    if (s->window_known && g_queue_is_empty(&s->to_host) &&
        (int8_t)(s->window - s->rx_seq) < CREDITS / 2 &&
        (uint8_t)(window_now(s) - s->window) >= CREDITS / 4) {
        packet_send(s, packet_new(CHANNEL_DATA, 0));
    }
}

static void packet_done(BCM43455State *s)
{
    g_byte_array_unref(g_queue_pop_head(&s->to_host));
    s->to_host_pos = 0;
    s->tx_seq++;
    tell_window(s);
    wire_goes_on(s);
}

/* A packet that was read to its end is gone */
void wlan_fw_read_end(BCM43455State *s)
{
    GByteArray *p = g_queue_peek_head(&s->to_host);

    if (p && s->to_host_pos >= p->len) {
        packet_done(s);
    }
}

void wlan_fw_begin(BCM43455State *s, bool write)
{
    GByteArray *p;

    s->from_host.rest_is_padding = false;
    if (write) {
        return;
    }
    wlan_fw_read_end(s);                    /* the last command was cut off */
    p = g_queue_peek_head(&s->to_host);
    if (p && s->to_host_pos == 0) {
        /* These two are the news of the moment when the host reads them */
        p->data[4] = s->tx_seq;
        p->data[9] = s->window = window_now(s);
        s->window_known = true;
    }
}

/* After the end of a packet come zeros; so do they when there is none */
void wlan_fw_read(BCM43455State *s, uint8_t *buf, size_t len)
{
    GByteArray *p = g_queue_peek_head(&s->to_host);
    size_t n = p ? MIN(len, p->len - s->to_host_pos) : 0;

    if (n) {
        memcpy(buf, p->data + s->to_host_pos, n);
        s->to_host_pos += n;
    }
    memset(buf + n, 0, len - n);
}

size_t wlan_fw_left(BCM43455State *s)
{
    GByteArray *p = g_queue_peek_head(&s->to_host);

    return p && s->to_host_pos ? p->len - s->to_host_pos : 0;
}

void wlan_fw_drop(BCM43455State *s, bool write)
{
    if (write) {
        s->from_host.have = 0;
        s->from_host.rest_is_padding = true;
    } else if (s->to_host_pos) {
        packet_done(s);
    }
}

bool wlan_fw_can_receive(BCM43455State *s)
{
    bool room = g_queue_get_length(&s->to_host) < QUEUE_LIMIT;

    s->wire_waits |= !room;
    return room;
}

static void send_event(BCM43455State *s, uint32_t type, uint32_t status,
                       uint32_t reason, uint16_t flags, const uint8_t *addr,
                       const void *data, size_t len)
{
    GByteArray *packet;
    uint8_t *p;

    trace_bcm43455_event(type, status, reason, flags);
    if (!(s->event_mask[type / 8] & (1 << type % 8))) {
        return;                             /* the host has not asked for it */
    }
    packet = packet_new(CHANNEL_EVENT, DATA_HEADER + ETH_HLEN + 10 + 48 + len);
    p = packet->data + SDPCM_HEADER;
    p[0] = 2 << 4;
    p += DATA_HEADER;

    memcpy(p, s->mac, ETH_ALEN);
    memcpy(p + ETH_ALEN, s->mac, ETH_ALEN);
    p[ETH_ALEN] |= 2;
    stw_be_p(p + 12, ETH_P_LINK_CTL);
    p += ETH_HLEN;

    stw_be_p(p, 0x8001);                    /* vendor specific, long */
    stw_be_p(p + 2, 48 + len + 6);
    memcpy(p + 5, "\x00\x10\x18", 3);       /* Broadcom */
    stw_be_p(p + 8, 1);                     /* an event */
    p += 10;

    stw_be_p(p, 2);
    stw_be_p(p + 2, flags);
    stl_be_p(p + 4, type);
    stl_be_p(p + 8, status);
    stl_be_p(p + 12, reason);
    stl_be_p(p + 20, len);
    if (addr) {
        memcpy(p + 24, addr, ETH_ALEN);
    }
    pstrcpy((char *)p + 30, 16, "wl0");
    if (len) {
        memcpy(p + 48, data, len);
    }
    packet_send(s, packet);
}

/* ------------------------------------------------------------- the link */

static void forget_keys(BCM43455State *s)
{
    memset(&s->pair_key, 0, sizeof(s->pair_key));
    memset(s->group_key, 0, sizeof(s->group_key));
}

static void link_down(BCM43455State *s, uint32_t reason)
{
    const WlanNetwork *n = s->joined;

    s->joined = NULL;
    forget_keys(s);
    timer_del(s->beacon_timer);
    timer_del(s->air_timer);
    g_queue_clear_full(&s->to_air, g_free);
    tell_window(s);
    send_event(s, EVENT_LINK, STATUS_SUCCESS, reason, 0, n->bssid, NULL, 0);
}

static void leave(BCM43455State *s)
{
    timer_del(s->join_timer);
    if (s->joined) {
        wlan_ap_leave(s);
        link_down(s, LINK_DISASSOCIATED);
    }
}

void wlan_fw_deauthenticated(BCM43455State *s, uint16_t reason)
{
    if (s->joined) {
        send_event(s, EVENT_DEAUTH_IND, STATUS_SUCCESS, reason, 0,
                   s->joined->bssid, NULL, 0);
        link_down(s, LINK_DISASSOCIATED);
    }
}

static uint32_t setting(BCM43455State *s, const char *name)
{
    GByteArray *v = g_hash_table_lookup(s->vars, name);

    return v && v->len >= 4 ? wlan_get32(v->data) : 0;
}

/*
 * Nobody says that a network is gone. The station notices it when no beacon
 * has come for so many seconds as the host has set.
 */
void wlan_fw_air_changed(BCM43455State *s)
{
    if (!s->joined) {
        return;
    }
    if (s->joined != &s->network[0] || s->up) {
        timer_del(s->beacon_timer);
    } else if (!timer_pending(s->beacon_timer)) {
        timer_mod(s->beacon_timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) +
                  1000 * MIN(MAX(setting(s, "bcn_timeout"), 1), 60));
    }
}

static void beacons_lost(void *opaque)
{
    BCM43455State *s = opaque;

    if (s->joined) {
        link_down(s, LINK_LOST_BEACONS);
    }
}

static bool on_channel_list(const uint8_t *list, int n, uint8_t channel)
{
    return n == 0 || memchr(list, channel, n);
}

static bool on_the_air(BCM43455State *s, const WlanNetwork *n)
{
    return n != &s->network[0] || s->up;
}

static bool is_name(const WlanName *name, const char *ssid)
{
    return name->len == strlen(ssid) && !memcmp(name->text, ssid, name->len);
}

static void join_now(void *opaque)
{
    BCM43455State *s = opaque;
    const WlanNetwork *best = NULL;
    int i;

    for (i = 0; i < s->networks; i++) {
        const WlanNetwork *n = &s->network[i];

        if (on_the_air(s, n) && is_name(&s->join.name, n->ssid) &&
            (!s->join.has_bssid ||
             !memcmp(n->bssid, s->join.bssid, ETH_ALEN)) &&
            on_channel_list(s->join.channel, s->join.channels, n->channel) &&
            (!best || n->signal > best->signal)) {
            best = n;
        }
    }
    if (!best) {
        bcm43455_refuse(s, "no network '%s' (%u bytes) is on the air",
                        s->join.name.text, s->join.name.len);
        send_event(s, EVENT_SET_SSID, STATUS_NO_NETWORKS, 0, 0, NULL, NULL, 0);
        return;
    }
    if (!wlan_ap_associate(s, best)) {
        send_event(s, EVENT_AUTH, STATUS_SUCCESS, 0, 0, best->bssid, NULL, 0);
        send_event(s, EVENT_ASSOC, STATUS_FAIL, 0, 0, best->bssid, NULL, 0);
        send_event(s, EVENT_SET_SSID, STATUS_FAIL, 0, 0, best->bssid, NULL, 0);
        return;
    }
    s->joined = best;
    s->joined_at = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
    send_event(s, EVENT_AUTH, STATUS_SUCCESS, 0, 0, best->bssid, NULL, 0);
    send_event(s, EVENT_ASSOC, STATUS_SUCCESS, 0, 0, best->bssid, NULL, 0);
    send_event(s, EVENT_LINK, STATUS_SUCCESS, 0, 1, best->bssid, NULL, 0);
    send_event(s, EVENT_SET_SSID, STATUS_SUCCESS, 0, 0, best->bssid, NULL, 0);
}

/* ------------------------------------------------------------- frames */

static bool wanted(BCM43455State *s, const uint8_t *to)
{
    int i;

    if (is_broadcast_ether_addr(to) || setting(s, "allmulti") || s->promisc) {
        return true;
    }
    for (i = 0; i < s->multicasts; i++) {
        if (!memcmp(s->multicast[i], to, ETH_ALEN)) {
            return true;
        }
    }
    return false;
}

bool wlan_fw_from_air(BCM43455State *s, const uint8_t *frame, size_t len,
                      const WlanSeal *seal)
{
    bool eapol = lduw_be_p(frame + 12) == ETH_P_EAPOL;
    GByteArray *packet;

    if (!s->running || !s->joined) {
        return false;
    }
    if (seal) {
        WlanKey *key = seal->group ? &s->group_key[seal->group] : &s->pair_key;

        if (!key->valid || memcmp(key->tk, seal->tk, WPA_KEY_LEN)) {
            trace_bcm43455_drop("from the air: encrypted with another key",
                                seal->group, len);
            return false;
        }
        if (seal->pn <= key->pn) {
            trace_bcm43455_drop("from the air: an old packet number",
                                seal->group, len);
            return false;
        }
        key->pn = seal->pn;
    } else if (s->joined->wpa2 && !eapol) {
        trace_bcm43455_drop("from the air: not encrypted", 0, len);
        return false;
    }
    if (is_multicast_ether_addr(frame) && !wanted(s, frame)) {
        return true;
    }
    packet = packet_new(CHANNEL_DATA, DATA_HEADER + len);
    packet->data[SDPCM_HEADER] = 2 << 4;
    memcpy(packet->data + SDPCM_HEADER + DATA_HEADER, frame, len);
    packet_send(s, packet);
    if (!eapol) {
        s->rx_frames++;
        s->rx_bytes += len;
    }
    return true;
}

/* 50 us for the preamble, the acknowledgement and the pauses, then the bits */
static int64_t time_on_air(BCM43455State *s, const WlanWaiting *w)
{
    return s->rate ? 50000 + (int64_t)w->len * 8000 / s->rate : 0;
}

static void on_air(void *opaque)
{
    BCM43455State *s = opaque;
    WlanWaiting *w;

    while ((w = g_queue_peek_head(&s->to_air))) {
        WlanSeal seal = { .tk = w->tk, .pn = w->pn };

        if (qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) < s->on_air_until) {
            timer_mod(s->air_timer, s->on_air_until);
            break;
        }
        g_queue_pop_head(&s->to_air);
        if (!g_queue_is_empty(&s->to_air)) {
            s->on_air_until += time_on_air(s, g_queue_peek_head(&s->to_air));
        }
        wlan_ap_from_air(s, w->frame, w->len, w->sealed ? &seal : NULL);
        g_free(w);
    }
    tell_window(s);
}

static void frame_from_host(BCM43455State *s, uint8_t *p, size_t len)
{
    size_t skip = len < DATA_HEADER ? len : DATA_HEADER + 4 * p[3];
    uint8_t *frame = p + skip;
    WlanWaiting *w;

    if (len < skip + ETH_HLEN || p[0] >> 4 != 2) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: a frame with a broken "
                      "header\n");
        return;
    }
    len -= skip;
    if (len > ETH_HLEN + PAYLOAD_MAX) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: a frame of %zu bytes is too "
                      "long for the air\n", len);
        return;
    }
    if (!s->joined) {
        trace_bcm43455_drop("from the host: not joined", 0, len);
        return;
    }
    if (g_queue_get_length(&s->to_air) >= CREDITS) {
        /* Its credits do not allow that, unless it repeats a number */
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: the host does not wait for "
                      "the air, a frame is lost\n");
        return;
    }
    if (memcmp(frame + ETH_ALEN, s->mac, ETH_ALEN)) {
        /* The sender has no field of its own in a frame to the AP */
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: a frame from " MAC_FMT
                      " goes out as from " MAC_FMT "\n",
                      MAC_ARG(frame + ETH_ALEN), MAC_ARG(s->mac));
        memcpy(frame + ETH_ALEN, s->mac, ETH_ALEN);
    }
    w = g_malloc0(sizeof(*w) + len);
    w->len = len;
    memcpy(w->frame, frame, len);
    if (s->pair_key.valid) {                /* now, not when it goes out */
        w->sealed = true;
        memcpy(w->tk, s->pair_key.tk, WPA_KEY_LEN);
        w->pn = ++s->tx_pn;
    }
    if (g_queue_is_empty(&s->to_air)) {
        s->on_air_until = MAX(qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),
                              s->on_air_until) + time_on_air(s, w);
    }
    g_queue_push_tail(&s->to_air, w);
    if (g_queue_get_length(&s->to_air) == 1) {
        on_air(s);
    }
}

/* ---------------------------------------------------------------- scan */

static size_t put_bss_info(const WlanNetwork *n, uint8_t *p, size_t size)
{
    static const uint8_t rates[] = {
        0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24, 0x30, 0x48, 0x60, 0x6c,
    };
    size_t elements = wlan_ap_elements(n, p + 128, size - 128);
    int first = n->channel > 14 ? 4 : 0;        /* 5 GHz: only from 6 Mbit/s */

    memset(p, 0, 128);
    stl_le_p(p, 109);                           /* version of this struct */
    stl_le_p(p + 4, 128 + elements);
    memcpy(p + 8, n->bssid, ETH_ALEN);
    stw_le_p(p + 14, 100);                      /* ms between beacons */
    stw_le_p(p + 16, 0x0401 | (n->wpa2 ? 0x10 : 0));    /* capabilities */
    p[18] = strlen(n->ssid);
    memcpy(p + 19, n->ssid, p[18]);
    stl_le_p(p + 52, sizeof(rates) - first);
    memcpy(p + 56, rates + first, sizeof(rates) - first);
    stw_le_p(p + 72, (n->channel > 14 ? 0xd000 : 0x1000) | n->channel);
    p[76] = 1;                                  /* beacons for each DTIM */
    stw_le_p(p + 78, n->signal);
    p[80] = -92;                                /* noise */
    p[81] = 1;                                  /* 802.11n */
    stl_le_p(p + 84, 0x0020);                   /* short guard interval */
    p[88] = n->channel;
    p[100] = 0xff;                              /* MCS 0 to 7 */
    stw_le_p(p + 116, 128);
    stl_le_p(p + 120, elements);
    stw_le_p(p + 124, n->signal + 92);
    return 128 + elements;
}

static void send_scan_result(BCM43455State *s, const WlanNetwork *n,
                             uint32_t status)
{
    uint8_t buf[600] = { 0 };
    size_t len = 12;

    if (n) {
        len += put_bss_info(n, buf + 12, sizeof(buf) - 12);
        stw_le_p(buf + 10, 1);
    }
    stl_le_p(buf, len);
    stl_le_p(buf + 4, 109);
    stw_le_p(buf + 8, s->scan.id);
    send_event(s, EVENT_ESCAN_RESULT, status, 0, 0, NULL, buf, len);
}

static void scan_end(BCM43455State *s, uint32_t status)
{
    if (s->scan.active) {
        s->scan.active = false;
        timer_del(s->scan_timer);
        send_scan_result(s, NULL, status);
    }
}

static bool scan_names(BCM43455State *s, const char *ssid)
{
    int i;

    for (i = 0; i < s->scan.names; i++) {
        if (is_name(&s->scan.name[i], ssid)) {
            return true;
        }
    }
    return false;
}

/* On 52 to 144 a station listens first, because of the radars there */
static void scan_channel(BCM43455State *s)
{
    uint8_t channel = s->scan.channel[s->scan.next];
    bool listens = s->scan.passive || (channel >= 52 && channel <= 144);

    timer_mod(s->scan_timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) +
              s->scan.ms[listens]);
}

/* The time on one channel is over */
static void scan_next(void *opaque)
{
    BCM43455State *s = opaque;
    int i;

    for (i = 0; i < s->networks; i++) {
        WlanNetwork n = s->network[i];

        if (!on_the_air(s, &s->network[i]) ||
            n.channel != s->scan.channel[s->scan.next]) {
            continue;
        }
        if (i == 0 && s->hidden &&
            (s->scan.passive || !scan_names(s, n.ssid))) {
            n.ssid[0] = 0;                  /* nobody asked for it by name */
        }
        if (!s->scan.names || scan_names(s, "") || scan_names(s, n.ssid)) {
            send_scan_result(s, &n, STATUS_PARTIAL);
        }
    }
    if (++s->scan.next == s->scan.channels) {
        scan_end(s, STATUS_SUCCESS);
        return;
    }
    scan_channel(s);
}

static const uint8_t all_channels[] = {
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13,
    36, 40, 44, 48, 52, 56, 60, 64, 100, 104, 108, 112, 116, 120, 124, 128,
    132, 136, 140, 144, 149, 153, 157, 161, 165,
};

/* Channel numbers from chanspecs: the low byte, in the old format and new */
static int read_channels(uint8_t *to, const uint8_t *from, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        to[i] = from[2 * i];
    }
    return n;
}

static bool read_name(WlanName *to, const uint8_t *from)
{
    uint32_t len = wlan_get32(from);

    if (len > WLAN_SSID_MAX) {
        return false;
    }
    to->len = len;
    memcpy(to->text, from + 4, len);
    to->text[len] = 0;                      /* for messages */
    return true;
}

/* ----------------------------------------------------------- variables */

/* A command: what came with it, and room for as much as the host asked for */
typedef struct Call {
    bool set;
    const uint8_t *in;
    size_t in_len;
    uint8_t *out;
    size_t out_len;
} Call;

static int answer(Call *c, const void *data, size_t len)
{
    if (len > c->out_len) {
        return E_BUFTOOSHORT;
    }
    if (len) {                                  /* data may be NULL then */
        memcpy(c->out, data, len);
    }
    return OK;
}

static int answer_int(Call *c, uint32_t value)
{
    uint8_t v[4];

    stl_le_p(v, value);
    return answer(c, v, sizeof(v));
}

static int answer_text(Call *c, const char *text)
{
    if (!c->out_len) {
        return E_BUFTOOSHORT;
    }
    pstrcpy((char *)c->out, c->out_len, text);
    return OK;
}

/* For a value of 32 bits that can be set and read */
static int int_value(Call *c, uint32_t *value)
{
    if (!c->set) {
        return answer_int(c, *value);
    }
    if (c->in_len < 4) {
        return E_BUFTOOSHORT;
    }
    *value = wlan_get32(c->in);
    return OK;
}

static int var_mac(BCM43455State *s, Call *c)
{
    if (!c->set) {
        return answer(c, s->mac, ETH_ALEN);
    }
    if (c->in_len < ETH_ALEN || is_multicast_ether_addr(c->in)) {
        return E_BADARG;
    }
    memcpy(s->mac, c->in, ETH_ALEN);
    return OK;
}

/* Linux takes the last word for the version */
static int var_version(BCM43455State *s, Call *c)
{
    return c->set ? E_UNSUPPORTED :
           answer_text(c, "wl0: emulated by QEMU, version 1\n");
}

static int var_capabilities(BCM43455State *s, Call *c)
{
    return c->set ? E_UNSUPPORTED : answer_text(c, "sta wme 802.11d 802.11h ");
}

/*
 * The table of channels and power for each country comes in pieces: the first
 * one and the last one are marked.
 */
static int var_clmload(BCM43455State *s, Call *c)
{
    uint16_t flags, kind;
    uint32_t len;

    if (!c->set) {
        return E_UNSUPPORTED;
    }
    if (c->in_len < 12) {
        return E_BUFTOOSHORT;
    }
    flags = lduw_le_p(c->in);
    kind = lduw_le_p(c->in + 2);
    len = wlan_get32(c->in + 4);
    if (flags & 2) {                            /* the first piece */
        g_byte_array_set_size(s->clm, 0);
        s->clm_comes = true;
    }
    if (!s->clm_comes || kind != 2 || len > c->in_len - 12 ||
        s->clm->len + len > CLM_MAX) {
        s->clm_comes = false;
        s->clm_status = 1;
        return E_BADARG;
    }
    g_byte_array_append(s->clm, c->in + 12, len);
    if (flags & 4) {                            /* the last piece */
        bool good = s->clm->len && bcm43455_arrived(s, WLAN_CLM, s->clm->data,
                                                    s->clm->len);

        s->clm_comes = false;
        s->clm_status = good ? 0 : 1;
        return good ? OK : E_BADARG;
    }
    return OK;
}

static int var_clmload_status(BCM43455State *s, Call *c)
{
    return c->set ? E_UNSUPPORTED : answer_int(c, s->clm_status);
}

static int var_clmver(BCM43455State *s, Call *c)
{
    return c->set ? E_UNSUPPORTED : answer_text(c, "emulated\n");
}

static int var_event_msgs(BCM43455State *s, Call *c)
{
    if (!c->set) {
        return answer(c, s->event_mask,
                      MIN(c->out_len, sizeof(s->event_mask)));
    }
    memcpy(s->event_mask, c->in, MIN(c->in_len, sizeof(s->event_mask)));
    return OK;
}

/* Two letters, a revision, two letters */
static int var_country(BCM43455State *s, Call *c)
{
    g_auto(GStrv) unknown = NULL;
    char letters[3] = "";

    if (!c->set) {
        return answer(c, s->country, sizeof(s->country));
    }
    if (c->in_len < sizeof(s->country)) {
        return E_BUFTOOSHORT;
    }
    memcpy(letters, c->in + 8, 2);
    unknown = g_strsplit(s->unknown_countries ?: "", ",", 0);
    if (!g_ascii_isalnum(letters[0]) || !g_ascii_isalnum(letters[1]) ||
        g_strv_contains((const char * const *)unknown, letters)) {
        return E_BADARG;
    }
    memcpy(s->country, c->in, sizeof(s->country));
    return OK;
}

static int var_wpaie(BCM43455State *s, Call *c)
{
    if (!c->set) {
        return answer(c, s->wpa_ie->data, s->wpa_ie->len);
    }
    if (c->in_len >= 2 && c->in_len < 2u + c->in[1]) {
        return E_BADARG;
    }
    g_byte_array_set_size(s->wpa_ie, 0);
    if (c->in_len >= 2) {
        g_byte_array_append(s->wpa_ie, c->in, 2 + c->in[1]);
    }
    return OK;
}

static int var_wsec(BCM43455State *s, Call *c)
{
    return int_value(c, &s->wsec);
}

static int var_wpa_auth(BCM43455State *s, Call *c)
{
    return int_value(c, &s->wpa_auth);
}

static int var_wsec_key(BCM43455State *s, Call *c)
{
    uint32_t index, len, algo;
    const uint8_t *addr;
    WlanKey *key;

    if (!c->set) {
        return E_UNSUPPORTED;
    }
    if (c->in_len < 164) {
        return E_BUFTOOSHORT;
    }
    index = wlan_get32(c->in);
    len = wlan_get32(c->in + 4);
    algo = wlan_get32(c->in + 112);
    addr = c->in + 156;
    if (index >= WLAN_GROUP_KEYS) {
        return E_BADKEYIDX;
    }
    if (!buffer_is_zero(addr, ETH_ALEN)) {      /* the key for one partner */
        if (!s->joined) {
            return E_NOTASSOCIATED;
        }
        if (memcmp(addr, s->joined->bssid, ETH_ALEN)) {
            return E_BADADDR;
        }
        key = &s->pair_key;
        s->tx_pn = 0;
    } else {
        key = &s->group_key[index];
    }
    memset(key, 0, sizeof(*key));
    if (len == 0) {
        trace_bcm43455_key("removed", key == &s->pair_key, index, 0);
        return OK;
    }
    if (algo != 4 || len != WPA_KEY_LEN) {      /* AES-CCM; no other here */
        trace_bcm43455_key("not for CCMP", key == &s->pair_key, index, 0);
        return OK;
    }
    key->valid = true;
    memcpy(key->tk, c->in + 8, WPA_KEY_LEN);
    if (wlan_get32(c->in + 132)) {
        key->pn = (uint64_t)wlan_get32(c->in + 140) << 16 |
                  lduw_le_p(c->in + 144);
    }
    trace_bcm43455_key("installed", key == &s->pair_key, index, key->pn);
    return OK;
}

static int start_join(BCM43455State *s, const uint8_t *ssid,
                      const uint8_t *bssid, const uint8_t *channels,
                      size_t channels_len)
{
    if (!s->powered) {
        return E_NOTUP;
    }
    if (wlan_get32(ssid) > WLAN_SSID_MAX) {
        return E_BADSSIDLEN;
    }
    leave(s);
    forget_keys(s);
    read_name(&s->join.name, ssid);
    s->join.has_bssid = bssid && !is_broadcast_ether_addr(bssid) &&
                        !buffer_is_zero(bssid, ETH_ALEN);
    if (s->join.has_bssid) {
        memcpy(s->join.bssid, bssid, ETH_ALEN);
    }
    s->join.channels = read_channels(s->join.channel, channels,
        MIN(channels_len / 2, sizeof(s->join.channel)));
    trace_bcm43455_join(s->join.name.text, s->join.channels ?
                        s->join.channel[0] : 0, s->wsec, s->wpa_auth);
    timer_mod(s->join_timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 60);
    return OK;
}

/* SSID (36 bytes), how to scan for it (20), BSSID (8), channels */
static int var_join(BCM43455State *s, Call *c)
{
    size_t channels;

    if (!c->set) {
        return E_UNSUPPORTED;
    }
    if (c->in_len < 68) {
        return E_BUFTOOSHORT;
    }
    channels = wlan_get32(c->in + 64);
    if (channels > (c->in_len - 68) / 2) {
        return E_BUFTOOSHORT;
    }
    return start_join(s, c->in, c->in + 56, c->in + 68, 2 * channels);
}

static int var_escan(BCM43455State *s, Call *c)
{
    const uint8_t *p = c->in;
    size_t channels, ssids, at, i;

    if (!c->set) {
        return E_UNSUPPORTED;
    }
    if (c->in_len < 72) {
        return E_BUFTOOSHORT;
    }
    if (wlan_get32(p) != 1) {                     /* version of the request */
        return E_BADARG;
    }
    if (lduw_le_p(p + 4) == 3) {
        scan_end(s, STATUS_ABORT);
        return OK;
    }
    if (!s->powered) {
        return E_NOTUP;
    }
    channels = lduw_le_p(p + 68);
    ssids = lduw_le_p(p + 70);
    at = ROUND_UP(72 + 2 * channels, 4);
    if (72 + 2 * channels > c->in_len || channels > sizeof(s->scan.channel) ||
        (ssids && at + 36 * ssids > c->in_len)) {
        return E_BUFTOOSHORT;
    }
    scan_end(s, STATUS_ABORT);

    s->scan.id = lduw_le_p(p + 6);
    if (channels) {
        s->scan.channels = read_channels(s->scan.channel, p + 72, channels);
    } else {
        s->scan.channels = sizeof(all_channels);
        memcpy(s->scan.channel, all_channels, sizeof(all_channels));
    }
    s->scan.names = 0;
    for (i = 0; i < ssids && i < ARRAY_SIZE(s->scan.name); i++) {
        s->scan.names += read_name(&s->scan.name[s->scan.names],
                                   p + at + 36 * i);
    }
    if (!ssids && wlan_get32(p + 8)) {
        s->scan.names += read_name(&s->scan.name[0], p + 8);
    }
    s->scan.passive = (p[51] & 1) || s->scan_passively;
    for (i = 0; i < 2; i++) {
        uint32_t ms = wlan_get32(p + 56 + 4 * i);   /* -1: as it was set */

        s->scan.ms[i] = ms > 0 && ms < 1000 ? ms :
                        CLAMP(s->scan_ms[i ? 2 : !s->joined], 1, 1000);
    }
    s->scan.next = 0;
    s->scan.active = true;
    trace_bcm43455_scan(s->scan.channels, s->scan.names,
                        s->scan.ms[s->scan.passive]);
    scan_channel(s);
    return OK;
}

static int var_mcast_list(BCM43455State *s, Call *c)
{
    uint32_t n;

    if (!c->set) {
        return E_UNSUPPORTED;
    }
    if (c->in_len < 4) {
        return E_BUFTOOSHORT;
    }
    n = wlan_get32(c->in);
    if (n > ARRAY_SIZE(s->multicast) || c->in_len < 4 + n * ETH_ALEN) {
        return E_BADARG;
    }
    memcpy(s->multicast, c->in + 4, n * ETH_ALEN);
    s->multicasts = n;
    return OK;
}

static uint16_t chanspec(uint8_t channel)
{
    return (channel > 14 ? 0xd000 : 0x1000) | channel;
}

/* The channels that may be used. The host may ask for those of one kind */
static int var_chanspecs(BCM43455State *s, Call *c)
{
    uint16_t kind = c->in_len >= 2 ? lduw_le_p(c->in) : 0;
    size_t i, n = 0;

    if (c->set) {
        return E_UNSUPPORTED;
    }
    if (c->out_len < 4 + 4 * sizeof(all_channels)) {
        return E_BUFTOOSHORT;
    }
    for (i = 0; i < sizeof(all_channels); i++) {
        uint16_t spec = chanspec(all_channels[i]);

        /* Bandwidth and band must be the same; here all have 20 MHz */
        if (!kind || (kind & 0xf800) == (spec & 0xf800)) {
            stl_le_p(c->out + 4 + 4 * n++, spec);
        }
    }
    stl_le_p(c->out, n);
    return OK;
}

/* Valid (1, 2), 5 GHz (4), shared with radar (8) and so only to listen (32) */
static int var_per_chan_info(BCM43455State *s, Call *c)
{
    uint8_t channel = c->in_len >= 4 ? wlan_get32(c->in) & 0xff : 0;

    if (c->set) {
        return E_UNSUPPORTED;
    }
    if (!memchr(all_channels, channel, sizeof(all_channels))) {
        return E_BADCHAN;
    }
    return answer_int(c, channel < 15 ? 3 :
                         channel < 52 || channel > 144 ? 7 : 47);
}

static int var_chanspec(BCM43455State *s, Call *c)
{
    if (c->set) {
        return s->joined ? E_BADARG : OK;
    }
    return answer_int(c, chanspec(s->joined ? s->joined->channel : 1));
}

/* Bit 0: 20 MHz, 1: 40, 2: 80. The question names the band, 2 is 2.4 GHz */
static int var_bw_cap(BCM43455State *s, Call *c)
{
    return c->set ? E_UNSUPPORTED : answer_int(c, 1);
}

static int var_assoc_info(BCM43455State *s, Call *c)
{
    uint8_t info[8];
    uint8_t elements[512];

    if (c->set) {
        return E_UNSUPPORTED;
    }
    if (!s->joined) {
        return E_NOTASSOCIATED;
    }
    stl_le_p(info, s->wpa_ie->len);
    stl_le_p(info + 4, wlan_ap_elements(s->joined, elements,
                                        sizeof(elements)));
    return answer(c, info, MIN(sizeof(info), c->out_len));
}

static int var_assoc_req(BCM43455State *s, Call *c)
{
    return c->set ? E_UNSUPPORTED : !s->joined ? E_NOTASSOCIATED :
           answer(c, s->wpa_ie->data, s->wpa_ie->len);
}

static int var_assoc_resp(BCM43455State *s, Call *c)
{
    uint8_t elements[512];

    return c->set ? E_UNSUPPORTED : !s->joined ? E_NOTASSOCIATED :
           answer(c, elements, wlan_ap_elements(s->joined, elements,
                                                sizeof(elements)));
}

/* Is this the address of the access point that we have joined? */
static int partner(BCM43455State *s, Call *c)
{
    if (!s->joined) {
        return E_NOTASSOCIATED;
    }
    if (c->in_len < ETH_ALEN) {
        return E_BUFTOOSHORT;
    }
    return memcmp(c->in, s->joined->bssid, ETH_ALEN) ? E_BADADDR : OK;
}

static int var_sta_info(BCM43455State *s, Call *c)
{
    uint8_t p[200] = { 0 };
    int ret = c->set ? E_UNSUPPORTED : partner(s, c);

    if (ret) {
        return ret;
    }
    /* Version 4 of the struct */
    stw_le_p(p, 4);
    stw_le_p(p + 2, sizeof(p));
    stl_le_p(p + 8, 0x401a |                /* WME, associated, counters */
                    (wlan_ap_online(s) ? 0x20 : 0));
    memcpy(p + 16, s->joined->bssid, ETH_ALEN);
    stl_le_p(p + 44, (qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) -
                      s->joined_at) / 1000);
    stl_le_p(p + 52, s->tx_frames);
    stl_le_p(p + 60, s->rx_frames);
    stl_le_p(p + 68, 65000);                    /* kbit/s: MCS 7, 20 MHz */
    stl_le_p(p + 72, 65000);
    stl_le_p(p + 84, s->tx_frames);
    stl_le_p(p + 88, s->rx_frames);
    stq_le_p(p + 96, s->tx_bytes);
    stq_le_p(p + 104, s->rx_bytes);
    p[144] = p[168] = s->joined->signal;        /* the first of 4 antennas */
    p[148] = -92;
    return answer(c, p, MIN(sizeof(p), c->out_len));
}

static const struct {
    const char *name;
    int (*handle)(BCM43455State *s, Call *c);
} variables[] = {
    { "assoc_info",         var_assoc_info },
    { "assoc_req_ies",      var_assoc_req },
    { "assoc_resp_ies",     var_assoc_resp },
    { "bw_cap",             var_bw_cap },
    { "cap",                var_capabilities },
    { "chanspec",           var_chanspec },
    { "chanspecs",          var_chanspecs },
    { "clmload",            var_clmload },
    { "clmload_status",     var_clmload_status },
    { "clmver",             var_clmver },
    { "country",            var_country },
    { "cur_etheraddr",      var_mac },
    { "escan",              var_escan },
    { "event_msgs",         var_event_msgs },
    { "join",               var_join },
    { "mcast_list",         var_mcast_list },
    { "per_chan_info",      var_per_chan_info },
    { "sta_info",           var_sta_info },
    { "ver",                var_version },
    { "wpa_auth",           var_wpa_auth },
    { "wpaie",              var_wpaie },
    { "wsec",               var_wsec },
    { "wsec_key",           var_wsec_key },
};

/*
 * Settings without an effect here: they are kept and can be read again.
 * Only those are in this list that the real firmware is known to have,
 * because one of the two drivers counts on it.
 */
static const struct {
    const char *name;
    uint32_t value;
} settings[] = {
    { "allmulti", 0 },
    { "ampdu_ba_wsize", 64 },
    { "arp_hostip", 0 },
    { "arp_hostip_clear", 0 },
    { "arp_ol", 0 },
    { "arpoe", 0 },
    { "assoc_listen", 0 },
    { "assoc_retry_max", 3 },
    { "auth", 0 },
    { "bcn_timeout", 4 },
    { "btc_mode", 1 },
    { "btc_params", 0 },
    { "bus:txglom", 0 },
    { "bus:txglomalign", 4 },
    { "join_pref", 0 },
    { "mfp", 0 },
    { "mpc", 1 },
    { "nd_hostip", 0 },
    { "nd_hostip_clear", 0 },
    { "ndoe", 0 },
    { "nmode", 1 },
    { "obss_coex", 1 },
    { "pm2_sleep_ret", 200 },
    { "qtxpower", 124 },
    { "roam_off", 0 },
    { "rxchain", 1 },
    { "txbf", 0 },
    { "txstreams", 1 },
    { "vhtmode", 1 },
    { "vndr_ie", 0 },
    { "wme_ac_sta", 0 },
};

static int variable(BCM43455State *s, Call *c)
{
    size_t len = strnlen((const char *)c->in, c->in_len);
    const char *name = (const char *)c->in;
    GByteArray *v;
    size_t i;

    if (len == c->in_len) {
        return E_BADARG;                        /* no end of the name */
    }
    c->in += len + 1;
    c->in_len -= len + 1;
    for (i = 0; i < ARRAY_SIZE(variables); i++) {
        if (!strcmp(variables[i].name, name)) {
            return variables[i].handle(s, c);
        }
    }
    v = g_hash_table_lookup(s->vars, name);
    if (!v) {
        return E_UNSUPPORTED;
    }
    if (!c->set) {
        return answer(c, v->data, MIN(v->len, c->out_len));
    }
    if (c->in_len > 512) {
        return E_BUFTOOLONG;
    }
    g_byte_array_set_size(v, 0);
    g_byte_array_append(v, c->in, c->in_len);
    return OK;
}

/* ------------------------------------------------------------ commands */

/* The numbers are those of the ioctls of Broadcom's driver */
static int run_command(BCM43455State *s, uint32_t cmd, Call *c)
{
    switch (cmd) {
    case 1:                                     /* format of chanspecs */
        return answer_int(c, 2);                /* that of 802.11ac */
    case 2:                                     /* up */
        s->powered = true;
        return OK;
    case 3:                                     /* down */
        leave(s);
        scan_end(s, STATUS_ABORT);
        s->powered = false;
        return OK;
    case 9:                                     /* promiscuous? */
        return answer_int(c, s->promisc);
    case 10: {
        uint32_t on = s->promisc;
        int ret = int_value(c, &on);

        s->promisc = on;
        return ret;
    }
    case 12:                                    /* rate, in 500 kbit/s */
        return s->joined ? answer_int(c, 130) : E_NOTASSOCIATED;
    case 19:                                    /* infrastructure? */
        return answer_int(c, 1);
    case 20:                                    /* there is nothing else here */
        return c->in_len >= 4 && wlan_get32(c->in) == 1 ? OK : E_BADARG;
    case 23:                                    /* BSSID */
        return s->joined ? answer(c, s->joined->bssid, ETH_ALEN) :
                           E_NOTASSOCIATED;
    case 25: {                                  /* SSID */
        uint8_t ssid[36] = { 0 };

        if (s->joined) {
            stl_le_p(ssid, strlen(s->joined->ssid));
            memcpy(ssid + 4, s->joined->ssid, strlen(s->joined->ssid));
        }
        return answer(c, ssid, sizeof(ssid));
    }
    case 26:                                    /* join, the old way */
        if (c->in_len < 36) {
            return E_BUFTOOSHORT;
        }
        return start_join(s, c->in, c->in_len >= 44 ? c->in + 36 : NULL,
                          c->in + 48, c->in_len >= 50 ?
                          2 * MIN(wlan_get32(c->in + 44),
                                  (c->in_len - 48) / 2) : 0);
    case 29:                                    /* channel, target, scan */
        if (c->out_len < 12) {
            return E_BUFTOOSHORT;
        }
        stl_le_p(c->out, s->joined ? s->joined->channel : 1);
        stl_le_p(c->out + 4, s->joined ? s->joined->channel : 1);
        return OK;
    case 49:
        return int_value(c, &s->scan_passively);
    case 185:                                   /* ms on a channel */
        return int_value(c, &s->scan_ms[0]);
    case 187:
        return int_value(c, &s->scan_ms[1]);
    case 258:
        return int_value(c, &s->scan_ms[2]);
    case 50:                                    /* only to stop a scan */
        scan_end(s, STATUS_ABORT);
        return OK;
    case 52:                                    /* disassociate */
        leave(s);
        return OK;
    case 98: {                                  /* what are you? */
        static const uint32_t info[17] = {
            0x14e4, 0x43ab, 0, 6, 54, 0x6e4, 0x14e4, 0x1304, 0, 0, 0, 0x4345,
        };
        uint8_t le[sizeof(info)];
        size_t i;

        for (i = 0; i < ARRAY_SIZE(info); i++) {
            stl_le_p(le + 4 * i, info[i]);
        }
        return answer(c, le, MIN(sizeof(le), c->out_len));
    }
    case 118:                                   /* access point mode */
        return c->in_len >= 4 && wlan_get32(c->in) == 0 ? OK : E_UNSUPPORTED;
    case 121:                                   /* the host trusts the AP */
    case 122:                                   /* or no longer */
        return partner(s, c);
    case 127:                                   /* signal */
        return s->joined ? answer_int(c, s->joined->signal) : E_NOTASSOCIATED;
    case 135:                                   /* noise */
        return answer_int(c, -92);
    case 136: {                                 /* all about the network */
        uint8_t info[600];

        if (!s->joined) {
            return E_NOTASSOCIATED;
        }
        stl_le_p(info, put_bss_info(s->joined, info + 4, sizeof(info) - 4));
        return answer(c, info, MIN(4 + wlan_get32(info), c->out_len));
    }
    case 140: {                                 /* bands: 2.4 and 5 GHz */
        uint8_t bands[12];

        stl_le_p(bands, 2);
        stl_le_p(bands + 4, 2);
        stl_le_p(bands + 8, 1);
        return answer(c, bands, sizeof(bands));
    }
    case 159: {                                 /* partners: only the AP */
        uint8_t list[4 + ETH_ALEN];

        stl_le_p(list, s->joined ? 1 : 0);
        if (s->joined) {
            memcpy(list + 4, s->joined->bssid, ETH_ALEN);
        }
        return answer(c, list, s->joined ? sizeof(list) : 4);
    }
    case 262:
    case 263:
        return variable(s, c);

    /* Settings without an effect here */
    case 55:                                    /* roaming: trigger, delta */
    case 57:
    case 86:                                    /* power saving */
    case 205:                                   /* the band it likes more */
    case 219:                                   /* one long frame at a time */
        return c->set ? OK : answer_int(c, 0);
    default:
        return E_UNSUPPORTED;
    }
}

static void command_from_host(BCM43455State *s, const uint8_t *p, size_t len)
{
    uint32_t cmd, flags;
    GByteArray *packet;
    Call c = { 0 };
    int ret;

    if (len < COMMAND_HEADER) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: a command of %zu bytes\n",
                      len);
        return;
    }
    cmd = wlan_get32(p);
    flags = wlan_get32(p + 8);
    c.set = flags & 2;
    c.in = p + COMMAND_HEADER;
    c.in_len = len - COMMAND_HEADER;
    c.out_len = c.set ? 0 : MIN(wlan_get32(p + 4) & 0xffff, 8192);

    packet = packet_new(CHANNEL_COMMAND, COMMAND_HEADER + c.out_len);
    c.out = packet->data + SDPCM_HEADER + COMMAND_HEADER;
    ret = run_command(s, cmd, &c);
    if (trace_event_get_state_backends(TRACE_BCM43455_COMMAND)) {
        bool named = cmd == 262 || cmd == 263;
        g_autofree char *name = g_strndup(named ? (char *)p + COMMAND_HEADER :
                                          "", len - COMMAND_HEADER);

        trace_bcm43455_command(cmd, c.set ? "set" : "get", name, ret);
    }

    memcpy(packet->data + SDPCM_HEADER, p, COMMAND_HEADER);
    stl_le_p(packet->data + SDPCM_HEADER + 8, flags | (ret ? 1 : 0));
    stl_le_p(packet->data + SDPCM_HEADER + 12, ret);
    packet_send(s, packet);
}

/* -------------------------------------------------------- packets, up */

static void packet_from_host(BCM43455State *s, uint8_t *p, size_t len)
{
    unsigned channel = p[5] & 0xf;
    uint8_t seq = p[4], offset = p[7];

    if (!s->running) {
        return;
    }
    if (offset < SDPCM_HEADER || offset > len) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: a packet of %zu bytes with "
                      "its data at %u\n", len, offset);
        return;
    }
    if (s->rx_seq_known && seq != s->rx_seq) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: packet number %u from the "
                      "host instead of %u\n", seq, s->rx_seq);
    }
    s->rx_seq = seq + 1;
    s->rx_seq_known = true;

    switch (channel) {
    case CHANNEL_COMMAND:
        command_from_host(s, p + offset, len - offset);
        break;
    case CHANNEL_DATA:
        if (!s->window_known || (int8_t)(s->window - seq) <= 0) {
            qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: the host sends packet "
                          "%u, but it has credit only up to %u\n", seq,
                          s->window);
            break;
        }
        frame_from_host(s, p + offset, len - offset);
        break;
    default:
        qemu_log_mask(LOG_UNIMP, "bcm43455: a packet for channel %u\n",
                      channel);
        break;
    }

    tell_window(s);
}

/*
 * The length in front of a packet tells where it ends. The rest of the
 * same command, up to the end of a block, is padding.
 */
void wlan_fw_write(BCM43455State *s, const uint8_t *buf, size_t len)
{
    uint8_t *p = s->from_host.data;

    while (len && !s->from_host.rest_is_padding) {
        size_t have = s->from_host.have;
        size_t size = have < 4 ? 4 : lduw_le_p(p);
        size_t n = MIN(len, size - have);

        memcpy(p + have, buf, n);
        buf += n;
        len -= n;
        s->from_host.have = have + n;
        if (s->from_host.have < size) {
            return;
        }
        if (size > 4) {                         /* complete */
            s->from_host.have = 0;
            s->from_host.rest_is_padding = true;
            packet_from_host(s, p, size);
            return;
        }
        size = lduw_le_p(p);
        if ((size ^ lduw_le_p(p + 2)) != 0xffff || size < SDPCM_HEADER ||
            size > WLAN_PACKET_MAX) {
            qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: a packet starts with "
                          "%08x, that is no length\n", ldl_be_p(p));
            wlan_fw_drop(s, true);
        }
    }
}

/* ------------------------------------------------------- life and death */

static void free_bytes(gpointer p)
{
    g_byte_array_unref(p);
}

void wlan_fw_start(BCM43455State *s)
{
    size_t i;

    memcpy(s->mac, s->conf.macaddr.a, ETH_ALEN);
    for (i = 0; i < ARRAY_SIZE(settings); i++) {
        GByteArray *v = g_byte_array_new();
        uint8_t le[4];

        stl_le_p(le, settings[i].value);
        g_byte_array_append(v, le, sizeof(le));
        g_hash_table_replace(s->vars, (gpointer)settings[i].name, v);
    }
    s->scan_ms[0] = s->scan_ms[1] = 40;
    s->scan_ms[2] = 110;
    s->running = true;
    s->to_host_data = TO_HOST_READY;
    bcm43455_raise(s, SDIO_INT_MAILBOX);
}

void wlan_fw_stop(BCM43455State *s)
{
    if (s->joined) {
        wlan_ap_leave(s);
    }
    timer_del(s->scan_timer);
    timer_del(s->join_timer);
    timer_del(s->beacon_timer);
    timer_del(s->air_timer);
    g_queue_clear_full(&s->to_air, g_free);
    s->joined = NULL;
    s->running = false;
    memset(&s->scan, 0, sizeof(s->scan));
    s->scan_passively = 0;
    memset(&s->join, 0, sizeof(s->join));
    forget_keys(s);

    g_queue_clear_full(&s->to_host, free_bytes);
    s->to_host_pos = 0;
    s->from_host.have = 0;
    s->from_host.rest_is_padding = false;
    s->tx_seq = s->rx_seq = s->window = 0;
    s->rx_seq_known = s->window_known = false;

    g_hash_table_remove_all(s->vars);
    memset(s->event_mask, 0, sizeof(s->event_mask));
    memset(s->country, 0, sizeof(s->country));
    g_byte_array_set_size(s->clm, 0);
    g_byte_array_set_size(s->wpa_ie, 0);
    s->clm_comes = false;
    s->clm_status = 0;
    s->powered = s->promisc = false;
    s->wsec = s->wpa_auth = 0;
    s->multicasts = 0;
    wire_goes_on(s);
}

void wlan_fw_init(BCM43455State *s)
{
    g_queue_init(&s->to_host);
    g_queue_init(&s->to_air);
    s->vars = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, free_bytes);
    s->clm = g_byte_array_new();
    s->wpa_ie = g_byte_array_new();
    s->scan_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, scan_next, s);
    s->join_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, join_now, s);
    s->beacon_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, beacons_lost, s);
    s->air_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, on_air, s);
}

void wlan_fw_finalize(BCM43455State *s)
{
    wlan_fw_stop(s);
    g_hash_table_destroy(s->vars);
    g_byte_array_unref(s->clm);
    g_byte_array_unref(s->wpa_ie);
    timer_free(s->scan_timer);
    timer_free(s->join_timer);
    timer_free(s->beacon_timer);
    timer_free(s->air_timer);
}
