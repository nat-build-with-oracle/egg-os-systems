// hid.c with real devices: their report descriptors, and reports they sent. What must come out was not taken from hid.c:
// - what a descriptor says was read with hid-tools 0.12, the parser of the Linux kernel's own HID tests. A value is
//   REPORT:BIT+BITS LOWEST..HIGHEST, where BIT counts from the first byte of the report; "up to" is the longest of all reports.
//   Between two reports of one device stands a ";";
// - the messages for the server, "x,y:buttons" on a monitor of 1920 x 1080, were calculated from the values that hid-tools reads
//   in the report. NULL: it is not one of the pointer's reports.
// "hid DIRECTORY" writes all this as seeds for fuzz-hid.c.
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOST 8                                                 // reports of one device
#define LENGTH(list) (sizeof (list) / sizeof *(list))

struct device { const char *name, *is, *descriptor; struct { const char *report, *sent; } says[10]; };

#define MOUSE "05 01 09 02 a1 01"                              // a mouse begins; X and Y; a collection ends
#define XY "09 30 09 31"
#define END "c0"

static const struct device devices[] = {
    // QEMU 11.2.0, hw/usb/dev-hid.c. Buttons (1 left, 2 right, 4 middle, 8 and 16 at the side), x, y, wheel (away from the
    // hand: 1)
    { "QEMU's mouse",
      "up to 4 bytes: moves, x 0:8+8 -127..127, y 0:16+8 -127..127, 5 buttons 0:0+1, wheel 0:24+8 -127..127",
      "05010902a1010901a1000509190129051500250195057501810295017503810105010930093109381581257f750895038106c0c0",
      { { "01 00 00 00", "960,540:1" }, { "01 03 fe 00", "963,538:1" }, { "00 00 00 00", "963,538:0" },
        { "02 00 00 00", "963,538:4" }, { "04 00 00 00", "963,538:2" }, { "00 00 00 01", "963,538:0 963,538:8 963,538:0" },
        { "00 00 00 fe", "963,538:16 963,538:0 963,538:16 963,538:0" }, { "18 81 7f 00", "836,665:0" } } },
    // The same file. Buttons, x (2 bytes, the lower one first), y (2 bytes), wheel
    { "QEMU's tablet",
      "up to 6 bytes: places, x 0:8+16 0..32767, y 0:24+16 0..32767, 5 buttons 0:0+1, wheel 0:40+8 -127..127",
      "05010902a1010901a10005091901290515002501950575018102950175038101050109300931150026ff7f350046ff7f75109502810205"
      "0109381581257f35004500750895018106c0c0",
      { { "00 00 00 00 00 00", "0,0:0" }, { "00 ff 7f ff 7f 00", "1919,1079:0" },
        { "01 00 40 00 40 00", "960,540:0 960,540:1" }, { "01 00 40 00 40 00", "" },
        { "00 00 40 00 40 ff", "960,540:0 960,540:16 960,540:0" } } },
    // The same file. It must not become a mouse
    { "QEMU's keyboard",
      "nothing that points",
      "05010906a10175019508050719e029e715002501810295017508810195057501050819012905910295017503910195067508150025ff05"
      "07190029ff8100c0",
      { { "00 00 04 00 00 00 00 00", NULL } } },
    // Linux, tools/testing/selftests/hid/tests/test_mouse.py, ButtonMouse. Buttons, x, y
    { "a mouse with three buttons",
      "up to 3 bytes: moves, x 0:8+8 -127..127, y 0:16+8 -127..127, 3 buttons 0:0+1",
      "05010902a1010902a1020901a100050919012903150025017501950381027505950181030501093009311581257f750895028106c0c0c0",
      { { "01 00 00", "960,540:1" }, { "00 7f 81", "1087,413:1 1087,413:0" }, { "06 00 00", "1087,413:6" } } },
    // "USB OPTICAL MOUSE" 0101:0007, read out of a computer that has one. Buttons, x and y (12 bits each in 3 bytes), wheel,
    // tilt (right: 1)
    { "a mouse with five buttons and a wheel that tilts",
      "up to 6 bytes: moves, x 0:8+12 -2048..2047, y 0:20+12 -2048..2047, 5 buttons 0:0+1, wheel 0:32+8 -127..127, "
      "sideways 0:40+8 -127..127",
      "05010902a1010901a100050919012905150025019505750181029501750381010501093009311600f826ff07750c950281060938158125"
      "7f750895018106050c0a3802950175081581257f8106c0c0",
      { { "00 ff 0f 00 00 00", "959,540:0" }, { "00 00 f0 ff 00 00", "959,539:0" }, { "00 ff f7 7f 00 00", "1919,1079:0" },
        { "00 00 08 80 00 00", "0,0:0" }, { "00 00 00 00 ff 01", "0,0:16 0,0:0 0,0:64 0,0:0" },
        { "00 00 00 00 00 ff", "0,0:32 0,0:0" } } },
    // Logitech receiver 046d:c534, interface 0, read out of a computer that has one
    { "a wireless set: its keyboard",
      "nothing that points",
      "05010906a101050719e029e71500250175019508810281039505050819012905910295017503910195067508150026a400050719002aa4"
      "008100c0",
      { { "00 00 04 00 00 00 00 00", NULL } } },
    // The same receiver, interface 1. 2, buttons (2 bytes), x and y (12 bits each), wheel, tilt. Volume keys come as report
    // 3. The longest report is no mouse at all: 20 bytes in Logitech's own language
    { "a wireless set: its mouse",
      "up to 20 bytes: moves, x 2:24+12 -2047..2047, y 2:36+12 -2047..2047, 16 buttons 2:8+1, wheel 2:48+8 -127..127, "
      "sideways 2:56+8 -127..127",
      "05010902a10185020901a1000509190129101500250195107501810205011601f826ff07750c95020930093181061581257f7508950109"
      "388106050c0a380295018106c0c0050c0901a1018503751095021501268c0219012a8c028100c005010980a10185047502950115012503"
      "098209810983816075068103c00600ff0901a101851075089506150026ff000901810009019100c00600ff0902a1018511750895131500"
      "26ff000902810009029100c0",
      { { "02 01 00 05 f0 ff 00 00", "965,539:0 965,539:1" }, { "02 00 00 00 00 00 01 00", "965,539:0 965,539:8 965,539:0" },
        { "02 00 00 00 00 00 00 ff", "965,539:32 965,539:0" }, { "02 08 00 00 00 00 00 00", "" }, { "03 e9 00 00 00", NULL },
        { "11 01 05 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00", NULL } } },
    // https://github.com/hrvach/deskhop/issues/47. 2, buttons (2 bytes), x, y (2 bytes each), wheel, tilt
    { "a wireless set with a fast mouse",
      "up to 9 bytes: moves, x 2:24+16 -32767..32767, y 2:40+16 -32767..32767, 16 buttons 2:8+1, wheel 2:56+8 "
      "-127..127, sideways 2:64+8 -127..127",
      "05010902a10185020901a100951075011500250105091901291081029502751016018026ff7f0501093009318106950175081581257f09"
      "3881069501050c0a38028106c0c0050c0901a101850395027510150126ff0219012aff028100c005010980a10185049501750215012503"
      "0982098109838100750115002501099b810675058103c0",
      { { "02 01 00 2c 01 d4 fe 00 00", "1260,240:0 1260,240:1" }, { "02 00 00 01 80 ff 7f 00 00", "0,1079:1 0,1079:0" } } },
    // Corsair 1b1c:1b8b, https://github.com/hrvach/deskhop/issues/45. 1, buttons (4 bytes), x, y (2 bytes each), wheel. Its
    // macros come as a keyboard, report 16, and 3 and 14 are its own language
    { "a mouse for games",
      "up to 64 bytes: moves, x 1:40+16 -32767..32767, y 1:56+16 -32767..32767, 32 buttons 1:8+1, wheel 1:72+8 "
      "-127..127",
      "05010902a10185010901a1000509190129201500250195207501810205010930093116018026ff7f75109502810609381581257f750895"
      "018106c0c0050c0901a1018502050c19002a3c02150026ff0f751095028100c006c1ff0902a1018503150026ff000902953f75088102c0"
      "06c2ff0903a101850e150026ff00953f750809038102c005010906a1018510050719e029e7150025017501950881021900299715002501"
      "750195988102c0",
      { { "01 01 00 00 00 05 00 fb ff 01", "965,535:0 965,535:1 965,535:9 965,535:1" },
        { "01 10 00 00 00 00 00 00 00 00", "965,535:0" }, { "10 00 00 04 00 00 00 00 00", NULL } } },
    // Genius Gila 0458:0138, from https://github.com/bentiss/hid-devices with what it sent: 1, buttons, x, y (2 bytes each),
    // wheel, tilt
    { "another mouse for games",
      "up to 8 bytes: moves, x 1:16+16 -32767..32767, y 1:32+16 -32767..32767, 5 buttons 1:8+1, wheel 1:48+8 -127..127, "
      "sideways 1:56+8 -127..127",
      "05010902a10185010901a1000509190129051500250175019505810275019503810105010930093116018026ff7f751095028106093815"
      "81257f750895018106050c0a380295018106c0c005010980a10185021981298315002501750195038102750595018101c0050c0901a101"
      "850319002aff7f150026ff7f751095038100750895018101c00600ff0901a1018506150026ff000930950375088102c00601ff0901a101"
      "8507150026ff00092075089507b102c0",
      { { "01 00 00 00 ff ff 00 00", "960,539:0" }, { "01 00 00 00 00 00 00 ff", "960,539:32 960,539:0" },
        { "01 00 01 00 00 00 00 00", "961,539:0" }, { "01 00 00 00 00 00 00 01", "961,539:64 961,539:0" },
        { "01 08 00 00 00 00 00 00", "" }, { "01 08 00 00 ff ff 00 00", "961,538:0" } } },
    // Linux, test_mouse.py, ResolutionMultiplierHWheelMouse. 26, buttons, x, y, wheel, tilt (2 bytes each). The wheel has
    // whole steps until somebody asks for finer ones, in report 18
    { "a mouse with a very fine wheel",
      "up to 10 bytes: moves, x 26:16+16 -32767..32767, y 26:32+16 -32767..32767, 5 buttons 26:8+1, wheel 26:48+16 "
      "-32767..32767, sideways 26:64+16 -32767..32767",
      "05010902a10105010902a102851a0901a100050919012905950575011500250181027503950181010501093009319502751016018026ff"
      "7f8106a1028512094895017502150025013501450cb102851a0938350045009501751016018026ff7f8106c0a102851209487502150025"
      "013501450cb102350045007504b101851a050c9501751016018026ff7f0a38028106c0c0c0c0",
      { { "1a 01 ff ff 01 00 00 00 00 00", "959,541:0 959,541:1" },
        { "1a 00 00 00 00 00 ff ff 01 00", "959,541:0 959,541:16 959,541:0 959,541:64 959,541:0" } } },
    // Linux, test_mouse.py, MIDongleMIWirelessMouse; the Kensington Expert Mouse and Nordic's example for its chips say the
    // same. 1, buttons, wheel, tilt. 2, x and y (12 bits each)
    { "a mouse with two reports",
      "up to 4 bytes: clicks, 5 buttons 1:8+1, wheel 1:16+8 -127..127, sideways 1:24+8 -127..127; moves, x 2:8+12 "
      "-2047..2047, y 2:20+12 -2047..2047",
      "05010902a10185010901a1009505750105091901290515002501810295017503810175089501050109381581257f8106050c0a38029501"
      "8106c085020901a100750c95020501093009311601f826ff078106c0c0050c0901a1018503150025017501950109cd81060a8301810609"
      "b5810609b6810609ea810609e981060a250281060a24028106c0",
      { { "02 05 f0 ff", "965,539:0" }, { "01 01 00 00", "965,539:1" }, { "02 01 00 00", "966,539:1" },
        { "01 00 ff 00", "966,539:0 966,539:16 966,539:0" }, { "01 00 00 01", "966,539:64 966,539:0" }, { "03 01", NULL } } },
    // Cherry MW 8C Advanced 046a:c117, https://github.com/hrvach/deskhop/issues/133
    { "another mouse with two reports",
      "up to 8 bytes: clicks, 5 buttons 1:8+1, wheel 1:16+8 -127..127, sideways 1:24+8 -127..127; moves, x 2:8+12 "
      "-2047..2047, y 2:20+12 -2047..2047",
      "05010902a10185010901a1009505750105091901290515002501810295017503810175089501050109381581257f8106050c0a38029501"
      "8106c085020901a100750c95020501093009311601f826ff078106c0c006a0ff0901a10185090901150026ff0075089507918209027508"
      "95078182c0",
      { { "01 01 00 00", "960,540:1" }, { "02 ff 0f 00", "959,540:1" }, { "01 00 01 00", "959,540:0 959,540:8 959,540:0" } } },
    // HP Elite Presenter Mouse 03f0:464a, https://github.com/bluez/bluez/issues/320 with what it sent: 1, buttons, x and y
    // (12 bits each), wheel, tilt. In the air it sends the same as report 2
    { "a presenter",
      "up to 7 bytes: moves, x 1:16+12 -2048..2047, y 1:28+12 -2048..2047, 5 buttons 1:8+1, wheel 1:40+8 -128..127, "
      "sideways 1:48+8 -128..127; moves, x 2:16+12 -2048..2047, y 2:28+12 -2048..2047, 5 buttons 2:8+1, wheel 2:40+8 "
      "-128..127, sideways 2:48+8 -128..127",
      "05010902a1018501050919012905150025019505750181029501750381010501093009311600f826ff07750c9502810609381580257f75"
      "0895018106050c0a38021580257f750895018106c005010902a10185020509190129051500250195057501810295017503810105010930"
      "09311600f826ff07750c9502810609381580257f750895018106050c0a38021580257f750895018106c005010907a10185050507150025"
      "010929093e094b094e09e309e809e809e875019508810295008101c0050c0901a10185061500250175019501093f8106093f8106093f81"
      "06093f8106093f8106093f8106093f8106093f8106c0050c0901a10185030905150026ff0075089502b102c0",
      { { "01 00 00 10 00 00 00", "960,541:0" }, { "01 00 ff 1f 00 00 00", "959,542:0" },
        { "01 00 ff 0f 00 00 00", "958,542:0" }, { "05 00 00", NULL }, { "02 00 00 d0 ff 00 00", "958,539:0" } } },
    // Posiflex 0d3a:a000, hid-devices. Buttons, x, y (2 bytes each), padding. Linux made the same places of these
    // (expected_evemu/3.6.x)
    { "a touch monitor that says it is a mouse",
      "up to 8 bytes: places, x 0:8+16 0..4095, y 0:24+16 0..4095, 3 buttons 0:0+1",
      "05010902a1010901a10005091901290395037501810295017505810305010930093126ff0f46ff0f751095028102750895038103c009ff"
      "75089510b102c0",
      { { "01 96 07 38 08 00 00 00", "910,554:0 910,554:1" }, { "01 96 07 38 08 00 00 00", "" },
        { "00 96 07 38 08 00 00 00", "910,554:0" }, { "01 1a 0f f8 0d 00 00 00", "1812,942:0 1812,942:1" },
        { "00 1a 0f f8 0d 00 00 00", "1812,942:0" }, { "01 3b 01 2a 03 00 00 00", "148,213:0 148,213:1" },
        { "01 58 01 de 02 00 00 00", "161,193:1" }, { "01 7e 01 9c 02 00 00 00", "179,176:1" } } },
    // Actionstar 2101:1011, hid-devices. 1, then for each finger: flags (1 it touches), its number, x, y (2 bytes each); how
    // many
    { "a touch screen for two fingers",
      "up to 14 bytes: places, x 1:24+16 0..19967, y 1:40+16 0..11263, finger 1:8+1",
      "050d0904a10185010922a102094215002501750195018102093281020947810295058103095175089501810205013500550e6533751095"
      "01093026ff4d4670038102093126ff2b46f1018102460000c0a102050d0942150025017501950181020932810209478102950581030951"
      "75089501810205013500550e653375109501093026ff4d4670038102093126ff2b46f1018102460000c0050d0954750895018102050d85"
      "020955250275089501b102c0",
      { { "01 ff 01 1f 1b 5a 09 fc 02 c0 19 fb 08 02", "667,229:0 667,229:1" },
        { "01 ff 01 21 1b 58 09 fc 02 c0 19 fb 08 02", "" }, { "01 ff 01 25 1b 59 09 fc 02 c0 19 fb 08 02", "668,229:1" },
        { "01 ff 01 62 1c 53 1f fc 02 c0 19 fb 08 02", "698,768:1" },
        { "01 fe 01 32 1a dc 09 fc 02 c0 19 fb 08 02", "698,768:0" }, { "01 fc 01 32 1a dc 09 fc 02 c0 19 fb 08 02", "" },
        { "01 ff 01 f3 19 dc 08 fc 02 c0 19 fb 08 02", "638,217:0 638,217:1" } } },
    // Elan 04f3:200a, hid-devices. 1, flags, size (2 bytes), x, x, y, y (2 bytes each), and the same again for a second
    // finger
    { "a touch screen that says 0, 0 at the end",
      "up to 28 bytes: places, x 1:32+16 0..3776, y 1:64+16 0..2112, finger 1:8+1",
      "050d0904a10185010922a102050d0942150025017501950181020932810275060951253f810226ff007508094881020949810295010501"
      "26c00e7510550f6511093035004626019502810226400846a60009318102c0a102050d0942150025017501950181020932810275060951"
      "253f810226ff00750809488102094981029501050126c00e7510550f6511093035004626019502810226400846a60009318102c0050d09"
      "565500650027ffff00009501752081020954257f950175088102850a0955250ab102850e0600ff09c5150026ff007508960001b102c0",
      { { "01 03 03 02 78 06 78 06 4d 02 4d 02 00 00 00 00 00 00 00 00 00 00 00 5f 49 64 00 01", "842,301:0 842,301:1" },
        { "01 03 03 02 65 06 65 06 3f 02 3f 02 00 00 00 00 00 00 00 00 00 00 00 b5 49 64 00 01", "832,294:1" },
        { "01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 39 83 64 00 01", "832,294:0" },
        { "01 03 03 02 c9 04 c9 04 19 02 19 02 00 00 00 00 00 00 00 00 00 00 00 de 9a 64 00 01", "623,274:0 623,274:1" },
        { "01 03 03 03 e1 07 e1 07 7a 03 7a 03 07 03 03 27 07 27 07 ca 04 ca 04 02 37 65 00 03", "1025,455:1" } } },
    // Asus 0486:0185, hid-devices. 3, buttons, x, y (2 bytes each). 1, flags, size, x, y (2 bytes each) for each finger; it
    // says that after a driver has switched it over
    { "a touch screen that can be a mouse",
      "up to 64 bytes: places, x 1:32+16 0..3478, y 1:48+16 0..3478, finger 1:8+1; places, x 3:16+16 0..3478, y 3:32+16 "
      "0..3478, 2 buttons 3:8+1",
      "050d0904a10185010922a102094215002501950175018102093281020947810275058103093026ff007508810209512502810226960d05"
      "017510550d65330930350046fd1d810209314660118102c00922a102050d35004500550065000942250175018102093281020947810275"
      "058103093026ff007508810209512502810226960d05017510550d6533093046fd1d810209314660118102c03500450055006500050d09"
      "5475082502810285080955b102c0090ea10185070922a1000952250ab102c0050c0901a1018506090126ff009508b102c0c005010902a1"
      "0185030901a10005091901290225017501950281029506810326960d050175109501550d6533093046fd1d810209314660118102c0c006"
      "ff010901a10126ff00350045005500650085057508953f09008102c0",
      { { "03 00 cb 06 cb 06", "" }, { "03 01 96 0d 00 00", "1919,0:0 1919,0:1" }, { "03 00 96 0d 00 00", "1919,0:0" },
        { "01 07 0c 01 ca 01 04 07 00 00 00 00 00 00 00 01", "253,557:0 253,557:1" } } },
    // eGalax 0eef:0001, https://lists.freebsd.org/archives/freebsd-usb/2021-August/000105.html. 2, flags (1 it touches), x, y
    // (2 bytes each): made of the events in 000111.html, where it has no driver of its maker. The mouse in report 1 said
    // nothing
    { "a touch panel",
      "up to 6 bytes: places, x 1:16+16 42..1981, y 1:32+16 42..1981, 2 buttons 1:8+1; places, x 2:16+16 30..4040, y "
      "2:32+16 60..4035, finger 2:8+1",
      "05010901a10185010901a10005091901290215002501950275018102950175068101050109300931162a0026bd0736000046ff0f660000"
      "751095028102c0c0050d0904a10185020920a10009420932150025019502750181029506750181030501093075109501a4550065003600"
      "00460000161e0026c80f81020931163c0026c30f3600004600008102b4c0c0",
      { { "02 03 c9 05 24 0a", "694,688:0 694,688:1" }, { "02 03 c6 05 27 0a", "693,689:1" },
        { "02 00 c6 05 27 0a", "693,689:0" }, { "01 01 c9 05 24 0a", "1424,1079:0 1424,1079:1" } } },
    // Ideacom 1cb6:6650, hid-devices. 10, flags (1 it touches), y, x (2 bytes each), how hard, which finger: each finger has a
    // report of its own. From the fifth on there are two. It has the report of a mouse, too, but nobody has seen it
    { "another touch panel",
      "up to 8 bytes: places, x 10:32+16 0..8191, y 10:16+16 0..8191, finger 10:8+1, which 10:56+8; places, x 1:32+16 "
      "0..8191, y 1:16+16 0..8191, 2 buttons 1:8+1",
      "050d0904a101850a0922a100094209321500250195027501810295068103050126ff1f75109501550d6533093135004661138102093046"
      "73228102050d75089501093026ff00810209518102850c095525029501b102c00600ff8502090175089507b1028503090275089507b102"
      "8504090375089507b1028505090475089507b102850609057508962700b102850709067508962700b1028508090775089507b102850909"
      "0875089507b102850b09097508960700b102850d090a7508962700b102c0090ea101850e095209539507b102c005010902a10185010901"
      "a10005091901290215002501750195028102750695018101050109310930150027ff1f0000751095028102c00901a102150026ff009502"
      "75088103c0c0",
      { { "0a 00 ec 1e e4 00 5e 01", "" }, { "0a 03 ec 1e e6 00 5c 01", "54,1043:0 54,1043:1" },
        { "0a 03 b2 04 32 1f f4 01", "1871,158:1" }, { "0a 00 b2 04 32 1f f4 01", "1871,158:0" },
        { "0a 03 e6 15 20 15 be 01", "1267,738:0 1267,738:1" }, { "0a 00 ee 0a 58 19 de 02", "" }, { "0a 03 e6 15 20 15 be 01", "" },
        { "0a 03 ee 0a 5a 19 70 02", "" }, { "0a 00 12 12 2a 12 e6 01", "1267,738:0" } } },
    // Huion Inspiroy Q11K, https://github.com/DIGImend/tablets with what it sent when no driver was there: 10, flags (1 it
    // touches, 64 or 128 it is near), x, y, how hard it is pressed (2 bytes each)
    { "a drawing tablet",
      "up to 8 bytes: places, x 10:16+16 0..32767, y 10:32+16 0..32767, pen 10:8+1",
      "050d0902a101850a0920a100094209440945093c094309441500250175019506810209327501950181028103050109300931550d653326"
      "ff7f3500460008751095028102050d093026ff1f751095018102c0c0",
      { { "0a 80 90 39 ea 38 00 00", "863,480:0" }, { "0a c0 28 34 af 4f 00 00", "782,672:0" },
        { "0a c0 0f 16 cc 3c 00 00", "331,513:0" }, { "0a c1 0f 16 cb 3c 10 01", "331,512:0 331,512:1" },
        { "0a c1 0f 16 cb 3c 88 02", "" } } },
    // XP-Pen Deco 01 v2, the same collection: 7, flags, x, y, how hard (2 bytes each), how it leans (2 bytes)
    { "another drawing tablet",
      "up to 10 bytes: places, x 7:16+16 0..32767, y 7:32+16 0..32767, pen 7:8+1",
      "050d0902a10185070920a100094209440945150025017501950381029502810309329501810295028103751095013500a4050109306513"
      "550d46102726ff7f81020931466a1826ff7f8102b40930450026ff1f8142093d1581257f750895018102093e1581257f8102c0c0",
      { { "07 a0 b4 31 b2 38 00 00 00 00", "745,478:0" }, { "07 a0 91 3f ef 04 00 00 09 00", "953,42:0" },
        { "07 a1 91 3f ef 04 53 00 09 00", "953,42:1" }, { "07 a1 91 3f ef 04 d0 00 09 00", "" },
        { "07 a0 07 40 00 00 00 00 0c 00", "960,0:1 960,0:0" } } },
    // XP-Pen Deco 03, the same collection. Report 8 moves, 9 knows places, and its pen sends that: 9, buttons, x, y, how hard
    // (2 bytes each)
    { "a drawing tablet with two kinds of mouse",
      "up to 8 bytes: moves, x 8:16+8 -127..127, y 8:24+8 -127..127, 3 buttons 8:8+1, wheel 8:32+8 -127..127; places, x "
      "9:16+16 0..32767, y 9:32+16 0..32767, 3 buttons 9:8+1",
      "05010902a10185080901a1000509190129031500250195037501810295058101050109300931093809001581257f750895048106c0c005"
      "010902a10185090901a100050919012903150025019503750181029505810105010930093126ff7f950275108102050d093026ff1f9501"
      "75108102c0c005010900a1018504a10026ff00090075089507b102c0c0",
      { { "09 00 39 34 eb 36 00 00", "783,463:0" }, { "09 00 39 34 c2 36 00 00", "783,462:0" },
        { "09 02 42 3e ee 37 00 00", "933,471:0 933,471:4" }, { "09 00 59 3e bf 37 00 00", "935,470:4 935,470:0" } } },
    // Surface Type Cover 045e:07a9, https://github.com/linuxwacom/wacom-hid-descriptors. 2, buttons, x, y, wheel, tilt; the
    // keys are report 1, and the touch pad has one of its own, 4, for those who ask
    { "a keyboard with a touch pad",
      "up to 35 bytes: moves, x 2:16+8 -127..127, y 2:24+8 -127..127, 5 buttons 2:8+1, wheel 2:32+8 -127..127, sideways "
      "2:40+8 -127..127",
      "05010906a10185011500250175019508050719e029e781027508950a1900299126ff008100050c0ac002a1021ac1022ac6029506b103c0"
      "050819012903750195032501910295059103c005010902a101850205091901290581029501750381031581257f75089502050109300931"
      "8106a1020948150025013501451075029501a4b10209381581257f3500450075088106c0a1020948b4b102350045007504b103050c0a38"
      "021581257f75088106c0c0050c0901a10185037510150026ff0319002aff038100c00605ff0901a101850925ff95027508092081020922"
      "91021581257f952075080921810209239102c00902a101850f150025ff950109009102c0050d0905a10185040922a10215002501094709"
      "4295027501810395017502250209518103750195048103050135006511550d75109501093026ff03465e1a8103093126ff0146800c8103"
      "c0050d0922a102150025010947094295027501810395017502250209518103750195048103050135006511550d75109501093026ff0346"
      "5e1a8103093126ff0146800c8103c0050d0922a10215002501094709429502750181039501750225020951810375019504810305013500"
      "6511550d75109501093026ff03465e1a8103093126ff0146800c8103c0050d0956550c66011047ffff000027ffff000081030954257f75"
      "0881030509090125017501810395078103050d85040955095975049502250fb1030600ff09c685051500250875089501b10209c726ff00"
      "75089520b102c0050d090ea10185060922a102095209521500250a75089501b102c0850b0922a100095709581500250175019502b10295"
      "06b103c0c0",
      { { "02 01 05 fb 00 00", "965,535:0 965,535:1" },
        { "02 00 00 00 ff 01", "965,535:0 965,535:16 965,535:0 965,535:64 965,535:0" },
        { "01 00 00 04 00 00 00 00 00", NULL } } },
    // DeskHop 2e8a:107c, https://github.com/hrvach/deskhop/issues/50. 1 is a keyboard; 2, buttons, x, y (2 bytes each, a
    // place), wheel
    { "a box for several computers",
      "up to 9 bytes: places, x 2:16+16 0..32767, y 2:32+16 0..32767, 5 buttons 2:8+1, wheel 2:48+8 -127..127",
      "05010906a1018501050719e029e715002501950875018102950175088101050819012905950575019102950175039101050719002aff00"
      "150026ff00950675088100c005010902a10185020901a10005091901290515002501950575018102950175038101050109300931150026"
      "ff7f75109502810209381581257f950175088106950175088101c0c0",
      { { "02 00 ff 3f ff 3f 00 00", "959,539:0" }, { "02 01 ff 7f 00 00 00 00", "1919,0:0 1919,0:1" },
        { "02 00 ff 7f 00 00 01 00", "1919,0:0 1919,0:8 1919,0:0" } } },
    // Microsoft Wired Keyboard 600 045e:0750, interface 1, https://github.com/hrvach/deskhop/issues/297
    { "the media keys of a keyboard",
      "nothing that points",
      "050c0901a1018501050c19002aff0395017510150027ff03000081000507190029ff750826ff00810081010600ff0a03fe0a04fe950275"
      "01250181020a05ff95017505251f8102750981010a02ff26ff0075088102c005010980a1018503190029ff150026ff008100c0",
      { { "01 e9 00 00 00 00 00 00", NULL } } },
    // Sony 054c:0268 (PlayStation 3), hid-devices. It has x and y, but of a joystick
    { "a game pad",
      "nothing that points",
      "05010904a101a102850175089501150026ff00810375019513150025013500450105091901291381027501950d0600ff8103150026ff00"
      "05010901a10075089504350046ff0009300931093209358102c0050175089527090181027508953009019102750895300901b102c0a102"
      "8502750895300901b102c0a10285ee750895300901b102c0a10285ef750895300901b102c0c0",
      { { "01 00 00 00 00 00 80 80 80 80", NULL } } },
    // Linux, tools/testing/selftests/hid/tests/test_gamepad.py, AsusGamepad
    { "another game pad",
      "nothing that points",
      "05010905a101850105090a01000a02000a04000a05000a07000a08000a0e000a0f000a0d00050c0a24020a2302150025017501950b8102"
      "7501950181030501750495012507463b01661400093981426600000901a1000930093109320935050209c509c4150026ff00350046ff00"
      "750895068102c0850205080a01000a02000a03000a040015002501750195049102750495019103c0050c0901a101850305010906a10205"
      "060920150026ff0075089501810206bcff0aadbd750895068102c0c0",
      { { "01 00 00 08 80 80 80 80 00 00", NULL } } },
};

