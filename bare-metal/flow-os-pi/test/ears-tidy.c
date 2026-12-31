// Numbers and repeated words in Thai text (src/core/ears-tidy.c): examples, then nonsense out of the same words.
#include "../src/core/ears-tidy.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;
static uint32_t seed = 1;
static uint32_t any(uint32_t n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }

static const char *const example[][2] = {
    { "", "" },
    { "เกือบเจ็ดพันเกาะ", "เกือบ 7,000 เกาะ" },
    { "ในปีหนึ่งพันเจ็ดร้อยหกสิบเจ็ด ก็มี", "ในปี 1767 ก็มี" },
    { "จากหนึ่งร้อยสิบหกคน", "จาก 116 คน" },
    { "ทศวรรษที่ หนึ่งพันเก้าร้อยเจ็ดสิบ การ", "ทศวรรษที่ 1970 การ" },
    { "หนึ่งหมื่นเก้าพันห้าร้อยตารางกิโลเมตร", "19,500 ตารางกิโลเมตร" },
    { "ราวสี่แสนราย", "ราว 400,000 ราย" },
    { "ยี่สิบเอ็ดต่อยี่สิบคะแนน", "21 ต่อ 20 คะแนน" },
    { "วัยสิบเอ็ดปี", "วัย 11 ปี" },
    { "สูงสี่พันแปดร้อยเก้าสิบสองเมตร", "สูง 4,892 เมตร" },
    { "ในปีสองพันสิบ ผู้ที่", "ในปี 2010 ผู้ที่" },
    { "เทียบกับปีสองพันแปด", "เทียบกับปี 2008" },
    { "พ.ศ. สองพันห้าร้อยหกสิบเก้า", "พ.ศ. 2569" },
    { "ร้อยละแปดของสินค้า", "ร้อยละ 8 ของสินค้า" },
    { "ร้อยละแปดสิบของสินค้า", "ร้อยละ 80 ของสินค้า" },
    { "วันที่หกตุลาคม", "วันที่ 6 ตุลาคม" },
    { "ห้าเปอร์เซ็นต์", "5 เปอร์เซ็นต์" },
    { "ยี่สิบสองจุดห้า", "22.5" },
    { "ศูนย์จุดห้าเมตร", "0.5 เมตร" },
    { "สองจุดห้าล้านคน", "2.5 ล้านคน" },
    { "สิบห้าล้านคน", "15 ล้านคน" },
    { "สองล้านห้าแสนบาท", "2,500,000 บาท" },
    { "สองพันล้าน", "2,000 ล้าน" },
    { "หนึ่งเก้าเก้าห้า", "1995" },
    { "ศูนย์แปดหนึ่ง สองสามสี่ ห้าหกเจ็ดแปด", "0812345678" },
    { "พันห้าร้อยบาท", "1,500 บาท" },
    { "ร้อยยี่สิบบาท", "120 บาท" },
    { "สิบคน (ยี่สิบ)", "10 คน (20)" },
    { "และ12 สิบสอง", "และ12 12" },
    { "abcสิบสองdef", "abc 12 def" },
    { "สิบห้ามิลลิเมตร", "15 มิลลิเมตร" },
    { "สิบจุดในแผนที่", "10 จุดในแผนที่" },
    { "สิบ", "10" },
    { "วันที่ห้ามกราคม", "วันที่ 5 มกราคม" },
    { "วันที่ยี่สิบห้ามีนาคม", "วันที่ 25 มีนาคม" },
    { "ต่างต่าง", "ต่าง ๆ" },
    { "ในประเทศต่างต่างที่มี", "ในประเทศต่าง ๆ ที่มี" },
    { "ในช่วงแรก แรกของ", "ในช่วงแรก ๆ ของ" },
    { "วัฒนธรรมย่อยหนึ่งหนึ่งนั้น", "วัฒนธรรมย่อยหนึ่ง ๆ นั้น" },
    { "สิบสองคนอื่นอื่นยี่สิบ", "12 คนอื่น ๆ 20" },
    { "อีกสิบปี เป็นสิบสองปี", "อีก 10 ปี เป็น 12 ปี" },
    { "สิบล้านบาท นับสิบเอ็ดตัว", "10 ล้านบาท นับ 11 ตัว" },
    { "หนึ่งร้อยสิบเอกสาร ยี่สิบโทรศัพท์", "110 เอกสาร 20 โทรศัพท์" },
    { "หนึ่งร้อยสิบหมู่บ้าน ยี่สิบตำรวจ", "110 หมู่บ้าน 20 ตำรวจ" },
    { "หนึ่งพันสามร้อยยอด", "1,300 ยอด" },
    { "ห้าร้อย สิบเอกสมชาย", "500 สิบเอกสมชาย" },
    { "ยี่สิบ ห้ามเข้า", "20 ห้ามเข้า" },
    { "หนึ่งร้อย ห้าสิบคน", "150 คน" },
    { "รวมเป็นสิบล้านห้าแสนบาท", "รวมเป็น 10,500,000 บาท" },
};
static const char *const same[] = {                            // stays as it is
    "สามารถห้ามคนนั่งเก้าอี้", "พันธุ์ไม้ร้อยละ", "สามีภรรยา", "สองล้านปี", "ห้านาที", "อันดับที่สี่ห้าและหก", "สามสี่คน", "หลายพันคน",
    "ร้อยล้าน", "จังหวัดร้อยเอ็ด", "สองพันห้า", "สิบเอกสมชาย", "หนึ่งในสาม", "สองจุด", "จุดห้า", "หนึ่งสามสิบคน", "สามสองร้อย",
    "ยี่ห้อ", "ยี่ ยี่ห้อเบียร์", "มาก มากกว่า", "สูงสูงขึ้น", "ยินดีดีใจ", "ผักสดสดุดี",
    "วันที่ห้ามเข้า", "ยี่ร้อยบาท", "เอ็ดสิบบาท", "สิบ็อค",
    "หนึ่งสองสามสี่ห้าหกเจ็ดแปดเก้าศูนย์หนึ่งสองสามสี่ห้าหกเจ็ดแปดเก้าศูนย์หนึ่งสองสามสี่ห้าหก",
    "ต่าง ๆ", "สิบล้านล้าน", "สองจุดห้าล้านห้าแสน", "Hello 12,345 world", "เก้าสิบสิบ", "พันพัน", "ล้าน", "จุด", "เอ็ด", "ยี่สิบสองจุดสิบ",
    "สองจุดล้านคน", "ศูนย์จุดล้าน", "สิบจุด ล้าน",
    "หลายสิบปี", "มาเป็นสิบปีแล้ว", "หลายสิบล้านบาท", "นับสิบคน", "หลักสิบ", "กี่สิบปี", "โรงเรียนนายสิบ", "สิบ ๆ ปี", "สิบๆปี",
    "สิบตำรวจเอกสมชาย", "ทั้งหก สิบสองปันนา", "สิบสองจุไทย", "สิบแปดมงกุฎ", "ช่างสิบหมู่", "ผู้ชนะสิบทิศ", "สิบปากว่าไม่เท่าตาเห็น",
    "เขาสามร้อยยอด",
};

