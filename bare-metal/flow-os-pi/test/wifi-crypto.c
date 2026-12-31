/*
 * The key functions of the emulated access point (tools/qemu/new/hw/sd/bcm43455-wpa.c) against published numbers.
 *
 * HMAC-SHA1 and AES come from QEMU in the real device. Here two small ones stand in for them, and they are checked too: wifi-shim/ has
 * headers with the names of QEMU's, and links to the file under test, so that this compiles without QEMU and without any option.
 */
#include <stdio.h>
#include "wifi-shim/bcm43455-wpa.inc"

static int failed, count;

static void check(const char *what, const uint8_t *got, const char *hex)
{
    size_t n = strlen(hex) / 2;
    uint8_t want[n];
    for (size_t i = 0; i < n; i++) sscanf(hex + 2 * i, "%2hhx", &want[i]);
    int bad = memcmp(got, want, n) != 0;
    count++;
    failed += bad;
    printf("%s %s\n", bad ? "FAILED" : "ok    ", what);
    if (bad) {
        printf("       is        ");
        for (size_t i = 0; i < n; i++) printf("%02x", got[i]);
        printf("\n       should be %s\n", hex);
    }
}

static const uint8_t *run(int from, int step, int n)            /* n bytes: from, from + step, ... */
{
    static uint8_t b[8][80];
    static int use;
    uint8_t *p = b[use++ % 8];
    for (int i = 0; i < n; i++) p[i] = from + step * i;
    return p;
}