static const struct device made_up[] = {
    // Logical Maximum ff is 255 when the minimum has no sign, and that may come later
    { "one byte says 255",
      "up to 2 bytes: places, x 0:0+8 0..255, y 0:8+8 0..255",
      MOUSE "25 ff 15 00 75 08 95 02" XY "81 02" END,
      { { "ff 00", "1919,0:0" }, { "80 80", "963,542:0" } } },
    // It has a sign when the minimum has one
    { "one byte says -1",
      "up to 2 bytes: places, x 0:0+8 -100..-1, y 0:8+8 -100..-1",
      MOUSE "15 9c 25 ff 75 08 95 02" XY "81 02" END,
      { { "9c ff", "0,1079:0" }, { "ce ce", "969,545:0" } } },
    // Pop brings back the page, the range, the size and the count that were there at Push
    { "Push and Pop",
      "up to 3 bytes: moves, x 0:8+8 -127..127, y 0:16+8 -127..127, 3 buttons 0:0+1",
      MOUSE "15 81 25 7f 75 08 95 02 a4 05 09 19 01 29 03 15 00 25 01 75 01 95 03 81 02 75 05 95 01 81 03 b4" XY "81 06"
      END,
      { { "01 81 7f", "833,667:0 833,667:1" } } },
    // Four bytes: the page is in the upper half, and the Usage Page of the moment does not matter
    { "usages that bring their page",
      "up to 3 bytes: moves, x 0:8+8 -127..127, y 0:16+8 -127..127, 3 buttons 0:0+1",
      MOUSE "05 09 15 00 25 01 75 01 95 03 1b 01 00 09 00 2b 03 00 09 00 81 02 75 05 95 01 81 03 05 0c 15 81 25 7f 75 08 "
      "95 02 0b 30 00 01 00 0b 31 00 01 00 81 06" END,
      { { "04 01 02", "961,542:0 961,542:2" } } },
    // What counts is the page at the Input item
    { "a page after its usages",
      "up to 3 bytes: moves, x 0:0+8 -127..127, y 0:8+8 -127..127, sideways 0:16+8 -127..127",
      MOUSE "05 09 15 81 25 7f 75 08 95 02" XY "05 01 81 06 95 01 0a 38 02 05 0c 81 06" END,
      { { "01 02 01", "961,542:0 961,542:64 961,542:0" } } },
    // The last usage is for the rest
    { "more values than usages",
      "up to 4 bytes: moves, x 0:0+8 -127..127, y 0:8+8 -127..127",
      MOUSE "15 81 25 7f 75 08 95 04" XY "81 06" END,
      { { "01 02 03 04", "961,542:0" } } },
    // The first ones count: x; then z and the wheel; a byte of padding; then y
    { "more usages than values",
      "up to 5 bytes: moves, x 0:0+8 -127..127, y 0:32+8 -127..127, wheel 0:16+8 -127..127",
      MOUSE "15 81 25 7f 75 08 95 01 19 30 29 38 09 31 81 06 95 02 09 32 09 38 09 31 81 06 95 01 81 03 09 31 81 06" END,
      { { "01 05 01 07 02", "961,542:0 961,542:8 961,542:0" } } },
    // The last two are x and y
    { "32 usages one by one",
      "up to 32 bytes: moves, x 0:240+8 -127..127, y 0:248+8 -127..127",
      MOUSE "15 81 25 7f 75 08 95 20 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 "
      "09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01 09 01" XY "81 06" END,
      { { "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 01 02", "961,542:0" } } },
    // Three of them mean something to VNC
    { "a mouse with 40 buttons",
      "up to 7 bytes: moves, x 0:40+8 -127..127, y 0:48+8 -127..127, 32 buttons 0:0+1",
      MOUSE "05 09 19 01 29 28 15 00 25 01 75 01 95 28 81 02 05 01 15 81 25 7f 75 08 95 02" XY "81 06" END,
      { { "ff 00 00 00 00 00 00", "960,540:7" }, { "f8 ff ff ff ff 01 00", "961,540:7 961,540:0" } } },
    // The wheel is padding here, and what follows has no usage at all
    { "values that nobody explains",
      "up to 4 bytes: moves, x 0:0+8 -127..127, y 0:8+8 -127..127",
      MOUSE "15 81 25 7f 75 08 95 02" XY "81 06 95 01 09 38 81 03 81 06" END,
      { { "01 02 01 01", "961,542:0" } } },
    { "buttons one by one",
      "up to 3 bytes: moves, x 0:8+8 -127..127, y 0:16+8 -127..127, 3 buttons 0:0+1",
      MOUSE "05 09 15 00 25 01 75 01 95 01 09 01 81 02 09 02 81 02 09 03 81 02 75 05 81 03 05 01 15 81 25 7f 75 08 95 02"
      XY "81 06" END,
      { { "05 00 00", "960,540:3" } } },
    // struct hid_field has room for buttons in a row: what follows the left one
    { "two buttons that do not lie side by side",
      "up to 3 bytes: moves, x 0:8+8 -127..127, y 0:16+8 -127..127, 1 buttons 0:0+1",
      MOUSE "05 09 15 00 25 01 75 01 95 01 09 01 81 02 81 03 09 02 81 02 75 05 81 03 05 01 15 81 25 7f 75 08 95 02" XY " "
      "81 06" END,
      { { "07 01 00", "961,540:0 961,540:1" } } },
    // 3 bits padding, x 13 bits, 1 bit padding, y 11 bits, wheel 4 bits
    { "fields at odd places",
      "up to 4 bytes: moves, x 0:3+13 -4096..4095, y 0:17+11 -1024..1023, wheel 0:28+4 -8..7",
      MOUSE "75 03 95 01 81 03 16 00 f0 26 ff 0f 75 0d 09 30 81 06 75 01 81 03 16 00 fc 26 ff 03 75 0b 09 31 81 06 15 f8 "
      "25 07 75 04 09 38 81 06" END,
      { { "f7 ff ff ff", "958,539:0 958,539:16 958,539:0" },
        { "08 00 02 e0", "959,540:0 959,540:16 959,540:0 959,540:16 959,540:0" }, { "00 00 00 10", "959,540:8 959,540:0" } } },
    // With a sign, all of them
    { "values of 32 bits",
      "up to 8 bytes: places, x 0:0+32 -2147483648..2147483647, y 0:32+32 -2147483648..2147483647",
      MOUSE "17 00 00 00 80 27 ff ff ff 7f 75 20 95 02" XY "81 02" END,
      { { "00 00 00 80 ff ff ff 7f", "0,1079:0" }, { "00 00 00 00 00 00 00 00", "960,540:0" } } },
    { "values of 32 bits without a sign",
      "up to 8 bytes: places, x 0:0+32 0..4294967295, y 0:32+32 0..4294967295",
      MOUSE "15 00 27 ff ff ff ff 75 20 95 02" XY "81 02" END,
      { { "ff ff ff ff 00 00 00 80", "1919,540:0" } } },
    // It goes to the edge
    { "a place outside of its range",
      "up to 4 bytes: places, x 0:0+16 10..1000, y 0:16+16 10..1000",
      MOUSE "15 0a 26 e8 03 75 10 95 02" XY "81 02" END,
      { { "00 00 ff ff", "0,1079:0" }, { "f9 01 f9 01", "960,540:0" } } },
    // -100 to 100: it goes to the left edge, not to 0, which is in the middle
    { "a place below a range with a sign",
      "up to 2 bytes: places, x 0:0+8 -100..100, y 0:8+8 -100..100",
      MOUSE "15 9c 25 64 75 08 95 02" XY "81 02" END,
      { { "88 78", "0,1079:0" }, { "00 9c", "960,0:0" } } },
    // Null state: outside of its range it is no place; the buttons count all the same
    { "a place that means nowhere",
      "up to 5 bytes: places, x 0:8+16 10..1000 or nowhere, y 0:24+16 10..1000 or nowhere, 3 buttons 0:0+1",
      MOUSE "05 09 15 00 25 01 75 01 95 03 19 01 29 03 81 02 75 05 95 01 81 03 05 01 15 0a 26 e8 03 75 10 95 02" XY " "
      "81 42" END,
      { { "00 0a 00 0a 00", "0,0:0" }, { "01 00 00 0b 00", "0,0:1" }, { "00 0b 00 e9 03", "0,0:0" },
        { "00 e8 03 e8 03", "1919,1079:0" } } },
    { "a mouse with a report for its wheel",
      "up to 4 bytes: moves, x 1:16+8 -127..127, y 1:24+8 -127..127, 3 buttons 1:8+1; clicks, wheel 2:8+8 -127..127",
      MOUSE "85 01 05 09 19 01 29 03 15 00 25 01 75 01 95 03 81 02 75 05 95 01 81 03 05 01 15 81 25 7f 75 08 95 02" XY " "
      "81 06 85 02 95 01 09 38 81 06" END,
      { { "01 00 01 01", "961,541:0" }, { "02 01", "961,541:8 961,541:0" } } },
    // Those of the joystick, which come first, are not meant
    { "buttons in a later report",
      "up to 3 bytes: moves, x 2:8+8 -127..127, y 2:16+8 -127..127; clicks, 3 buttons 3:16+1, wheel 3:8+8 -127..127",
      "05 01 09 04 a1 01 85 01 05 09 19 01 29 08 15 00 25 01 75 01 95 08 81 02" END MOUSE "85 02 15 81 25 7f 75 08 95 02"
      XY "81 06 85 03 09 38 95 01 81 06 05 09 19 01 29 03 15 00 25 01 75 01 95 03 81 02 95 05 81 03" END,
      { { "01 ff", NULL }, { "03 00 01", "960,540:1" }, { "02 01 02", "961,542:1" },
        { "03 01 00", "961,542:0 961,542:8 961,542:0" } } },
    // They change nothing about the place
    { "a tablet with buttons in another report",
      "up to 5 bytes: places, x 1:8+16 0..32767, y 1:24+16 0..32767; clicks, 3 buttons 2:8+1",
      MOUSE "85 01 15 00 26 ff 7f 75 10 95 02" XY "81 02 85 02 05 09 19 01 29 03 25 01 75 01 95 03 81 02 95 05 81 03"
      END,
      { { "01 ff 7f 00 00", "1919,0:0" }, { "02 01", "1919,0:1" }, { "01 ff 7f ff 7f", "1919,1079:1" },
        { "02 00", "1919,1079:0" } } },
    // Nobody can tell where that is; the buttons count all the same
    { "places without a range",
      "up to 3 bytes: places, x 0:0+8 0..0, y 0:8+8 0..0, 8 buttons 0:16+1",
      MOUSE "15 00 25 00 75 08 95 02" XY "81 02 05 09 19 01 29 08 25 01 75 01 95 08 81 02" END,
      { { "80 80 01", "960,540:1" }, { "40 40 00", "960,540:0" } } },
    // The length of the longest is what a USB request needs
    { "a longer report that is no mouse",
      "up to 9 bytes: moves, x 1:16+16 -32767..32767, y 1:32+16 -32767..32767, 8 buttons 1:8+1, wheel 1:48+8 -127..127, "
      "sideways 1:56+8 -127..127",
      MOUSE "85 01 05 09 19 01 29 08 15 00 25 01 75 01 95 08 81 02 05 01 16 01 80 26 ff 7f 75 10 95 02" XY "81 06 15 81 "
      "25 7f 75 08 95 01 09 38 81 06 05 0c 0a 38 02 81 06" END "06 00 ff 09 01 a1 01 85 02 09 01 15 00 26 ff 00 75 08 "
      "95 08 81 02 c0",
      { { "01 01 01 00 ff ff 00 00", "961,539:0 961,539:1" }, { "02 01 01 00 ff ff 00 00 00", NULL } } },
    { "a pen, and a mouse beside it",
      "up to 6 bytes: places, x 1:16+16 0..32767, y 1:32+16 0..32767, pen 1:8+1; moves, x 2:16+8 -127..127, y 2:24+8 "
      "-127..127, 8 buttons 2:8+1, wheel 2:32+8 -127..127",
      "05 0d 09 02 a1 01 85 01 09 42 15 00 25 01 75 01 95 01 81 02 75 07 81 03 05 01 26 ff 7f 75 10 95 02" XY "81 02 c0"
      MOUSE "85 02 05 09 19 01 29 08 15 00 25 01 75 01 95 08 81 02 05 01 15 81 25 7f 75 08 95 03" XY "09 38 81 06" END,
      { { "01 01 ff 3f ff 3f", "959,539:0 959,539:1" }, { "02 02 05 05 01", "964,544:1 964,544:4 964,544:12 964,544:4" } } },
    { "a tablet with two reports",
      "up to 5 bytes: places, x 1:8+16 0..32767, y 1:24+16 0..32767; places, x 2:8+16 0..32767, y 2:24+16 0..32767",
      MOUSE "85 01 15 00 26 ff 7f 75 10 95 02" XY "81 02 85 02" XY "81 02" END,
      { { "01 ff 3f ff 3f", "959,539:0" }, { "02 ff 7f ff 7f", "1919,1079:0" } } },
    // Two reports of one screen
    { "a pen and fingers",
      "up to 6 bytes: places, x 1:16+16 0..32767, y 1:32+16 0..32767, pen 1:8+1; places, x 2:16+16 0..32767, y 2:32+16 "
      "0..32767, finger 2:8+1",
      "05 0d 09 02 a1 01 85 01 09 42 15 00 25 01 75 01 95 01 81 02 75 07 81 03 05 01 26 ff 7f 75 10 95 02" XY "81 02 c0 "
      "05 0d 09 04 a1 01 85 02 09 42 15 00 25 01 75 01 95 01 81 02 75 07 81 03 05 01 26 ff 7f 75 10 95 02" XY "81 02 c0",
      { { "01 01 ff 3f ff 3f", "959,539:0 959,539:1" }, { "02 01 ff 3f ff 3f", "" } } },
    { "fingers and a mouse that only moves",
      "up to 6 bytes: moves, x 3:16+8 -127..127, y 3:24+8 -127..127, 8 buttons 3:8+1; places, x 2:16+16 0..32767, y "
      "2:32+16 0..32767, finger 2:8+1",
      MOUSE "85 03 05 09 19 01 29 08 15 00 25 01 75 01 95 08 81 02 05 01 15 81 25 7f 75 08 95 02" XY "81 06" END "05 0d "
      "09 04 a1 01 85 02 09 42 15 00 25 01 75 01 95 01 81 02 75 07 81 03 05 01 26 ff 7f 75 10 95 02" XY "81 02 c0",
      { { "03 01 05 05", "965,545:0 965,545:1" }, { "02 01 ff 3f ff 3f", "959,539:1" } } },
    // Until a driver writes something into that, it may send only the one or the other: both are understood
    { "the same with a Device Mode",
      "up to 6 bytes: moves, x 3:16+8 -127..127, y 3:24+8 -127..127, 8 buttons 3:8+1; places, x 2:16+16 0..32767, y "
      "2:32+16 0..32767, finger 2:8+1",
      MOUSE "85 03 05 09 19 01 29 08 15 00 25 01 75 01 95 08 81 02 05 01 15 81 25 7f 75 08 95 02" XY "81 06" END "05 0d "
      "09 04 a1 01 85 02 09 42 15 00 25 01 75 01 95 01 81 02 75 07 81 03 05 01 26 ff 7f 75 10 95 02" XY "81 02 c0 05 0d "
      "09 0e a1 01 85 04 09 52 15 00 25 0a 75 08 95 01 b1 02 c0",
      { { "03 01 05 05", "965,545:0 965,545:1" }, { "02 01 ff 3f ff 3f", "959,539:1" } } },
    // It may say 0, 0 then, and that is no place: the pens in Linux, tools/testing/selftests/hid/tests/test_tablet.py, do so.
    // Where it touches is one, at 0, 0, too
    { "a pen that goes away",
      "up to 5 bytes: places, x 0:8+16 0..32767, y 0:24+16 0..32767, pen 0:0+1",
      "05 0d 09 02 a1 01 09 42 15 00 25 01 75 01 95 01 81 02 75 07 81 03 05 01 26 ff 7f 75 10 95 02" XY "81 02 c0",
      { { "00 ff 3f ff 3f", "959,539:0" }, { "01 ff 3f ff 3f", "959,539:1" }, { "00 00 00 00 00", "959,539:0" },
        { "00 00 00 ff 3f", "0,539:0" }, { "00 ff 3f 00 00", "959,0:0" }, { "01 00 00 00 00", "0,0:0 0,0:1" } } },
    { "x and y in two reports",
      "nothing that points",
      MOUSE "15 81 25 7f 75 08 95 01 85 01 09 30 81 06 85 02 09 31 81 06" END,
      { { "01 01", NULL } } },
    // Its places are not those of the screen
    { "a touch pad and nothing else",
      "nothing that points",
      "05 0d 09 05 a1 01 09 22 a1 02 09 42 15 00 25 01 75 01 95 01 81 02 75 07 81 03 05 01 26 ff 0f 75 10 95 02" XY " "
      "81 02 c0 c0",
      { { "01 00 01 00 01", NULL } } },
};
static int failed;
static char sent[4000];
static size_t sent_n;

