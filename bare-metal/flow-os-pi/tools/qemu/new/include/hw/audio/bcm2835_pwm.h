/*
 * The two PWM channels of the BCM2835, on the pins of the 3.5 mm socket
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_AUDIO_BCM2835_PWM_H
#define HW_AUDIO_BCM2835_PWM_H

#include "hw/core/clock.h"
#include "hw/core/sysbus.h"
#include "hw/dma/bcm2835_dma.h"
#include "hw/gpio/bcm2838_gpio.h"
#include "qemu/timer.h"
#include "qom/object.h"

#define TYPE_BCM2835_PWM "bcm2835-pwm"
OBJECT_DECLARE_SIMPLE_TYPE(BCM2835PWMState, BCM2835_PWM)

#define BCM2835_PWM_FIFO        16

/* The socket: the first channel is right, the second one left */
enum { BCM2835_PWM_PIN_1 = 40, BCM2835_PWM_PIN_2 };

struct BCM2835PWMState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq dreq;
    Clock *clk;                 /* from the clock manager */
    BCM2835DMAState *dma;
    BCM2838GpioState *gpio;

    uint32_t ctl, sta, dmac, range[2], data[2];
    uint32_t fifo[BCM2835_PWM_FIFO];
    unsigned first, level;
    bool dreq_is;

    QEMUTimer *timer;
    int64_t base, late_since;
    uint64_t since_base;        /* periods */

    /* For tests */
    char *record;               /* a file for what comes out of the pins */
    FILE *file;
    uint64_t played;            /* periods with sound from the FIFO */
    uint64_t starved;           /* those without, in the middle of the sound */
    uint64_t empty;             /* those since the last one with sound */
    uint64_t waited;            /* us */
    uint64_t too_late;          /* periods that did not wait any longer */
    uint32_t patience;          /* ms */
};

#endif
