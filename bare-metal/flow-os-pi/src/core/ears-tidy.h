// Thai text that is easier to read. The small speech models write every number in words and a word that is said twice twice:
//     หนึ่งพันเก้าร้อยเจ็ดสิบแปดคน -> 1,978 คน    ปีสองพันแปด -> ปี 2008    ยี่สิบสองจุดห้า -> 22.5    ต่างต่าง -> ต่าง ๆ
// Numbers below ten stay words, as books have them, but not after ร้อยละ and วันที่. What could mean two things stays as it is.
#ifndef EARS_TIDY_H
#define EARS_TIDY_H

#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

// text: UTF-8, ends with a 0. Changed in its place: it never becomes longer. Returns the new length
size_t ears_tidy(char *text);

#ifdef __cplusplus
}
#endif
#endif
