// Numbers in digits, and ๆ for a word that is said twice: see ears-tidy.h. No dictionary: only the words that are written down here.
#include "ears-tidy.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { DIGITS = 12, TEN = 12, MILLION = 17, POINT, WORDS };    // items below TEN are single digits
static const char *const word[WORDS] = { "ศูนย์", "หนึ่ง", "สอง", "สาม", "สี่", "ห้า", "หก", "เจ็ด", "แปด", "เก้า", "ยี่", "เอ็ด",
                                         "สิบ", "ร้อย", "พัน", "หมื่น", "แสน", "ล้าน", "จุด" };
enum { TWENTY = 10, ELEVEN = 11 };                             // ยี่ is only in 20 to 29, เอ็ด only at the end
static const uint8_t digit[DIGITS] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 2, 1 };
static const int size[] = { 10, 100, 1000, 10000, 100000 };    // from TEN on

static bool begins(const char *at, const char *with) { return !strncmp(at, with, strlen(with)); }

static bool sign(const char *at)               // a vowel or tone sign that belongs to the letter before it: U+0E30 to 3A, 45, 47 to 4E
{
    const uint8_t *p = (const uint8_t *)at;
    if (p[0] != 0xe0) return false;
    return (p[1] == 0xb8 && p[2] >= 0xb0 && p[2] <= 0xba) || (p[1] == 0xb9 && (p[2] == 0x85 || (p[2] >= 0x87 && p[2] <= 0x8e)));
}

static bool ends(const char *text, const char *end, const char *with)         // without spaces after it
{
    const size_t n = strlen(with);
    while (end > text && end[-1] == ' ') end--;
    return (size_t)(end - text) >= n && !memcmp(end - n, with, n);
}

// Which one stands here? -1: none, or it is the beginning of another word. new: nothing of a number stands directly before it
static int number_word(const char *at, bool new)
{
    // พันธุ์, ร้อยละ, เก้าอี้, หกล้ม, แสนยานุภาพ; then ranks, "tens of", names and sayings: those that stood most often in 2 GB of Thai texts.
    // true: only if it is new. สิบเอก is a sergeant, but หนึ่งร้อยสิบเอกสาร are 110 documents
    static const struct { int item; const char *next; bool new; } others[] = {
        { TEN + 2, "ธ", false }, { TEN + 1, "ละ", false }, { 9, "อี้", false }, { 6, "ล้ม", false }, { TEN + 4, "ยา", false },
        { TEN, "เอก", true }, { TEN, "ตรี", true }, { TEN, "โท", true }, { TEN, "ตำรวจ", true }, { TEN, "ๆ", true }, { TEN, " ๆ", true },
        { TEN, "สองปันนา", true }, { TEN, "สองจุไท", true }, { TEN, "ทิศ", true }, { TEN, "แปดมงกุ", true }, { TEN, "ปากว่า", true },
        { 3, "ร้อยยอด", true }, { 3, "พันโบก", true } };
    for (int i = 0; i < WORDS; i++) {
        if (!begins(at, word[i])) continue;
        const char *next = at + strlen(word[i]);
        if (sign(next)) return -1;                             // สามี
        const bool month = begins(next, "มกรา") || begins(next, "มีนา") || begins(next, "มิถุนา");
        if (new && i == 5 && begins(next, "ม") && !month) return -1;                                // ห้าม
        for (size_t k = 0; k < sizeof others / sizeof *others; k++)
            if (others[k].item == i && (new || !others[k].new) && begins(next, others[k].next)) return -1;
        return i;
    }
    return -1;
}

struct number { bool good, spelled; int value, digits; };      // spelled: digit after digit, "one nine two zero"; then digits says how many