static void note(void *ctx, int x, int y, int buttons)
{
    (void)ctx;
    sent_n += snprintf(sent + sent_n, sizeof sent - sent_n, "%s%d,%d:%d", sent_n ? " " : "", x, y, buttons);
}

static bool same(const char *what, const char *detail, const char *got, const char *wanted)
{
    if (!strcmp(got, wanted)) return true;
    printf("FAILED %s, %s: got \"%s\", wanted \"%s\"\n", what, detail, got, wanted);
    failed = 1;
    return false;
}

// Of its own size, so that the sanitizer sees one byte too far
static void *copy(const void *from, size_t n) { return n ? memcpy(malloc(n), from, n) : NULL; }

static uint8_t *bytes(const char *hex, size_t *n)
{
    uint8_t all[1000];
    for (*n = 0; *hex; hex += *hex == ' ' ? 1 : 2)
        if (*hex != ' ') sscanf(hex, "%2hhx", &all[(*n)++]);
    return copy(all, *n);
}

// ---- what hid_parse() found, in the words of the tables

static int value(char *out, const char *name, const struct hid_pointer *p, const struct hid_field *f, bool range)
{
    long long high = f->low < 0 ? f->high : (long long)(uint32_t)f->high;
    int n = f->bits ? sprintf(out, ", %s %d:%d+%d", name, p->report, f->bit, f->bits) : 0;
    return n && range ? n + sprintf(out + n, " %d..%lld", f->low, high) : n;
}

