// The VNC client against the bytes of RFC 6143, against recordings of real servers, and against pictures made up here.
//   rfb                                          the tests
//   rfb DIRECTORY                                the same; what the servers of the tests say goes there, as seeds for fuzz-rfb.c
//   rfb live HOST PORT USER PASSWORD RECORDING   a viewer without a window for a real server, see rfb-live.py
//   rfb speed RECORDING                          how long each message of a recording takes
#include "../src/core/core.h"
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

static int failed;

static void ok(const char *what) { printf("ok %s\n", what); }

static void same_text(const char *what, const char *got, const char *wanted)
{
    if (!strcmp(got, wanted)) return ok(what);
    printf("FAILED %s: got \"%s\", wanted \"%s\"\n", what, got, wanted);
    failed = 1;
}

static void same_number(const char *what, long got, long wanted)
{
    if (got == wanted) return ok(what);
    printf("FAILED %s: got %ld, wanted %ld\n", what, got, wanted);
    failed = 1;
}

static void same_bytes(const char *what, const uint8_t *got, size_t n, const void *wanted, size_t wanted_n)
{
    if (n == wanted_n && !memcmp(got, wanted, n)) return ok(what);
    printf("FAILED %s: got", what);
    for (size_t i = 0; i < n && i < 200; i++) printf(" %02x", got[i]);
    printf(", wanted");
    for (size_t i = 0; i < wanted_n && i < 200; i++) printf(" %02x", ((const uint8_t *)wanted)[i]);
    printf("\n");
    failed = 1;
}

// ---- a server that says what it was told to, and writes down what it hears

struct server {
    const uint8_t *says;
    size_t size, at;
    uint8_t heard[4096];                                       // the first of it
    size_t heard_size;
    struct rfb r;                                              // the client
    int w, h, updates;
    uint32_t *px, *told;                                       // told: what the client has reported with drawn()
    size_t most;                                               // pixels that there is memory for
    int deaf;                                                  // from this message on it hears nothing, 0: it hears them all
    bool meddles;                                              // keys, the mouse and questions go out whenever the client waits
    const char *broken;                                        // a promise of core.h that was not kept
};
static struct server s;                                        // the one of the tests; each of them leaves it empty
static const char *seeds;                                      // the directory for them, or NULL

static bool hear(void *ctx, const void *from, size_t n)
{
    struct server *s = ctx;
    if (s->deaf == 1) return false;
    if (s->deaf) s->deaf--;
    size_t room = sizeof s->heard - s->heard_size;
    memcpy(s->heard + s->heard_size, from, n < room ? n : room);
    s->heard_size += n < room ? n : room;
    return true;
}

static void meddle(struct server *s)
{
    static uint8_t before[sizeof s->heard];
    static const uint8_t wanted[] = { 4, 1, 0, 0, 0, 0, 0xff, 0x0d, 5, 4, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 1, 0, 1 };
    size_t size = s->heard_size;
    memcpy(before, s->heard, size);
    s->heard_size = 0;
    int sent = rfb_key(&s->r, 0xff0d, true) + rfb_pointer(&s->r, 0, 0, 4) + rfb_ask(&s->r, false, (struct rect){ 0, 0, 1, 1 });
    bool as_wanted = s->heard_size == sizeof wanted && !memcmp(s->heard, wanted, sizeof wanted);
    if (s->r.ready ? sent != 3 || !as_wanted : sent || s->heard_size) s->broken = "what is sent while the client waits";
    memcpy(s->heard, before, size);
    s->heard_size = size;
}

static bool speak(void *ctx, void *to, size_t n)
{
    struct server *s = ctx;
    if (s->meddles) meddle(s);
    if (!n) s->broken = "a read of nothing";
    if (n > s->size - s->at) return false;
    memcpy(to, s->says + s->at, n);
    s->at += n;
    return true;
}

static void no_dice(void *ctx, void *to, size_t n) { (void)ctx; memset(to, 0x5a, n); }

static uint32_t *new_screen(void *ctx, int w, int h)
{
    struct server *s = ctx;
    size_t n = (size_t)w * h;
    free(s->px), free(s->told);
    s->px = s->told = NULL;
    if (w < 1 || h < 1 || w > 16384 || h > 16384) s->broken = "the size of a screen";
    if (n > s->most) return NULL;
    s->w = w, s->h = h;
    s->told = calloc(n, 4);
    return s->px = calloc(n, 4);
}

static void hear_drawn(void *ctx, struct rect a)
{
    struct server *s = ctx;
    if (a.x < 0 || a.y < 0 || a.w < 1 || a.h < 1 || a.h > 64 || a.x + a.w > s->w || a.y + a.h > s->h) {
        s->broken = "the place of what was drawn";
        return;
    }
    for (int y = a.y; y < a.y + a.h; y++) {
        size_t at = (size_t)y * s->w + a.x;
        memcpy(s->told + at, s->px + at, a.w * 4);
        for (int x = 0; x < a.w; x++) if (s->px[at + x] >> 24) s->broken = "0x00RRGGBB";
    }
}

static void hear_updated(void *ctx)
{
    struct server *s = ctx;
    if (memcmp(s->told, s->px, (size_t)s->w * s->h * 4)) s->broken = "every new pixel is told";
    s->updates++;
}

static void keep_seed(uint8_t settings, const void *says, size_t n)            // settings: see fuzz-rfb.c
{
    static int count;
    static char path[300];
    if (!seeds || n > 60000) return;                           // a fuzzer gets nowhere with long ones
    snprintf(path, sizeof path, "%s/%04d", seeds, count++);
    FILE *f = fopen(path, "wb");
    if (!f) abort();
    putc(settings, f);
    fwrite(says, 1, n, f);
    fclose(f);
}

static bool begin(const void *says, size_t n, const char *user, const char *password)
{
    static const struct rfb_host host = { &s, speak, hear, no_dice, new_screen, hear_drawn, hear_updated };
    keep_seed((*password ? 1 : 0) + (*user ? 2 : 0) + (s.meddles ? 4 : 0), says, n);
    s.says = says, s.size = n;
    if (!s.most) s.most = 1 << 22;
    return rfb_start(&s.r, &host, user, password);
}

static void end(void)
{
    rfb_end(&s.r), rfb_end(&s.r);                              // once more does no harm
    if (s.broken) same_text("the promises of core.h", s.broken, "kept");
    free(s.px), free(s.told);
    memset(&s, 0, sizeof s);
}

static bool play(const void *says, size_t n, const char *user, const char *password)       // all of it
{
    if (!begin(says, n, user, password)) return false;
    while (rfb_message(&s.r));
    return true;
}

// ---- words of a server

struct words { size_t n; uint8_t b[1 << 20]; };
static struct words words;

static void say(const void *p, size_t n)
{
    if (n > sizeof words.b - words.n) abort();
    memcpy(words.b + words.n, p, n);
    words.n += n;
}
static void say8(unsigned v) { say(&(uint8_t){ v }, 1); }
static void say16(unsigned v) { say8(v >> 8), say8(v); }
static void say32(unsigned v) { say16(v >> 16), say16(v); }

