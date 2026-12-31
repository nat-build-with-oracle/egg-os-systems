/*
 * Broadcom BCM43455: the other side of the air
 *
 * One access point with the netdev behind it, and the names of some other
 * networks. Ours has WPA2-PSK with CCMP (or nothing: an open network), and
 * it is strict: it derives the keys from the password, checks the MICs of
 * the 4-way handshake, renews the group key, and lets data pass only if it
 * is encrypted with the right key and has a new packet number. The numbers in
 * the messages are those of IEEE 802.11-2020, 12.7; the times are those of
 * hostapd.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "net/eth.h"
#include "qapi/error.h"
#include "qemu/ctype.h"
#include "qemu/cutils.h"
#include "qemu/guest-random.h"
#include "bcm43455-internal.h"
#include "trace.h"

#define ETH_P_EAPOL         0x888e

/* An EAPOL-Key frame, from the 802.1X header on. Numbers are big endian */
typedef struct QEMU_PACKED EapolKey {
    uint8_t version;
    uint8_t type;
    uint16_t len;                           /* without these first 4 bytes */
    uint8_t descriptor;
    uint16_t info;
    uint16_t key_len;
    uint64_t replay;
    uint8_t nonce[WPA_NONCE_LEN];
    uint8_t iv[16];
    uint8_t rsc[8];                         /* little endian */
    uint8_t reserved[8];
    uint8_t mic[16];
    uint16_t data_len;
    uint8_t data[];
} EapolKey;

#define EAPOL_TYPE_KEY      3
#define DESCRIPTOR_RSN      2

#define INFO_HMAC_SHA1_AES  2
#define INFO_PAIRWISE       (1 << 3)
#define INFO_INSTALL        (1 << 6)
#define INFO_ACK            (1 << 7)
#define INFO_MIC            (1 << 8)
#define INFO_SECURE         (1 << 9)
#define INFO_REQUEST        (1 << 11)
#define INFO_ENCRYPTED      (1 << 12)

/* Reasons to send a station away */
#define REASON_AP_LEAVES    3
#define REASON_4WAY_TIMEOUT 15
#define REASON_GROUP_TIMEOUT 16
#define REASON_IE_DIFFERS   17

/* A message goes out so often. The first wait is short, as in hostapd */
#define TRIES               4
#define FIRST_WAIT          100
#define FIRST_WAIT_GROUP    500
#define NEXT_WAIT           1000

/* The longest frame that a wire takes: with a VLAN tag */
#define WIRE_MAX            (ETH_HLEN + 4 + 1500)

/* WPA2: group and pairwise cipher CCMP, key management PSK */
static const uint8_t rsn_element[] = {
    0x30, 20, 1, 0,
    0x00, 0x0f, 0xac, 4,
    1, 0, 0x00, 0x0f, 0xac, 4,
    1, 0, 0x00, 0x0f, 0xac, 2,
    0, 0,
};

/* -------------------------------------------------------- the networks */