static const char *describe(const struct hid_pointer *p, int count)
{
    static char s[1000];
    char buttons[20];
    if (!count) return "nothing that points";
    int n = sprintf(s, "up to %d bytes: ", p->bytes);
    for (int i = 0; i < count; i++, p++) {
        n += sprintf(s + n, "%s%s", i ? "; " : "", p->absolute ? "places" : p->x.bits ? "moves" : "clicks");
        n += value(s + n, "x", p, &p->x, true);
        if (p->null) n += sprintf(s + n, " or nowhere");
        n += value(s + n, "y", p, &p->y, true);
        if (p->null) n += sprintf(s + n, " or nowhere");
        sprintf(buttons, "%d buttons", p->buttons.count);
        n += value(s + n, buttons, p, &p->buttons, false);
        n += value(s + n, p->kind == HID_FINGER ? "finger" : "pen", p, &p->touch, false);
        n += value(s + n, "which", p, &p->contact, false);
        n += value(s + n, "wheel", p, &p->wheel, true);
        n += value(s + n, "sideways", p, &p->sideways, true);
    }
    return s;
}

static int parse(struct hid_pointer p[MOST], const uint8_t *descriptor, size_t n)
{
    uint8_t *d = copy(descriptor, n);
    memset(p, 0, MOST * sizeof *p);
    int found = hid_parse(p, MOST, d, n);
    free(d);
    return found;
}

