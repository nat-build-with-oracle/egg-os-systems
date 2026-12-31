// The picture on the monitor: a bar with the address, below it the page that an agent has open, or what is wrong
#ifndef MONITOR_H
#define MONITOR_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
bool monitor_start(int width, int height);                     // of the monitor, in pixels
void monitor_page_size(int width, int height, int *page_width, int *page_height);
void monitor_page(const uint8_t *rgb, int width, int height);  // NULL: no page any more
const uint32_t *monitor_draw(void);                            // the whole picture, 0xRRGGBB, if something is new, else NULL. One caller only
#ifdef __cplusplus
}
#endif
#endif