size_t wlan_ap_elements(const WlanNetwork *n, uint8_t *to, size_t size)
{
    bool ghz5 = n->channel > 14;
    uint8_t *p = to;

    assert(size >= 200);
#define PUT(...) do {                                               \
        static const uint8_t bytes[] = { __VA_ARGS__ };             \
        memcpy(p, bytes, sizeof(bytes));                            \
        p += sizeof(bytes);                                         \
    } while (0)

    *p++ = 0;                                                   /* SSID */
    *p++ = strlen(n->ssid);
    memcpy(p, n->ssid, strlen(n->ssid));
    p += strlen(n->ssid);
    if (ghz5) {
        PUT(1, 8, 0x8c, 0x12, 0x98, 0x24, 0xb0, 0x48, 0x60, 0x6c);  /* rates */
    } else {
        PUT(1, 8, 0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24);
        PUT(3, 1);                                              /* channel */
        *p++ = n->channel;
    }
    PUT(5, 4, 0, 1, 0, 0);                                      /* TIM */
    if (!ghz5) {
        PUT(42, 1, 0);                                          /* ERP */
        PUT(50, 4, 0x30, 0x48, 0x60, 0x6c);                     /* rates */
    }
    if (n->wpa2) {
        memcpy(p, rsn_element, sizeof(rsn_element));
        p += sizeof(rsn_element);
    }
    PUT(45, 26);                                                /* 802.11n */
    memset(p, 0, 26);
    p[0] = 0x20;                                                /* short GI */
    p[3] = 0xff;                                                /* MCS 0-7 */
    p += 26;
    PUT(61, 22);
    memset(p, 0, 22);
    p[0] = n->channel;
    p += 22;
    PUT(0xdd, 24, 0x00, 0x50, 0xf2, 2, 1, 1, 0, 0,              /* WMM */
        0x03, 0xa4, 0, 0, 0x27, 0xa4, 0, 0, 0x42, 0x43, 0x5e, 0,
        0x62, 0x32, 0x2f, 0);
#undef PUT
    return p - to;
}

static bool passphrase_is_good(const char *p, Error **errp)
{
    size_t len = strlen(p), i;

    for (i = 0; i < len; i++) {
        if (!qemu_isprint(p[i])) {
            error_setg(errp, "passphrase: only printable ASCII is allowed");
            return false;
        }
    }
    if (len && (len < 8 || len > 63)) {
        error_setg(errp, "passphrase: 8 to 63 characters, or none");
        return false;
    }
    return true;
}

static bool ssid_is_good(const char *ssid, Error **errp)
{
    if (!*ssid || strlen(ssid) > WLAN_SSID_MAX) {
        error_setg(errp, "ssid: 1 to %d bytes", WLAN_SSID_MAX);
        return false;
    }
    return true;
}

/* name:channel:signal. They have a password that nobody knows */
static bool parse_neighbour(const char *text, int number, WlanNetwork *n,
                            Error **errp)
{
    g_autofree char *name = g_strdup(text);
    char *signal = strrchr(name, ':'), *channel;
    int value[2] = { 0 };

    if (signal) {
        *signal++ = 0;
    }
    channel = strrchr(name, ':');
    if (channel) {
        *channel++ = 0;
    }
    if (!channel || qemu_strtoi(channel, NULL, 10, &value[0]) ||
        qemu_strtoi(signal, NULL, 10, &value[1]) ||
        value[0] < 1 || value[0] > 165 || value[1] < -100 || value[1] > 0) {
        error_setg(errp, "neighbours: '%s' is not name:channel:signal", text);
        return false;
    }
    if (!ssid_is_good(name, errp)) {
        return false;
    }
    memset(n, 0, sizeof(*n));
    strcpy(n->ssid, name);
    n->channel = value[0];
    n->signal = value[1];
    n->wpa2 = true;
    memcpy(n->bssid, "\x00\x00\x5e\x00\x53", 5);
    n->bssid[5] = 0xb0 + number;
    qemu_guest_getrandom_nofail(n->pmk, sizeof(n->pmk));
    return true;
}

static void new_group_key(BCM43455State *s, int index)
{
    qemu_guest_getrandom_nofail(s->ap.gtk[index], WPA_KEY_LEN);
    s->ap.gtk_pn[index] = 0;
}

static void send_away(BCM43455State *s, uint16_t reason);

