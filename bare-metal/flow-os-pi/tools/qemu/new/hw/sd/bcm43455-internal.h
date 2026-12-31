/*
 * Emulated BCM43455: what its three parts know of each other
 *
 *   bcm43455.c           the chip: SDIO card, backplane, memory, properties
 *   bcm43455-firmware.c  what the firmware does with it: packets, commands,
 *                        events, scan, join
 *   bcm43455-ap.c        the other side of the air: networks, the access
 *                        point, the keys
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_SD_BCM43455_INTERNAL_H
#define HW_SD_BCM43455_INTERNAL_H

#include "hw/core/qdev.h"
#include "hw/sd/bcm43455.h"
#include "hw/sd/sd.h"
#include "net/net.h"
#include "qemu/timer.h"
#include "qemu/bswap.h"
#include "bcm43455-wpa.h"

#define BCM43455_RAM_BASE   0x198000
#define BCM43455_RAM_SIZE   0xc8000
#define BCM43455_CORES      4

/* Bits of the SDIO core's interrupt status */
#define SDIO_INT_FC_STATE   (1u << 4)
#define SDIO_INT_FC_CHANGE  (1u << 5)
#define SDIO_INT_FRAME      (1u << 6)       /* a packet for the host */
#define SDIO_INT_MAILBOX    (1u << 7)       /* a message for the host */

/* The longest packet of the host: a command with 8 KB of data */
#define WLAN_PACKET_MAX     8400
#define WLAN_SSID_MAX       32
#define WLAN_NETWORKS       17              /* the access point, 16 others */

#define WLAN_GROUP_KEYS     4

/* ldl_le_p() gives a signed number, and that goes wrong in comparisons */
static inline uint32_t wlan_get32(const void *p)
{
    return ldl_le_p(p);
}

/*
 * An encrypted frame does not have to be encrypted here: whoever has the
 * same key can read it and nobody else can. So a frame travels with the key
 * that it would be encrypted with, and with its CCMP packet number.
 */
typedef struct WlanSeal {
    const uint8_t *tk;
    uint64_t pn;
    int group;                              /* key index, 0: pairwise */
} WlanSeal;

/* A frame of the host that waits until the air is free */
typedef struct WlanWaiting {
    bool sealed;
    uint8_t tk[WPA_KEY_LEN];
    uint64_t pn;
    size_t len;
    uint8_t frame[];
} WlanWaiting;

typedef struct WlanKey {
    bool valid;
    uint8_t tk[WPA_KEY_LEN];
    uint64_t pn;                            /* the last one seen or used */
} WlanKey;

/* What the host loads into the chip */
typedef enum WlanPart {
    WLAN_FIRMWARE,
    WLAN_SETTINGS,                          /* of the board, "NVRAM" */
    WLAN_CLM,                               /* channels for each country */
    WLAN_PARTS,
} WlanPart;

/* The name that a host asks for: any bytes, also zeros */
typedef struct WlanName {
    uint8_t len;
    char text[WLAN_SSID_MAX + 1];
} WlanName;

typedef struct WlanNetwork {
    char ssid[WLAN_SSID_MAX + 1];
    uint8_t bssid[ETH_ALEN];
    uint8_t channel;
    int8_t signal;                          /* dBm */
    bool wpa2;
    uint8_t pmk[WPA_PMK_LEN];
} WlanNetwork;

/* What the access point thinks of the station */
typedef enum ApPhase {
    AP_ALONE,                               /* there is none */
    AP_MESSAGE_2,                           /* waits for this message */
    AP_MESSAGE_4,
    AP_OPEN,                                /* data may flow */
    AP_GROUP_2,                             /* the same, with a new key sent */
} ApPhase;

struct BCM43455State {
    DeviceState parent_obj;

