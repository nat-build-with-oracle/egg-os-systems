// What reads other people's bytes: boot.txt, a plan, a device tree, and the SHA-256. Also a fuzzer, with -DFUZZ
#include "../src/plan.h"
#include "../src/sha256.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t tree[1 << 18];
static size_t tree_n;
static void get_tree(void)
{
    FILE *f = fopen("/tmp/tree.dtb", "rb");
    tree_n = f ? fread(tree, 1, sizeof tree, f) : 0;
    assert(tree_n);
    fclose(f);
}

#ifdef FUZZ
int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n)
{
    char *exact = malloc(n ? n : 1);                           // so that one byte behind it is a mistake
    memcpy(exact, d, n);
    struct settings s; struct plan p;
    settings_read(&s, exact, n);
    assert(strlen(s.host) <= HOST_LONGEST && strlen(s.system) <= NAME_LONGEST && strlen(s.wrong) < sizeof s.wrong && s.port && s.port < 65536 && strlen(s.wifi_name) <= WIFI_NAME_LONGEST && strlen(s.wifi_password) <= WIFI_PASSWORD_LONGEST);
    if (!plan_read(&p, exact, n)) assert(p.piece[KERNEL].size && *p.system && p.is_signed < n);
    tree_fill((uint8_t *)exact, n, &(struct tree_values){ 1, 2, 3, "words" });
    if (n > 3) {                                               // and a good tree with some wrong bytes
        if (!tree_n) get_tree();
        uint8_t *t = malloc(tree_n);
        memcpy(t, tree, tree_n);
        for (size_t i = 0; i + 4 <= n; i += 4) t[(d[i] | d[i + 1] << 8 | d[i + 2] << 16) % tree_n] = d[i + 3];
        tree_fill(t, tree_n, &(struct tree_values){ 1, 2, 3, "words" });
        free(t);
    }
    free(exact);
    return 0;
}
#else
#define SUM "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
#define GOOD "net-boot-pi 1\nsystem egg\nkind bare-metal\nwatchdog on\nkernel 100 " SUM "\n"
#define LINUX "net-boot-pi 1\nsystem x\nkind linux\nwatchdog on\nkernel 100 " SUM "\ntree 9 " SUM "\nroot 8 " SUM "\nwords a=b  c\n"
static struct plan p;
static struct settings s;
static const char *plan(const char *t) { return plan_read(&p, t, strlen(t)); }
static void set(const char *t) { settings_read(&s, t, strlen(t)); }