bool wlan_ap_configure(BCM43455State *s, Error **errp)
{
    g_auto(GStrv) names = g_strsplit(s->neighbours, ",", 0);
    WlanNetwork network[WLAN_NETWORKS] = { 0 }, *own = &network[0];
    bool other;
    int n = 1, i;

    if (!ssid_is_good(s->ssid, errp) ||
        !passphrase_is_good(s->passphrase, errp)) {
        return false;
    }
    strcpy(own->ssid, s->ssid);
    memcpy(own->bssid, s->bssid, ETH_ALEN);
    own->channel = s->channel;
    own->signal = s->signal;
    own->wpa2 = *s->passphrase != 0;
    if (own->wpa2) {
        wpa_pmk(s->passphrase, s->ssid, own->pmk);
    }
    for (i = 0; names[i]; i++) {
        if (!*g_strstrip(names[i])) {
            continue;
        }
        if (n == WLAN_NETWORKS) {
            error_setg(errp, "neighbours: %d at most", WLAN_NETWORKS - 1);
            return false;
        }
        if (!parse_neighbour(names[i], n, &network[n], errp)) {
            return false;
        }
        n++;
    }

    /*
     * An access point starts again when its network becomes another one, and
     * tells that its station, if this can still hear it. One that comes back
     * sends everybody away who thinks that he is still joined.
     */
    other = strcmp(own->ssid, s->network[0].ssid) ||
            memcmp(own->bssid, s->network[0].bssid, ETH_ALEN) ||
            memcmp(own->pmk, s->network[0].pmk, WPA_PMK_LEN) ||
            own->channel != s->network[0].channel;
    if (s->joined && s->joined != &s->network[0]) {
        send_away(s, REASON_AP_LEAVES);     /* a neighbour: they all change */
    } else if (s->joined && !s->up) {
        wlan_ap_leave(s);
    } else if (s->joined && (other || s->ap.phase == AP_ALONE)) {
        send_away(s, REASON_AP_LEAVES);
    }
    memcpy(s->network, network, sizeof(network));
    s->networks = n;
    if (other) {
        new_group_key(s, s->ap.gtk_now);
    }
    trace_bcm43455_network(own->ssid, own->channel, s->up, own->wpa2, n - 1);
    wlan_fw_air_changed(s);
    return true;
}

/* ----------------------------------------------------- to the station */

static void ap_wait(BCM43455State *s, int ms)
{
    timer_mod(s->ap.timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + ms);
}

/* From here on the station is nobody. It hears why */
static void send_away(BCM43455State *s, uint16_t reason)
{
    trace_bcm43455_deauth(reason);
    wlan_ap_leave(s);
    wlan_fw_deauthenticated(s, reason);
}

static bool can_hear(BCM43455State *s)
{
    return s->joined && (s->joined != &s->network[0] || s->up);
}

static void send_sealed(BCM43455State *s, const uint8_t *frame, size_t len)
{
    WlanSeal seal;

    if (is_multicast_ether_addr(frame)) {
        seal.group = s->ap.gtk_now + 1;
        seal.tk = s->ap.gtk[s->ap.gtk_now];
        seal.pn = ++s->ap.gtk_pn[s->ap.gtk_now];
    } else {
        seal.group = 0;
        seal.tk = s->ap.ptk.tk;
        seal.pn = ++s->ap.pn;
    }
    wlan_fw_from_air(s, frame, len, &seal);
}

/* The group key travels in an element ("KDE"), wrapped with the KEK */
static size_t put_group_key(BCM43455State *s, uint8_t *p, int index)
{
    memcpy(p, "\xdd\x16\x00\x0f\xac\x01", 6);
    p[6] = index + 1;                       /* not for sending: bit 2 is 0 */
    p[7] = 0;
    memcpy(p + 8, s->ap.gtk[index], WPA_KEY_LEN);
    return 8 + WPA_KEY_LEN;
}

