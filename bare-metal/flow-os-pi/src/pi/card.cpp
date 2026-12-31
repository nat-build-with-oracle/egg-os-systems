// The SD card: our settings, the program of the Wi-Fi chip, and the recordings. FAT32, as the firmware of the Pi needs it.
#include "pi.h"
#include <SDCard/emmc.h>
#include <circle/devicenameservice.h>
#include <circle/interrupt.h>
#include <circle/timer.h>
#include <fatfs/ff.h>
#include <fatfs/diskio.h>
#include <string.h>

static CEMMCDevice *card;
static FATFS files;
static bool works;

// ---- A system that came over the network has its card with it, in the memory (along.S). What gets written there is gone with the power. The card in the
// socket belongs to the boot loader that has fetched us (net-boot-pi): it says which Wi-Fi to use, and nothing is ever written to it

extern "C" { extern char card_along[] __attribute__((weak)), card_along_end[] __attribute__((weak)); }

class Along : public CDevice
{
public:
    Along(void)
    {
        auto b = (const uint8_t *)card_along;                  // its first sector says how large the disk is. The end is empty, and has not come along
        const size_t sectors = b[19] | b[20] << 8;
        have = (size_t)(card_along_end - card_along);
        size = (sectors ? sectors : b[32] | b[33] << 8 | b[34] << 16 | (size_t)b[35] << 24) * FF_MAX_SS;
        if (size > have) rest = new char[size - have];
        if (rest) memset(rest, 0, size - have);
        else size = have;
    }
    u64 Seek(u64 to) override { return at = (size_t)to; }
    u64 GetSize(void) const override { return size; }
    int Read(void *to, size_t n) override { return copy((char *)to, NULL, n); }
    int Write(const void *from, size_t n) override { return copy(NULL, (const char *)from, n); }
    int IOCtl(unsigned long, void *) override { return 0; }

private:
    int copy(char *to, const char *from, size_t n)
    {
        if (at > size || n > size - at) return -1;
        for (size_t done = 0, some; done < n; done += some, at += some) {
            char *here = at < have ? card_along + at : rest + (at - have);
            some = at < have && n - done > have - at ? have - at : n - done;
            if (to) memcpy(to + done, here, some);
            else memcpy(here, from + done, some);
        }
        return (int)n;
    }
    size_t at = 0, have, size;
    char *rest = NULL;
};

bool card_came_along(void) { return card_along; }
static char *loader;                                           // what stands in the loader's boot.txt. It may have a password
static size_t loader_size;

bool card_works(void) { return works; }

// A card that did not answer may come back from another computer, or be another one. What FatFs still remembers of it, and wanted to write,
// must not get onto it then: it looks at the card anew the next time, and files that are open are none any more
bool card_ok(int result)
{
    if (result == FR_DISK_ERR || result == FR_INT_ERR || result == FR_NOT_READY) files.fs_type = 0;
    return result == FR_OK;
}

static bool mount(void)
{
    const FRESULT r = f_mount(&files, "SD:", 1);
    if (r != FR_OK) say("card: its files cannot be read (FatFs error %d)", r);
    return works = r == FR_OK;
}

bool card_start(void)
{
    awake stay;
    card = new CEMMCDevice(CInterruptSystem::Get(), CTimer::Get());
    bool there = card->Initialize();
    if (!there) say("card: there is no SD card that answers");
    if (card_along) {
        if (there && mount()) loader = card_read("boot.txt", &loader_size);
        works = false;
        f_mount(NULL, "SD:", 0);
        if (there) CDeviceNameService::Get()->RemoveDevice("emmc1", TRUE);
        CDeviceNameService::Get()->AddDevice("emmc1", new Along, TRUE);
        there = true;
        say("card: this system came over the network, and has its card in the memory. The one in the socket stays as it is");
    }
    if (!there || !mount()) return false;
    unsigned mb, free_mb;
    card_size(&mb, &free_mb);
    say("card: %u MB, %u MB free", mb, free_mb);
    return true;
}