#define TEXT(literal) literal, sizeof literal - 1
#define LOGIN "RFB 003.008\n\1\1\0\0\0\0"                      // 3.8, one way in and that without a password, and it is granted
#define PIXELS "\x20\x18\0\1\0\xff\0\xff\0\xff\x10\x08\0\0\0\0"
#define SCREEN "\0\2\0\1" PIXELS "\0\0\0\4Test"                // 2x1 pixels, called "Test"

static void say_hello(int w, int h)
{
    words.n = 0;
    say(TEXT(LOGIN));
    say16(w), say16(h);
    say(TEXT(PIXELS "\0\0\0\4Test"));
}
static void say_update(int rectangles) { say16(0), say16(rectangles); }
static void say_rectangle(int x, int y, int w, int h, int kind) { say16(x), say16(y), say16(w), say16(h), say32(kind); }

static z_stream zip;                                           // of the server: one for the whole connection

static void say_zipped(const void *data, size_t n)
{
    static uint8_t packed[1 << 20];
    zip.next_in = (void *)data, zip.avail_in = n;
    zip.next_out = packed, zip.avail_out = sizeof packed;
    if (deflate(&zip, Z_SYNC_FLUSH) != Z_OK || zip.avail_in) abort();
    say32(sizeof packed - zip.avail_out);
    say(packed, sizeof packed - zip.avail_out);
}

static void say_hello_zipped(int w, int h, int level)
{
    say_hello(w, h);
    deflateEnd(&zip);
    if (deflateInit(&zip, level) != Z_OK) abort();
}

// ---- the login. Numbers and order of the bytes: RFC 6143, 7.1 to 7.5 and appendix A

#define SHARED "\1"
#define KINDS "\2\0\0\5" "\0\0\0\x10" "\0\0\0\1" "\0\0\0\0" "\xff\xff\xff\x21" "\xff\xff\xff\1"     // five: 16, 1, 0, -223, -255
#define ASK_ALL "\3\0\0\0\0\0\0\2\0\1"
#define ALL SHARED "\0\0\0\0" PIXELS KINDS ASK_ALL             // what follows when we are in
#define GRANTED "\0\0\0\0" SCREEN
#define CHALLENGE "\0\1\2\3\4\5\6\7\x8\x9\xa\xb\xc\xd\xe\xf"
// openssl enc -des-ecb -nopad with the bits of each byte of the key reversed; the passwords are "secret" and "a long password"
#define SECRET "\xee\x22\x53\x9f\x33\xa5\x98\x3e\xc1\x2f\x9c\x2e\xdb\xc9\x95\xdd"
#define LONG "\x27\xeb\x48\x65\x16\x3f\xdc\x66\x26\x3a\xae\xf4\x03\x33\x0d\x9a"
#define V38 "RFB 003.008\n"
#define V37 "RFB 003.007\n"
#define V33 "RFB 003.003\n"
#define WANTS_PASSWORD "The server wants a password; put it into vnc.txt"
#define WANTS_ACCOUNT "The server wants a user name and a password; put both into vnc.txt"
#define WRONG "The server does not accept the password in vnc.txt"
#define THAI "\u0e01\u0e01\u0e01\u0e01\u0e01\u0e01\u0e01\u0e01\u0e01\u0e01"      /* 30 bytes */
#define ENCRYPTED "The server insists on encryption, which this version cannot do"
#define STRANGE "It does not speak VNC with us: "

static const struct login {
    const char *what, *says;
    size_t n;
    const char *user, *password, *hears;
    size_t hears_n;
    const char *error;
} logins[] = {
    { "3.8", TEXT(LOGIN SCREEN), "", "", TEXT(V38 "\1" ALL), "" },
    { "3.7: no word that all is well", TEXT(V37 "\1\1" SCREEN), "", "", TEXT(V37 "\1" ALL), "" },
    { "3.3: the server decides", TEXT(V33 "\0\0\0\1" SCREEN), "", "", TEXT(V33 ALL), "" },
    { "3.5 counts as 3.3", TEXT("RFB 003.005\n\0\0\0\1" SCREEN), "", "", TEXT(V33 ALL), "" },
    { "3.889, a Mac", TEXT("RFB 003.889\n\1\1" GRANTED), "", "", TEXT(V38 "\1" ALL), "" },
    { "4.0", TEXT("RFB 004.000\n\1\1" GRANTED), "", "", TEXT(V38 "\1" ALL), "" },
    { "5.0", TEXT("RFB 005.000\n\1\1" GRANTED), "", "", TEXT(V38 "\1" ALL), "" },
    { "a password, 3.8", TEXT(V38 "\1\2" CHALLENGE GRANTED), "", "secret", TEXT(V38 "\2" SECRET ALL), "" },
    { "a password, 3.7", TEXT(V37 "\1\2" CHALLENGE GRANTED), "", "a long password", TEXT(V37 "\2" LONG ALL), "" },
    { "a password, 3.3", TEXT(V33 "\0\0\0\2" CHALLENGE GRANTED), "", "secret", TEXT(V33 SECRET ALL), "" },
    { "a password is used when there is one", TEXT(V38 "\2\1\2" CHALLENGE GRANTED), "", "secret", TEXT(V38 "\2" SECRET ALL), "" },
    { "and when not, the way without it", TEXT(V38 "\2\2\1" GRANTED), "", "", TEXT(V38 "\1" ALL), "" },
    { "a user name for a server without accounts", TEXT(V38 "\2\2\1" CHALLENGE GRANTED), "someone", "secret",
      TEXT(V38 "\2" SECRET ALL), "" },
    { "no user name for a Mac that takes a password too", TEXT(V38 "\2\x1e\2" CHALLENGE GRANTED), "", "secret",
      TEXT(V38 "\2" SECRET ALL), "" },
    { "encryption or a password", TEXT(V38 "\3\x13\2\x10" CHALLENGE GRANTED), "", "secret", TEXT(V38 "\2" SECRET ALL), "" },
    { "a wrong password, 3.8", TEXT(V38 "\1\2" CHALLENGE "\0\0\0\1\0\0\0\2No"), "", "secret", TEXT(V38 "\2" SECRET),
      WRONG ". It says: No" },
    { "refused for another reason", TEXT(V38 "\1\2" CHALLENGE "\0\0\0\1\0\0\0\x21" "Connection rejected by local user"), "",
      "secret", TEXT(V38 "\2" SECRET), WRONG ". It says: Connection rejected by local user" },
    { "a wrong password, with a reason that is empty", TEXT(V38 "\1\2" CHALLENGE "\0\0\0\1\0\0\0\0"), "", "secret",
      TEXT(V38 "\2" SECRET), WRONG },
    { "... that never comes", TEXT(V38 "\1\2" CHALLENGE "\0\0\0\1"), "", "secret", TEXT(V38 "\2" SECRET), WRONG },
    { "... that ends too early", TEXT(V38 "\1\2" CHALLENGE "\0\0\0\1\0\0\0\3No"), "", "secret", TEXT(V38 "\2" SECRET), WRONG },
    { "... that is longer than the monitor has room for", TEXT(V38 "\1\2" CHALLENGE "\0\0\0\1\0\0\0\x7b" THAI THAI THAI THAI "end"), "",
      "secret", TEXT(V38 "\2" SECRET), WRONG ". It says: " THAI THAI "\u0e01\u0e01\u0e01\u0e01\u0e01\u0e01\u0e01\u0e01\u0e01" },
    { "3.7 has no reasons", TEXT(V37 "\1\2" CHALLENGE "\0\0\0\1\0\0\0\2No"), "", "secret", TEXT(V37 "\2" SECRET), WRONG },
    { "a wrong password, 3.3", TEXT(V33 "\0\0\0\2" CHALLENGE "\0\0\0\1"), "", "secret", TEXT(V33 SECRET), WRONG },
    { "a wrong password, and it hangs up", TEXT(V38 "\1\2" CHALLENGE), "", "secret", TEXT(V38 "\2" SECRET), WRONG },
    { "no password", TEXT(V38 "\1\2" CHALLENGE), "", "", TEXT(V38), WANTS_PASSWORD },
    { "no password, 3.3", TEXT(V33 "\0\0\0\2" CHALLENGE), "", "", TEXT(V33), WANTS_PASSWORD },
    { "no password for a Mac", TEXT(V38 "\2\x1e\2"), "", "", TEXT(V38), WANTS_PASSWORD },
    { "a user name without a password", TEXT(V38 "\1\x1e"), "someone", "", TEXT(V38), WANTS_PASSWORD },
    { "a password without a user name", TEXT(V38 "\4\x1e\x21\x24\x23"), "", "secret", TEXT(V38), WANTS_ACCOUNT },
    { "only VeNCrypt", TEXT(V38 "\1\x13"), "someone", "secret", TEXT(V38), ENCRYPTED },
    { "only what RealVNC has", TEXT(V38 "\6\x5\x6\xd\x81\x82\x85"), "", "secret", TEXT(V38), ENCRYPTED },
    { "only what nobody knows", TEXT(V38 "\2\x10\x71"), "", "", TEXT(V38),
      STRANGE "it wants a login of a kind that we do not know (16)" },
    { "the reason, instead of a login", TEXT(V38 "\0\0\0\0\x1aToo many security failures"), "", "secret", TEXT(V38),
      STRANGE "Too many security failures" },
    { "the reason, 3.3", TEXT(V33 "\0\0\0\0\0\0\0\4Full"), "", "", TEXT(V33), STRANGE "Full" },
    { "the reason, after a login without a password", TEXT(V38 "\1\1\0\0\0\1\0\0\0\x0cNot\nto\1day\xff!"), "", "",
      TEXT(V38 "\1"), STRANGE "Not to day?!" },
    { "no reason", TEXT(V38 "\0\0\0\0\0"), "", "", TEXT(V38), STRANGE "it does not say why" },
    { "3.3, and a number that is no login", TEXT(V33 "\0\0\1\1"), "", "", TEXT(V33),
      STRANGE "it wants a login of a kind that we do not know (0)" },
    { "another protocol", TEXT("SSH-2.0-OpenSSH_10.0\r\n"), "", "", TEXT(""), STRANGE "it begins with \"SSH-2.0-Open\"" },
    { "a version that is none", TEXT("RFB 003.0x8\n"), "", "", TEXT(""), STRANGE "it begins with \"RFB 003.0x8 \"" },
    { "an account, but a key that is too short", TEXT(V38 "\1\x1e\0\2\0\x3f"), "someone", "secret", TEXT(V38 "\x1e"),
      STRANGE "its key has 63 bytes" },
    { "an account, but a key that is too long", TEXT(V38 "\1\x1e\0\2\2\1"), "someone", "secret", TEXT(V38 "\x1e"),
      STRANGE "its key has 513 bytes" },
};

