// The shell: a line of words, and an answer. It runs at the serial port, on the screen with a USB keyboard (F1), and once for everybody who
// comes in with ssh (remote.cpp). All of them show the log, too.
#include "shell.h"
#include "../core/loops.h"
#include <circle/memory.h>
#include <circle/sched/scheduler.h>
#include <circle/serial.h>
#include <circle/synchronize.h>
#include <circle/util.h>
#include <fatfs/ff.h>
#include <string.h>

void Shell::print(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    int n = text_list(out, sizeof out, fmt, a);
    va_end(a);
    write(1, out, n);
}

// ---- the commands. Each gets all words of the line, and always four of them: those that nobody wrote are empty

static void help(Shell *, char **);

static const char *task_state(TTaskState s)
{
    return s == TaskStateReady ? "runs" : s == TaskStateSleeping ? "sleeps" : "waits";
}

static boolean task(CTask *t, const char *name, TTaskState state, TTaskFlags, void *shell)
{
    if (state != TaskStateTerminated) ((Shell *)shell)->print("%-28s %s\n", name, task_state(state));
    return TRUE;
}

static void ps(Shell *s, char **)
{
    CScheduler::Get()->EnumerateTasks(task, s);
    struct drawn p = picture();
    s->print("cores 1, 2, 3                the picture: %.1f a second, %.1f ms each, a soft part for %d x %d pixels\n", p.fps, p.ms, p.cell, p.cell);
}

static void mem(Shell *s, char **)
{
    auto m = CMemorySystem::Get();
    char mhz[20] = "";
    if (clock_mhz()) text(mhz, sizeof mhz, ", %d MHz", clock_mhz());
    s->print("%u MB, %.2f MB free. %d degrees%s. Running for %u seconds\n", (unsigned)(m->GetMemSize() >> 20),
             (double)m->GetHeapFreeSpace(HEAP_ANY) / (1 << 20), temperature(), mhz, now() / 1000);
}

static void link_line(Shell *s, const char *name, const struct link *l)
{
    s->print("%-10s%s  %s  %s\n", name, l->there ? l->mac : "does not work", l->up ? "connected" : "not connected",
             *l->address ? l->address : "no address");
}

static void net(Shell *s, char **)
{
    struct link c = net_cable();
    struct air a = wifi_air();
    if (HAS_ETHERNET || c.there) link_line(s, "ethernet", &c);
    if (a.wanted) link_line(s, "wifi", &a.link);
    else if (!HAS_ETHERNET && !c.there) s->print("there is no wifi_name in flow.txt on the card, and no network adapter in the USB socket\n");
}

static void wifi(Shell *s, char **)
{
    struct air a = wifi_air();
    if (!a.wanted) return s->print("off: there is no wifi_name in flow.txt on the card\n");
    s->print("%s: %s", settings.wifi_name, a.state);
    if (a.mhz) s->print(", %d MHz, %d dBm", a.mhz, a.dbm);
    if (a.refused) s->print(", refused %d times: is wifi_password in flow.txt right?", a.refused);
    s->print("\n");
}

static void usb(Shell *s, char **)
{
    char list[16][100];
    int n = usb_list(list, 16);
    for (int i = 0; i < n; i++) s->print("%s\n", list[i]);
    if (!n) s->print("nothing\n");
}

static void show_mic(Shell *s, char **)
{
    struct mic m = mic();
    struct drawn p = picture();
    struct hat h = hat();
    if (!m.hat) s->print("HAT: %s%s%s\n", h.there ? "" : "none, ", h.name, h.there && m.there ? ". It waits until no USB microphone is plugged in" : "");
    if (!m.there) return s->print("there is none\n");
    s->print("%s, %u Hz, %u channel%s, gain %d dB, %lu frames so far\n", m.name, m.rate, m.channels, m.channels == 1 ? "" : "s", mic_gain(),
             (unsigned long)m.frames);
    s->print("level %.3f, peak %.3f, bass %.3f, voice %.0f%%, strongest tone %.1f Hz: %s\n", p.sound.level, p.sound.peak, p.sound.bass,
             p.sound.voice * 100, p.sound.peak_hz, p.sound.speaking ? "somebody speaks" : "nobody speaks");
}