int main(int argc, char *argv[] __attribute__((unused)))
{
    if (argc > 1) {                                            // the SHA-256 of what comes in, in pieces of all sizes
        struct sha256 h; uint8_t sum[32]; static char b[200]; size_t n, k = 1;
        sha256_begin(&h);
        while ((n = fread(b, 1, k = k % 199 + 1, stdin))) sha256_more(&h, b, n);
        sha256_end(&h, sum);
        for (int i = 0; i < 32; i++) printf("%02x", sum[i]);
        return puts(""), 0;
    }
    assert(!plan(GOOD) && !strcmp(p.system, "egg") && p.watchdog && !p.linux_system && p.piece[KERNEL].size == 100 && p.piece[KERNEL].sum[0] == 0xba && !p.is_signed);
    assert(!plan(LINUX) && p.linux_system && !strcmp(p.words, "a=b  c") && p.piece[ROOT].size == 8);
    const struct { const char *words; bool is; } trial[] = { { "", false }, { "a=b  c", false }, { "claw.try=1800", true }, { "a  claw.try=60 b", true }, { "xclaw.try=60", false }, { "claw.try=", false }, { "claw.tr", false }, { "a claw.try=9", true } };
    for (size_t i = 0; i < sizeof trial / sizeof *trial; i++) { strcpy(p.words, trial[i].words); assert(plan_on_trial(&p) == trial[i].is); }
    char sig[1000]; int n = sprintf(sig, "%ssignature ", GOOD);
    for (int i = 0; i < 64; i++) n += sprintf(sig + n, "%02x", i);
    assert(!plan(sig) && p.is_signed == strlen(GOOD) && p.signature[63] == 63);
    strcpy(sig + n, "\n"); assert(!plan(sig));
    strcpy(sig + n, "\nwatchdog off\n"); assert(plan(sig));    // nothing may follow what is signed
    const char *bad[] = { "", "net-boot-pi 2\n", GOOD "kernel 5 " SUM "\n", GOOD "other 1\n", GOOD "words x\n", GOOD "watchdog off\n", GOOD "signature 00\n", GOOD "system other\n",
        "net-boot-pi 1\nsystem egg\nkind bare-metal\nwatchdog on\n", "net-boot-pi 1\nsystem egg\nkind bare-metal\nkernel 100 " SUM "\n",
        "net-boot-pi 1\nsystem ../x\nkind bare-metal\nwatchdog on\nkernel 100 " SUM "\n", "net-boot-pi 1\nsystem egg\nkind bare-metal\nwatchdog on\nkernel 999999999 " SUM "\n",
        "net-boot-pi 1\nsystem egg\nkind bare-metal\nwatchdog on\nkernel -1 " SUM "\n", "net-boot-pi 1\nsystem egg\nkind bare-metal\nwatchdog on\nkernel 100 " SUM "00\n" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) if (!plan(bad[i])) return printf("BAD  taken: %s\n", bad[i]), 1;
    set("# x\r\nserver = 192.0.2.1:7000 # here\r\nsystem=small-linux\r\nkey =\r\nusb = slow\r\n");
    assert(!*s.wrong && !strcmp(s.host, "192.0.2.1") && s.port == 7000 && !strcmp(s.system, "small-linux") && !s.has_key && s.slow_usb);
    set("\xef\xbb\xbfserver = my-box.lan\nkey = " SUM "\n"); assert(!*s.wrong && s.port == PORT && s.has_key && s.key[31] == 0xad && !s.slow_usb);
    set("system = egg\nkey = 12\n"); assert(!strcmp(s.wrong, "line 2: key") && !s.has_key);              // half of a key must not count as "no key"
    set("sever = 1.2.3.4\n"); assert(!strcmp(s.wrong, "line 1: sever"));
    set("server = 1.2.3.4:0\n"); assert(*s.wrong);
    set("wifi_name = My #1 = net \r\nwifi_password = pass#word=1 2 \r\nwifi_country = th\r\nusb = fast\n");
    assert(!*s.wrong && !strcmp(s.wifi_name, "My #1 = net") && !strcmp(s.wifi_password, "pass#word=1 2") && !strcmp(s.wifi_country, "TH"));
    set("wifi_name =\nwifi_password = \nwifi_country = TH\n"); assert(!*s.wrong && !*s.wifi_name && !*s.wifi_password);
    set("wifi_password = secret7\n"); assert(!strcmp(s.wrong, "line 1: wifi_password") && !*s.wifi_password);   // too short; and it is not told
    set("\nwifi_password secret-secret\n"); assert(!strcmp(s.wrong, "line 2: a line without ="));
    set("secret-secret\n"); assert(!strcmp(s.wrong, "line 1: a line without ="));
    set("wifi_name = 123456789012345678901234567890123\n"); assert(!strcmp(s.wrong, "line 1: wifi_name"));
    get_tree();
    struct tree_values v = { 0x1c000000, 0x2000000, 0x2100000, "console=tty1 x=y" };
    const char *w = tree_fill(tree, tree_n, &v);
    if (w) return printf("BAD  tree: %s\n", w), 1;
    FILE *f = fopen("/tmp/filled.dtb", "wb"); fwrite(tree, 1, tree_n, f); fclose(f);
    char long_words[3000]; memset(long_words, 'x', sizeof long_words - 1); long_words[2999] = 0; v.words = long_words;
    assert(tree_fill(tree, tree_n, &v));
    puts("ok   boot.txt, plans, the device tree");
}
#endif