// ---- one report, and what the main loop does after it. NULL: hid_read() did not want it

static const char *read(const struct hid_pointer *p, const uint8_t *report, size_t n, struct mouse *m)
{
    uint8_t *r = copy(report, n);
    sent_n = 0, *sent = 0;
    bool ok = false;
    for (int i = 0; i < MOST && !ok; i++) ok = hid_read(&p[i], r, n, m);
    free(r);
    if (ok) mouse_flush(m);
    return ok || *sent ? sent : NULL;
}

static bool same_report(const char *device, const char *report, const char *got, const char *wanted)
{
    return same(device, report, got ? got : "not one of its reports", wanted ? wanted : "not one of its reports");
}

// A report that ends too early is refused, or all that matters was in it
static bool shorter(const struct device *d, const struct hid_pointer *p, const uint8_t *report, size_t n, struct mouse before,
                    const char *wanted)
{
    for (size_t k = 0; k < n; k++) {
        struct mouse m = before;
        const char *got = read(p, report, k, &m);
        if (got && !same_report(d->name, "a part of a report", got, wanted)) return false;
        if (!got && (m.x != before.x || m.y != before.y || m.buttons != before.buttons || m.moved))
            return same(d->name, "a report that is refused", "it changed something", "nothing");
    }
    return true;
}