static void test_logins(void)
{
    for (size_t i = 0; i < 2 * sizeof logins / sizeof *logins; i++) {
        const struct login *l = &logins[i / 2];
        char what[200];
        s.meddles = i % 2;
        snprintf(what, sizeof what, "login: %s%s", l->what, s.meddles ? ", with other tasks" : "");
        bool in = play(l->says, l->n, l->user, l->password);
        bool refused = !strncmp(l->error, WRONG, strlen(WRONG)) || !strcmp(l->error, WANTS_PASSWORD) || !strcmp(l->error, WANTS_ACCOUNT);
        if (in != !*l->error || s.r.refused != refused) same_text(what, in ? "in" : s.r.refused ? "refused" : "failed", "not so");
        else if (strcmp(s.r.error, l->error)) same_text(what, s.r.error, l->error);
        else same_bytes(what, s.heard, s.heard_size, l->hears, l->hears_n);
        end();
    }
}

static void test_answered(void)                                // only a server that said no has answered: not one that fell silent
{
    static const struct { const char *what, *says; size_t n; bool answered; } all[] = {
        { "no, and why", TEXT("\0\0\0\1\0\0\0\2No"), true }, { "no, and then nothing", TEXT("\0\0\0\1"), true },
        { "half of an answer", TEXT("\0\0\0"), false }, { "nothing", TEXT(""), false }, { "yes", TEXT(GRANTED), false },
    };
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
        char what[100];
        words.n = 0;
        say(TEXT(V38 "\1\2" CHALLENGE));
        say(all[i].says, all[i].n);
        begin(words.b, words.n, "", "secret");
        snprintf(what, sizeof what, "to the password it says %s: is that an answer", all[i].what);
        same_number(what, s.r.answered, all[i].answered);
        end();
    }
}

static void test_account(void)                                 // of a Mac. That the answer is the right one is shown in auth.c
{
    static uint8_t says[14 + 4 + 2 * 128 + 4 + sizeof SCREEN - 1] = V38 "\1\x1e\0\2\0\x80";
    memset(says + 18, 0xff, 128);                              // a prime number is odd, and larger than the key
    memset(says + 18 + 128, 0x55, 128);
    memcpy(says + sizeof says - sizeof SCREEN + 1, SCREEN, sizeof SCREEN - 1);
    same_number("login: an account", play(says, sizeof says, "someone", "secret"), 1);
    same_number("login: an account: 128 bytes and the key", s.heard_size, 12 + 1 + 128 + 128 + sizeof ALL - 1);
    end();
    memset(says + 18, 0, 128);
    play(says, sizeof says, "someone", "secret");
    same_text("login: an account, but a key of zeros", s.r.error, STRANGE "its key makes no sense");
    end();
}

static void test_deaf_server(void)                             // each of our messages in turn is the first that it does not take
{
    static const char says[] = V38 "\1\2" CHALLENGE GRANTED "\0\0\0\0";
    int good = 0;
    for (int i = 1; i <= 8; i++) {
        s.deaf = i;
        bool in = play(TEXT(says), "", "secret");
        good += in == (i == 8) && !s.r.ready && !s.r.refused && !*s.r.error && (in || !s.r.zrle);
        end();
    }
    same_number("when nothing gets through any more it is over, and there is nothing to say about it", good, 8);
}

// ---- the screen of the server