int main(void)
{
    uint8_t out[64];

    /* RFC 2202, HMAC-SHA1, cases 1, 2, 3, 6 */
    wpa_hmac_sha1(run(0x0b, 0, 20), 20, "Hi There", 8, out);
    check("HMAC-SHA1, RFC 2202 case 1", out, "b617318655057264e28bc0b6fb378c8ef146be00");
    wpa_hmac_sha1((const uint8_t *)"Jefe", 4, "what do ya want for nothing?", 28, out);
    check("HMAC-SHA1, RFC 2202 case 2", out, "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79");
    wpa_hmac_sha1(run(0xaa, 0, 20), 20, run(0xdd, 0, 50), 50, out);
    check("HMAC-SHA1, RFC 2202 case 3", out, "125d7342b9ac11cd91a39af48aa17b4f63f175d3");
    wpa_hmac_sha1(run(0xaa, 0, 80), 80, "Test Using Larger Than Block-Size Key - Hash Key First", 54, out);
    check("HMAC-SHA1, RFC 2202 case 6", out, "aa4ae5e15272d00e95705637ce8a3b55ed402112");

    /* RFC 6070, PBKDF2 with HMAC-SHA1. Its case with 16777216 rounds takes too long for a test that runs often */
    wpa_pbkdf2("password", 8, "salt", 4, 1, out, 20);
    check("PBKDF2, RFC 6070, 1 round", out, "0c60c80f961f0e71f3a9b524af6012062fe037a6");
    wpa_pbkdf2("password", 8, "salt", 4, 2, out, 20);
    check("PBKDF2, RFC 6070, 2 rounds", out, "ea6c014dc72d6f8ccd1ed92ace1d41f0d8de8957");
    wpa_pbkdf2("password", 8, "salt", 4, 4096, out, 20);
    check("PBKDF2, RFC 6070, 4096 rounds", out, "4b007901b765489abead49d926f721d065a429c1");
    wpa_pbkdf2("passwordPASSWORDpassword", 24, "saltSALTsaltSALTsaltSALTsaltSALTsalt", 36, 4096, out, 25);
    check("PBKDF2, RFC 6070, more than one block", out, "3d2eec4fe41c849b80c8d83662c0e44a8b291a964cf2f07038");
    wpa_pbkdf2("pass\0word", 9, "sa\0lt", 5, 4096, out, 16);
    check("PBKDF2, RFC 6070, with zeros inside", out, "56fa6aa75548099dcc37d7f03425e0c3");

    /* IEEE 802.11-2020, J.4.2: from a passphrase to the key of a network */
    wpa_pmk("password", "IEEE", out);
    check("PSK, 802.11 J.4.2, password / IEEE", out, "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e");
    wpa_pmk("ThisIsAPassword", "ThisIsASSID", out);
    check("PSK, 802.11 J.4.2, ThisIsAPassword / ThisIsASSID", out, "0dc0d6eb90555ed6419756b9a15ec3e3209b63df707dd508d14581f8982721af");
    wpa_pmk("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "ZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZ", out);
    check("PSK, 802.11 J.4.2, 32 x a / 32 x Z", out, "becb93866bb8c3832cb777c2f559807c8c59afcb6eae734885001300a981cc62");

    /* IEEE 802.11-2020, J.3: the PRF */
    wpa_prf(run(0x0b, 0, 20), 20, "prefix", (const uint8_t *)"Hi There", 8, out, 64);
    check("PRF-512, 802.11 J.3 case 1", out, "bcd4c650b30b9684951829e0d75f9d54b862175ed9f00606e17d8da35402ffee"
                                             "75df78c3d31e0f889f012120c0862beb67753e7439ae242edb8373698356cf5a");
    wpa_prf((const uint8_t *)"Jefe", 4, "prefix", (const uint8_t *)"what do ya want for nothing?", 28, out, 64);
    check("PRF-512, 802.11 J.3 case 2", out, "51f4de5b33f249adf81aeb713a3c20f4fe631446fabdfa58244759ae58ef9009"
                                             "a99abf4eac2ca5fa87e692c440eb40023e7babb206d61de7b92f41529092b8fc");
    wpa_prf(run(0xaa, 0, 20), 20, "prefix", run(0xdd, 0, 50), 50, out, 64);
    check("PRF-512, 802.11 J.3 case 3", out, "e1ac546ec4cb636f9976487be5c86be17a0252ca5d8d8df12cfb0473525249ce"
                                             "9dd8d177ead710bc9b590547239107aef7b4abd43d87f0a68f1cbd9e2b6f7607");

    /* The keys of a 4-way handshake; the number was computed with Python's hashlib and hmac.
       It must not matter which side has the smaller address or nonce */
    static const char ptk[] = "e79498d36bd81b9b41819b48f3c97f966e620972f3d263238df571d65fa2b8fad503e8b5891f81c74422468fc2d4dd39";
    uint8_t pmk[32];
    WpaPtk a, b;
    wpa_pmk("ThisIsAPassword", "ThisIsASSID", pmk);
    const uint8_t *aa = (const uint8_t *)"\xa0\xa1\xa1\xa3\xa4\xa5", *spa = (const uint8_t *)"\xb0\xb1\xb2\xb3\xb4\xb5";
    wpa_ptk(pmk, aa, spa, run(0xe0, 1, 32), run(0xc0, 1, 32), &a);
    wpa_ptk(pmk, spa, aa, run(0xc0, 1, 32), run(0xe0, 1, 32), &b);
    check("PTK of a handshake", (uint8_t *)&a, ptk);
    check("PTK, with the two sides exchanged", (uint8_t *)&b, ptk);

    /* RFC 3394, 4.1: 128 bits of key data, the only case with a key of 128 bits. What message 3 of a handshake carries is longer; that
       number comes from OpenSSL (openssl enc -id-aes128-wrap), which has the published one right, too */
    wpa_key_wrap(run(0, 1, 16), run(0, 0x11, 16), 16, out);
    check("AES key wrap, RFC 3394 4.1", out, "1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5");
    wpa_key_wrap(run(0, 1, 16), run(0, 1, 48), 48, out);
    check("AES key wrap, 48 bytes", out, "b37c378ecb4211ec022189d70b826a5bb1c4118933a12da21e76fbd45fac173f"
                                        "5f00b01ca7d63b5cd9af141c04374604e461886cabcbccbc");
    uint8_t large[400], wrapped[408];
    for (int i = 0; i < 400; i++) large[i] = i;
    wpa_key_wrap(run(0, 1, 16), large, 400, wrapped);
    check("AES key wrap, 400 bytes: its counter gets a second byte", wrapped, "9aa571ee6c2ce2d4e5ff9dfa9c1da1a15d4517eca47b05fa");

    printf("%d of %d are right\n", count - failed, count);
    return failed != 0;
}