    /* Set from outside */
    NICConf conf;
    char *ssid;
    char *passphrase;
    char *neighbours;
    uint8_t bssid[ETH_ALEN];
    uint8_t channel;
    int8_t signal;
    bool up;
    bool hidden;                            /* beacons without the name */
    char *stuck;                            /* what never comes: a test */
    bool keeps_power;                       /* a restart does not reset it */
    bool was_reset;
    char *want[WLAN_PARTS];                 /* SHA-256; NULL: any will do */
    char *unknown_countries;
    uint32_t rekey;                         /* seconds */
    uint32_t rate;                          /* Mbit/s, 0: no limit */
    uint32_t noise;                         /* of 1000 commands so many */

    NICState *nic;
    uint64_t tx_frames;
    uint64_t rx_frames;
    uint64_t tx_bytes;
    uint64_t rx_bytes;
    char *refused;                          /* why the last join failed */
    char *fault;                            /* why the firmware does not run */

    /* SDIO card */
    uint16_t rca;
    bool selected;
    uint8_t cccr[0x100];
    uint16_t blksize[4];
    struct {
        bool active;
        bool write;
        bool increment;
        uint8_t fn;
        uint32_t addr;
        uint32_t left;
    } xfer;
    bool irq;

    /* Function 1 and what is behind it */
    uint8_t misc[0x20];                     /* 0x10000 to 0x1001f */
    uint32_t cc[0x400];                     /* registers of ChipCommon */
    struct {
        uint32_t ioctrl;
        uint32_t resetctrl;
    } wrap[BCM43455_CORES];
    bool arm_on;                            /* clocked and not halted */
    uint32_t arm_bank;
    uint32_t intstatus;
    uint32_t hostintmask;
    uint32_t to_sb_data;
    uint32_t to_host_data;
    uint8_t *ram;
    size_t image_len;                       /* written without a gap */
    char *arrived[WLAN_PARTS];              /* name:bytes:SHA-256 */
    uint32_t reset_vector;                  /* the word at address 0 */

    /* Function 2: packets on their way */
    struct {
        uint8_t data[WLAN_PACKET_MAX];
        size_t have;
        bool rest_is_padding;
    } from_host;
    bool wire_waits;                        /* too much is in to_host */
    GQueue to_host;                         /* of GByteArray */
    size_t to_host_pos;                     /* read of the first one */
    GQueue to_air;                          /* of WlanWaiting */
    int64_t on_air_until;                   /* the first one, ns */
    QEMUTimer *air_timer;

    /* Firmware */
    bool running;
    uint8_t mac[ETH_ALEN];
    uint8_t tx_seq;                         /* of the next packet to the host */
    uint8_t rx_seq;                         /* expected from the host */
    bool rx_seq_known;
    uint8_t window;                         /* the last one told to the host */
    bool window_known;
    GHashTable *vars;                       /* settings: name to GByteArray */
    uint8_t event_mask[32];
    GByteArray *clm;
    bool clm_comes;                         /* the first piece was there */
    uint32_t clm_status;
    uint8_t country[12];
    bool powered;                           /* command UP */
    bool promisc;
    GByteArray *wpa_ie;                     /* for the association request */
    uint32_t wsec;
    uint32_t wpa_auth;
    WlanKey pair_key;
    uint64_t tx_pn;
    WlanKey group_key[WLAN_GROUP_KEYS];
    uint8_t multicast[32][ETH_ALEN];
    int multicasts;

    QEMUTimer *scan_timer;
    struct {
        bool active;
        uint16_t id;
        uint8_t channel[256];
        int channels;
        int next;
        WlanName name[16];
        int names;                          /* 0: any */
        bool passive;                       /* only listens */
        uint32_t ms[2];                     /* on a channel: asks, listens */
    } scan;
    uint32_t scan_passively;                /* the settings for all scans */
    uint32_t scan_ms[3];                    /* joined, not joined, listens */

    QEMUTimer *join_timer;
    struct {
        WlanName name;
        bool has_bssid;                     /* or any that has this name */
        uint8_t bssid[ETH_ALEN];
        uint8_t channel[256];
        int channels;                       /* 0: any */
    } join;
    const WlanNetwork *joined;              /* NULL: none */
    int64_t joined_at;                      /* ms */
    QEMUTimer *beacon_timer;                /* the network is gone */