static bool utf8(const char *s)
{
    for (const uint8_t *p = (const uint8_t *)s; *p;) {
        const int more = *p < 0x80 ? 0 : *p >= 0xe0 && *p < 0xf0 ? 2 : -1;
        if (more < 0) return false;
        p++;
        for (int i = 0; i < more; i++) if ((*p++ & 0xc0) != 0x80) return false;
    }
    return true;
}

static bool check(const char *from, const char *wanted)
{
    char *text = strdup(from);                                 // exactly as long as it has to be: the sanitizer sees every step beyond it
    const size_t n = ears_tidy(text);
    const bool good = !strcmp(text, wanted) && n == strlen(wanted);
    if (!good) printf("FAILED %s: %s instead of %s\n", from, text, wanted), failed++;
    free(text);
    return good;
}

static void say(char *to, int value)                           // behind what stands there, as a person says it. Below 1,000 million
{
    static const char *const digit[] = { "", "หนึ่ง", "สอง", "สาม", "สี่", "ห้า", "หก", "เจ็ด", "แปด", "เก้า" };
    static const char *const scale[] = { "", "สิบ", "ร้อย", "พัน", "หมื่น", "แสน" };
    if (value >= 1000000) say(to, value / 1000000), strcat(to, "ล้าน");
    bool more = false;
    for (int p = 5, size = 100000; p >= 0; p--, size /= 10) {
        const int k = value / size % 10;
        if (!k) continue;
        strcat(to, p == 1 && k == 1 ? "" : p == 1 && k == 2 ? "ยี่" : !p && k == 1 && more ? "เอ็ด" : digit[k]);
        strcat(to, scale[p]);
        more = true;
    }
}