static void send_key_message(BCM43455State *s, uint16_t info,
                             const uint8_t *data, size_t data_len, int gtk)
{
    uint8_t frame[ETH_HLEN + sizeof(EapolKey) + 128] = { 0 };
    EapolKey *k = (EapolKey *)(frame + ETH_HLEN);
    size_t len = sizeof(*k);
    uint8_t plain[120] = { 0 };

    memcpy(frame, s->ap.station, ETH_ALEN);
    memcpy(frame + ETH_ALEN, s->joined->bssid, ETH_ALEN);
    stw_be_p(frame + 12, ETH_P_EAPOL);

    k->version = 2;
    k->type = EAPOL_TYPE_KEY;
    k->descriptor = DESCRIPTOR_RSN;
    k->info = cpu_to_be16(info | INFO_HMAC_SHA1_AES);
    k->replay = cpu_to_be64(++s->ap.replay);
    if (info & INFO_PAIRWISE) {
        k->key_len = cpu_to_be16(WPA_KEY_LEN);
        memcpy(k->nonce, s->ap.anonce, WPA_NONCE_LEN);
    }
    if (info & INFO_ENCRYPTED) {
        /* Padding: one 0xdd, then zeros, up to a multiple of 8 */
        assert(data_len < sizeof(plain) - 8);
        memcpy(plain, data, data_len);
        if (data_len % 8) {
            plain[data_len] = 0xdd;
            data_len = ROUND_UP(data_len, 8);
        }
        wpa_key_wrap(s->ap.ptk.kek, plain, data_len, k->data);
        data_len += 8;
        k->data_len = cpu_to_be16(data_len);
        stq_le_p(k->rsc, s->ap.gtk_pn[gtk]);
        len += data_len;
    }
    k->len = cpu_to_be16(len - 4);
    if (info & INFO_MIC) {
        uint8_t mac[WPA_SHA1_LEN];

        wpa_hmac_sha1(s->ap.ptk.kck, WPA_KEY_LEN, k, len, mac);
        memcpy(k->mic, mac, sizeof(k->mic));
    }
    if (s->ap.ptk_used) {
        send_sealed(s, frame, ETH_HLEN + len);
    } else {
        wlan_fw_from_air(s, frame, ETH_HLEN + len, NULL);
    }
}

/* Sends what this phase of the handshake needs, for the first time or again */
static void send_current(BCM43455State *s)
{
    uint8_t data[sizeof(rsn_element) + 32];
    int next = !s->ap.gtk_now;
    size_t len;

    s->ap.tries++;
    trace_bcm43455_handshake(s->ap.phase == AP_MESSAGE_2 ? "1 of 4 sent" :
                             s->ap.phase == AP_MESSAGE_4 ? "3 of 4 sent" :
                             "1 of 2 sent", s->ap.tries);
    switch (s->ap.phase) {
    case AP_MESSAGE_2:
        send_key_message(s, INFO_PAIRWISE | INFO_ACK, NULL, 0, 0);
        break;
    case AP_MESSAGE_4:
        memcpy(data, rsn_element, sizeof(rsn_element));
        len = sizeof(rsn_element);
        len += put_group_key(s, data + len, s->ap.gtk_now);
        send_key_message(s, INFO_PAIRWISE | INFO_INSTALL | INFO_ACK |
                         INFO_MIC | INFO_SECURE | INFO_ENCRYPTED, data, len,
                         s->ap.gtk_now);
        break;
    case AP_GROUP_2:
        len = put_group_key(s, data, next);
        send_key_message(s, INFO_ACK | INFO_MIC | INFO_SECURE |
                         INFO_ENCRYPTED, data, len, next);
        break;
    default:
        return;
    }
    ap_wait(s, s->ap.tries > 1 ? NEXT_WAIT :
               s->ap.phase == AP_GROUP_2 ? FIRST_WAIT_GROUP : FIRST_WAIT);
}

static void enter(BCM43455State *s, ApPhase phase)
{
    s->ap.phase = phase;
    s->ap.tries = 0;
    s->ap.first_replay = s->ap.replay + 1;
    timer_del(s->ap.timer);
}

