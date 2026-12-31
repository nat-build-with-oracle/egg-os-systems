/*
 * The two PWM channels of the BCM2835, on the pins of the 3.5 mm socket
 *
 * After "BCM2835 ARM Peripherals", chapter 9. Here for sound: each period of a
 * channel takes a word from the FIFO, and is high for so many clocks of its
 * range. The DMA fills the FIFO, whenever the DREQ line asks for more. So the
 * sound takes as long as on the board, and what the guest gives too late is
 * missing.
 *
 * Property "record": a file for all periods with sound, two unsigned 16 bit
 * numbers each (channel 1, channel 2), 65535 for a pin that is always high. A
 * pin that is not switched to ALT0 stays low. "played", "starved" and "rate"
 * count them.
 *
 * On a busy computer the guest can be late with the interrupt of its DMA for
 * much longer than on the board. Then the periods wait for it, up to "patience"
 * ms (1000). "waited" says how long that was, all in all. "too_late" counts the
 * periods after that: the DMA has gone round again, and the guest has lost sound.
 *
 * Not here: serial mode, the repetition of the last word (RPTL), silence and
 * polarity bits, and that the board does not go on where a period ended.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qapi/error.h"
#include "qapi/qapi-builtin-type-infos.h"
#include "qapi/qapi-builtin-visit.h"
#include "qapi/visitor.h"
#include "hw/audio/bcm2835_pwm.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-clock.h"
#include "hw/core/qdev-properties.h"
#include "migration/vmstate.h"

enum {
    CTL = 0x00, STA = 0x04, DMAC = 0x08, RNG1 = 0x10, DAT1 = 0x14, FIF1 = 0x18,
    RNG2 = 0x20, DAT2 = 0x24,
};

#define CTL_PWEN(ch)    BIT(0 + 8 * (ch))
#define CTL_USEF(ch)    BIT(5 + 8 * (ch))
#define CTL_CLRF        BIT(6)

#define STA_FULL        BIT(0)
#define STA_EMPT        BIT(1)
#define STA_WERR        BIT(2)
#define STA_STICKY      0x1fc           /* written with a 1 they go away */

#define DMAC_ENAB       BIT(31)
#define DMAC_DREQ(d)    extract32(d, 0, 8)

#define TICK_NS         SCALE_MS

static double pwm_rate(BCM2835PWMState *s)      /* periods a second */
{
    uint32_t range = s->range[0] ? s->range[0] : s->range[1];

    return range && (s->ctl & (CTL_PWEN(0) | CTL_PWEN(1))) ?
           (double)clock_get_hz(s->clk) / range : 0;
}

static void pwm_update(BCM2835PWMState *s)
{
    bool asks = (s->dmac & DMAC_ENAB) &&
                (s->ctl & (CTL_PWEN(0) | CTL_PWEN(1))) &&
                s->level <= DMAC_DREQ(s->dmac) && s->level < BCM2835_PWM_FIFO;

    if (asks != s->dreq_is) {
        s->dreq_is = asks;
        qemu_set_irq(s->dreq, asks);    /* the DMA fills it before this returns */
    }
}

static void pwm_keep(BCM2835PWMState *s, const uint16_t out[2])
{
    if (s->record && !s->file) {
        s->file = fopen(s->record, "wb");
        if (!s->file) {
            qemu_log("%s: cannot write %s\n", TYPE_BCM2835_PWM, s->record);
            g_free(s->record);
            s->record = NULL;
        }
    }
    if (s->file) {
        fwrite(out, sizeof(uint16_t), 2, s->file);
    }
}