static void device(const struct device *d)
{
    static struct hid_pointer p[MOST], q[MOST];
    struct mouse m = { .send = note };
    size_t n, k;
    uint8_t *descriptor = bytes(d->descriptor, &n);
    bool good = same(d->name, "its descriptor", describe(p, parse(p, descriptor, n)), d->is);
    mouse_monitor(&m, 1920, 1080);
    for (size_t i = 0; i < LENGTH(d->says) && d->says[i].report; i++) {
        uint8_t *report = bytes(d->says[i].report, &k);
        good = good && shorter(d, p, report, k, m, d->says[i].sent);
        for (size_t cut = 0; cut < n; cut++) {                 // a descriptor that is not complete: only the sanitizer looks
            struct mouse other = m;
            if (parse(q, descriptor, cut)) read(q, report, k, &other);
        }
        good = good && same_report(d->name, d->says[i].report, read(p, report, k, &m), d->says[i].sent);
        free(report);
    }
    free(descriptor);
    if (good) printf("ok %s\n", d->name);
}

static void lengths(void)                                      // QEMU's mouse says 4 bytes, its tablet 6; the pointer is at 0, 0
{
    static const uint8_t report[12];
    bool good = true;
    for (int i = 0; i < 2; i++) {
        size_t n;
        static struct hid_pointer p[MOST];
        struct mouse m = { .send = note };
        uint8_t *descriptor = bytes(devices[i].descriptor, &n);
        parse(p, descriptor, n);
        free(descriptor);
        for (size_t k = 0; k <= sizeof report; k++)
            good = good && same_report(devices[i].name, "zeros", read(p, report, k, &m), k < (i ? 6 : 4) ? NULL : "");
    }
    if (good) printf("ok a shorter report is refused, a longer one is not\n");
}

// ---- descriptors that make no sense

static const struct { const char *what, *descriptor; } broken[] = {
    { "nothing", "" },
    { "half an item", "05" },
    { "a long item without its length", "fe" },
    { "a mouse without its end", MOUSE "15 81 25 7f 75 08 95 02" XY "81" },
    { "Pop without Push", MOUSE "15 81 25 7f 75 08 95 02 b4" XY "81 06" END },
    { "too much Push", MOUSE "15 81 25 7f 75 08 95 02 a4 a4 a4 a4 a4 a4 a4 a4 a4" XY "81 06" END },
    { "values of 0 bits", MOUSE "15 81 25 7f 75 00 95 02" XY "81 06" END },
    { "values of 33 bits", MOUSE "15 81 25 7f 75 21 95 02" XY "81 06" END },
    { "no values", MOUSE "15 81 25 7f 75 08 95 00" XY "81 06" END },
    { "four thousand million values", MOUSE "15 81 25 7f 75 08 97 ff ff ff ff" XY "81 06" END },
    { "four thousand million bits, twice", MOUSE "15 81 25 7f 77 00 00 00 80 95 02" XY "81 06" END },
    { "a report longer than any", MOUSE "15 81 25 7f 75 08 96 00 40 81 03 95 02" XY "81 06" END },
    { "report 256", MOUSE "86 00 01 15 81 25 7f 75 08 95 02" XY "81 06" END },
    { "usages that end before they begin", MOUSE "15 81 25 7f 75 08 95 02 19 30 29 2f 81 06" END },
    { "x without y", MOUSE "15 81 25 7f 75 08 95 01 09 30 81 06" END },
    { "y without x", MOUSE "15 81 25 7f 75 08 95 01 09 31 81 06" END },
    { "x and y that are only padding", MOUSE "15 81 25 7f 75 08 95 02" XY "81 07" END },
    { "x and y that are a list of keys", MOUSE "15 81 25 7f 75 08 95 02" XY "81 04" END },
    { "x and y after the mouse has ended", MOUSE END "15 81 25 7f 75 08 95 02" XY "81 06" },
};