static void path(char *to, size_t size, const char *name) { text(to, size, "SD:/%s", *name == '/' ? name + 1 : name); }

static void ls(Shell *s, char **w)
{
    char p[256];
    DIR d;
    FILINFO f;
    awake stay;
    path(p, sizeof p, w[1]);
    if (!card_works() || !card_ok(f_opendir(&d, p))) return s->print("there is no such folder\n");
    bool ok;
    while ((ok = card_ok(f_readdir(&d, &f))) && *f.fname) {
        if (f.fattrib & (AM_HID | AM_SYS)) continue;
        if (f.fattrib & AM_DIR) s->print("%10s  %s/\n", "", f.fname);
        else s->print("%10lu  %s\n", (unsigned long)f.fsize, f.fname);
    }
    f_closedir(&d);
    if (!ok) s->print("the card does not answer\n");
}

static void cat(Shell *s, char **w)
{
    size_t n = 0;
    char *file = card_read(w[1], &n);
    if (!file) return s->print("there is no such file\n");
    bool plain = true;
    for (size_t i = 0; i < n; i++) plain = plain && file[i];
    if (!plain) s->print("this is no text\n");
    for (size_t at = 0, next; plain && at < n; at += next) {
        size_t length = line_end(file + at, n - at, &next), shown = settings_shown(file + at, length);
        for (size_t i = at; i < at + shown; i++)
            if ((unsigned char)file[i] < ' ' && file[i] != '\t') file[i] = '.';
        for (size_t i = 0; i < shown; i += 2000) s->print("%.*s", shown - i < 2000 ? (int)(shown - i) : 2000, file + at + i);
        s->print(shown < length ? " = (not shown)\n" : "\n");
    }
    if (n == CARD_READ) s->print("(this was the beginning)\n");
    delete[] file;
}

// What a claw-linux before this start has written down of itself (its src/recorder.c): two slots at 446 MB. Only looks
static void show_linux(Shell *s, char **w)
{
    for (int slot = 0; slot < 2; slot++) {
        const volatile unsigned *const at = (const volatile unsigned *)((446ul << 20) + (unsigned long)slot * (512ul << 10));
        if (at[0] != 0x57414c43 || at[1] != 0x00474f4c || at[4] > (512u << 10) - 32) { s->print("slot %d: nothing (%x %x)\n", slot, at[0], at[1]); continue; }
        const unsigned n = at[4];
        s->print("slot %d: run %u, %u bytes\n", slot, at[2], n);
        char line[161];
        unsigned k = 0;
        for (unsigned i = 0; i < n; i++) {
            const unsigned char c = (unsigned char)(at[8 + i / 4] >> (i % 4 * 8));
            if (c == '\n' || k == sizeof line - 1) { line[k] = 0, k = 0, s->print("%s\n", line); if (c == '\n') continue; }
            line[k++] = c >= ' ' && c < 127 ? (char)c : '?';
        }
        if (k) line[k] = 0, s->print("%s\n", line);
    }
    (void)w;
}

static void show_log(Shell *s, char **)
{
    char line[LOG_LENGTH];
    unsigned end = log_count();
    for (unsigned n = end < LOG_LINES ? 0 : end - LOG_LINES; n < end; n++)
        if (log_line(n, line)) s->print("%s\n", line);
}

static void show_state(Shell *s, char **)
{
    static char all[8000];
    const int n = state(all, sizeof all);
    for (int i = 0; i < n; i += 2000) s->print("%.*s", n - i < 2000 ? n - i : 2000, all + i);              // print() has room for 4200
    s->print("\n");
}