static void test_sizes(void)
{
    static const struct { int w, h; size_t most; const char *error; } sizes[] = {
        { 1, 1, 1, "" }, { 16384, 1, 16384, "" }, { 1, 16384, 16384, "" },
        { 0, 0, 1, "Its screen has no size (0x0)" }, { 0, 600, 1, "Its screen has no size (0x600)" },
        { 800, 0, 1, "Its screen has no size (800x0)" }, { 16385, 1, 1 << 20, "Its screen is too large (16385x1)" },
        { 1, 16385, 1 << 20, "Its screen is too large (1x16385)" },
        { 65535, 65535, 1 << 20, "Its screen is too large (65535x65535)" },
        { 1920, 1080, 1920 * 1080 - 1, "Its screen is too large (1920x1080)" },
    };
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        char what[80];
        s.most = sizes[i].most;
        say_hello(sizes[i].w, sizes[i].h);
        snprintf(what, sizeof what, "a screen of %dx%d at the start", sizes[i].w, sizes[i].h);
        play(words.b, words.n, "", "");
        same_text(what, s.r.error, sizes[i].error);
        end();

        s.most = sizes[i].most;                                // the same as a new size
        say_hello(2, 1);
        say_update(1);
        say_rectangle(7, 7, sizes[i].w, sizes[i].h, -223);
        snprintf(what, sizeof what, "a screen of %dx%d later on", sizes[i].w, sizes[i].h);
        if (s.most == 1) s.most = 2;
        play(words.b, words.n, "", "");
        same_text(what, s.r.error, sizes[i].error);
        end();
    }
}

static void test_names(void)
{
    static char many[301], cut[80], thai[160], thai_cut[80];
    memset(many, 'x', 300);
    memset(cut, 'x', 79);
    for (int i = 0; i < 50; i++) memcpy(thai + 3 * i, "\u0e01", 3);
    memcpy(thai_cut, thai, 78);                                // 26 characters of 3 bytes; a part of the next one would be damage
    // What is UTF-8 and what is not: Python's bytes.decode("utf-8")
    const struct { const char *what, *name, *wanted; } names[] = {
        { "an ordinary one", "raspberrypi:1 (pi)", "raspberrypi:1 (pi)" }, { "none", "", "" },
        { "UTF-8 of 2, 3 and 4 bytes", "Café’s \u0e01 \U0001f600", "Café’s \u0e01 \U0001f600" },
        { "Latin-1", "Caf\xe9 noir \xe9", "Caf? noir ?" }, { "a lone second byte", "a\x80\xbf", "a??" },
        { "a character that ends too early", "\xe2\x80", "??" }, { "a surrogate", "\xed\xa0\x80", "???" },
        { "a longer form than needed", "\xc0\xaf\xe0\x80\xaf\xf0\x80\x80\xaf", "?????????" },
        { "beyond Unicode", "\xf4\x90\x80\x80\xf8\x88\x80\x80\x80", "?????????" },
        { "control characters", "a\tb\r\nc\x7f\xc2\x85", "a b  c???" },
        { "a long one", many, cut }, { "a long one of 3 bytes each", thai, thai_cut },
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        char what[100];
        words.n = 0;
        say(TEXT(LOGIN "\0\2\0\1" PIXELS));
        say32(strlen(names[i].name));
        say(names[i].name, strlen(names[i].name));
        say8(2);                                               // the bell: is this where the client goes on?
        snprintf(what, sizeof what, "the name of a server: %s", names[i].what);
        begin(words.b, words.n, "", "");
        if (!rfb_message(&s.r) || s.at != s.size) same_text(what, "lost its place", "goes on behind the name");
        else same_text(what, s.r.name, names[i].wanted);
        end();
    }
}

// ---- messages

static void test_messages(void)
{
    say_hello(300, 200);
    say8(1), say8(0), say16(0), say16(65535);                  // colours
    for (int i = 0; i < 65535 * 6; i++) say8(i);
    say8(2);                                                   // the bell
    say8(3), say8(0), say16(0), say32(100000);                 // the clipboard
    for (int i = 0; i < 100000; i++) say8(i);
    say8(3), say8(0), say16(0), say32(0);
    say_update(0);
    say_update(1);
    say_rectangle(299, 199, 1, 1, 0);
    say(TEXT("\x33\x22\x11\xff"));
    begin(words.b, words.n, "", "");
    s.heard_size = 0;
    for (int i = 0; i < 4; i++) rfb_message(&s.r);
    same_number("colours, the bell and the clipboard need no answer", s.heard_size, 0);
    rfb_message(&s.r);
    same_bytes("after a picture we ask for what changes, anywhere", s.heard, s.heard_size, TEXT("\3\1\0\0\0\0\1\x2c\0\xc8"));
    rfb_message(&s.r);
    same_number("a pixel is blue, green, red and anything", s.px[300 * 200 - 1], 0x112233);
    same_number("the end of each answer is told", s.updates, 2);
    s.heard_size = 0;
    rfb_key(&s.r, 0x1000e01, true), rfb_key(&s.r, 'a', false), rfb_key(&s.r, 0xfe20, true);
    same_bytes("keys, and Shift+Tab is a Tab", s.heard, s.heard_size,
               TEXT("\4\1\0\0\1\0\x0e\1" "\4\0\0\0\0\0\0\x61" "\4\1\0\0\0\0\xff\x09"));
    s.heard_size = 0;
    rfb_key(&s.r, 0xffe7, true), rfb_key(&s.r, 0xffe7, false), rfb_key(&s.r, 0xffe8, true), rfb_key(&s.r, 0xffe8, false);
    rfb_key(&s.r, 0xffe9, true), rfb_key(&s.r, 0xffea, false), rfb_key(&s.r, 0xffeb, true), rfb_key(&s.r, 0x100ffe7, true);
    same_bytes("Alt after Shift, which is Meta, goes out as Alt, and nothing else changes", s.heard, s.heard_size,
               TEXT("\4\1\0\0\0\0\xff\xe9" "\4\0\0\0\0\0\xff\xe9" "\4\1\0\0\0\0\xff\xea" "\4\0\0\0\0\0\xff\xea"
                    "\4\1\0\0\0\0\xff\xe9" "\4\0\0\0\0\0\xff\xea" "\4\1\0\0\0\0\xff\xeb" "\4\1\0\0\1\0\xff\xe7"));
    s.heard_size = 0;
    rfb_pointer(&s.r, 259, 17, 1 | 16), rfb_pointer(&s.r, -5, 200, 0), rfb_pointer(&s.r, 300, -1, 128);
    same_bytes("the mouse, inside of the screen", s.heard, s.heard_size,
               TEXT("\5\x11\1\3\0\x11" "\5\0\0\0\0\xc7" "\5\x80\1\x2b\0\0"));
    s.heard_size = 0;
    rfb_ask(&s.r, true, (struct rect){ 1, 2, 3, 4 }), rfb_ask(&s.r, false, (struct rect){ 290, -1, 100000, 100000 });
    same_bytes("questions, inside of the screen", s.heard, s.heard_size,
               TEXT("\3\1\0\1\0\2\0\3\0\4" "\3\0\1\x22\0\0\0\x0a\0\xc8"));
    same_number("the connection ends", rfb_message(&s.r), 0);
    same_text("... and there is nothing to say about it", s.r.error, "");
    s.heard_size = 0;
    int sent = rfb_key(&s.r, 'a', true) + rfb_pointer(&s.r, 0, 0, 0) + rfb_ask(&s.r, true, (struct rect){ 0, 0, 1, 1 });
    same_number("then nothing is sent", sent + s.heard_size + rfb_message(&s.r), 0);
    end();
}