static void pwm_period(BCM2835PWMState *s)
{
    uint16_t out[2] = { 0, 0 };
    bool sound = false;
    int ch;

    for (ch = 0; ch < 2; ch++) {
        uint32_t value = s->data[ch];

        if (!(s->ctl & CTL_PWEN(ch))) {
            continue;
        }
        if (s->ctl & CTL_USEF(ch)) {
            if (!s->level) {
                continue;
            }
            value = s->fifo[s->first];
            s->first = (s->first + 1) % BCM2835_PWM_FIFO;
            s->level--;
            sound = true;
        }
        if (s->range[ch] &&
            s->gpio->fsel[BCM2835_PWM_PIN_1 + ch] == BCM2838_FSEL_ALT0) {
            out[ch] = (uint64_t)MIN(value, s->range[ch]) * 65535 / s->range[ch];
        }
    }
    if (!sound) {
        s->empty++;
        return;
    }
    if (s->played && s->empty < pwm_rate(s) / 2) {      /* a hole in the sound */
        static const uint16_t low[2];

        for (s->starved += s->empty; s->empty; s->empty--) {
            pwm_keep(s, low);
        }
    }
    s->empty = 0;
    s->played++;
    pwm_keep(s, out);
}

static void pwm_tick(void *opaque)
{
    BCM2835PWMState *s = opaque;
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    double rate = pwm_rate(s);
    uint64_t due;

    if (!rate) {
        return;
    }
    due = (now - s->base) * rate / NANOSECONDS_PER_SECOND;
    while (s->since_base < due) {
        BCM2835DMAGuest guest = { BCM2835_DMA_ANSWERED };

        bcm2835_dma_look_at_guest(s->dma, BCM2835_DREQ_PWM, &guest);
        if (guest.answer != BCM2835_DMA_FULL) {
            s->late_since = 0;
        } else if (!s->late_since) {
            s->late_since = now;
        }
        if (s->late_since &&
            now - s->late_since < (int64_t)s->patience * SCALE_MS) {
            /* What is due now comes later */
            int64_t behind = (due - s->since_base) * NANOSECONDS_PER_SECOND / rate;

            s->base += behind;
            s->waited += behind / SCALE_US;
            break;
        }
        s->too_late += s->late_since != 0;
        s->since_base++;
        pwm_period(s);
        pwm_update(s);
    }
    if (s->file) {
        fflush(s->file);
    }
    timer_mod(s->timer, now + TICK_NS);
}

static void pwm_begin(BCM2835PWMState *s)       /* the clocks may be others now */
{
    s->base = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->since_base = 0;
    s->late_since = 0;
    if (pwm_rate(s)) {
        timer_mod(s->timer, s->base + TICK_NS);
    } else {
        timer_del(s->timer);
    }
}

static void pwm_clk_changed(void *opaque, ClockEvent event)
{
    pwm_begin(opaque);
}

static uint64_t pwm_read(void *opaque, hwaddr offset, unsigned size)
{
    BCM2835PWMState *s = opaque;

    switch (offset) {
    case CTL:
        return s->ctl;
    case STA:
        return s->sta | (s->level == BCM2835_PWM_FIFO ? STA_FULL : 0) |
               (s->level ? 0 : STA_EMPT) | (s->ctl & CTL_PWEN(0) ? BIT(9) : 0) |
               (s->ctl & CTL_PWEN(1) ? BIT(10) : 0);
    case DMAC:
        return s->dmac;
    case RNG1:
    case RNG2:
        return s->range[offset == RNG2];
    case DAT1:
    case DAT2:
        return s->data[offset == DAT2];
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: read of 0x%" HWADDR_PRIx "\n",
                      TYPE_BCM2835_PWM, offset);
        return 0;
    }
}

static void pwm_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    BCM2835PWMState *s = opaque;

    switch (offset) {
    case CTL:
        if (value & CTL_CLRF) {
            s->level = 0;
        }
        value &= 0xbfbf;                        /* CLRF is no state */
        if (value != s->ctl) {
            bool on = pwm_rate(s) != 0;

            s->ctl = value;
            if (on != (pwm_rate(s) != 0)) {
                pwm_begin(s);
            }
        }
        break;
    case STA:
        s->sta &= ~(value & STA_STICKY);
        return;
    case DMAC:
        s->dmac = value;
        break;
    case RNG1:
    case RNG2:
        s->range[offset == RNG2] = value;
        pwm_begin(s);
        break;
    case DAT1:
    case DAT2:
        s->data[offset == DAT2] = value;
        return;
    case FIF1:
        if (s->level == BCM2835_PWM_FIFO) {
            s->sta |= STA_WERR;
        } else {
            s->fifo[(s->first + s->level++) % BCM2835_PWM_FIFO] = value;
        }
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: write to 0x%" HWADDR_PRIx "\n",
                      TYPE_BCM2835_PWM, offset);
        return;
    }
    pwm_update(s);
}

