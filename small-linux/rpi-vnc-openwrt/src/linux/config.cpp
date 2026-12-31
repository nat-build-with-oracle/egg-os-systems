// Says vnc.txt in the words of OpenWrt: a file "network" for netifd with one interface, and what wpa_supplicant wants to know. And which
// of the two viewers has to run: it prints "cable" or "wifi".
#include "linux.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool write_file(const char *folder, const char *name, const char *what)         // whole or not at all
{
    char file[200], fresh[210];
    text(file, sizeof file, "%s/%s", folder, name);
    text(fresh, sizeof fresh, "%s.new", file);
    const int f = open(fresh, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600), n = strlen(what);
    if (f < 0) return false;
    const bool ok = write(f, what, n) == n;
    return !close(f) && ok && !rename(fresh, file);
}

static int dots(char *to, size_t size, const char *name, const uint8_t a[4])           // nothing, if it is not given
{
    if (!a[0]) return *to = 0;
    return text(to, size, "\toption %s '%d.%d.%d.%d'\n", name, a[0], a[1], a[2], a[3]);
}

#ifdef WIFI
// SHA-1 (RFC 3174), and the key that WPA2 makes of a password with it: PBKDF2, 4096 rounds, the name of the network as salt (RFC 2898).
// wpa_supplicant can do this, too, but its settings file cuts off a password that has a " and then a # in it.
static uint32_t left(uint32_t x, int n) { return x << n | x >> (32 - n); }

static void sha1_block(uint32_t h[5], const uint8_t *block)
{
    uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 16; i++, block += 4) w[i] = (uint32_t)block[0] << 24 | block[1] << 16 | block[2] << 8 | block[3];
    for (int i = 16; i < 80; i++) w[i] = left(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        const uint32_t f = i < 20 ? (b & c) | (~b & d) : i < 40 || i >= 60 ? b ^ c ^ d : (b & c) | (b & d) | (c & d);
        const uint32_t next = left(a, 5) + f + e + w[i] + (i < 20 ? 0x5a827999 : i < 40 ? 0x6ed9eba1 : i < 60 ? 0x8f1bbcdc : 0xca62c1d6);
        e = d, d = c, c = left(b, 30), b = a, a = next;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
}

static void sha1_end(const uint32_t from[5], const uint8_t *what, size_t n, uint8_t result[20])       // after one block; at most 55 more bytes
{
    uint8_t block[64] = {};
    uint32_t h[5];
    memcpy(h, from, sizeof h);
    memcpy(block, what, n);
    block[n] = 0x80;
    block[62] = (64 + n) * 8 >> 8, block[63] = (uint8_t)((64 + n) * 8);
    sha1_block(h, block);
    for (int i = 0; i < 20; i++) result[i] = h[i / 4] >> (24 - i % 4 * 8);
}

static void wpa_key(const char *password, const char *name, char digits[65])
{
    const uint32_t start[5] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 };
    const size_t n = strnlen(name, 32);
    uint8_t pad[64] = {}, salt[36], u[20], t[20];
    uint32_t inner[5], outer[5];
    memcpy(pad, password, strnlen(password, 63));
    for (uint8_t &b : pad) b ^= 0x36;
    memcpy(inner, start, sizeof inner), sha1_block(inner, pad);
    for (uint8_t &b : pad) b ^= 0x36 ^ 0x5c;
    memcpy(outer, start, sizeof outer), sha1_block(outer, pad);
    memcpy(salt, name, n);
    for (int part = 0; part < 2; part++) {                     // 20 bytes, and 12 more
        const uint8_t number[4] = { 0, 0, 0, (uint8_t)(part + 1) };
        memcpy(salt + n, number, 4);
        for (int round = 0; round < 4096; round++) {
            sha1_end(inner, round ? u : salt, round ? 20 : n + 4, u);
            sha1_end(outer, u, 20, u);
            for (int i = 0; i < 20; i++) t[i] = round ? t[i] ^ u[i] : u[i];
        }
        for (int i = 0; i < (part ? 12 : 20); i++) text(digits + 40 * part + 2 * i, 3, "%02x", t[i]);
    }
}

// Name and key in hexadecimal digits: so any character may be in them
static bool wifi(const char *folder, const struct settings *s)
{
    char name[65] = "", key[65], all[600];
    const size_t n = strlen(s->wifi);
    for (size_t i = 0; i < n; i++) text(name + 2 * i, 3, "%02x", (uint8_t)s->wifi[i]);
    if (strlen(s->wifi_password) == 64) text(key, sizeof key, "%s", s->wifi_password);
    else wpa_key(s->wifi_password, s->wifi, key);
    int m = text(all, sizeof all, "ctrl_interface=/var/run/wpa_supplicant\n");
    if (n) text(all + m, sizeof all - m, "country=%s\nnetwork={\n\tssid=%s\n\tscan_ssid=1\n\tpsk=%s\n\tproto=RSN\n\tkey_mgmt=WPA-PSK\n}\n",
                s->wifi_country, name, key);                   // scan_ssid: some networks hide their name
    return write_file(folder, "wpa.conf", all);
}
#else
static bool has_port(void)                                     // some models have only Wi-Fi
{
    char model[80];
    return !read_file("/proc/device-tree/model", model, sizeof model) || (!strstr(model, " Model A") && !strstr(model, " Zero"));
}
#endif

int configure(const char *folder)
{
    static char file[65536];
    static struct settings s;
    size_t n;
    const char *card = getenv("CATLAB_CARD");
    const bool found = read_file(card ? card : "/boot/vnc.txt", file, sizeof file, &n);
    settings_read(&s, found ? file : NULL, n);
#ifndef WIFI
    if (s.wifi || !has_port()) {                               // the other program knows more about that
        char *slash, other[200];
        const ssize_t length = readlink("/proc/self/exe", other, sizeof other - 5);
        other[length > 0 ? length : 0] = 0;
        if ((slash = strrchr(other, '/'))) {
            strcpy(slash + 1, "wifi");
            execl(other, other, "config", folder, (char *)NULL);
        }
        say("config: %s does not start", other);
        return 1;
    }
#else
    if (!wifi(folder, &s)) return 1;
#endif
    char all[1000], address[60], mask[60], gateway[60], dns[60];
    dots(address, sizeof address, "ipaddr", s.address);
    dots(mask, sizeof mask, "netmask", s.mask);
    dots(gateway, sizeof gateway, "gateway", s.gateway);
    dots(dns, sizeof dns, "dns", s.dns);
    text(all, sizeof all, "config interface 'loopback'\n\toption device 'lo'\n\toption proto 'static'\n\toption ipaddr '127.0.0.1'\n"
         "\toption netmask '255.0.0.0'\n\nconfig interface 'net'\n\toption device '" PORT "'\n\toption proto '%s'\n%s%s%s%s",
         s.fixed ? "static" : "dhcp", s.fixed ? address : "\toption hostname 'cat-lab'\n", s.fixed ? mask : "", gateway, s.fixed ? dns : "");
    if (!write_file(folder, "network", all)) {
        say("config: %s cannot be written", folder);
        return 1;
    }
#ifdef WIFI
    puts("wifi");
#else
    puts("cable");
#endif
    return 0;
}