static void test_mistakes(void)
{
    static const struct { int x, y, w, h, kind; const char *data; size_t n; const char *error; } mistakes[] = {
        { 1, 0, 300, 1, 0, "", 0, "It draws outside of its screen (300x1 at 1,0 of 300x200)" },
        { 0, 199, 1, 2, 16, "", 0, "It draws outside of its screen (1x2 at 0,199 of 300x200)" },
        { 65535, 65535, 65535, 65535, 1, "", 0, "It draws outside of its screen (65535x65535 at 65535,65535 of 300x200)" },
        { 0, 0, 10, 10, 1, TEXT("\1\x23\0\0"), "It copies from outside of its screen (300x200)" },
        { 0, 0, 10, 10, 1, TEXT("\0\0\0\xbf"), "It copies from outside of its screen (300x200)" },
        { 0, 0, 10, 10, 15, "", 0, "It sends a kind of picture that we did not ask for (15)" },
        { 0, 0, 10, 10, -239, "", 0, "It sends a kind of picture that we did not ask for (-239)" },
        { 0, 0, 0, 0, -308, "", 0, "It sends a kind of picture that we did not ask for (-308)" },
    };
    for (size_t i = 0; i < sizeof mistakes / sizeof *mistakes; i++) {
        char what[100];
        int x = mistakes[i].x, y = mistakes[i].y, w = mistakes[i].w, h = mistakes[i].h, kind = mistakes[i].kind;
        say_hello(300, 200);
        say_update(1);
        say_rectangle(x, y, w, h, kind);
        say(mistakes[i].data, mistakes[i].n);
        say8(2);                                               // the bell, but nobody listens any more
        play(words.b, words.n, "", "");
        snprintf(what, sizeof what, "a mistake: kind %d, %dx%d at %d,%d", kind, w, h, x, y);
        same_text(what, rfb_message(&s.r) ? "it goes on" : s.r.error, mistakes[i].error);
        end();
    }
    say_hello(300, 200);
    say8(111);
    play(words.b, words.n, "", "");
    same_text("a mistake: a message that does not exist", s.r.error, "It sends a kind of message that we do not know (111)");
    end();
}

static uint32_t dice(void)                                     // the same ones every time, on every computer
{
    static uint64_t state = 1;
    state = state * 6364136223846793005u + 1442695040888963407u;
    return state >> 33;
}

static void test_copy(void)                                    // against a copy by way of a second picture
{
    enum { W = 60, H = 100 };
    static uint32_t wanted[W * H], before[W * H];
    say_hello(W, H);
    say_update(1);
    say_rectangle(0, 0, W, H, 0);
    for (int i = 0; i < W * H; i++) wanted[i] = dice() & 0xffffff, say(&wanted[i], 4);
    for (int i = 0; i < 300; i++) {
        int w = dice() % (W + 1), h = dice() % (H + 1), from_x = dice() % (W - w + 1), from_y = dice() % (H - h + 1);
        int x = dice() % 3 ? (int)(dice() % (W - w + 1)) : from_x, y = dice() % 3 ? (int)(dice() % (H - h + 1)) : from_y;
        say_update(1);
        say_rectangle(x, y, w, h, 1);
        say16(from_x), say16(from_y);
        memcpy(before, wanted, sizeof before);
        for (int j = 0; j < w * h; j++) wanted[(y + j / w) * W + x + j % w] = before[(from_y + j / w) * W + from_x + j % w];
    }
    play(words.b, words.n, "", "");
    same_number("copies that overlap", s.updates == 301 ? memcmp(s.px, wanted, sizeof wanted) : -1, 0);
    end();
}

static void test_new_size(void)                                // one that is announced twice, and pictures around it
{
    say_hello(2, 1);
    say_update(4);
    say_rectangle(0, 0, 1, 1, 0), say(TEXT("\1\0\0\0"));
    say_rectangle(0, 0, 3, 100, -223);
    say_rectangle(2, 99, 1, 1, 0), say(TEXT("\2\0\0\0"));
    say_rectangle(0, 0, 3, 100, -223);
    say_update(1);
    say_rectangle(0, 0, 3, 100, -223);
    begin(words.b, words.n, "", "");
    s.heard_size = 0;
    rfb_message(&s.r);
    same_bytes("after a new size all of the new screen is asked for", s.heard, s.heard_size, TEXT("\3\0\0\0\0\0\0\3\0\x64"));
    same_number("a new size: what was drawn before is gone", s.w == 3 && s.h == 100 && !s.px[0], 1);
    same_number("a new size: what was drawn after it is there", s.px[299], 2);
    s.heard_size = 0;
    rfb_message(&s.r);
    same_bytes("a size that is not new: only the changes", s.heard, s.heard_size, TEXT("\3\1\0\0\0\0\0\3\0\x64"));
    same_number("a size that is not new: the picture stays", s.px[299], 2);
    end();
}

// ---- tiles

static void put_colour(uint8_t **to, uint32_t c) { *(*to)++ = c, *(*to)++ = c >> 8, *(*to)++ = c >> 16; }

static void put_length(uint8_t **to, int length)
{
    for (length--; length >= 255; length -= 255) *(*to)++ = 255;
    *(*to)++ = length;
}

static void test_run_lengths(void)                             // the examples in RFC 6143, 7.7.5, "128: Plain RLE"
{
    static const struct { int length, n; uint8_t bytes[3]; } runs[] = {
        { 1, 1, { 0 } }, { 255, 1, { 254 } }, { 256, 2, { 255, 0 } }, { 257, 2, { 255, 1 } }, { 510, 2, { 255, 254 } },
        { 511, 3, { 255, 255, 0 } }, { 4096 - 1790, 0, { 0 } }             // the last one fills up the tile, not from the RFC
    };
    uint8_t tile[100] = { 128 }, *p = tile + 1;
    static uint32_t wanted[4096];
    uint32_t *w = wanted;
    for (int i = 0; i < 7; i++) {
        for (int k = 0; k < runs[i].length; k++) *w++ = 0x10203 * i;
        put_colour(&p, 0x10203 * i);
        if (runs[i].n) memcpy(p, runs[i].bytes, 3), p += runs[i].n;
        else put_length(&p, runs[i].length);
    }
    say_hello_zipped(64, 64, 1);
    say_update(1);
    say_rectangle(0, 0, 64, 64, 16);
    say_zipped(tile, p - tile);
    play(words.b, words.n, "", "");
    same_number("runs as long as in the RFC", s.updates == 1 ? memcmp(s.px, wanted, sizeof wanted) : -1, 0);
    end();
}