char *card_loader(size_t *n)
{
    char *text = loader;
    loader = NULL;
    return *n = loader_size, text;
}

void card_size(unsigned *mb, unsigned *free_mb)
{
    *mb = *free_mb = 0;
    if (!works || !files.fs_type) return;
    awake stay;
    DWORD clusters;
    FATFS *f;
    if (!card_ok(f_getfree("SD:", &clusters, &f))) return;     // it may have to count them, on the card
    *mb = (unsigned)((uint64_t)(f->n_fatent - 2) * f->csize / 2048);
    *free_mb = (unsigned)((uint64_t)clusters * f->csize / 2048);
}

char *card_read(const char *name, size_t *n)
{
    awake stay;
    FIL f;
    char path[280];
    text(path, sizeof path, "SD:/%s", name);
    if (!works || !card_ok(f_open(&f, path, FA_READ))) return NULL;
    size_t size = f_size(&f);
    if (size > CARD_READ) size = CARD_READ;
    char *all = new char[size + 1];
    UINT got = 0;
    if (all && (!card_ok(f_read(&f, all, size, &got)) || got != size)) {
        delete[] all;
        all = NULL;
    }
    f_close(&f);
    if (!all) return NULL;
    all[size] = 0;
    *n = size;
    return all;
}

// Whoever pulls the plug in the middle of this leaves the old file, or the new one, but never half of one. Between the last two steps there is
// for a moment only the one with the other name: who reads it has to look there, too
bool card_write(const char *name, const void *from, size_t n)
{
    awake stay;
    FIL f;
    UINT done = 0;
    char path[280], first[280];
    text(path, sizeof path, "SD:/%s", name);
    text(first, sizeof first, "SD:/%s.new", name);
    if (!works || !card_ok(f_open(&f, first, FA_WRITE | FA_CREATE_ALWAYS))) return false;
    bool ok = card_ok(f_write(&f, from, (UINT)n, &done)) && done == n;
    ok = card_ok(f_close(&f)) && ok;                           // it is on the card after this
    if (ok) f_unlink(path);
    return ok && card_ok(f_rename(first, path));
}

size_t card_file(const char *name)
{
    awake stay;
    FILINFO info;
    char path[280];
    text(path, sizeof path, "SD:/%s", name);
    return works && card_ok(f_stat(path, &info)) && !(info.fattrib & AM_DIR) ? info.fsize : 0;
}

// FatFs asks the card once for each cluster of a file, and clusters can be as small as 1 KB. Here it only says where they are, and all that
// lie one after the other come at once: 40 times faster. The others have to wait for as long as one piece takes. 64 KB are 3 ms with a good
// card, but in the emulator they can be a second: then the pieces get smaller
bool card_load(const char *name, char *to, size_t n)
{
    enum { MOST = 64 << 10, LEAST = 2 << 10 };
    size_t at_once = MOST;
    FIL f;
    char path[280];
    text(path, sizeof path, "SD:/%s", name);
    awake stay;
    if (!works || !card_ok(f_open(&f, path, FA_READ))) return false;
    const size_t cluster = (size_t)files.csize * FF_MAX_SS;
    DWORD first = 0;
    size_t run = 0;                                            // so many bytes from there on
    bool ok = f_size(&f) == n;
    for (size_t at = 0; ok && (at < n || run); at += cluster) {
        if (at < n) ok = card_ok(f_lseek(&f, at + FF_MAX_SS < n ? at + FF_MAX_SS : n));                   // so f.clust is the one at this place
        if (ok && at < n && run && run < at_once && f.clust == first + run / cluster) {
            run += cluster;
            continue;
        }
        if (ok && run) {
            ok = ff_mutex_take(files.ldrv);
            const uint64_t start = clock_us();
            if (ok) ok = card_ok(disk_read(files.pdrv, (BYTE *)to, files.database + (LBA_t)(first - 2) * files.csize, (UINT)(run / FF_MAX_SS)) ? FR_DISK_ERR : FR_OK);
            ff_mutex_give(files.ldrv);
            const uint64_t took = clock_us() - start;
            if (took > 10000 && at_once > LEAST) at_once /= 2;
            if (took < 4000 && at_once < MOST) at_once *= 2;
            to += run;
            let_others();
        }
        first = f.clust;
        run = at < n ? cluster : 0;
    }
    f_close(&f);
    return ok;
}