static void nonsense(void)
{
    bool good = true;
    for (size_t i = 0; i < LENGTH(broken); i++) {
        size_t n;
        static struct hid_pointer p[MOST];
        struct mouse m = { .send = note };
        uint8_t *descriptor = bytes(broken[i].descriptor, &n);
        good = same("a descriptor", broken[i].what, describe(p, parse(p, descriptor, n)), "nothing that points") && good;
        good = same_report(broken[i].what, "a report", read(p, (uint8_t[8]){ 0 }, 8, &m), NULL) && good;
        free(descriptor);
    }
    if (good) printf("ok %zu descriptors that make no sense\n", LENGTH(broken));
}

static void longest(void)                                      // 16384 bytes are the most, as in Linux
{
    size_t n;
    static struct hid_pointer p[MOST];
    uint8_t *d = bytes(MOUSE "15 81 25 7f 75 08" XY "96 00 40 81 06" END, &n);
    const char *is = "up to 16384 bytes: moves, x 0:0+8 -127..127, y 0:8+8 -127..127";
    bool good = same("a mouse", "16384 bytes", describe(p, parse(p, d, n)), is);
    d[n - 5]++;                                                // the lower byte of the count
    if (same("a mouse", "one byte more", describe(p, parse(p, d, n)), "nothing that points") && good)
        printf("ok a report of 16384 bytes, and not of one more\n");
    free(d);
}

static void many_usages(void)                                  // two values: the first two usages count, and the next 1000 do not
{
    static uint8_t d[3000];
    size_t n, more;
    static struct hid_pointer p[MOST];
    uint8_t *mouse = bytes(MOUSE "15 81 25 7f 75 08 95 02" XY, &n), *end = bytes("81 06" END, &more);
    memcpy(d, mouse, n);
    for (int i = 0; i < 1000; i++, n += 2) memcpy(d + n, "\x09\x01", 2);
    memcpy(d + n, end, more);
    free(mouse);
    free(end);
    const char *is = "up to 2 bytes: moves, x 0:0+8 -127..127, y 0:8+8 -127..127";
    if (same("a mouse", "1000 usages too many", describe(p, parse(p, d, n + more)), is))
        printf("ok 1000 usages too many\n");
}

static void deep(void)                                         // a mouse inside of 1000 collections
{
    static uint8_t d[4000];
    size_t n, more;
    static struct hid_pointer p[MOST];
    uint8_t *mouse = bytes(MOUSE, &n), *inside = bytes("15 81 25 7f 75 08 95 02" XY "81 06", &more);
    memcpy(d, mouse, n);
    for (int i = 0; i < 1000; i++, n += 2) memcpy(d + n, "\xa1", 2);
    memcpy(d + n, inside, more);
    free(mouse);
    free(inside);
    const char *is = "up to 2 bytes: moves, x 0:0+8 -127..127, y 0:8+8 -127..127";
    if (same("a mouse", "1000 collections deep", describe(p, parse(p, d, n + more)), is))
        printf("ok a mouse 1000 collections deep\n");
}

static void long_item(void)                                    // HID 1.11, 6.2.2.3: 0xfe, its length, its tag, and data to skip
{
    uint8_t d[1000];
    size_t n;
    static struct hid_pointer p[MOST];
    uint8_t *mouse = bytes(devices[0].descriptor, &n);
    memcpy(d, "\xfe\x05\xf0\xb4\xb4\xb4\xb4\xb4", 8);          // as items of their own these would make no sense
    memcpy(d + 8, mouse, n);
    free(mouse);
    if (same("a mouse", "after a long item", describe(p, parse(p, d, 8 + n)), devices[0].is)) printf("ok a long item\n");
}

static void kinds(void)                                        // the same report from things of all kinds
{
    static const struct { const char *name, *said; uint8_t page, usage; } things[] = {
        { "a pointer", "points", 1, 1 }, { "a mouse", "points", 1, 2 }, { "a joystick", "does not", 1, 4 },
        { "a game pad", "does not", 1, 5 }, { "a keyboard", "does not", 1, 6 }, { "a multi-axis controller", "does not", 1, 8 },
        { "a digitizer", "points", 13, 1 }, { "a pen", "points", 13, 2 }, { "a light pen", "points", 13, 3 },
        { "a touch screen", "points", 13, 4 }, { "a touch pad", "does not", 13, 5 }, { "a white board", "points", 13, 6 },
        { "a stereo plotter", "does not", 13, 7 }, { "a volume control", "does not", 12, 1 },
    };
    bool good = true;
    for (size_t i = 0; i < LENGTH(things); i++) {
        size_t n;
        static struct hid_pointer p[MOST];
        uint8_t *d = bytes(MOUSE "05 01 15 00 26 ff 7f 75 10 95 02" XY "81 02" END, &n);
        d[1] = things[i].page, d[3] = things[i].usage;
        good = same(things[i].name, "x and y", parse(p, d, n) ? "points" : "does not", things[i].said) && good;
        free(d);
    }
    if (good) printf("ok what points and what does not\n");
}

// ---- devices that nobody has made: everything somewhere, of any size. The test knows the values, because it packs them itself

struct maker { uint8_t descriptor[400], report[300]; size_t n; int bits; };

static uint32_t random32(void) { return (uint32_t)rand() << 16 ^ (uint32_t)rand(); }

static void item(struct maker *k, int tag, int64_t v, bool sign)                   // in 1, 2 or 4 bytes, but large enough
{
    int least = sign ? v >= INT8_MIN && v <= INT8_MAX ? 1 : v >= INT16_MIN && v <= INT16_MAX ? 2 : 3
                     : v <= UINT8_MAX ? 1 : v <= UINT16_MAX ? 2 : 3;
    int most = (tag & 0x0c) == 0x08 ? 2 : 3;                   // a usage of 4 bytes would say its page, too
    int code = least + rand() % (most + 1 - least), size = code == 3 ? 4 : code;
    k->descriptor[k->n++] = (uint8_t)(tag | code);
    for (int i = 0; i < size; i++) k->descriptor[k->n++] = (uint8_t)(v >> 8 * i);
}

static void pack(struct maker *k, int64_t v, int bits)
{
    for (int i = 0; i < bits; i++, k->bits++) k->report[k->bits / 8] |= (uint8_t)((v >> i & 1) << k->bits % 8);
}

static void padding(struct maker *k)
{
    int bits = 1 + rand() % 40;
    if (rand() % 2) return;
    item(k, 0x74, bits, false);                                // Report Size, Report Count, Input (Constant)
    item(k, 0x94, 1, false);
    item(k, 0x80, 1 + 2 * (rand() % 2), false);
    pack(k, (int64_t)random32() << 20 ^ random32(), bits);
}

struct made { int64_t low, high, value; };                     // a value and its range

static struct made field(struct maker *k, uint32_t usage, bool relative, bool small)
{
    int bits = small ? 3 + rand() % 6 : 1 + rand() % 32;
    bool sign = relative || rand() % 2;
    int64_t half = (int64_t)1 << (bits - 1);
    struct made f = sign ? (struct made){ -half, half - 1, 0 } : (struct made){ 0, 2 * half - 1, 0 };
    f.value = f.low + (int64_t)random32() % (f.high - f.low + 1);
    if (small) f.value = rand() % 7 - 3;
    padding(k);
    item(k, 0x14, f.low, true);                                // Logical Minimum, Logical Maximum
    item(k, 0x24, f.high, sign);
    item(k, 0x74, bits, false);
    item(k, 0x94, 1, false);
    if (rand() % 2) item(k, 0x04, usage >> 16, false), item(k, 0x08, usage & 0xffff, false);           // Usage Page, Usage
    else k->descriptor[k->n++] = 0x0b, memcpy(k->descriptor + k->n, &usage, 4), k->n += 4;             // both in one
    item(k, 0x80, relative ? 6 : 2, false);                    // Input
    pack(k, f.value, bits);
    return f;
}

static int buttons(struct maker *k)                            // returns what VNC wants to hear: 1 left, 2 middle, 4 right
{
    int count = 3 + rand() % 14, down = rand();
    padding(k);
    item(k, 0x14, 0, true);
    item(k, 0x24, 1, false);
    item(k, 0x74, 1, false);
    item(k, 0x94, count, false);
    item(k, 0x04, 9, false);
    item(k, 0x18, 1, false);                                   // Usage Minimum, Usage Maximum
    item(k, 0x28, count, false);
    item(k, 0x80, 2, false);
    pack(k, down, count);
    return (down & 1) | (down >> 2 & 1) << 1 | (down >> 1 & 1) << 2;
}

static int pixel(struct made f, int middle, int size, bool relative)               // the nearest one
{
    int64_t range = f.high - f.low;
    int64_t v = relative ? middle + f.value : ((f.value - f.low) * (size - 1) + range / 2) / range;
    return v < 0 ? 0 : v >= size ? size - 1 : (int)v;
}

static void turned(char *out, int x, int y, int held, int steps, int forward, int back, int *left)
{
    for (; steps && *left; steps += steps > 0 ? -1 : 1, --*left)
        sprintf(out + strlen(out), " %d,%d:%d %d,%d:%d", x, y, held | (steps > 0 ? forward : back), x, y, held);
}