static size_t make_runs(uint8_t *to, uint32_t *px, int stride, int runs)       // a tile of 1 + 4 * runs bytes; 0: raw, 12289
{
    uint8_t *p = to;
    *p++ = runs ? 128 : 0;
    for (int i = 0, at = 0, n = runs ? runs : 4096; i < n; i++) {
        uint32_t c = dice() & 0xffffff;
        int length = 4096 / n + (i < 4096 % n);
        put_colour(&p, c);
        if (runs) put_length(&p, length);
        for (; length; length--, at++) px[at / 64 * stride + at % 64] = c;
    }
    return p - to;
}

static void test_full_memory(void)                             // zrle.c unpacks 65536 bytes at a time
{
    static const struct { const char *what; int count, runs[7]; } rows[] = {
        { "the largest tile, when all but its last byte is there", 5, { 3071, 3072, 3072, 3072, 4096 } },
        { "raw pixels at the very end of the memory for tiles", 7, { 511, 511, 0, 0, 0, 0, 0 } },
    };
    static uint32_t wanted[7 * 64 * 64];
    static uint8_t tiles[1 << 17];
    for (int i = 0; i < 2; i++) {
        size_t n = 0;
        int w = rows[i].count * 64;
        for (int k = 0; k < rows[i].count; k++) n += make_runs(tiles + n, wanted + k * 64, w, rows[i].runs[k]);
        say_hello_zipped(w, 64, 1);
        say_update(1);
        say_rectangle(0, 0, w, 64, 16);
        say_zipped(tiles, n);
        play(words.b, words.n, "", "");
        same_number(rows[i].what, s.updates == 1 ? memcmp(s.px, wanted, w * 64 * 4) : -1, 0);
        end();
    }
}

// One tile of w x h pixels, a kind of its own each time. px gets what it should look like; returns its bytes
static size_t make_tile(uint8_t *to, uint32_t *px, int stride, int w, int h)
{
    uint8_t *p = to;
    int kind = dice() % 5, colours = 2 + dice() % (kind == 2 ? 15 : 126), longest = 1 + dice() % (dice() % 4 ? 20 : 5000);
    uint32_t palette[127];
    for (int i = 0; i < 127; i++) palette[i] = dice() & 0xffffff;
    *p++ = kind < 2 ? kind : kind == 2 ? colours : kind == 3 ? 128 : 128 + colours;
    if (kind == 1) put_colour(&p, palette[0]);
    if (kind == 2 || kind == 4) for (int i = 0; i < colours; i++) put_colour(&p, palette[i]);
    int bits = colours == 2 ? 1 : colours <= 4 ? 2 : 4;
    for (int i = 0, n = 0, index = 0; i < w * h; i++, n--) {
        uint32_t *here = px + i / w * stride + i % w;
        if (kind == 0) {
            put_colour(&p, *here = dice() & 0xffffff);
        } else if (kind == 1) {
            *here = palette[0];
        } else if (kind == 2) {                                // the bits that fill up a row may be anything
            int at = i % w * bits % 8;
            index = dice() % colours;
            if (!at) *p++ = dice();
            p[-1] = (p[-1] & ~(((1 << bits) - 1) << (8 - bits - at))) | index << (8 - bits - at);
            *here = palette[index];
        } else {
            if (!n) {
                n = 1 + dice() % longest;
                if (n > w * h - i) n = w * h - i;
                index = dice() % colours;
                if (kind == 3) put_colour(&p, palette[index]), put_length(&p, n);
                else if (n == 1 && dice() % 8) *p++ = index;
                else *p++ = index | 128, put_length(&p, n);
            }
            *here = palette[index];
        }
    }
    return p - to;
}

static void test_tiles(void)                                   // rectangles of any size, on one stream
{
    static uint32_t wanted[200 * 170];
    static uint8_t seed[2 + 200 * 170 * 5], *tiles = seed + 2;
    long bad = 0, rectangles = 0;
    for (int round = 0; round < 60; round++) {
        int width = round % 4 ? 200 : 70, height = round % 4 ? 170 : 66;
        s.meddles = round % 2;
        memset(wanted, 0, sizeof wanted);
        say_hello_zipped(width, height, round % 10);
        for (int i = 0; i < 6; i++, rectangles++) {
            int w = 1 + dice() % width, h = 1 + dice() % height, x = dice() % (width - w + 1), y = dice() % (height - h + 1);
            size_t n = 0;
            for (int ty = 0; ty < h; ty += 64) {
                for (int tx = 0; tx < w; tx += 64) {
                    uint32_t *at = wanted + (y + ty) * width + x + tx;
                    n += make_tile(tiles + n, at, width, w - tx < 64 ? w - tx : 64, h - ty < 64 ? h - ty : 64);
                }
            }
            say_update(1);
            say_rectangle(x, y, w, h, 16);
            say_zipped(tiles, n);
            seed[0] = w - 1, seed[1] = h - 1;
            if (w <= 150 && h <= 150) keep_seed(128, seed, 2 + n);
        }
        play(words.b, words.n, "", "");
        if (s.updates != 6 || *s.r.error || s.at != s.size) same_text("random tiles", s.r.error, "no error"), bad++;
        else bad += memcmp(s.px, wanted, (size_t)width * height * 4) != 0;
        end();
    }
    same_number("360 rectangles of random tiles", rectangles - bad, 360);
}

#define ENDS "Its picture ends too early"
#define PALETTE "Its picture uses a colour that is not in the palette"
#define KIND "Its picture has a tile of a kind that does not exist"
#define RUN "Its picture has a run that is longer than the tile"
#define LONGER "Its picture is longer than it can be"