static struct number read(const uint8_t *item, int n, bool year)
{
    struct number no = { false, false, 0, 0 }, r = { true, false, 0, 0 };
    int scales = 0;
    for (int i = 0; i < n; i++) scales += item[i] >= TEN;
    if (!n) return no;
    if (!scales) {
        bool zero = false;
        for (int i = 0; i < n; i++) {
            if (item[i] > 9) return no;
            zero |= item[i] == 0;
            r.value = n > 9 ? 0 : r.value * 10 + item[i];
        }
        r.spelled = n > 1, r.digits = n;
        r.good = n == 1 || n > 2 || zero;                      // "three four people" are not 34
        return r;
    }
    int last = -1, scale = 1000000;                            // last: a digit that waits for its scale
    for (int i = 0; i < n; i++) {
        if (item[i] < TEN) {
            if (last >= 0 || item[i] == 0) return no;
            if (item[i] == TWENTY && (i + 1 == n || item[i + 1] != TEN)) return no;
            if (item[i] == ELEVEN && (!i || i + 1 < n)) return no;
            last = digit[item[i]];
            continue;
        }
        const int new = size[item[i] - TEN];
        if (new >= scale) return no;
        if (last < 0 && !(new == 10 || (i == 0 && scales > 1))) return no;                          // "hundreds of", also ร้อยเอ็ด, a town
        r.value += (last < 0 ? 1 : last) * new;
        scale = new, last = -1;
    }
    if (last >= 0) {
        if (scale > 100 && !year) return no;                   // "two thousand five" is 2005, or 2500 on the market
        r.value += last;
    }
    return r;
}

static char *put(char *to, int value, bool commas)
{
    char s[16];
    int n = 0;
    do {
        if (commas && n % 4 == 3) s[n++] = ',';
        s[n++] = (char)('0' + value % 10);
    } while (value /= 10);
    while (n) *to++ = s[--n];
    return to;
}

// The number whose words begin at "at"; text..before is what stands in front of it. Writes it to "to" (below 40 bytes) and returns
// where its words end. NULL: there is none, or it stays in words; these go on until *stay then
static const char *number(const char *text, const char *before, const char *at, char *to, char **end, const char **stay)
{
    enum { MOST = 24 };
    uint8_t item[MOST];
    const char *after[MOST];                                   // where each word ends
    int n = 0;
    for (const char *p = at; n < MOST;) {
        const int i = number_word(p, !n || p[-1] == ' ');
        if (i < 0) break;
        item[n] = (uint8_t)i;
        p += strlen(word[i]);
        after[n++] = p;
        if (*p == ' ') p++;
    }
    if (!n) return NULL;
    *stay = after[n - 1];
    if (n == MOST) return NULL;
    while (n && item[n - 1] == POINT) n--;                     // จุด is a spot, too
    if (!n) return NULL;

    int point = -1, million = -1;
    for (int i = 0; i < n; i++) {
        if (item[i] == POINT) { if (point >= 0 || million >= 0) return NULL; point = i; }
        if (item[i] == MILLION) { if (million >= 0) return NULL; million = i; }
    }
    // "many tens of years", "in the tens", a sergeant, ช่างสิบหมู่: behind these สิบ alone is not 10, nor สิบล้าน ten million
    static const char *const tens[] = { "หลาย", "เป็น", "นับ", "หลัก", "กี่", "นาย", "ช่าง" };
    if (item[0] == TEN && (n == 1 || (n == 2 && item[1] == MILLION)))
        for (size_t k = 0; k < sizeof tens / sizeof *tens; k++) if (ends(text, before, tens[k])) return NULL;

    static const char *const years[] = { "ปี", "ศักราช", "ค.ศ.", "พ.ศ.", "คศ", "พศ", "ทศวรรษ", "ทศวรรษที่" };
    bool year = false;
    for (size_t k = 0; k < sizeof years / sizeof *years; k++) year |= ends(text, before, years[k]);
    const int whole = point >= 0 ? point : million >= 0 ? million : n, head = million >= 0 ? million : n;
    const struct number a = read(item, whole, year);
    if (!a.good || (a.spelled && (point >= 0 || million >= 0))) return NULL;
    const char *last = after[n - 1];
    const char *next = last + (*last == ' ');
    const bool always = ends(text, before, "ร้อยละ") || ends(text, before, "วันที่") || begins(next, "เปอร์เซ็น") || begins(next, "นาฬิกา");
    if (point >= 0) {
        for (int i = point + 1; i < head; i++) if (item[i] > 9) return NULL;
        if (head - point < 2 || head - point > 9 || (million >= 0 && million + 1 < n)) return NULL;                   // จุดล้าน: no digit
        to = put(to, a.value, a.value >= 1000);
        *to++ = '.';
        for (int i = point + 1; i < head; i++) *to++ = (char)('0' + item[i]);
    } else if (million >= 0 && million + 1 < n) {              // two million and five hundred thousand
        const struct number b = read(item + million + 1, n - million - 1, false);
        if (!b.good || b.spelled || a.value > 999 || b.value < 1000) return NULL;
        to = put(to, a.value * 1000000 + b.value, true);
        *end = to;
        return last;
    } else if (a.spelled) {
        for (int i = 0; i < whole; i++) *to++ = (char)('0' + item[i]);
    } else {
        if (a.value < 10 && !always) return NULL;
        to = put(to, a.value, a.value >= 1000 && !(year && a.value < 3000));
    }
    if (million >= 0) {
        *to++ = ' ';
        memcpy(to, word[MILLION], strlen(word[MILLION]));
        to += strlen(word[MILLION]);
    }
    *end = to;
    return last;
}