// ---- a new file in the place of one that the Pi needs for its start. For the way there is a rule: whatever moment the power goes off, NAME.img is a
// whole one, the old or the new. FatFs cannot do that: it has to delete the old name before another file can get it. But where a file lies on the card
// and how long it is stands in its entry in the folder, 32 bytes that lie in one sector, and a card writes a sector as a whole or not at all. So the
// new file is written beside the old one, and then one sector turns the name over to it.
//
// Between the steps two names mean the same file for a moment. Deleting one of them would take the other one's data away: card_settle() finds that
// after a power cut, and takes only the name

static const char no_answer[] = "the card does not answer, or it is full";

struct entry { LBA_t sector; unsigned at; DWORD first, size; };                    // where it stands, and what it says

static void in_folder(char (&to)[80], const char *name, const char *end) { text(to, sizeof to, "SD:/%s%s", name, end); }

static bool entry_find(const char *path, struct entry *e)
{
    FIL f;
    *e = { };
    if (!card_ok(f_open(&f, path, FA_READ))) return false;
    *e = { f.dir_sect, (unsigned)(f.dir_ptr - files.win), f.obj.sclust, (DWORD)f.obj.objsize };
    return f_close(&f), files.fs_type == FS_FAT32 && e->sector && e->at <= FF_MAX_SS - 32;
}

static bool entry_point(const struct entry *e, DWORD first, DWORD size)            // this name now means that file. One sector gets written, once
{
    alignas(64) static BYTE sector[FF_MAX_SS], again[FF_MAX_SS];
    if (!ff_mutex_take(files.ldrv)) return false;
    // FatFs may have changed a sector for another task, a recording for example, and not have written it yet. Below it forgets what it has, so that comes first
    bool ok = !files.wflag || !disk_write(files.pdrv, files.win, files.winsect, 1);
    if (ok && files.wflag && files.winsect - files.fatbase < files.fsize && files.n_fats == 2)      // the table of clusters is there twice
        disk_write(files.pdrv, files.win, files.winsect + files.fsize, 1);
    if (ok) files.wflag = 0;
    ok = ok && !disk_read(files.pdrv, sector, e->sector, 1);
    BYTE *b = sector + e->at;
    const WORD high = (WORD)(first >> 16), low = (WORD)first;
    memcpy(b + 20, &high, 2);
    memcpy(b + 26, &low, 2);
    memcpy(b + 28, &size, 4);
    ok = ok && !disk_write(files.pdrv, sector, e->sector, 1) && !disk_ioctl(files.pdrv, CTRL_SYNC, NULL);
    ok = ok && !disk_read(files.pdrv, again, e->sector, 1) && !memcmp(sector, again, sizeof sector);
    if (!files.wflag) files.winsect = (LBA_t)-1;               // FatFs may still have the sector as it was
    ff_mutex_give(files.ldrv);
    return ok;
}

static bool name_drop(const char *path, const struct entry *e)                     // the name goes, the data stays: another name has it
{
    return entry_point(e, 0, 0) && card_ok(f_unlink(path));
}

// There is no file with the new name, or an empty one. Not with f_rename: a long name is several entries, and they can lie in two sectors. With the power off
// between these, a short name would stay that nobody looks for, and it would still mean the data of the file. So the old name loses the data first
static bool name_move(const char *from, const char *to)
{
    FIL f;
    struct entry had, gets;
    return card_ok(f_open(&f, to, FA_WRITE | FA_CREATE_ALWAYS)) && card_ok(f_close(&f)) && entry_find(from, &had) && had.first && entry_find(to, &gets)
        && entry_point(&gets, had.first, had.size) && name_drop(from, &had);
}