static void test_bad_tiles(void)
{
    static const struct { const char *what, *data; size_t n; const char *error; } tiles[] = {              // of 5x2 pixels
        { "nothing", TEXT(""), ENDS },
        { "raw, one byte too few", TEXT("\0" "abcabcabcabcabcabcabcabcabcab"), ENDS },
        { "one colour, one byte too few", TEXT("\1ab"), ENDS },
        { "a palette that ends too early", TEXT("\2abcab"), ENDS },
        { "2 colours, one row too few", TEXT("\2abcabc\0"), ENDS },
        { "3 colours, and a pixel has the fourth", TEXT("\3abcabcabc\0\0\x0c\0"), PALETTE },
        { "3 colours, and the last of a row has the fourth", TEXT("\3abcabcabc\0\xc0\0\0"), PALETTE },
        { "5 colours, and a pixel has the sixth", TEXT("\5abcabcabcabcabc\0\0\0\x05\0\0"), PALETTE },
        { "5 colours, and the last of a row has the sixth", TEXT("\5abcabcabcabcabc\0\0\x50\0\0\0"), PALETTE },
        { "kind 17", TEXT("\x11"), KIND },
        { "kind 127", TEXT("\x7f"), KIND },
        { "kind 129", TEXT("\x81"), KIND },
        { "runs that end too early", TEXT("\x80" "abc\x8"), ENDS },
        { "a run without a length", TEXT("\x80" "abc"), ENDS },
        { "a run without the end of its length", TEXT("\x80" "abc\xff"), ENDS },
        { "a run that is too long", TEXT("\x80" "abc\xa"), RUN },
        { "a second run that is too long", TEXT("\x80" "abc\x8" "abc\1"), RUN },
        { "a palette for runs that ends too early", TEXT("\x84" "abcabc"), ENDS },
        { "a palette and too few runs", TEXT("\x82" "abcabc\x80\x7\1"), ENDS },
        { "a run from the palette that is too long", TEXT("\x82" "abcabc\x81\xa"), RUN },
        { "a pixel of a colour that is not there", TEXT("\x82" "abcabc\x2"), PALETTE },
        { "a run of a colour that is not there", TEXT("\x82" "abcabc\x82\1"), PALETTE },
    };
    char what[100];
    for (size_t i = 0; i < sizeof tiles / sizeof *tiles; i++) {
        say_hello_zipped(5, 2, 1);
        say_update(1);
        say_rectangle(0, 0, 5, 2, 16);
        say_zipped(tiles[i].data, tiles[i].n);
        play(words.b, words.n, "", "");
        snprintf(what, sizeof what, "a bad tile: %s", tiles[i].what);
        same_text(what, s.r.error, tiles[i].error);
        end();
    }
    say_hello(4, 2);
    say_update(1);
    say_rectangle(0, 0, 4, 2, 16);
    say(TEXT("\0\0\0\4ABCD"));
    play(words.b, words.n, "", "");
    same_text("a bad tile: not packed by zlib", s.r.error, "Its picture is damaged");
    end();

    static const struct { int w, h; uint32_t length; const char *error; } lengths[] = {
        { 4, 2, 1540, "" }, { 4, 2, 1541, LONGER }, { 4, 2, 0xffffffff, LONGER },
        { 0, 2, 1000, "" }, { 0, 2, 1001, LONGER }, { 65, 64, 22800, "" }, { 65, 64, 22801, LONGER },
    };
    for (size_t i = 0; i < sizeof lengths / sizeof *lengths; i++) {
        say_hello(65, 64);
        say_update(1);
        say_rectangle(0, 0, lengths[i].w, lengths[i].h, 16);
        say32(lengths[i].length);                              // ... and then it does not come
        play(words.b, words.n, "", "");
        snprintf(what, sizeof what, "%dx%d pixels in %u bytes", lengths[i].w, lengths[i].h, lengths[i].length);
        same_text(what, s.updates ? "it takes them" : s.r.error, lengths[i].error);
        end();
    }
}

static void test_rest(void)                                    // whatever follows the last tile: the next rectangle is right
{
    static uint8_t much[300000];
    say_hello_zipped(4, 2, 1);
    say_update(4);
    say_rectangle(0, 0, 4, 2, 16), say_zipped(TEXT("\1\1\0\0" "more than one tile"));
    say_rectangle(4, 0, 0, 2, 16), say_zipped(TEXT("not even one tile"));
    say_rectangle(0, 0, 1, 1, 16), memcpy(much, "\1\2\0\0", 4), say_zipped(much, sizeof much);
    say_rectangle(1, 1, 3, 1, 16), say_zipped(TEXT("\1\3\0\0"));
    play(words.b, words.n, "", "");
    same_bytes("more than the tiles need", (uint8_t *)s.px, s.updates == 1 ? 32 : 0,
               (uint32_t[]){ 2, 1, 1, 1, 1, 3, 3, 3 }, 32);
    end();
}

// ---- recordings of real servers

