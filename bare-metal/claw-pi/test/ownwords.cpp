// src/ownwords.h: what is its own echo, and what is an answer of somebody? bars.sh runs it
#include <stdio.h>
#include "../src/ownwords.h"
int main(void)
{
    static const struct { bool echo; const char *heard, *said, *why; } all[] = {
        { true, "พรุ่งนี้ฝนจะตกครับ", "สวัสดีครับ พรุ่งนี้ฝนจะตกครับ", "the whole last sentence" },
        { true, "ฝนจะตกคับ", "สวัสดีครับ พรุ่งนี้ฝนจะตกครับ", "its end, one letter wrong" },
        { true, "จะตกครับ", "พรุ่งนี้ฝนจะตกครับ!", "a short end, and a sign behind it" },
        { true, "ครับ", "พรุ่งนี้ฝนจะตกครับ", "only its last word" },
        { true, "ready now", "The Pi is READY, now.", "large letters and signs" },
        { true, "พรุ่งนี้ฝนจะตก", "พรุ่งนี้ฝนจะตกค่ะ", "the last letters were too faint" },
        { false, "สองทุ่ม", "จะนัดสองทุ่มหรือสามทุ่มดีครับ", "an answer with words of the question" },
        { false, "เปิดไฟห้องนอน", "ปิดไฟห้องครัวแล้วครับ", "another order" },
        { false, "แล้วพรุ่งนี้อากาศเป็นยังไง", "วันนี้ฝนตกครับ", "a question" },
        { false, "หยุด", "กำลังทำอยู่ครับ", "stop" },
        { false, "ใช่", "ให้เปิดไฟไหมครับ", "yes" },
        { false, "", "สวัสดีครับ", "nothing heard" }, { false, "สวัสดีครับ", "", "nothing said" },
    };
    int bad = 0;
    for (const auto &a : all) { const bool is = echo_of(a.heard, a.said); bad += is != a.echo; printf("%s   echo: %s: %s\n", is == a.echo ? "ok " : "BAD", a.why, is ? "its own" : "somebody"); }
    static char longest[9000]; for (int i = 0; i + 4 < (int)sizeof longest; i += 3) memcpy(longest + i, "ก", 3);
    printf("%s   echo: 3000 letters\n", echo_of(longest, longest) ? "ok " : (bad++, "BAD"));
    echo_of("\xe0\xb8", "\xf0\xff\xe0");                       // broken letters: only the watchers of memory may say something
    return bad;
}