/* No answer until now */
static void ap_timeout(void *opaque)
{
    BCM43455State *s = opaque;

    if (!can_hear(s)) {
        s->ap.phase = AP_ALONE;
        return;
    }
    if (s->ap.tries < TRIES) {
        send_current(s);
        return;
    }
    switch (s->ap.phase) {
    case AP_MESSAGE_2:
        if (s->ap.bad_mic) {
            bcm43455_refuse(s, "wrong password: message 2 of the handshake "
                            "is signed with another key");
        } else {
            bcm43455_refuse(s, "the station does not answer to message 1 of "
                            "the handshake");
        }
        send_away(s, REASON_4WAY_TIMEOUT);
        break;
    case AP_MESSAGE_4:
        bcm43455_refuse(s, "the station does not answer to message 3 of the "
                        "handshake");
        send_away(s, REASON_4WAY_TIMEOUT);
        break;
    case AP_GROUP_2:
        bcm43455_refuse(s, "the station does not take the new group key");
        send_away(s, REASON_GROUP_TIMEOUT);
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------- from the station */

/* Has a list of suites in an RSN element this one, and only this one? */
static bool only_suite(const uint8_t **p, const uint8_t *end, uint8_t type)
{
    const uint8_t suite[] = { 0x00, 0x0f, 0xac, type };
    bool ok = end - *p >= 6 && lduw_le_p(*p) == 1 && !memcmp(*p + 2, suite, 4);

    *p += 6;
    return ok;
}

static const char *what_is_wrong_with(const uint8_t *ie, size_t len)
{
    const uint8_t *p, *end;

    if (len < 8 || ie[0] != 0x30 || lduw_le_p(ie + 2) != 1) {
        return "no WPA2 in the request of the station";
    }
    p = ie + 8;
    end = ie + len;
    if (memcmp(ie + 4, "\x00\x0f\xac\x04", 4)) {
        return "the station wants another group cipher than CCMP";
    }
    if (!only_suite(&p, end, 4)) {
        return "the station wants another pairwise cipher than CCMP";
    }
    if (!only_suite(&p, end, 2)) {
        return "the station wants another key management than PSK";
    }
    return NULL;
}

bool wlan_ap_associate(BCM43455State *s, const WlanNetwork *n)
{
    const uint8_t *ie = s->wpa_ie->data;
    size_t len = s->wpa_ie->len;
    const char *wrong = NULL;

    if (n->wpa2) {
        /* The host tells the chip the same as the access point: AES, PSK */
        wrong = !(s->wsec & 4) ? "the station's cipher (wsec) is not CCMP" :
                !(s->wpa_auth & 0x80) ? "the station's key management "
                "(wpa_auth) is not WPA2-PSK" : what_is_wrong_with(ie, len);
    } else if (s->wsec & 7) {
        wrong = "the network is open, but the station wants encryption";
    }
    if (len > sizeof(s->ap.rsn_ie)) {
        wrong = "the station's elements are too long";
    }
    if (wrong) {
        bcm43455_refuse(s, "%s", wrong);
        return false;
    }
    if (len) {
        memcpy(s->ap.rsn_ie, ie, len);
    }
    s->ap.rsn_len = len;
    memcpy(s->ap.station, s->mac, ETH_ALEN);
    s->ap.wpa2 = n->wpa2;
    s->ap.ptk_used = false;
    s->ap.bad_mic = false;
    s->ap.pn = s->ap.rx_pn = 0;
    s->ap.replay = 0;
    memset(&s->ap.ptk, 0, sizeof(s->ap.ptk));
    if (n->wpa2) {
        qemu_guest_getrandom_nofail(s->ap.anonce, WPA_NONCE_LEN);
        enter(s, AP_MESSAGE_2);
        ap_wait(s, 10);
    } else {
        enter(s, AP_OPEN);
        g_clear_pointer(&s->refused, g_free);
    }
    return true;
}

void wlan_ap_leave(BCM43455State *s)
{
    s->ap.phase = AP_ALONE;
    timer_del(s->ap.timer);
}

static bool mic_is_good(const WpaPtk *ptk, const EapolKey *k, size_t len)
{
    g_autofree EapolKey *copy = g_memdup2(k, len);
    uint8_t mac[WPA_SHA1_LEN];

    memset(copy->mic, 0, sizeof(copy->mic));
    wpa_hmac_sha1(ptk->kck, WPA_KEY_LEN, copy, len, mac);
    return !memcmp(mac, k->mic, sizeof(k->mic));
}

/* Message 2 of 4: only who knows the password can sign it */
static void message_2(BCM43455State *s, const EapolKey *k, size_t len)
{
    size_t data_len = be16_to_cpu(k->data_len);
    WpaPtk ptk;

    wpa_ptk(s->joined->pmk, s->joined->bssid, s->ap.station, s->ap.anonce,
            k->nonce, &ptk);
    if (!mic_is_good(&ptk, k, len)) {
        trace_bcm43455_handshake("2 of 4 has a wrong MIC", s->ap.tries);
        s->ap.bad_mic = true;
        return;
    }
    trace_bcm43455_handshake("2 of 4 is right", s->ap.tries);
    if (data_len != s->ap.rsn_len ||
        memcmp(k->data, s->ap.rsn_ie, data_len)) {
        bcm43455_refuse(s, "message 2 of the handshake has another RSN "
                        "element than the association request");
        send_away(s, REASON_IE_DIFFERS);
        return;
    }
    s->ap.ptk = ptk;
    s->ap.bad_mic = false;
    enter(s, AP_MESSAGE_4);
    send_current(s);
}

static void eapol_from_station(BCM43455State *s, const uint8_t *frame,
                               size_t len)
{
    const EapolKey *k = (const EapolKey *)(frame + ETH_HLEN);
    uint16_t info;
    uint64_t replay;

    len -= ETH_HLEN;
    if (len < sizeof(*k) || k->type != EAPOL_TYPE_KEY ||
        be16_to_cpu(k->len) + 4u > len ||
        k->descriptor != DESCRIPTOR_RSN ||
        be16_to_cpu(k->data_len) > len - sizeof(*k)) {
        trace_bcm43455_drop("to the AP: no EAPOL-Key frame", 0, len);
        return;
    }
    len = be16_to_cpu(k->len) + 4;
    info = be16_to_cpu(k->info);
    replay = be64_to_cpu(k->replay);
    if ((info & 7) != INFO_HMAC_SHA1_AES || (info & INFO_ACK) ||
        (info & INFO_REQUEST) || !(info & INFO_MIC) || len < sizeof(*k) ||
        replay < s->ap.first_replay || replay > s->ap.replay) {
        trace_bcm43455_drop("to the AP: not the message it waits for", info,
                            len);
        return;
    }
    if (s->ap.phase == AP_MESSAGE_2 && (info & INFO_PAIRWISE) &&
        !(info & INFO_SECURE)) {
        message_2(s, k, len);
        return;
    }
    if (!mic_is_good(&s->ap.ptk, k, len) || !(info & INFO_SECURE)) {
        trace_bcm43455_drop("to the AP: a wrong MIC", info, len);
        return;
    }
    if (s->ap.phase == AP_MESSAGE_4 && (info & INFO_PAIRWISE)) {
        trace_bcm43455_handshake("4 of 4 is right", s->ap.tries);
        s->ap.ptk_used = true;
        enter(s, AP_OPEN);
        g_clear_pointer(&s->refused, g_free);
    } else if (s->ap.phase == AP_GROUP_2 && !(info & INFO_PAIRWISE)) {
        trace_bcm43455_handshake("2 of 2 is right", s->ap.tries);
        s->ap.gtk_now = !s->ap.gtk_now;
        enter(s, AP_OPEN);
    }
}

void wlan_ap_from_air(BCM43455State *s, const uint8_t *frame, size_t len,
                      const WlanSeal *seal)
{
    bool eapol = lduw_be_p(frame + 12) == ETH_P_EAPOL;

    if (!can_hear(s) || s->ap.phase == AP_ALONE ||
        memcmp(frame + ETH_ALEN, s->ap.station, ETH_ALEN)) {
        trace_bcm43455_drop("to the AP: it does not know this station", 0,
                            len);
        return;
    }
    if (seal && (!s->ap.ptk_used ||
                 memcmp(seal->tk, s->ap.ptk.tk, WPA_KEY_LEN))) {
        trace_bcm43455_drop("to the AP: encrypted with another key", 0, len);
        return;
    }
    if (seal) {
        /* It starts again at 1 when the host puts the same key in once more */
        if (seal->pn <= s->ap.rx_pn) {
            trace_bcm43455_drop("to the AP: an old packet number", 0, len);
            return;
        }
        s->ap.rx_pn = seal->pn;
    }
    if (eapol && s->ap.wpa2) {
        eapol_from_station(s, frame, len);
        return;
    }
    if (s->ap.phase < AP_OPEN || (s->ap.wpa2 && !seal)) {
        trace_bcm43455_drop("to the AP: not encrypted, or too early", 0, len);
        return;
    }
    if (s->joined != &s->network[0]) {
        return;
    }
    if (len > WIRE_MAX) {
        trace_bcm43455_drop("to the wire: too long", 0, len);
        return;
    }
    s->tx_frames++;
    s->tx_bytes += len;
    qemu_send_packet(qemu_get_queue(s->nic), frame, len);
}

/* ----------------------------------------------------- from the wire */

void wlan_ap_from_wire(BCM43455State *s, const uint8_t *frame, size_t len)
{
    if (!can_hear(s) || s->ap.phase < AP_OPEN ||
        s->joined != &s->network[0] ||
        (!is_multicast_ether_addr(frame) &&
         memcmp(frame, s->ap.station, ETH_ALEN)) ||
        !memcmp(frame + ETH_ALEN, s->ap.station, ETH_ALEN)) {
        return;
    }
    if (len > WIRE_MAX) {
        trace_bcm43455_drop("from the wire: too long", 0, len);
        return;
    }
    if (s->ap.wpa2) {
        send_sealed(s, frame, len);
    } else {
        wlan_fw_from_air(s, frame, len, NULL);
    }
}

/* Is everything as it should be, the keys in the chip among it? */
bool wlan_ap_online(const BCM43455State *s)
{
    const WlanKey *group = &s->group_key[s->ap.gtk_now + 1];

    if (s->ap.phase < AP_OPEN || !s->up) {
        return false;
    }
    return !s->ap.wpa2 ||
           (s->pair_key.valid && group->valid &&
            !memcmp(s->pair_key.tk, s->ap.ptk.tk, WPA_KEY_LEN) &&
            !memcmp(group->tk, s->ap.gtk[s->ap.gtk_now], WPA_KEY_LEN));
}

/* ------------------------------------------------------- the group key */

static void rekey_later(BCM43455State *s)
{
    if (s->rekey) {
        timer_mod(s->ap.rekey_timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) +
                  1000 * (int64_t)s->rekey);
    } else {
        timer_del(s->ap.rekey_timer);
    }
}

static void rekey_now(void *opaque)
{
    BCM43455State *s = opaque;

    if (s->ap.phase == AP_OPEN && s->ap.wpa2 && can_hear(s)) {
        new_group_key(s, !s->ap.gtk_now);
        enter(s, AP_GROUP_2);
        send_current(s);
    } else if (s->ap.phase == AP_ALONE) {
        new_group_key(s, s->ap.gtk_now);
    }
    rekey_later(s);
}

void wlan_ap_rekey_changed(BCM43455State *s)
{
    rekey_later(s);
}

/* ------------------------------------------------------- life and death */

void wlan_ap_reset(BCM43455State *s)
{
    s->ap.phase = AP_ALONE;
    timer_del(s->ap.timer);
    rekey_later(s);
}

void wlan_ap_init(BCM43455State *s)
{
    s->ap.timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, ap_timeout, s);
    s->ap.rekey_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, rekey_now, s);
}

void wlan_ap_finalize(BCM43455State *s)
{
    timer_free(s->ap.timer);
    timer_free(s->ap.rekey_timer);
}