static uint8_t *load(const char *file, size_t *n)
{
    FILE *f = fopen(file, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *n = ftell(f);
    rewind(f);
    uint8_t *data = malloc(*n + 1);
    if (fread(data, 1, *n, f) != *n) abort();
    fclose(f);
    return data;
}

static unsigned long picture_sum(void)                         // CRC-32 of red, green, blue: zlib.crc32(image.tobytes()) with PIL
{
    unsigned long sum = 0;
    for (size_t i = 0; i < (size_t)s.w * s.h; i++) sum = crc32(sum, (uint8_t[]){ s.px[i] >> 16, s.px[i] >> 8, s.px[i] }, 3);
    return sum;
}

static void test_cut_and_damaged(const char *what, const uint8_t *says, size_t n, const char *password, int cuts, int damages)
{
    static char all[200];
    const char *keep = seeds;
    long other = 0;
    seeds = NULL;                                              // the fuzzer does this better
    for (int i = 0; i < cuts; i++) {
        play(says, cuts > (int)n ? i % n : dice() % n, "", password);
        other += *s.r.error && strcmp(s.r.error, WRONG);       // to hang up while the password is checked is an answer too
        end();
    }
    snprintf(all, sizeof all, "%s: cut off %d times, and there is nothing else to complain about", what, cuts);
    same_number(all, other, 0);
    uint8_t *copy = malloc(n);
    for (int i = 0; i < damages; i++) {
        s.most = 1 << 18;
        memcpy(copy, says, n);
        for (int k = 1 + dice() % 4; k; k--) {
            size_t most = n > 300 && dice() % 4 == 0 ? 300 : n;                        // the login, too
            copy[dice() % most] = dice() % 2 ? dice() : 255;
        }
        play(copy, n, "", password);
        end();
    }
    free(copy);
    seeds = keep;
    snprintf(all, sizeof all, "%s: damaged %d times, and no harm done", what, damages);
    ok(all);
}

// The size and the sum of the last picture are those of the server's own screen, taken there with other programs:
//   tigervnc  Xvnc of TigerVNC 1.15.0 in rfb-live.py, which prints the sum of what PIL's ImageGrab got from X11. The password is
//             "secret". All kinds of tiles but runs without a palette; a copy; a new size
//   qemu      QEMU 11.2.0, whose guest painted noise, stripes and runs; the sum of what its "screendump" wrote. All kinds of
//             tiles; a new size
static void test_recording(const char *name, const char *password, int w, int h, unsigned long sum)
{
    static char path[500], what[100];
    const char *slash = strrchr(__FILE__, '/');
    snprintf(path, sizeof path, "%.*sdata/%s.rfb", slash ? (int)(slash + 1 - __FILE__) : 0, __FILE__, name);
    size_t n;
    uint8_t *says = load(path, &n);
    if (!says) return same_text(path, "nothing", "a recording");
    play(says, n, "", password);
    snprintf(what, sizeof what, "a recording of %s, to its end", name);
    same_text(what, s.at == n ? s.r.error : "it stopped", "");
    snprintf(what, sizeof what, "a recording of %s: the last picture", name);
    same_number(what, s.w == w && s.h == h ? picture_sum() : 0, sum);
    end();
    test_cut_and_damaged(name, says, n, password, 300, 2000);
    free(says);
}

static void test_recordings(void)
{
    test_recording("tigervnc", "secret", 300, 200, 0xd87d6135);
    test_recording("qemu", "", 150, 70, 0xfecb1f84);
}

static void test_conversation(void)                            // a short one with everything in it, for the cuts at each byte
{
    say_hello_zipped(70, 3, 6);
    words.n = 0;
    say(TEXT(V38 "\1\2" CHALLENGE "\0\0\0\0" "\0\x46\0\3" PIXELS "\0\0\0\4Test"));
    say8(2);
    say8(1), say8(0), say16(0), say16(2), say(TEXT("123456123456"));
    say8(3), say8(0), say16(0), say32(5), say(TEXT("hello"));
    say_update(5);
    say_rectangle(0, 0, 4, 1, 0), say(TEXT("1234123412341234"));
    say_rectangle(1, 0, 3, 2, 1), say32(0);
    say_rectangle(0, 0, 70, 3, 16), say_zipped(TEXT("\1abc\x82" "abcdef\x81\x7\1\x80\x8"));
    say_rectangle(0, 0, 4, 2, -223);
    say_rectangle(0, 0, 4, 2, 16), say_zipped(TEXT("\3abcdefghi\x18\x24"));
    play(words.b, words.n, "", "secret");
    same_number("a short conversation", s.updates == 1 && s.at == s.size && !*s.r.error, 1);
    end();
    test_cut_and_damaged("a short conversation", words.b, words.n, "secret", 1000, 20000);
}

// ---- a viewer without a window, for real servers

struct live { int socket; FILE *recording; struct server s; };

static bool live_read(void *ctx, void *to, size_t n)
{
    struct live *l = ctx;
    for (size_t at = 0; at < n;) {
        ssize_t got = recv(l->socket, (char *)to + at, n - at, 0);
        if (got <= 0) return false;
        fwrite((char *)to + at, 1, got, l->recording);
        at += got;
    }
    return true;
}
static bool live_write(void *ctx, const void *from, size_t n)
{
    struct live *l = ctx;
    return send(l->socket, from, n, MSG_NOSIGNAL) == (ssize_t)n;
}
static void live_random(void *ctx, void *to, size_t n) { (void)ctx; if (getentropy(to, n > 256 ? 256 : n)) abort(); }
static uint32_t *live_size(void *ctx, int w, int h) { return new_screen(&((struct live *)ctx)->s, w, h); }
static void live_drawn(void *ctx, struct rect a) { hear_drawn(&((struct live *)ctx)->s, a); }
static void live_updated(void *ctx) { hear_updated(&((struct live *)ctx)->s); }

static void write_picture(const struct server *s, const char *file)
{
    FILE *f = fopen(file, "wb");
    if (!f) return;
    fprintf(f, "P6 %d %d 255\n", s->w, s->h);
    for (size_t i = 0; i < (size_t)s->w * s->h; i++) fwrite((uint8_t[]){ s->px[i] >> 16, s->px[i] >> 8, s->px[i] }, 1, 3, f);
    fclose(f);
}

static bool obey(struct live *l)                               // "picture FILE", "key KEYSYM DOWN", "mouse X Y BUTTONS"
{
    static char line[300], file[200];
    unsigned a, b, c;
    size_t n = 0;                                              // not with stdio: poll would not know what waits in its memory
    while (n < sizeof line - 1 && read(0, line + n, 1) == 1 && line[n] != '\n') n++;
    line[n] = 0;
    if (sscanf(line, "key %x %u", &a, &b) == 2) return rfb_key(&l->s.r, a, b);
    if (sscanf(line, "mouse %u %u %u", &a, &b, &c) == 3) return rfb_pointer(&l->s.r, a, b, c);
    if (sscanf(line, "picture %199s", file) != 1) return false;
    write_picture(&l->s, file);
    printf("picture %dx%d after %d answers\n", l->s.w, l->s.h, l->s.updates);
    return true;
}

static int live(char **args)
{
    static struct live l;
    static const struct rfb_host host = { &l, live_read, live_write, live_random, live_size, live_drawn, live_updated };
    struct addrinfo hints = { .ai_socktype = SOCK_STREAM }, *a;
    l.recording = fopen(args[4], "wb"), l.s.most = 1 << 26;
    if (!l.recording || getaddrinfo(args[0], args[1], &hints, &a)) return 1;
    l.socket = socket(a->ai_family, SOCK_STREAM, 0);
    if (connect(l.socket, a->ai_addr, a->ai_addrlen)) return printf("over: nobody there\n"), 1;
    freeaddrinfo(a);
    setsockopt(l.socket, SOL_SOCKET, SO_RCVTIMEO, &(struct timeval){ .tv_sec = 20 }, sizeof(struct timeval));
    setvbuf(stdout, NULL, _IOLBF, 0);

    bool on = rfb_start(&l.s.r, &host, args[2], args[3]);
    if (on) printf("connected to \"%s\", %dx%d\n", l.s.r.name, l.s.r.w, l.s.r.h);
    for (struct pollfd p[2] = { { .fd = 0, .events = POLLIN }, { .fd = l.socket, .events = POLLIN } }; on;) {
        poll(p, 2, -1);
        on = p[1].revents ? rfb_message(&l.s.r) : obey(&l);
    }
    printf("over: %s%s\n", l.s.broken ? "BROKEN: " : l.s.r.refused ? "refused: " : "", l.s.broken ? l.s.broken : l.s.r.error);
    rfb_end(&l.s.r);
    fclose(l.recording);
    free(l.s.px), free(l.s.told);
    return l.s.broken != NULL;
}

// ---- speed

static void quiet_drawn(void *ctx, struct rect a) { (void)ctx, (void)a; }
static void quiet_updated(void *ctx) { ((struct server *)ctx)->updates++; }

static int speed(const char *file)
{
    enum { MANY = 1000 };
    static double best[MANY];
    static size_t bytes[MANY];
    size_t n;
    uint8_t *says = load(file, &n);
    if (!says) return 1;
    for (int round = 0; round < 20; round++) {
        static const struct rfb_host host = { &s, speak, hear, no_dice, new_screen, quiet_drawn, quiet_updated };
        s.says = says, s.size = n, s.most = 1 << 26;
        bool on = rfb_start(&s.r, &host, "x", "x");
        for (int i = 0; on && i < MANY; i++) {
            struct timespec a, b;
            size_t at = s.at;
            clock_gettime(CLOCK_MONOTONIC, &a);
            on = rfb_message(&s.r);
            clock_gettime(CLOCK_MONOTONIC, &b);
            double ms = (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6;
            if (!best[i] || ms < best[i]) best[i] = ms;
            bytes[i] = on ? s.at - at : 0;
        }
        if (!round) printf("%dx%d\n", s.w, s.h);
        end();
    }
    for (int i = 0; i < MANY && bytes[i]; i++) printf("message %d: %zu bytes, %.2f ms\n", i, bytes[i], best[i]);
    free(says);
    return 0;
}

int main(int argc, char **argv)
{
    static void (*const tests[])(void) = {
        test_logins, test_answered, test_account, test_deaf_server, test_sizes, test_names, test_messages, test_mistakes, test_copy,
        test_new_size, test_run_lengths, test_full_memory, test_tiles, test_bad_tiles, test_rest, test_conversation,
        test_recordings
    };
    if (argc == 7 && !strcmp(argv[1], "live")) return live(argv + 2);
    if (argc == 3 && !strcmp(argv[1], "speed")) return speed(argv[2]);
    if (argc == 2) seeds = argv[1];
    for (size_t i = 0; i < sizeof tests / sizeof *tests; i++) tests[i]();
    deflateEnd(&zip);
    return failed;
}