bool card_rename(const char *from, const char *to)
{
    awake stay;
    char a[80], b[80];
    in_folder(a, from, "");
    in_folder(b, to, "");
    return works && name_move(a, b);
}

const char *card_settle(const char *name)
{
    awake stay;
    char path[3][80];
    struct entry img, old, fresh;
    in_folder(path[0], name, ".img");
    in_folder(path[1], name, ".old");
    in_folder(path[2], name, ".new");
    if (!works || !entry_find(path[0], &img) || !img.first) return "the card has no such file, or it is not FAT32";
    entry_find(path[1], &old);
    entry_find(path[2], &fresh);
    if (fresh.first && (fresh.first == img.first || fresh.first == old.first)) {
        if (!name_drop(path[2], &fresh)) return no_answer;
        fresh = { };
    }
    if (old.first && old.first == img.first) {
        if (!name_drop(path[1], &old)) return no_answer;
        old = { };
    }
    if (!old.first && fresh.first && fresh.size) {             // it was written to its end, or its entry would not say how long it is
        if (!name_move(path[2], path[1])) return no_answer;
        fresh = { };
    }
    if (fresh.sector && !card_ok(f_unlink(path[2]))) return no_answer;             // nobody else has its data
    return NULL;
}

enum { AT_ONCE = 32 << 10 };                                   // the others get their turn in between

static bool file_is(const char *path, const char *what, size_t n)
{
    FIL f;
    UINT done;
    if (!card_ok(f_open(&f, path, FA_READ))) return false;
    bool ok = f_size(&f) == n;
    char *back = ok ? new char[AT_ONCE] : NULL;
    for (size_t at = 0; ok && at < n; at += done, let_others())
        ok = card_ok(f_read(&f, back, AT_ONCE, &done)) && done && !memcmp(back, what + at, done);
    f_close(&f);
    delete[] back;
    return ok;
}

bool card_has(const char *name, const char *what, size_t n)
{
    awake stay;
    char path[80];
    in_folder(path, name, ".img");
    return works && file_is(path, what, n);
}

const char *card_new(const char *name, const char *from, size_t n)
{
    awake stay;
    char path[80];
    FIL f;
    UINT done;
    in_folder(path, name, ".new");
    if (!works || !card_ok(f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS))) return no_answer;
    bool ok = true;
    for (size_t at = 0; ok && at < n; at += done, let_others()) {
        const UINT some = n - at < AT_ONCE ? (UINT)(n - at) : (UINT)AT_ONCE;
        ok = card_ok(f_write(&f, from + at, some, &done)) && done == some;
    }
    ok = card_ok(f_close(&f)) && ok;
    if (!ok) return f_unlink(path), no_answer;
    if (file_is(path, from, n)) return NULL;
    f_unlink(path);                                            // it is as long as it should be: card_settle() would take it for a whole one
    return "the card gives back something else than what was written to it";
}

const char *card_switch(const char *name)
{
    awake stay;
    char path[3][80];
    struct entry img, old, fresh;
    FIL f;
    in_folder(path[0], name, ".img");
    in_folder(path[1], name, ".old");
    in_folder(path[2], name, ".new");
    if (!works || !card_ok(f_open(&f, path[1], FA_WRITE | FA_CREATE_ALWAYS)) || !card_ok(f_close(&f))) return no_answer;       // the one before the last one goes
    if (!entry_find(path[0], &img) || !entry_find(path[1], &old) || !entry_find(path[2], &fresh) || !fresh.first || !fresh.size) return no_answer;
    if (!entry_point(&old, img.first, img.size)) return no_answer;
    if (!entry_point(&img, fresh.first, fresh.size)) return no_answer;             // here it happens
    return name_drop(path[2], &fresh) ? NULL : no_answer;
}

void card_rest(void)
{
    if (works) ff_mutex_take(files.ldrv);
    works = false;
}
