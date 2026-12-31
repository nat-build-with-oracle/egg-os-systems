// Everything that there is to know about the running system, in one line of JSON: for the shell, the web page, and the tests.
#include "pi.h"
#include <circle/machineinfo.h>
#include <circle/memory.h>
#include <string.h>

struct json { char *to; size_t size, n; };

__attribute__((weak)) volatile unsigned usb_frames[4];         // patches/95-usb-frames.patch: seen, late, skipped, the longest gap. A Pi 4 has another driver: 0
__attribute__((weak)) volatile unsigned usb_split[8];          // polls of slow devices behind a fast hub: begun, data, nothing new, not ready, ACK, else, given up; the least time left at a start
__attribute__((weak)) volatile unsigned usb_every[4];         // how often these devices want to be asked, in microframes
__attribute__((weak)) volatile unsigned usb_when[5][8];       // the same in microframes since the poll began: the start seen, an answer, a "not ready"; and in which one it began: with an answer, given up

static void add(struct json *j, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void add(struct json *j, const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    j->n += text_list(j->to + j->n, j->size - j->n, fmt, a);
    va_end(a);
}

// Names come from strangers: from USB devices, and from whoever wrote the card
static void quoted(struct json *j, const char *s)
{
    add(j, "\"");
    while (*s) {
        unsigned char c = (unsigned char)*s;
        int more = c < 0xc2 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : c < 0xf5 ? 3 : 0, n = 1;
        while (n <= more && ((unsigned char)s[n] & 0xc0) == 0x80) n++;
        if (c < ' ' || c == '"' || c == '\\' || c == 127) add(j, "\\u%04x", c);
        else if (c > 127 && (!more || n <= more)) add(j, "?");                         // not UTF-8
        else add(j, "%.*s", more + 1, s), n = more + 1;
        s += c > 127 && (!more || n <= more) ? 1 : n;
    }
    add(j, "\"");
}

static const char *yes(bool b) { return b ? "true" : "false"; }

static void add_link(struct json *j, const struct link *l)
{
    add(j, "\"there\":%s,\"up\":%s,\"address\":\"%s\",\"mac\":\"%s\"", yes(l->there), yes(l->up), l->address, l->mac);
}

static void add_spent(struct json *j, const char *name, const struct spent &s)
{
    add(j, "\"%s\":{\"n\":%u,\"ms\":%.3f,\"most\":%.3f}", name, s.n, s.n ? (double)s.us / s.n / 1000 : 0., s.most / 1000.);
}

static void add_shown(struct json *j, const struct times &t)
{
    add_spent(j, "flip", t.flip);
    add(j, ",\"odd\":%u,\"held\":[", t.odd);
    for (int i = 0; i < TIMES_HELD; i++) add(j, "%s%u", i ? "," : "", t.held[i]);
    add(j, "]");
}

static void add_times(struct json *j)                          // the command "times" shows the same
{
    const struct times all = times();
    add(j, ",\"times\":{\"seconds\":%.1f", times_since() / 1000.);
    for (int kind = 0; kind < TIMES_KINDS; kind++) {
        const struct times t = times(kind);
        const double n = t.picture.n ? t.picture.n * 1000. : 1;
        add(j, ",\"%s\":{", kind == TIMES_QUIET ? "quiet" : "writing");
        add_spent(j, "picture", t.picture);
        for (int step = 0; step < FLOW_STEPS; step++) {
            add(j, ",\"step%d\":{\"ms\":%.3f,\"most\":%.3f,\"cores\":[", step + 1, (double)t.step[step].us / n, t.step[step].most / 1000.);
            for (int core = 0; core < CORES; core++) add(j, "%s%.3f", core ? "," : "", (double)t.draw[core][step].us / n);       // ms of a picture
            add(j, "]}");
        }
        add(j, ",");
        add_shown(j, t);
        add(j, "}");
    }
    add(j, ",");
    add_shown(j, all);
    add(j, ",\"phrase\":{\"n\":%u,\"waited\":%u,\"worked\":%u,\"pieces\":[", all.phrases, all.waited_ms, all.worked_ms);
    for (int core = 0; core < CORES; core++) add(j, "%s%u", core ? "," : "", all.phrase_pieces[core]);
    add(j, "]}}");
}

int state(char *to, size_t size)
{
    struct json j = { to, size, 0 };
    struct drawn p = picture();
    struct mic m = mic();
    struct hat h = hat();
    struct link cable = net_cable();
    struct air air = wifi_air();
    char devices[8][100];
    unsigned mb, free_mb;
    uint32_t ms = now();
    card_size(&mb, &free_mb);
    add(&j, "{\"system\":\"" SYSTEM "\",\"version\":\"" VERSION "\",\"board\":\"%s\",\"started\":\"%s\",\"up\":%u.%u,\"temperature\":%d,\"memory_mb\":{\"all\":%u,\"free\":%u}", CMachineInfo::Get()->GetMachineName(), started, ms / 1000, ms / 100 % 10,
        temperature(), (unsigned)(CMemorySystem::Get()->GetMemSize() >> 20), (unsigned)(CMemorySystem::Get()->GetHeapFreeSpace(HEAP_ANY) >> 20));
    add(&j, ",\"card\":{\"works\":%s,\"mb\":%u,\"free\":%u}", yes(card_works()), mb, free_mb);
    add(&j, ",\"screen\":{\"width\":%d,\"height\":%d,\"pages\":%d,\"fps\":%.1f,\"ms\":%.1f,\"cell\":%d,\"frames\":%u,\"turns\":%d,\"odd\":%u}", screen.w, screen.h,
        screen.pages, p.fps, p.ms, p.cell, p.frames, p.turns, p.odd);
    add(&j, ",\"look\":{\"voice\":%s,\"outward\":%s,\"text\":%s,\"console\":%s,\"power\":%s}", yes(look.voice), yes(look.outward),
        yes(look.words), yes(look.console), yes(look.power));
    add(&j, ",\"sound\":{\"level\":%.3f,\"peak\":%.3f,\"bass\":%.3f,\"voice\":%.3f,\"peak_hz\":%.1f,\"speaking\":%s}", p.sound.level,
        p.sound.peak, p.sound.bass, p.sound.voice, p.sound.peak_hz, yes(p.sound.speaking));
    add(&j, ",\"mic\":{\"there\":%s,\"hat\":%s,\"rate\":%u,\"channels\":%u,\"frames\":%lu,\"gain\":%d,\"name\":", yes(m.there), yes(m.hat), m.rate,
        m.channels, (unsigned long)m.frames, mic_gain());
    quoted(&j, m.name);
    if (const struct noise q = mic_noise(); q.known)
        add(&j, ",\"noise\":{\"left\":%.1f,\"right\":%.1f,\"tone_hz\":%d,\"tone\":%.1f}", q.left, q.right, q.hz, q.tone);
    add(&j, "},\"hat\":{\"there\":%s,\"button\":%s,\"name\":", yes(h.there), yes(h.button));
    quoted(&j, h.name);
    add(&j, "},\"pointer\":{\"x\":%d,\"y\":%d,\"buttons\":%d,\"wheel\":%d,\"moves\":%u}", pointer.x, pointer.y, pointer.buttons, pointer.wheel,
        pointer.moves);
    add(&j, ",\"ethernet\":{");
    add_link(&j, &cable);
    add(&j, "},\"wifi\":{\"wanted\":%s,\"state\":\"%s\",\"mhz\":%d,\"dbm\":%d,\"refused\":%d,", yes(air.wanted), air.state, air.mhz, air.dbm,
        air.refused);
    add_link(&j, &air.link);
    add(&j, ",\"name\":");
    quoted(&j, settings.wifi_name);
    add(&j, "},\"ssh\":{\"on\":%s,\"inside\":%d", yes(settings.ssh_keys), remote_inside(NULL, 0));
    struct speech sp = speech();                               // numbers only: whatever was said is nobody's business
    add(&j, "},\"speech\":{\"on\":%s,\"phrases\":%u,\"by\":[", yes(sp.on), sp.phrases);
    for (int i = 0; i < sp.writers; i++) {
        add(&j, i ? ",{\"name\":" : "{\"name\":");
        quoted(&j, sp.by[i].name);
        add(&j, ",\"busy\":%s,\"written\":%u,\"failed\":%u,\"lost\":%u,\"ms\":%d}", yes(sp.by[i].busy), sp.by[i].written, sp.by[i].failed,
            sp.by[i].lost, sp.by[i].ms);
    }
    add(&j, "]},\"usb\":[");
    int n = usb_list(devices, 8);
    for (int i = 0; i < n; i++) {
        if (i) add(&j, ",");
        quoted(&j, devices[i]);
    }
    add(&j, "],\"usb_frames\":{\"seen\":%u,\"late\":%u,\"skipped\":%u,\"longest\":%u}", usb_frames[0], usb_frames[1], usb_frames[2], usb_frames[3]);
    add(&j, ",\"usb_split\":[%u,%u,%u,%u,%u,%u,%u,%u]", usb_split[0], usb_split[1], usb_split[2], usb_split[3], usb_split[4], usb_split[5], usb_split[6], usb_split[7]);
    for (int i = 0; i < 40; i++) add(&j, "%s%u", i == 0 ? ",\"usb_when\":[[" : i % 8 ? "," : "],[", usb_when[i / 8][i % 8]);
    add(&j, "]]");
    add(&j, ",\"usb_every\":[%u,%u,%u,%u]", usb_every[0], usb_every[1], usb_every[2], usb_every[3]);
    bool tried, kept;
    update_state(&tried, &kept);
    add(&j, ",\"update\":{\"tried\":%s,\"kept\":%s}", yes(tried), yes(kept));
    const struct processor chip = processor();
    add(&j, ",\"processor\":{\"mhz\":%d,\"core\":%d,\"weak\":%u,\"hot\":%u},\"monitor\":{\"turn\":%.3f,\"wanted\":%d}", chip.mhz, chip.core, chip.weak, chip.hot, screen.turn / 1000.,
        settings.fps);
    add_times(&j);
    add(&j, "}");
    return (int)j.n;
}
