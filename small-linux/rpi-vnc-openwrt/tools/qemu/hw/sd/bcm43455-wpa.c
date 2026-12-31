/*
 * Key functions of IEEE 802.11 (WPA2-PSK) for the emulated BCM43455
 *
 * QEMU's crypto API has PBKDF2 and AES only when it was built with nettle,
 * gcrypt or gnutls. This has to work without them, so it takes no more than
 * HMAC-SHA1, which comes from glib then, and QEMU's own AES block function.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "crypto/aes.h"
#include "crypto/hmac.h"
#include "bcm43455-wpa.h"

void wpa_hmac_sha1(const uint8_t *key, size_t key_len,
                   const void *data, size_t len, uint8_t mac[WPA_SHA1_LEN])
{
    QCryptoHmac *hmac = qcrypto_hmac_new(QCRYPTO_HASH_ALGO_SHA1, key, key_len,
                                         &error_abort);
    size_t mac_len = WPA_SHA1_LEN;

    qcrypto_hmac_bytes(hmac, data, len, &mac, &mac_len, &error_abort);
    qcrypto_hmac_free(hmac);
}

void wpa_pbkdf2(const void *password, size_t password_len,
                const void *salt, size_t salt_len,
                unsigned iterations, uint8_t *out, size_t out_len)
{
    uint8_t first[WPA_SHA1_LEN * 4];
    uint32_t block;
    unsigned i, j;

    assert(salt_len + 4 <= sizeof(first));
    memcpy(first, salt, salt_len);

    for (block = 1; out_len; block++) {
        uint8_t u[WPA_SHA1_LEN], t[WPA_SHA1_LEN];
        size_t n = MIN(out_len, sizeof(t));

        first[salt_len] = block >> 24;
        first[salt_len + 1] = block >> 16;
        first[salt_len + 2] = block >> 8;
        first[salt_len + 3] = block;
        wpa_hmac_sha1(password, password_len, first, salt_len + 4, u);
        memcpy(t, u, sizeof(t));
        for (i = 1; i < iterations; i++) {
            wpa_hmac_sha1(password, password_len, u, sizeof(u), u);
            for (j = 0; j < sizeof(t); j++) {
                t[j] ^= u[j];
            }
        }
        memcpy(out, t, n);
        out += n;
        out_len -= n;
    }
}

void wpa_pmk(const char *passphrase, const char *ssid,
             uint8_t pmk[WPA_PMK_LEN])
{
    wpa_pbkdf2(passphrase, strlen(passphrase), ssid, strlen(ssid), 4096,
               pmk, WPA_PMK_LEN);
}

void wpa_prf(const uint8_t *key, size_t key_len, const char *label,
             const uint8_t *data, size_t data_len,
             uint8_t *out, size_t out_len)
{
    size_t label_len = strlen(label) + 1;       /* its zero belongs to it */
    uint8_t in[128], mac[WPA_SHA1_LEN];
    uint8_t *count = in + label_len + data_len;

    assert(label_len + data_len + 1 <= sizeof(in));
    memcpy(in, label, label_len);
    memcpy(in + label_len, data, data_len);

    for (*count = 0; out_len; ++*count) {
        size_t n = MIN(out_len, sizeof(mac));

        wpa_hmac_sha1(key, key_len, in, count + 1 - in, mac);
        memcpy(out, mac, n);
        out += n;
        out_len -= n;
    }
}

/* Both sides must feed the same bytes, whoever they are: smaller one first */
static uint8_t *put_sorted(uint8_t *p, const uint8_t *a, const uint8_t *b,
                           size_t len)
{
    bool a_first = memcmp(a, b, len) < 0;

    memcpy(p, a_first ? a : b, len);
    memcpy(p + len, a_first ? b : a, len);
    return p + 2 * len;
}

void wpa_ptk(const uint8_t pmk[WPA_PMK_LEN],
             const uint8_t aa[WPA_ETH_LEN], const uint8_t spa[WPA_ETH_LEN],
             const uint8_t anonce[WPA_NONCE_LEN],
             const uint8_t snonce[WPA_NONCE_LEN], WpaPtk *ptk)
{
    uint8_t data[2 * WPA_ETH_LEN + 2 * WPA_NONCE_LEN];
    uint8_t *p = put_sorted(data, aa, spa, WPA_ETH_LEN);

    put_sorted(p, anonce, snonce, WPA_NONCE_LEN);
    QEMU_BUILD_BUG_ON(sizeof(*ptk) != 3 * WPA_KEY_LEN);
    wpa_prf(pmk, WPA_PMK_LEN, "Pairwise key expansion", data, sizeof(data),
            (uint8_t *)ptk, sizeof(*ptk));
}

void wpa_key_wrap(const uint8_t kek[WPA_KEY_LEN],
                  const uint8_t *in, size_t len, uint8_t *out)
{
    size_t n = len / 8, i;
    uint8_t b[AES_BLOCK_SIZE];
    uint64_t t = 0;
    AES_KEY key;
    int j, k;

    assert(n >= 2 && len % 8 == 0);
    AES_set_encrypt_key(kek, 128, &key);
    memset(b, 0xa6, 8);
    memmove(out + 8, in, len);

    for (j = 0; j < 6; j++) {
        for (i = 1; i <= n; i++) {
            memcpy(b + 8, out + 8 * i, 8);
            AES_encrypt(b, b, &key);
            t++;
            for (k = 0; k < 8; k++) {
                b[7 - k] ^= t >> (8 * k);
            }
            memcpy(out + 8 * i, b + 8, 8);
        }
    }
    memcpy(out, b, 8);
}
