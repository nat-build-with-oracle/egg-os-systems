// A false model inside the Pi, in the place of "direct" (./build pack --false-model): for the first look at a real board. No key, no network, no other computer: what somebody
// says never leaves the Pi. It reads each question, forgets it, and gives one of three answers in turn, slowly, as a real model does. The log gets times and numbers, no words.
//
// The keeper hands it the same four files as "direct": 3 the port, 4 the key (closed at once; the keeper of this package has not read one), 5 the log, 6 the line on the monitor
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { HEAD = 16 << 10, BODY = 4 << 20, THINKS_MS = 2500, PIECE = 18, PAUSE_MS = 60 };       // PIECE: bytes, six Thai letters
static const char *const answers[] = {
    "สวัสดีครับ ผมคือ thClaws บน Raspberry Pi เครื่องนี้ ตอนนี้ยังเป็นโมเดลปลอมสำหรับทดสอบครับ",
    "ได้ยินแล้วครับ คำตอบนี้เตรียมไว้ล่วงหน้า ไม่ได้มาจากโมเดลจริง\nเสียงที่พูดเข้ามาไม่ได้ออกไปนอกเครื่องนี้ครับ",
    "คำตอบนี้ยาวหน่อยนะครับ เพื่อให้ลองกดปุ่มให้เงียบได้\nประโยคที่สอง ลูกกลมบนจอควรขยับไปเรื่อย ๆ ขณะที่ผมพูด\n"
    "ประโยคที่สาม ตัวหนังสือควรอ่านได้ชัดจากระยะไกล\nประโยคที่สี่ ถ้ากดปุ่มสั้น ๆ ตอนนี้ เสียงควรเงียบทันที\nประโยคสุดท้าย จบการทดสอบแล้วครับ",
};
static int asked;

static void rest(int ms) { nanosleep(&(struct timespec){ ms / 1000, ms % 1000 * 1000000L }, NULL); }
static long now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static bool all(int fd, const char *b, size_t n) { for (ssize_t w; n; b += w, n -= (size_t)w) if ((w = send(fd, b, n, 0)) <= 0) return false; return true; }
static void say(const char *what) { char l[200]; const int n = snprintf(l, sizeof l, "<5>claw: FALSE MODEL: %s\n", what); if (write(5, l, (size_t)n)) {} }

static void trace(char kind, const char *what) { char l[200]; const int n = snprintf(l, sizeof l, "D %ld %c %s\n", now(), kind, what); if (write(6, l, (size_t)n)) {} }        // for the page Debug, as "direct" does

static size_t in_json(char *to, const char *from, size_t n)    // only what stands in the answers above: a new line is the one sign that must not stay as it is
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) if (from[i] == '\n') to[o++] = '\\', to[o++] = 'n'; else to[o++] = from[i];
    return to[o] = 0, o;
}
static bool event(int fd, const char *delta, const char *why)
{
    char b[600];
    const int n = snprintf(b, sizeof b, "data: {\"id\":\"x\",\"object\":\"chat.completion.chunk\",\"created\":0,\"model\":\"false-model\",\"choices\":[{\"index\":0,\"delta\":%s,\"finish_reason\":%s}]}\n\n", delta, why);
    return all(fd, b, (size_t)n);
}

static void *visitor(void *arg)
{
    const int fd = (int)(long)arg;
    char *head = malloc(HEAD + 1), *end = NULL, line[120]; size_t have = 0; const long begin = now();
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &(struct timeval){ 20, 0 }, sizeof(struct timeval)), setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &(struct timeval){ 30, 0 }, sizeof(struct timeval));
    for (ssize_t r; head && !end && have < HEAD && (r = read(fd, head + have, HEAD - have)) > 0; end = strstr(head, "\r\n\r\n")) have += (size_t)r, head[have] = 0;
    const char *length = end ? strcasestr(head, "\r\ncontent-length:") : NULL; const long size = length ? atol(length + 17) : 0;
    if (!end || strncmp(head, "POST /v1/chat/completions ", 26) || size < 1 || size > BODY) {
        static const char no[] = "HTTP/1.1 400 Bad Request\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
        all(fd, no, sizeof no - 1), say("that was no question");
    } else {
        long left = size - (long)(have - (size_t)(end + 4 - head));
        for (ssize_t r; left > 0 && (r = read(fd, head, left < HEAD ? (size_t)left : HEAD)) > 0;) left -= r;
        explicit_bzero(head, HEAD);
        const int n = __atomic_fetch_add(&asked, 1, __ATOMIC_RELAXED); const char *t = answers[n % (int)(sizeof answers / sizeof *answers)];
        snprintf(line, sizeof line, "question %d, %ld bytes", n + 1, size), say(line);
        snprintf(line, sizeof line, "the false model in this Pi, %ld bytes", size), trace('Q', line);
        static const char good[] = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n";
        rest(THINKS_MS);
        bool goes = !left && all(fd, good, sizeof good - 1) && event(fd, "{\"role\":\"assistant\",\"content\":\"\"}", "null"); const long first = now() - begin;
        while (goes && *t) {
            size_t p = strnlen(t, PIECE); while (p && (t[p] & 0xc0) == 0x80) p--;                 // never in the middle of a letter
            char text[2 * PIECE + 1], delta[2 * PIECE + 40]; in_json(text, t, p), snprintf(delta, sizeof delta, "{\"content\":\"%s\"}", text);
            goes = event(fd, delta, "null"), t += p, rest(PAUSE_MS);
        }
        goes = goes && event(fd, "{}", "\"stop\"") && all(fd, "data: [DONE]\n\n", 14);
        snprintf(line, sizeof line, "answer %d: first word after %ld ms, %s after %ld ms", n + 1, first, goes ? "all of it" : "BROKEN OFF", now() - begin), say(line), trace('A', line);
    }
    free(head), shutdown(fd, SHUT_WR), close(fd);
    return NULL;
}
static void *memory(void *arg)                                 // what is left, once a minute: nothing else in this system writes that down
{
    for (rest(20000);; rest(60000)) {
        FILE *f = fopen("/proc/meminfo", "re"); char l[100], out[100]; long k;
        while (f && fgets(l, sizeof l, f)) if (sscanf(l, "MemAvailable: %ld", &k) == 1) snprintf(out, sizeof out, "memory: %ld MB available", k / 1024), say(out);
        if (f) fclose(f);
    }
    return arg;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN), prctl(PR_SET_DUMPABLE, 0), close(4);
    if (!getuid()) return 2;
    static const char line[] = "S FALSE MODEL, in this Pi\n";
    if (write(6, line, sizeof line - 1)) {}
    say("there. No key, and nothing leaves this Pi");
    pthread_t t; pthread_attr_t a; pthread_attr_init(&a), pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED), pthread_attr_setstacksize(&a, 128 << 10);
    pthread_create(&t, &a, memory, NULL);
    for (;;) {
        const int fd = accept4(3, NULL, NULL, SOCK_CLOEXEC);
        if (fd < 0) rest(100); else if (pthread_create(&t, &a, visitor, (void *)(long)fd)) close(fd);
    }
}
