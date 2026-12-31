/*
 * Key functions of IEEE 802.11 (WPA2-PSK) for the emulated BCM43455
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_SD_BCM43455_WPA_H
#define HW_SD_BCM43455_WPA_H

#define WPA_SHA1_LEN    20
#define WPA_PMK_LEN     32
#define WPA_NONCE_LEN   32
#define WPA_KEY_LEN     16
#define WPA_ETH_LEN     6

/* The pairwise transient key for CCMP, in the order of the PRF's output */
typedef struct WpaPtk {
    uint8_t kck[WPA_KEY_LEN];   /* signs the messages of a handshake */
    uint8_t kek[WPA_KEY_LEN];   /* wraps the group key */
    uint8_t tk[WPA_KEY_LEN];    /* encrypts data */
} WpaPtk;

void wpa_hmac_sha1(const uint8_t *key, size_t key_len,
                   const void *data, size_t len, uint8_t mac[WPA_SHA1_LEN]);

/* PBKDF2 with HMAC-SHA1 (RFC 8018) */
void wpa_pbkdf2(const void *password, size_t password_len,
                const void *salt, size_t salt_len,
                unsigned iterations, uint8_t *out, size_t out_len);

/* The pairwise master key of a network: IEEE 802.11-2020, J.4.1 */
void wpa_pmk(const char *passphrase, const char *ssid,
             uint8_t pmk[WPA_PMK_LEN]);

/* PRF-n of IEEE 802.11-2020, 12.7.1.2 */
void wpa_prf(const uint8_t *key, size_t key_len, const char *label,
             const uint8_t *data, size_t data_len,
             uint8_t *out, size_t out_len);

void wpa_ptk(const uint8_t pmk[WPA_PMK_LEN],
             const uint8_t aa[WPA_ETH_LEN], const uint8_t spa[WPA_ETH_LEN],
             const uint8_t anonce[WPA_NONCE_LEN],
             const uint8_t snonce[WPA_NONCE_LEN], WpaPtk *ptk);

/*
 * AES key wrap (RFC 3394) with a key of 128 bits. @len is a multiple of 8,
 * 16 at least; @out gets 8 bytes more than that.
 */
void wpa_key_wrap(const uint8_t kek[WPA_KEY_LEN],
                  const uint8_t *in, size_t len, uint8_t *out);

#endif