static bool put(FIL *f, const void *from, size_t n)
{
    awake stay;
    UINT done = 0;
    return card_ok(f_write(f, from, n, &done)) && done == n;
}

static void record(Shell *s, char **w)
{
    static const unsigned LEAST = 2048, MOST = 16384;          // frames for the card at once: all that waits, for that is quicker than bit by bit
    struct mic m = mic();
    int seconds;
    if (!number_read(w[1], 1, 3600, &seconds) || !*w[2]) return s->print("record SECONDS FILE, for example: record 10 hello.wav\n");
    if (!m.there) return s->print("there is no microphone\n");
    char p[256];
    FIL f;
    path(p, sizeof p, w[2]);
    if (!card_works() || !card_ok(f_open(&f, p, FA_WRITE | FA_CREATE_NEW))) return s->print("%s: it exists already, or it cannot be made\n", w[2]);

    // The samples as the microphone sent them: gain is only for the picture. The file is a good one at any time, even if somebody pulls the
    // plug: its head says from the start how long it shall become, and the card knows each second how long it is
    auto frames = new int16_t[MOST][2];
    uint64_t at = mic_frames(), total = (uint64_t)seconds * m.rate, done = 0, safe = 0;
    struct { char riff[4]; uint32_t size; char wave[8]; uint32_t n; uint16_t kind, channels; uint32_t rate, bytes; uint16_t block, bits; char data[4];
             uint32_t length; } head = { { 'R', 'I', 'F', 'F' }, 0, { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' }, 16, 1, 2, m.rate, m.rate * 4, 4, 16,
                                         { 'd', 'a', 't', 'a' }, (uint32_t)total * 4 };
    static_assert(sizeof head == 44);
    head.size = head.length + 36;
    const char *trouble = put(&f, &head, sizeof head) ? NULL : "the card is full, or broken";
    while (!trouble && done < total) {
        const uint32_t left = total - done, since = now();
        uint32_t there;
        while ((there = mic_frames() - at) < least(left, LEAST) && now() - since < 1000) let_others(5);
        const uint32_t n = least(least(there, MOST), left);
        if (there < least(left, LEAST)) trouble = "the microphone is silent";
        else if (s->stopped()) trouble = "nobody waits for it any more";
        else if (mic().rate != m.rate) trouble = "another microphone has taken over, with another rate";
        else if (!mic_copy(at, frames, n)) trouble = "the card is too slow";
        else if (!put(&f, frames, n * 4)) trouble = "the card is full, or broken";
        else at += n, done += n;
        if (trouble || done - safe < m.rate) continue;
        awake stay;
        if (!card_ok(f_sync(&f))) trouble = "the card is full, or broken";
        safe = done;
    }
    delete[] frames;
    head.length = (uint32_t)done * 4;
    head.size = head.length + 36;
    if (done < total && (!card_ok(f_lseek(&f, 0)) || !put(&f, &head, sizeof head))) trouble = "the card is full, or broken";
    awake stay;
    if (!card_ok(f_close(&f))) trouble = "the card is full, or broken";
    else if (!done) card_ok(f_unlink(p));                      // nothing was recorded: the name can be used again
    s->print("%s: %.1f seconds%s%s\n", w[2], (double)done / m.rate, trouble ? ", then it stopped: " : "", trouble ? trouble : "");
}

static void print_said(Shell *s, unsigned number)
{
    const struct spoken *now = speech_spoken(number);
    if (!now) return;
    auto copy = new struct spoken(*now);                       // the others go on while this gets printed
    const struct spoken &k = *copy;
    struct speech all = speech();
    s->print("%u: %.1f seconds\n", k.number, k.seconds);
    for (int i = 0; i < all.writers; i++) {
        const struct writing *w = &k.by[i];
        s->print("  %-12s", all.by[i].name);
        if (w->state == SAID_WAITS) s->print("%6s    ...\n", "");
        else s->print("%6.1f s  %s\n", w->ms / 1000., w->text);
    }
    delete copy;
}

static void said(Shell *s, char **)
{
    unsigned last = speech().phrases;
    if (!last) return s->print("nobody has said anything yet, or nobody writes it down\n");
    for (unsigned n = last > 8 ? last - 7 : 1; n <= last; n++) print_said(s, n);
}

static void hear(Shell *s, char **w)
{
    if (!*w[1]) return s->print("hear FILE.wav\n");
    char p[256];
    path(p, sizeof p, w[1]);
    unsigned before = speech().phrases;
    const char *trouble = speech_hear(p, print_said, [](Shell *shell) { return shell->stopped(); }, s);
    if (trouble) s->print("%s: %s\n", w[1], trouble);
    else if (speech().phrases == before) s->print("no voice in it\n");
}

static bool choice(Shell *s, char **w, const char *no, const char *yes, volatile bool *to)
{
    if (!strcmp(w[1], no)) *to = false;
    else if (!strcmp(w[1], yes)) *to = true;
    else return s->print("%s %s, or: %s %s\n", w[0], no, w[0], yes), false;
    return true;
}

static void set_look(Shell *s, char **w)
{
    if (choice(s, w, "porthole", "voice", &look.voice)) look.outward = look.voice;                // as with the V key
}

static void set_bars(Shell *s, char **w) { choice(s, w, "in", "out", &look.outward); }
static void set_text(Shell *s, char **w) { choice(s, w, "off", "on", &look.words); }
static void set_power(Shell *s, char **w) { choice(s, w, "off", "on", &look.power); }

// For a film in slow motion. A page that changes while the monitor is in the middle of a picture breaks the bar into two. LATE asks for the page
// so many hundredths of a turn after its beginning: then a break says that the firmware does not wait for the end of a picture
static void set_bar(Shell *s, char **w)
{
    int late = 0;
    if (*w[2] && !number_read(w[2], 0, 80, &late)) return s->print("bar on LATE, from 0 to 80 hundredths of a turn, for example: bar on 50\n");
    if (choice(s, w, "off", "on", &look.bar)) look.late = look.bar ? late : 0;
}

static void set_speech(Shell *s, char **w)
{
    volatile bool on = speech().on;
    if (!choice(s, w, "off", "on", &on)) return;
    speech_turn(on);
    if (on && !speech().on) s->print("nobody is there who could write it down: no ears.bin on the card, no send_to in flow.txt, or not ready yet\n");
}

static void set_gain(Shell *s, char **w)
{
    int db = mic_gain();
    if (*w[1] && !number_read(w[1], -20, 40, &db)) return s->print("gain DB, from -20 to 40, for example: gain 6\n");
    mic_gain(db);
    s->print("%d dB\n", mic_gain());
}

static void again(Shell *s, char **)
{
    s->goodbye();
    restart();
}

static void leave(Shell *s, char **)
{
    if (!s->leave()) s->print("this shell has no end. Only one that came with ssh does\n");
}

static void crash(Shell *s, char **)
{
    s->goodbye();                                              // else ssh waits for a Pi that does not say anything any more
    let_others(100);
    *(volatile int *)0xDEAD00000000 = 1;                       // there is no such memory
}

static double ms(const struct spent &s) { return s.n ? (double)s.us / s.n / 1000 : 0; }

static void show_times(Shell *s, char **w)
{
    static const char *const step_name[FLOW_STEPS] = { "step 1, rim and bars", "step 2, soft parts", "step 3, pixels, text" };
    if (!strcmp(w[1], "new")) return times_new();
    if (*w[1]) return s->print("times, or: times new\n");
    const struct times all = times();
    s->print("counted for %u s. ms, on average and the longest\n", times_since() / 1000);
    for (int kind = 0; kind < TIMES_KINDS; kind++) {
        const struct times t = times(kind);
        const unsigned n = t.picture.n;
        s->print("%s: %u pictures\n", kind == TIMES_QUIET ? "no phrase to write down" : "while a phrase gets written down, by core 3", n);
        if (!n) continue;
        double steps = 0;
        s->print("  %-22s%8.3f%9.3f\n", "a picture", ms(t.picture), t.picture.most / 1000.);
        for (const struct spent &step : t.step) steps += (double)step.us / 1000 / n;
        s->print("  %-22s%8.3f\n", "= sound, words", ms(t.picture) - steps);
        for (int step = 0; step < FLOW_STEPS; step++) {
            s->print("  + %-20s%8.3f%9.3f   of it work on core", step_name[step], ms(t.step[step]), t.step[step].most / 1000.);
            for (int core = 1; core < CORES; core++) s->print("%s %d: %.3f", core > 1 ? "," : "", core, (double)t.draw[core][step].us / 1000 / n);
            s->print("\n");
        }
        s->print("  %-22s%8.3f%9.3f   (%u of them)\n", "the page gets shown", ms(t.flip), t.flip.most / 1000., t.flip.n);
        s->print("  turns of the monitor that a picture stayed:");
        for (int i = 0; i < TIMES_HELD; i++) s->print("%s %d%s: %u", i ? "," : "", i, i == TIMES_HELD - 1 ? " or more" : "", t.held[i]);
        s->print(". %u came at another turn than planned\n", t.odd);
    }
    s->print("now a picture should stay for %d turn%s of the monitor", picture().turns, picture().turns == 1 ? "" : "s");
    if (screen.turn) s->print(", %.2f ms each", screen.turn / 1000.);
    s->print("\nphrases written down: %u", all.phrases);
    if (all.phrases) s->print(". The last one began %u ms after its last word and took %u ms; pieces done by core 0: %u, 1: %u, 2: %u, 3: %u", all.waited_ms, all.worked_ms, all.phrase_pieces[0], all.phrase_pieces[1],
                              all.phrase_pieces[2], all.phrase_pieces[3]);
    if (all.guesses_right + all.guesses_wrong) s->print(". Begun in a pause: %u, in vain: %u", all.guesses_right + all.guesses_wrong, all.guesses_wrong);
    s->print("\n");
    for (int core = 0; core < CORES; core++)
        if (all.hear[core].n) s->print("  core %d: %u pieces of speech, %.3f ms each, the longest %.3f\n", core, all.hear[core].n, ms(all.hear[core]), all.hear[core].most / 1000.);
    const struct processor p = processor();
    s->print("processor: %d MHz, and %d MHz for what leads to the memory. %d degrees, held back %u times for the voltage, %u times for the heat\n", p.mhz, p.core, p.degrees,
             p.weak, p.hot);
}

static void loops(Shell *s, char **w)
{
    const char *const way[] = { "auto", "old", "new", "deep" };
    int to = -1;
    if (*w[1]) {
        for (int i = 0; i < 4; i++)
            if (!strcmp(w[1], way[i])) to = i;
        if (to < 0) return s->print("loops auto, or: loops old, or: loops new, or: loops deep (new, and the halves eight deep)\n");
        loops_take(to - 1);
    }
    const struct race *r;
    for (int i = 0; (r = loops_race(i)); i++) {
        s->print("%-7s", r->name);
        for (int k = 0; k < r->ways; k++) s->print(" %s %u us%s,", loops_name(k), r->us[k], r->same[k] ? "" : " (OTHER RESULTS)");
        s->print(" chosen at the start: %s. Now: %s\n", loops_name(r->way), loops_name(loops_way(i)));
    }
}

static const struct command { const char *name, *words, *what; void (*run)(Shell *s, char **words); } commands[] = {
    { "help", "", "this list", help },
    { "look", "porthole|voice", "how the orb looks (key V)", set_look },
    { "bars", "in|out", "where its bars point (space bar)", set_bars },
    { "text", "on|off", "the lines of text on it (key H)", set_text },
    { "power", "on|off", "the flames (hold Ctrl)", set_power },
    { "gain", "[DB]", "how loud the microphone counts, -20 to 40 (keys + and -)", set_gain },
    { "mic", "", "the microphone, and what it hears", show_mic },
    { "record", "SECONDS FILE", "from the microphone to the card, as a WAV file", record },
    { "tone", "[HZ SECONDS]", "a soft tone where the voice comes out: the 3.5 mm socket, or the HAT", speaker_tone },
    { "said", "", "what was said, as the model on the card and the computers in flow.txt have written it down", said },
    { "hear", "FILE", "writes down what is said in a WAV file on the card", hear },
    { "speech", "on|off", "listens for words, or not", set_speech },
    { "net", "", "Ethernet and Wi-Fi: addresses", net },
    { "wifi", "", "how it goes with Wi-Fi", wifi },
    { "usb", "", "what is plugged in", usb },
    { "ls", "[FOLDER]", "the files on the card", ls },
    { "cat", "FILE", "shows one", cat },
    { "ps", "", "who does what", ps },
    { "mem", "", "memory, temperature", mem },
    { "times", "[new]", "how fast everything really is; new: counts from now on", show_times },
    { "state", "", "everything, as one line of JSON; also at http://ADDRESS/state", show_state },
    { "log", "", "what happened", show_log },
    { "linux", "", "what a claw-linux before this start has left in the memory", show_linux },
    { "exit", "", "ends this shell, if you came with ssh (or Ctrl-D)", leave },
    { "reboot", "", "starts again", again },
    { "layer", "[off]", "tries whether the display hardware enlarges a small picture over ours, for a minute", gpu_layer },
    { "gpu", "", "tries whether the 3D part of a Raspberry Pi 3 draws for us, and how fast", gpu_probe },
    { "crash", "", "breaks the system, to see what it looks like. Only the power switch helps after that, or the watchdog after \"try\"", crash },
    { "loops", "[auto|old|new|deep]", "which loops suit this processor, and how fast each one was at the start", loops },
    { "bench", "flow|ears FILE", "the same work again and again, to compare versions", bench },
    { "pmu", "[off]", "counts inside of the processor from now on; again: shows it", pmu },
    { "bar", "on [LATE]|off", "a white bar that moves by the same step in each turn of the monitor, to film it", set_bar },
    { "try", "SHA256", "starts the kernel that comes along with this, over ssh with the key of update_key. The card stays as it is", update_try },
    { "keep", "", "writes the system that was started with \"try\" onto the card", update_keep },
    { "back", "", "the one before it again, from the next start on", update_back },
};

static void help(Shell *s, char **)
{
    for (const struct command &c : commands) s->print("%-7s%-21s%s\n", c.name, c.words, c.what);
}

int Shell::run(void)
{
    char *word[4] = { };
    int n = 0;
    for (char *at = line; n < 4; n++) {
        while (*at == ' ') at++;
        word[n] = at;
        while (*at && *at != ' ') at++;
        if (*at) *at++ = 0;
    }
    if (!*word[0]) return 0;
    for (const struct command &c : commands)
        if (!strcasecmp(word[0], c.name)) return failed = 0, halted = false, c.run(this, word), failed;
    print("%s? \"help\" lists what there is\n", word[0]);
    return 127;
}

// ---- the loop of all

bool Shell::tell_log(void)
{
    unsigned end = log_count();
    if (quiet || told == end) return false;
    char text[LOG_LENGTH + 1];
    hide();
    if (end - told > LOG_LINES) told = end - LOG_LINES;
    for (; told != end; told++) {
        if (!log_line(told, text)) continue;
        size_t n = strlen(text);
        text[n++] = '\n';
        write(0, text, n);
    }
    show();
    return true;
}

void Shell::Run(void)
{
    for (show(); !over;) {
        tell_log();
        char keys[64];
        int n = early_n;
        memcpy(keys, early, sizeof keys);                      // what was typed while the last command ran comes first
        early_n = 0;
        if (!n) n = read(keys, sizeof keys);
        bool changed = false;
        for (int i = 0; i < n && !over; i++) {
            enum edit e = edit(keys[i]);
            changed |= e == EDIT_CHANGED;
            if (e != EDIT_DONE && e != EDIT_STOP) continue;
            if (e == EDIT_DONE) status = run();
            if (!over && !tell_log()) show();
            changed = false;
        }
        if (changed) hide(), show();
        let_others(n > 0 ? 0 : 10);                            // somebody who types waits for nothing, and a file that comes in goes on
    }
}

// ---- with a terminal

void Terminal::write(int, const char *s, size_t n)
{
    char some[256];                                            // in pieces that are not too small: ssh packs each one for itself
    size_t used = 0;
    for (size_t i = 0; i < n; i++) {
        if (used > sizeof some - 2) send(some, used), used = 0;
        if (s[i] == '\n' && !quiet) some[used++] = '\r';
        some[used++] = s[i];
    }
    if (used) send(some, used);
}

enum edit Terminal::edit(char c)
{
    enum edit e = editor_key(&keys, c);
    if (e != EDIT_DONE && e != EDIT_STOP) return e;
    text(line, sizeof line, "%s", keys.line);
    if (quiet) return e;
    hide();
    text(whole, sizeof whole, "flow> %s\n", e == EDIT_DONE ? line : "^C");
    write(1, whole, strlen(whole));
    return e;
}

void Terminal::hide(void) { if (!quiet) send("\r\x1b[K", 4); }

void Terminal::show(void)
{
    if (quiet) return;
    int n = text(whole, sizeof whole, "flow> %s", keys.n ? keys.line : "");
    send(whole, n);
}

class Serial : public Terminal
{
public:
    Serial(CSerialDevice *p) : Terminal("shell"), port(p) { port->SetOptions(0); }

protected:
    int read(char *to, int max) override { return port->Read(to, max); }           // below 0: something was wrong on the line
    void send(const char *s, size_t n) override
    {
        while (n) {
            int done = port->Write(s, n);
            if (done > 0) s += done, n -= done;
            else let_others(2);                                // its buffer is full: 11 characters leave it in a millisecond
        }
    }

private:
    CSerialDevice *port;
};

// ---- on the screen: cores.cpp draws it

static char pressed[256];
static unsigned pressed_in, pressed_out;

void shell_key(const char *keys)
{
    for (; *keys; keys++) {
        unsigned n = pressed_in;
        if (n - __atomic_load_n(&pressed_out, __ATOMIC_ACQUIRE) == sizeof pressed) return;
        pressed[n % sizeof pressed] = *keys;
        __atomic_store_n(&pressed_in, n + 1, __ATOMIC_RELEASE);
    }
}

class Screen : public Shell
{
public:
    Screen(void) : Shell("console") { }

protected:
    void write(int kind, const char *s, size_t n) override
    {
        alone me(console_lock);
        console_put(&console, kind, s, n);
    }
    int read(char *to, int max) override
    {
        int n = 0;
        for (; n < max && pressed_out != __atomic_load_n(&pressed_in, __ATOMIC_ACQUIRE); n++) {
            to[n] = pressed[pressed_out % sizeof pressed];
            __atomic_store_n(&pressed_out, pressed_out + 1, __ATOMIC_RELEASE);
        }
        return n;
    }
    enum edit edit(char c) override
    {
        alone me(console_lock);
        enum edit e = editor_key(&typed, c);
        if (e != EDIT_DONE) return e;
        int n = text(line, sizeof line, "%s", typed.line);
        console_put(&console, 1, "flow> ", 6);
        console_put(&console, 1, line, n);
        console_put(&console, 1, "\n", 1);
        return e;
    }
};

void shell_start(CSerialDevice *port)
{
    if (port) {
        new Serial(port);
    } else {
        console_start(&console, (screen.w - 44) / letters_small.w);
        new Screen;
    }
}