static const MemoryRegionOps pwm_ops = {
    .read = pwm_read,
    .write = pwm_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void pwm_get_rate(Object *obj, Visitor *v, const char *name,
                         void *opaque, Error **errp)
{
    uint32_t rate = pwm_rate(BCM2835_PWM(obj)) + 0.5;

    visit_type_uint32(v, name, &rate, errp);
}

static void pwm_reset(DeviceState *dev)
{
    BCM2835PWMState *s = BCM2835_PWM(dev);

    s->ctl = s->sta = 0;
    s->dmac = 0x707;
    s->range[0] = s->range[1] = 0x20;
    s->data[0] = s->data[1] = 0;
    s->first = s->level = 0;
    pwm_begin(s);
    pwm_update(s);
}

static void pwm_init(Object *obj)
{
    BCM2835PWMState *s = BCM2835_PWM(obj);

    memory_region_init_io(&s->iomem, obj, &pwm_ops, s, TYPE_BCM2835_PWM, 0x28);
    /* The DMA fills the FIFO while the guest writes a register: see update */
    s->iomem.disable_reentrancy_guard = true;
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->iomem);
    qdev_init_gpio_out_named(DEVICE(obj), &s->dreq, "dreq", 1);
    s->clk = qdev_init_clock_in(DEVICE(obj), "clk", pwm_clk_changed, s,
                                ClockUpdate);
    object_property_add_uint64_ptr(obj, "played", &s->played,
                                   OBJ_PROP_FLAG_READ);
    object_property_add_uint64_ptr(obj, "starved", &s->starved,
                                   OBJ_PROP_FLAG_READ);
    object_property_add_uint64_ptr(obj, "too_late", &s->too_late,
                                   OBJ_PROP_FLAG_READ);
    object_property_add_uint64_ptr(obj, "waited", &s->waited,
                                   OBJ_PROP_FLAG_READ);
    object_property_add(obj, "rate", "uint32", &uint32_type_info, pwm_get_rate,
                        NULL, NULL, NULL);
}

static void pwm_realize(DeviceState *dev, Error **errp)
{
    BCM2835PWMState *s = BCM2835_PWM(dev);

    if (!s->gpio || !s->dma) {
        error_setg(errp, "the properties \"gpio\" and \"dma\" have to be set");
        return;
    }
    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, pwm_tick, s);
}

static const Property pwm_properties[] = {
    DEFINE_PROP_LINK("gpio", BCM2835PWMState, gpio, TYPE_BCM2838_GPIO,
                     BCM2838GpioState *),
    DEFINE_PROP_LINK("dma", BCM2835PWMState, dma, TYPE_BCM2835_DMA,
                     BCM2835DMAState *),
    DEFINE_PROP_STRING("record", BCM2835PWMState, record),
    DEFINE_PROP_UINT32("patience", BCM2835PWMState, patience, 1000),
};

static const VMStateDescription vmstate_pwm = {
    .name = TYPE_BCM2835_PWM,
    .unmigratable = 1,
};

static void pwm_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = pwm_realize;
    dc->vmsd = &vmstate_pwm;
    dc->desc = "PWM channels of the BCM2835";
    device_class_set_legacy_reset(dc, pwm_reset);
    device_class_set_props(dc, pwm_properties);
}

static const TypeInfo pwm_info = {
    .name = TYPE_BCM2835_PWM,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(BCM2835PWMState),
    .instance_init = pwm_init,
    .class_init = pwm_class_init,
};

static void pwm_register_types(void)
{
    type_register_static(&pwm_info);
}

type_init(pwm_register_types)
