// The start on Linux: vnc.txt, and then the viewer. And what the bare Pi has in its hardware: a clock that starts it again when it hangs,
// a thermometer, random numbers.
#include "linux.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/sysinfo.h>
#include <sys/wait.h>
#include <unistd.h>

void say(const char *fmt, ...)
{
    char line[400];
    const uint32_t ms = now();
    int n = text(line, sizeof line, "[%4u.%u] ", ms / 1000, ms / 100 % 10);
    va_list a;
    va_start(a, fmt);
    n += text_list(line + n, sizeof line - 1 - n, fmt, a);
    va_end(a);
    line[n++] = '\n';
    if (write(STDOUT_FILENO, line, n) < 0) { }                 // nobody listens
}

bool read_file(const char *name, char *to, size_t size, size_t *length)
{
    const int f = open(name, O_RDONLY | O_CLOEXEC);
    size_t n = 0;
    ssize_t got = -1;
    while (f >= 0 && n < size - 1 && (got = read(f, to + n, size - 1 - n)) > 0) n += got;
    if (f >= 0) close(f);
    to[n] = 0;
    if (length) *length = n;
    return f >= 0 && got >= 0;
}

// ---- memory, heat, chance

CMemorySystem *CMemorySystem::Get(void) { static CMemorySystem m; return &m; }

size_t CMemorySystem::GetMemSize(void) const
{
    struct sysinfo s;
    return sysinfo(&s) ? 0 : (size_t)s.totalram * s.mem_unit;
}

size_t CMemorySystem::GetHeapFreeSpace(int heap) const         // what programs could still get
{
    char all[2048];
    if (heap != HEAP_LOW || !read_file("/proc/meminfo", all, sizeof all)) return 0;
    const char *free = strstr(all, "MemAvailable:");
    return free ? strtoull(free + 13, NULL, 10) << 10 : 0;
}

static void *picture;                                          // room for the largest screen of a server, 130 MB: the only thing that ...
static size_t picture_size;                                    // ... asks here. Linux gives the memory when something is written there

void *CMemorySystem::HeapAllocate(size_t size, int)
{
    picture = mmap(NULL, picture_size = size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return picture == MAP_FAILED ? picture = NULL : picture;
}

void picture_ends(void) { if (picture) madvise(picture, picture_size, MADV_DONTNEED); }          // and Linux gets it back

CCPUThrottle *CCPUThrottle::Get(void) { static CCPUThrottle t; return &t; }

unsigned CCPUThrottle::GetTemperature(void) const
{
    char degrees[32];
    return read_file("/sys/class/thermal/thermal_zone0/temp", degrees, sizeof degrees) ? strtoul(degrees, NULL, 10) / 1000 : 0;
}

uint32_t CBcmRandomNumberGenerator::GetNumber(void)
{
    uint32_t n;
    while (getrandom(&n, sizeof n, 0) != sizeof n) { }
    return n;
}

// ---- the watchdog: the viewer runs in a process of its own, and this one starts it again if it ever ends or hangs

static uint32_t *limit;                                        // both see it: until then the viewer has to say that it works

void CBcmWatchdog::Start(unsigned seconds) { if (limit) __atomic_store_n(limit, now() + seconds * 1000, __ATOMIC_RELAXED); }

static void guard(void)                                        // returns in the viewer only
{
    limit = (uint32_t *)mmap(NULL, sizeof *limit, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (limit == MAP_FAILED) limit = NULL;
    for (;;) {
        CBcmWatchdog().Start(30);
        const pid_t viewer = fork();
        if (!viewer) {
            prctl(PR_SET_PDEATHSIG, SIGKILL);                  // nobody else would stop it
            return;
        }
        int how = 0;
        while (viewer > 0 && !waitpid(viewer, &how, WNOHANG)) {
            usleep(200000);
            if (!limit || (int32_t)(now() - __atomic_load_n(limit, __ATOMIC_RELAXED)) < 0) continue;
            say("viewer: it hangs");
            kill(viewer, SIGKILL);
            waitpid(viewer, &how, 0);
            break;
        }
        if (WIFSIGNALED(how)) say("viewer: it has ended (signal %d), and starts again", WTERMSIG(how));
        else say("viewer: it has ended (code %d), and starts again", WEXITSTATUS(how));
        usleep(1000000);
    }
}

// ---- what C++ wants to have. Its library would bring a megabyte of other things

void *operator new(size_t size)
{
    void *p = malloc(size);
    if (!p) abort();
    return p;
}
void operator delete(void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
extern "C" void __cxa_pure_virtual(void) { abort(); }

// ---- what somebody has asked for

static void model(char *to, size_t size)
{
    if (!read_file("/proc/device-tree/model", to, size) || !*to) text(to, size, "computer");
}

static void load(struct settings *s)
{
    static char file[65536];
    size_t n;
    const char *name = getenv("CATLAB_CARD");
    const bool found = read_file(name ? name : "/boot/vnc.txt", file, sizeof file, &n);
    settings_read(s, found ? file : NULL, n);
}

static int splash(void)                                        // the first picture. It stays until the viewer draws
{
    static struct settings s;
    load(&s);
    if (!screen_open(s.width, s.height, s.rotate)) return 1;
    desk_start(&screen, 0, true);
    screen_show({ 0, 0, screen.w, screen.h });
    return 0;
}

class First : public CTask                                     // what the program has started with is a task, too
{
public:
    First(void) : CTask(0) { SetName("main"); }
    void Run(void) override { }
};

int main(int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "";
    static struct settings s;
    char board[80];
    if (!strcmp(what, "splash")) return splash();
    if (!strcmp(what, "config") && argc == 3) return configure(argv[2]);
    if (strcmp(what, "view")) {
        say("%s splash | config FOLDER | view", *argv);
        return 2;
    }
    model(board, sizeof board);
    guard();
    say("rpi-vnc-openwrt on a %s", board);
    load(&s);
    if (*s.error) say("%s", s.error);
    if (s.start) say("start in vnc.txt does nothing in this version");
    if (s.idle_dns) say("dns in vnc.txt does nothing, it needs a fixed address");
    new First;
    view(&s);
}