static const char *twice(const char *at, size_t *n)            // a word that is said twice: its length, and where the second one ends
{
    static const char *const words[] = {
        "ต่าง", "อื่น", "เรื่อย", "จริง", "แรก", "หนึ่ง", "เก่า", "ใหม่", "เล็ก", "ใหญ่", "หลาย", "ทั่ว", "คล้าย", "ใกล้", "ไกล",
        "บ่อย", "ช้า", "เร็ว", "ค่อย", "ซ้ำ", "ยาก", "ง่าย", "สูง", "ยาว", "สั้น", "นาน", "ทุก", "กลุ่ม", "เด็ก", "พี่", "น้อง",
        "เพื่อน", "หมู่", "เฉย", "สบาย", "ลึก", "ตรง", "ชัด", "เบา", "หนัก", "พอ", "ด้าน", "คร่าว", "ต้น", "รอบ", "ใด", "เปล่า",
        "ลอย", "ดี", "มาก", "ร้อน", "สด", "แท้" };
    static const char *const others[] = { "กว่า", "ที่สุด", "ขึ้น", "ลง", "ใจ" };                     // "big, bigger" is not "big ones"
    for (size_t k = 0; k < sizeof words / sizeof *words; k++) {
        if (!begins(at, words[k])) continue;
        const char *p = at + (*n = strlen(words[k]));
        if (*p == ' ') p++;
        if (!begins(p, words[k])) continue;
        p += *n;
        bool other = sign(p);
        for (size_t i = 0; i < sizeof others / sizeof *others; i++) other |= begins(p, others[i]);
        if (!other) return p;
    }
    return NULL;
}

static bool apart(char c) { return !c || strchr(" .,;:!?()[]\"'/-%", c); }                            // no space is needed beside these

size_t ears_tidy(char *text)
{
    char *to = text;                           // what stands before it is done. It never overtakes "at": all that is written is shorter
    for (const char *at = text; *at;) {
        char made[64], *end = made;
        const char *next = NULL, *stay = at + 1;
        size_t n;
        if (!sign(at) && (next = number(text, to, at, made, &end, &stay))) {
            if (to > text && !apart(to[-1])) *to++ = ' ';
            memcpy(to, made, (size_t)(end - made));
            to += end - made;
            if (made[end - made - 1] >= '0' && made[end - made - 1] <= '9' && !apart(*next)) *to++ = ' ';               // not after ล้าน
        } else if (!sign(at) && (next = twice(at, &n))) {
            memmove(to, at, n);
            memcpy(to + n, " ๆ", 4);
            to += n + 4;
            if (!apart(*next)) *to++ = ' ';
        }
        if (next) at = next;
        else do *to++ = *at++; while (at < stay);
    }
    *to = 0;
    return (size_t)(to - text);
}