    /* The air and the access point */
    WlanNetwork network[WLAN_NETWORKS];     /* the first one is ours */
    int networks;
    struct {
        ApPhase phase;
        bool wpa2;
        uint8_t station[ETH_ALEN];
        uint8_t rsn_ie[64];                 /* of the association request */
        size_t rsn_len;
        uint8_t anonce[WPA_NONCE_LEN];
        WpaPtk ptk;
        bool ptk_used;
        bool bad_mic;
        uint64_t pn;                        /* for the pairwise key */
        uint64_t rx_pn;                     /* the station's last one with it */
        uint64_t replay;                    /* counter of the last message */
        uint64_t first_replay;              /* and when it went out first */
        int tries;                          /* of the message on its way */
        uint8_t gtk[2][WPA_KEY_LEN];        /* key index 1 and 2 */
        uint64_t gtk_pn[2];
        int gtk_now;                        /* index into them */
        QEMUTimer *timer;
        QEMUTimer *rekey_timer;
    } ap;
};

/* bcm43455.c */
void bcm43455_update_irq(BCM43455State *s);
void bcm43455_raise(BCM43455State *s, uint32_t bits);
void G_GNUC_PRINTF(2, 3) bcm43455_fault(BCM43455State *s, const char *fmt, ...);
void G_GNUC_PRINTF(2, 3) bcm43455_refuse(BCM43455State *s,
                                         const char *fmt, ...);
/* A part is complete. False: it is not the one that is wanted */
bool bcm43455_arrived(BCM43455State *s, WlanPart part, const void *data,
                      size_t len);

/* bcm43455-firmware.c */
void wlan_fw_init(BCM43455State *s);
void wlan_fw_finalize(BCM43455State *s);
void wlan_fw_start(BCM43455State *s);
void wlan_fw_stop(BCM43455State *s);
/* A read or write command for packets begins; its data; a read has ended */
void wlan_fw_begin(BCM43455State *s, bool write);
void wlan_fw_write(BCM43455State *s, const uint8_t *buf, size_t len);
void wlan_fw_read(BCM43455State *s, uint8_t *buf, size_t len);
void wlan_fw_read_end(BCM43455State *s);
size_t wlan_fw_left(BCM43455State *s);
void wlan_fw_drop(BCM43455State *s, bool write);
/* A frame arrives from the air; false: this station cannot read it */
bool wlan_fw_from_air(BCM43455State *s, const uint8_t *frame, size_t len,
                      const WlanSeal *seal);
/* The access point has sent the station away */
void wlan_fw_deauthenticated(BCM43455State *s, uint16_t reason);
/* What is on the air has changed: is our network still there? */
void wlan_fw_air_changed(BCM43455State *s);
bool wlan_fw_can_receive(BCM43455State *s);

/* bcm43455-ap.c */
void wlan_ap_init(BCM43455State *s);
void wlan_ap_finalize(BCM43455State *s);
void wlan_ap_reset(BCM43455State *s);
/* The properties have changed, or are there for the first time */
bool wlan_ap_configure(BCM43455State *s, Error **errp);
/* Elements of beacons and responses, for a scan result. Returns their size */
size_t wlan_ap_elements(const WlanNetwork *n, uint8_t *to, size_t size);
/* An association request. False: refused, and the reason is noted */
bool wlan_ap_associate(BCM43455State *s, const WlanNetwork *n);
void wlan_ap_leave(BCM43455State *s);
void wlan_ap_from_air(BCM43455State *s, const uint8_t *frame, size_t len,
                      const WlanSeal *seal);
/* A frame from the wire behind the access point */
void wlan_ap_from_wire(BCM43455State *s, const uint8_t *frame, size_t len);
bool wlan_ap_online(const BCM43455State *s);
void wlan_ap_rekey_changed(BCM43455State *s);

#endif
