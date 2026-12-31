// src/rest.h on this computer: when there are 30 pictures a second, and when 60. test/bars.sh
#include "../src/rest.h"
#include <stdio.h>
static int bad;
static void see(const char *what, bool good) { printf("%s  %s\n", good ? "ok " : "BAD", what); bad += !good; }

int main()
{
    printf("\nHow many pictures a second\n");
    struct idle r = { };
    int n = 0;
    while (!rest_now(&r, 1 / 60.f, false, 64) && n < 60 * 600) n++;
    see("a minute in which nothing happens: then 30", n > 59 * 60 && n < 61 * 60);
    see("something happens: 60 with the same picture", !rest_now(&r, 1 / 30.f, true, 64));
    bool all = true;
    for (int i = 0; i < 60 * 300; i++) all = all && !rest_now(&r, 1 / 60.f, i % (60 * 50) == 0, 79);       // every 50 s
    see("something every 50 s: always 60, also with 79 degrees", all);
    see("80 degrees: still 60", !rest_now(&r, 1 / 60.f, true, 80));
    see("81: 30, also while somebody speaks", rest_now(&r, 1 / 60.f, true, 81));
    see("down to 75: it stays with 30", rest_now(&r, 1 / 30.f, true, 79) && rest_now(&r, 1 / 30.f, true, 75));
    see("no temperature: that changes nothing", rest_now(&r, 1 / 30.f, true, 0));
    see("74: 60 again", !rest_now(&r, 1 / 30.f, true, 74));
    rest_now(&r, 1 / 30.f, true, 90);
    for (int i = 0; i < 30 * 70; i++) rest_now(&r, 1 / 30.f, false, 90);
    see("cooled down, but nobody there: 30", rest_now(&r, 1 / 30.f, false, 60));
    return bad != 0;
}