// Several fingers or devices: each word is a report, and what is sent for all of them is compared
static bool plays(const char *what, const struct hid_pointer *p, struct mouse *m, const char *const *reports, const char *wanted)
{
    static char got[5000];
    int all = 0;
    *got = 0;
    for (; *reports; reports++) {                              // "1:01 05 00 00": from the second device; "1:": it is unplugged
        size_t n;
        uint8_t *r = bytes(*reports + 2, &n);
        m->device = **reports - '0';
        const char *one = n ? read(p, r, n, m) : (sent_n = 0, *sent = 0, mouse_unplugged(m, m->device), sent);
        if (one && *one && all < 900) all += snprintf(got + all, sizeof got - all, "%s%s", all ? " " : "", one);
        free(r);
    }
    bool good = same(what, "all reports", got, wanted);
    if (good) printf("ok %s\n", what);
    return good;
}
#define PLAYS(what, p, m, wanted, ...) plays(what, p, m, (const char *const[]){ __VA_ARGS__, NULL }, wanted)

static void two_mice(void)
{
    static struct hid_pointer p[MOST];
    struct mouse m = { .send = note };
    size_t n;
    uint8_t *d = bytes(devices[0].descriptor, &n);             // QEMU's mouse
    parse(p, d, n);
    free(d);
    mouse_monitor(&m, 1920, 1080);
    PLAYS("one mouse drags while another one moves, and is unplugged", p, &m, "960,540:1 961,540:1 966,540:1 966,540:0",
          "0:01 00 00 00", "1:00 01 00 00", "0:01 05 00 00", "1:", "0:00 00 00 00");

    d = bytes("05 01 09 02 a1 01 09 38 15 81 25 7f 75 08 95 01 81 06 c0", &n);
    parse(p, d, n);
    free(d);
    m.device = 0;
    mouse_moved(&m, 0, 0, 1, 0, 0);
    PLAYS("a wheel without buttons turns while a mouse drags", p, &m, "966,540:9 966,540:1", "1:01");
    m.device = 0;
    sent_n = 0, *sent = 0;
    mouse_moved(&m, 0, 0, 0, 0, 0);
    if (same("a wheel without buttons", "the mouse lets go", sent, "966,540:0"))
        printf("ok ... and does not take over what the mouse held\n");
}

// One finger in each report: tip, its number, x and y (0 to 1000); how many there are. Made by hand, no recording of such a screen
#define FINGER "09 22 a1 02 09 42 15 00 25 01 75 01 95 01 81 02 75 07 81 03 09 51 25 7f 75 08 81 02 05 01 26 e8 03 75 10 95 02" XY \
    "81 02 05 0d c0"
static void fingers(void)
{
    static const char down[] = "0:01 00 64 00 64 00 02", other[] = "0:01 01 84 03 84 03 00";
    static struct hid_pointer p[MOST];
    struct mouse m = { .send = note };
    size_t n;
    uint8_t *d = bytes("05 0d 09 04 a1 01" FINGER "09 54 75 08 95 01 81 02 c0", &n);
    same("one finger in each report", "its descriptor", describe(p, parse(p, d, n)),
         "up to 7 bytes: places, x 0:16+16 0..1000, y 0:32+16 0..1000, finger 0:0+1, which 0:8+8");
    free(d);
    mouse_monitor(&m, 1920, 1080);
    PLAYS("a second finger does nothing while the first one touches", p, &m, "192,108:0 192,108:1 384,216:1 384,216:0",
          down, other, down, other, "0:00 01 84 03 84 03 02", "0:01 00 c8 00 c8 00 01", "0:00 00 c8 00 c8 00 01");
    PLAYS("then it may be the first", p, &m, "1727,971:0 1727,971:1 1727,971:0", other, "0:00 01 84 03 84 03 01");
    PLAYS("a finger on each of two screens", p, &m, "192,108:0 192,108:1 1727,971:1 1727,971:0",
          down, "1:01 01 84 03 84 03 01", "0:00 00 64 00 64 00 01", "1:");
    PLAYS("a screen that comes back has forgotten its finger", p, &m, "192,108:0 192,108:1 192,108:0 1727,971:0 1727,971:1 1727,971:0",
          down, "0:", other, "0:");
    #define TEN other, other, other, other, other, other, other, other, other, other
    #define FIFTY TEN, TEN, TEN, TEN, TEN
    #define NINE other, other, other, other, other, other, other, other, other
    PLAYS("the first one is still there now and then", p, &m, "192,108:0 192,108:1 192,108:0",
          down, FIFTY, NINE, down, FIFTY, NINE, "0:");
    PLAYS("nobody says that it went, and 60 reports are of another: let go, and then take that one", p, &m,
          "192,108:1 192,108:0 1727,971:0 1727,971:1 1727,971:0", down, FIFTY, TEN, other, "0:");

    m.turn = 90;
    PLAYS("on a monitor that stands on its side", p, &m, "192,971:0 192,971:1 192,971:0", down, "0:");
    m.turn = 0;

    d = bytes("05 0d 09 04 a1 01" FINGER FINGER "c0", &n);     // two of them in each report: their places in it may change
    same("two fingers in each report", "its descriptor", describe(p, parse(p, d, n)),
         "up to 12 bytes: places, x 0:16+16 0..1000, y 0:32+16 0..1000, finger 0:0+1");
    free(d);
    mouse_monitor(&m, 1920, 1080);
    PLAYS("then the first place in the report counts", p, &m, "192,108:0 192,108:1 1727,971:1 1727,971:0",
          "0:01 00 64 00 64 00 01 01 84 03 84 03", "0:01 01 84 03 84 03 00 00 64 00 64 00", "0:00 01 84 03 84 03 00 00 00 00 00 00");
}

static void random_devices(void)
{
    enum { DEVICES = 20000 };
    for (int i = 0; i < DEVICES; i++) {
        static struct maker k;
        static char wanted[2000];
        struct made x = { 0 }, y = { 0 }, wheel = { 0 }, tilt = { 0 };
        static struct hid_pointer p[MOST];
        struct mouse m = { .send = note };
        int held = 0, left = 20, first = rand() % 5, number = rand() % 2 ? 1 + rand() % 255 : 0;
        bool relative = rand() % 2;
        k = (struct maker){ .descriptor = "\x05\x01\x09\x02\xa1\x01", .n = 6 };
        if (number) item(&k, 0x84, number, false), pack(&k, number, 8);
        for (int n = 0; n < 5; n++) switch ((first + n * 2) % 5) {
            case 0: held = buttons(&k); break;
            case 1: x = field(&k, 0x10030, relative, false); break;
            case 2: y = field(&k, 0x10031, relative, false); break;
            case 3: wheel = field(&k, 0x10038, true, true); break;
            case 4: tilt = field(&k, 0xc0238, true, true); break;
        }
        mouse_monitor(&m, 1920, 1080);
        int to_x = pixel(x, m.x, m.w, relative), to_y = pixel(y, m.y, m.h, relative);
        bool found = parse(p, k.descriptor, k.n) == 1, moved = to_x != m.x || to_y != m.y, turns = wheel.value || tilt.value;
        // First the place, then the buttons, then the wheel
        *wanted = 0;
        if (moved) sprintf(wanted, " %d,%d:0", to_x, to_y);
        if (held) sprintf(wanted + strlen(wanted), " %d,%d:%d", to_x, to_y, held);
        if (turns) turned(wanted, to_x, to_y, held, (int)wheel.value, 8, 16, &left);
        if (turns) turned(wanted, to_x, to_y, held, (int)tilt.value, 64, 32, &left);
        const char *got = found ? read(p, k.report, (k.bits + 7) / 8, &m) : NULL;
        if (!same_report("a device that nobody has made", "its report", got, wanted + (*wanted == ' '))) return;
        if (p->bytes != (k.bits + 7) / 8) printf("FAILED a report of %d bits: got %d bytes\n", k.bits, p->bytes), failed = 1;
    }
    printf("ok %d devices that nobody has made\n", DEVICES);
}

// ---- seeds for the fuzzer

static int seeds(const char *directory)
{
    for (size_t i = 0; i < LENGTH(devices) + LENGTH(made_up); i++) {
        const struct device *d = i < LENGTH(devices) ? &devices[i] : &made_up[i - LENGTH(devices)];
        char path[500];
        size_t n;
        uint8_t *b = bytes(d->descriptor, &n);
        snprintf(path, sizeof path, "%s/hid-%zu", directory, i);
        FILE *f = fopen(path, "wb");
        if (!f) return perror(path), 1;
        fprintf(f, "%c%c", (int)(n >> 8), (int)(n & 255));
        fwrite(b, 1, n, f);
        free(b);
        for (size_t k = 0; k < LENGTH(d->says) && d->says[k].report; k++) {
            b = bytes(d->says[k].report, &n);
            fputc((int)n, f);
            fwrite(b, 1, n, f);
            free(b);
        }
        fclose(f);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1) return seeds(argv[1]);
    for (size_t i = 0; i < LENGTH(devices); i++) device(&devices[i]);
    for (size_t i = 0; i < LENGTH(made_up); i++) device(&made_up[i]);
    lengths();
    nonsense();
    kinds();
    longest();
    many_usages();
    deep();
    long_item();
    two_mice();
    fingers();
    random_devices();
    return failed;
}