static void digits(char *to, int value)
{
    if (value >= 1000) digits(to, value / 1000);
    sprintf(to + strlen(to), value >= 1000 ? ",%03d" : "%d", value % 1000);
}

static void close_up(char *text)                               // without spaces
{
    char *to = text;
    for (; *text; text++) if (*text != ' ') *to++ = *text;
    *to = 0;
}

// สิบเอก is a sergeant, but หนึ่งร้อยสิบเอกสาร are 110 documents, not "100 สิบเอกสาร": a number between other words is in digits as a whole,
// or in words as a whole
static void whole(void)
{
    static const char *const before[] = { "", "มี", "เป็น", "หลาย", "นาย", "ทั้งหมด " };
    static const char *const after[] = {
        "", "คน", "เอกสาร", "โทรศัพท์", "ตรีคูณ", "ตำรวจ", "ทิศ", "หมู่บ้าน", " ๆ", "ยอด", "มงกุฎ", "ปากกา", "โบก" };
    enum { BEFORE = sizeof before / sizeof *before, AFTER = sizeof after / sizeof *after, ALL = 400 * BEFORE * AFTER };
    int bad = 0, changed = 0;
    for (int i = 0; i < ALL; i++) {
        const char *a = before[i % BEFORE], *b = after[i / BEFORE % AFTER];
        const int turn = i / (BEFORE * AFTER), value = turn < 200 ? turn + 1 : 1 + (int)any(turn % 2 ? 999999999 : 3000000);
        char words[400], text[400], number[400], millions[400];
        strcpy(words, a), say(words, value), strcat(words, b);
        strcpy(text, words);
        ears_tidy(text);
        strcpy(number, a), digits(number, value), strcat(number, b);
        snprintf(millions, sizeof millions, "%s%dล้าน%s", a, value / 1000000, b);
        close_up(words), close_up(text), close_up(number), close_up(millions);
        const bool good = !strcmp(text, words) || !strcmp(text, number) || (value % 1000000 == 0 && !strcmp(text, millions));
        changed += strcmp(text, words) != 0;
        if (!good && bad++ < 5) printf("FAILED %s: %s\n", words, text);
    }
    const bool fine = !bad && changed > ALL / 2;
    printf("%s %d numbers between other words: none is cut in two (%d in digits)\n", fine ? "ok" : "FAILED", ALL, changed);
    failed += !fine;
}

int main(int argc, char **argv)
{
    int good = 0, all = 0;
    if (argc > 1) {                                            // for test/fuzz-ears-tidy.c
        for (size_t i = 0; i < sizeof example / sizeof *example; i++) {
            char path[300];
            snprintf(path, sizeof path, "%s/%zu", argv[1], i);
            FILE *f = fopen(path, "wb");
            if (!f || fputs(example[i][0], f) < 0 || fclose(f)) return 1;
        }
        return 0;
    }
    for (size_t i = 0; i < sizeof example / sizeof *example; i++) good += check(example[i][0], example[i][1]), all++;
    for (size_t i = 0; i < sizeof same / sizeof *same; i++) good += check(same[i], same[i]), all++;
    printf("%s %d of %d examples\n", good == all ? "ok" : "FAILED", good, all);
    whole();

    static const char *const piece[] = {
        "ศูนย์", "หนึ่ง", "สอง", "สาม", "สี่", "ห้า", "หก", "เจ็ด", "แปด", "เก้า", "ยี่", "เอ็ด", "สิบ", "ร้อย", "พัน", "หมื่น", "แสน",
        "ล้าน", "จุด", " ", " ", "ปี", "ร้อยละ", "วันที่", "ต่าง", "ดี", "ใด", "่", "า", "ๆ", "ม", "a", "7", ".", "ต้น", "กว่า" };
    int changed = 0;
    bool fine = true;
    for (int turn = 0; turn < 300000 && fine; turn++) {
        char from[600] = "";
        for (int k = (int)any(12); k; k--) strcat(from, piece[any(sizeof piece / sizeof *piece)]);
        char *text = strdup(from);
        const size_t before = strlen(from), n = ears_tidy(text);
        fine = n <= before && n == strlen(text) && utf8(text);
        changed += strcmp(from, text) != 0;
        if (!fine) printf("FAILED %s: %s\n", from, text);
        free(text);
    }
    fine &= changed > 50000;
    printf("%s 300000 texts of nonsense: never longer, always whole characters (%d were changed)\n", fine ? "ok" : "FAILED", changed);
    failed += !fine;
    return failed != 0;
}
