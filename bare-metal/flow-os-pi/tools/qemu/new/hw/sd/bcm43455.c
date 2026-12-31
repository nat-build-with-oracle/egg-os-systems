/*
 * Broadcom BCM43455 Wi-Fi chip on a SDIO bus: the chip itself
 *
 * The host sees a SDIO card with a window (function 1) into the memory and
 * the registers of the chip, and a pipe for packets (function 2). It loads
 * the firmware into the memory and starts the ARM core. That core is not
 * emulated: bcm43455-firmware.c does what the firmware would do, as soon as
 * a firmware file and its settings are in the memory.
 *
 * There is no public data sheet of the chip. This follows the SDIO
 * specification and what two drivers expect: brcmfmac of Linux, and the
 * driver of Circle, which comes from Plan 9. Where a number is not known
 * from them, a comment says so.
 *
 * Not here: the third function's Bluetooth, sleep states, the access point
 * mode of the chip.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "crypto/hash.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/qdev-properties-system.h"
#include "migration/vmstate.h"
#include "net/eth.h"
#include "net/util.h"
#include "qapi/error.h"
#include "qapi/qapi-builtin-type-infos.h"
#include "qapi/visitor.h"
#include "qemu/cutils.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "bcm43455-internal.h"
#include "trace.h"

/* Function 0: common registers, the same 0x100 further for each function */
enum {
    CCCR_REVISION       = 0x00,
    CCCR_SD_REVISION    = 0x01,
    CCCR_IO_ENABLE      = 0x02,
    CCCR_IO_READY       = 0x03,
    CCCR_INT_ENABLE     = 0x04,
    CCCR_INT_PENDING    = 0x05,
    CCCR_ABORT          = 0x06,
    CCCR_BUS            = 0x07,
    CCCR_CAPABILITY     = 0x08,
    CCCR_CIS            = 0x09,     /* 3 bytes; also of each function */
    CCCR_BLKSIZE        = 0x10,     /* 2 bytes; also of each function */
    CCCR_POWER          = 0x12,
    CCCR_SPEED          = 0x13,
    CCCR_VENDOR         = 0xf0,
};

#define CCCR_ABORT_RESET    (1 << 3)
#define CIS_BASE            0x1000

/* Response of CMD52 and CMD53 */
#define R5_STATE_CMD        (1 << 12)
#define R5_ERROR            (1 << 11)
#define R5_NO_FUNCTION      (1 << 9)

/* Function 1 from 0x10000 on */
enum {
    F1_WINDOW_LOW       = 0x0a,
    F1_WINDOW_MID       = 0x0b,
    F1_WINDOW_HIGH      = 0x0c,
    F1_FRAME_CONTROL    = 0x0d,
    F1_CLOCK            = 0x0e,
    F1_WRITE_LEFT_LOW   = 0x19,
    F1_WRITE_LEFT_HIGH  = 0x1a,
    F1_READ_LEFT_LOW    = 0x1b,
    F1_READ_LEFT_HIGH   = 0x1c,
    F1_SLEEP            = 0x1f,
};

#define FRAME_READ_END      (1 << 0)
#define FRAME_WRITE_END     (1 << 1)
#define CLOCK_FORCE_ALP     (1 << 0)
#define CLOCK_FORCE_HT      (1 << 1)
#define CLOCK_WANT_ALP      (1 << 3)
#define CLOCK_WANT_HT       (1 << 4)
#define CLOCK_HAS_ALP       (1 << 6)
#define CLOCK_HAS_HT        (1 << 7)
#define SLEEP_KEEP_ON       (1 << 0)
#define SLEEP_IS_ON         (1 << 1)

/*
 * The cores behind function 1. The real chip has more of them (PCIe, USB).
 * No driver cares for the addresses, they are read from the table of the
 * chip (EROM). The revisions of ChipCommon, D11 and CR4 are not proven.
 */
enum { CORE_CHIPCOMMON, CORE_D11, CORE_ARM, CORE_SDIO };

static const struct {
    uint16_t id;
    uint8_t rev;
    uint32_t base;
    uint32_t wrap;
} cores[BCM43455_CORES] = {
    [CORE_CHIPCOMMON] = { 0x800, 54, 0x18000000, 0x18100000 },
    [CORE_D11]        = { 0x812, 54, 0x18001000, 0x18101000 },
    [CORE_ARM]        = { 0x83e,  9, 0x18002000, 0x18102000 },
    [CORE_SDIO]       = { 0x829, 21, 0x18005000, 0x18105000 },
};

#define EROM_BASE           0x18109000
#define EROM_WORDS          5       /* for each core */
#define EROM_END            0xf

#define CC_CHIPID           0x000
#define CC_CAPABILITIES     0x004
#define CC_EROM             0x0fc
#define CC_PMU_CAPABILITIES 0x604
#define CC_CAP_PMU          (1u << 28)

/* As Linux reports it from real boards: BCM4345, revision 6, AXI */
#define CHIPID              0x15264345

#define WRAP_IOCTRL         0x408
#define WRAP_RESETCTRL      0x800
#define IOCTRL_CLOCK        (1 << 0)
#define IOCTRL_FORCE_CLOCK  (1 << 1)
#define IOCTRL_ARM_HALT     (1 << 5)

/* The memory is said to be 4 banks of 200 KB. Only the sum is known */
#define ARM_CAPABILITIES    0x04
#define ARM_BANK_INDEX      0x40
#define ARM_BANK_INFO       0x44
#define ARM_BANKS           4

#define SDIO_INTSTATUS      0x20
#define SDIO_HOSTINTMASK    0x24
#define SDIO_TO_SB_MAILBOX  0x40
#define SDIO_TO_SB_DATA     0x48
#define SDIO_TO_HOST_DATA   0x4c

#define MAILBOX_NAK         (1 << 0)

/* ------------------------------------------------------------ messages */

void bcm43455_fault(BCM43455State *s, const char *fmt, ...)
{
    va_list ap;

    g_free(s->fault);
    va_start(ap, fmt);
    s->fault = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    trace_bcm43455_fault(s->fault);
}

void bcm43455_refuse(BCM43455State *s, const char *fmt, ...)
{
    va_list ap;

    g_free(s->refused);
    va_start(ap, fmt);
    s->refused = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    trace_bcm43455_refused(s->refused);
}

/* ----------------------------------------------------------- interrupt */

static bool irq_pending(BCM43455State *s)
{
    return (s->intstatus & s->hostintmask) != 0;
}

/* A SDIO card pulls DAT1 low as long as there is something to do */
void bcm43455_update_irq(BCM43455State *s)
{
    uint8_t enable = s->cccr[CCCR_INT_ENABLE];
    bool irq = irq_pending(s) && (enable & 1) && (enable & (1 << 1)) &&
               s->noise < 1000;

    if (irq != s->irq) {
        s->irq = irq;
        trace_bcm43455_irq(irq, s->intstatus, s->hostintmask);
        sdbus_set_card_irq(SD_BUS(qdev_get_parent_bus(DEVICE(s))), irq);
    }
}

void bcm43455_raise(BCM43455State *s, uint32_t bits)
{
    s->intstatus |= bits;
    bcm43455_update_irq(s);
}

/* ------------------------------------------------ start of the firmware */

/*
 * What is in the files is the business of their maker, and nothing here looks
 * into them. Whether one came undamaged, and all of it, shows its SHA-256: in
 * the property "arrived", to compare with that of the file, or before that in
 * "firmware-sha256" and so on; then the chip takes no other.
 */
bool bcm43455_arrived(BCM43455State *s, WlanPart part, const void *data,
                      size_t len)
{
    static const char *const name[] = { "firmware", "settings", "clm" };
    const char *want = s->want[part];
    g_autofree char *sum = NULL;

    qcrypto_hash_digest(QCRYPTO_HASH_ALGO_SHA256, data, len, &sum,
                        &error_abort);
    trace_bcm43455_arrived(name[part], len, sum);
    g_free(s->arrived[part]);
    s->arrived[part] = g_strdup_printf("%s:%zu:%s", name[part], len, sum);
    if (want && *want && g_ascii_strcasecmp(want, sum)) {
        bcm43455_fault(s, "%s: %zu bytes came with the SHA-256 %s, but another "
                       "one was expected", name[part], len, sum);
        return false;
    }
    return true;
}

static bool image_is_here(BCM43455State *s)
{
    if (!s->image_len) {
        bcm43455_fault(s, "there is no firmware in the memory");
        return false;
    }
    if (!bcm43455_arrived(s, WLAN_FIRMWARE, s->ram, s->image_len)) {
        return false;
    }
    if (s->reset_vector != wlan_get32(s->ram)) {
        bcm43455_fault(s, "the word at address 0 is not the first one of the "
                       "firmware");
        return false;
    }
    return true;
}

/*
 * The settings of the board ("NVRAM") are at the end of the memory. The last
 * word tells how long they are.
 */
static bool settings_are_here(BCM43455State *s)
{
    uint8_t *end = s->ram + BCM43455_RAM_SIZE - 4;
    uint32_t token = wlan_get32(end);
    uint32_t words = token & 0xffff;

    if (words == 0 || words > 0x1000 || (token >> 16) != (words ^ 0xffff)) {
        bcm43455_fault(s, "no settings (NVRAM) at the end of the memory: "
                       "the length word is %08x", token);
        return false;
    }
    return bcm43455_arrived(s, WLAN_SETTINGS, end - 4 * words, 4 * words);
}

/*
 * The firmware tells where its trap and console data is: the last word of
 * the memory has the address. Linux with CONFIG_BRCMDBG reads it. There is
 * free room for it between the image and the settings.
 */
static void publish_shared(BCM43455State *s)
{
    uint32_t at = 0xb0000;
    uint8_t *p = s->ram + at;

    memset(p, 0, 0x100);
    stl_le_p(p, 3);                                 /* version */
    stl_le_p(p + 20, BCM43455_RAM_BASE + at + 0x40);    /* console: empty */
    stl_le_p(s->ram + BCM43455_RAM_SIZE - 4, BCM43455_RAM_BASE + at);
}

static void arm_update(BCM43455State *s)
{
    uint32_t ioctrl = s->wrap[CORE_ARM].ioctrl;
    bool on = !(s->wrap[CORE_ARM].resetctrl & 1) && (ioctrl & IOCTRL_CLOCK) &&
              !(ioctrl & (IOCTRL_FORCE_CLOCK | IOCTRL_ARM_HALT));

    if (on == s->arm_on) {
        return;
    }
    s->arm_on = on;
    if (!on) {
        wlan_fw_stop(s);
        return;
    }
    if (!image_is_here(s) || !settings_are_here(s)) {
        return;
    }
    publish_shared(s);
    g_clear_pointer(&s->fault, g_free);
    wlan_fw_start(s);
}

/* ----------------------------------------------------------- backplane */

/*
 * A chip that does not do what a driver waits for. No real one is known to be
 * like this: it shows whether the driver waits for ever.
 */
static bool stuck(BCM43455State *s, const char *what)
{
    return s->stuck && !strcmp(s->stuck, what);
}

static uint32_t erom_read(uint32_t offset)
{
    unsigned core = offset / 4 / EROM_WORDS;

    if (core >= BCM43455_CORES) {
        return EROM_END;
    }
    switch (offset / 4 % EROM_WORDS) {
    case 0:                                 /* made by Broadcom, part number */
        return 0x4bfu << 20 | cores[core].id << 8 | 1;
    case 1:                                 /* one port of each kind */
        return cores[core].rev << 24 | 1 << 14 | 1 << 9 | 1 << 4 | 1;
    case 2:                                 /* the master port */
        return 3;
    case 3:                                 /* 4 KB of registers */
        return cores[core].base | 5;
    default:                                /* the wrapper of the master */
        return cores[core].wrap | 3 << 6 | 5;
    }
}

static uint32_t sdio_core_read(BCM43455State *s, uint32_t offset)
{
    switch (offset) {
    case SDIO_INTSTATUS:
        return s->intstatus;
    case SDIO_HOSTINTMASK:
        return s->hostintmask;
    case SDIO_TO_SB_DATA:
        return s->to_sb_data;
    case SDIO_TO_HOST_DATA:
        return s->to_host_data;
    default:
        return 0;
    }
}

static void sdio_core_write(BCM43455State *s, uint32_t offset, uint32_t val)
{
    switch (offset) {
    case SDIO_INTSTATUS:
        s->intstatus &= ~val;
        bcm43455_update_irq(s);
        break;
    case SDIO_HOSTINTMASK:
        s->hostintmask = val;
        bcm43455_update_irq(s);
        break;
    case SDIO_TO_SB_MAILBOX:
        if (val & MAILBOX_NAK) {
            qemu_log_mask(LOG_UNIMP, "bcm43455: the host asks for a packet "
                          "once more\n");
        }
        break;
    case SDIO_TO_SB_DATA:
        s->to_sb_data = val;
        break;
    default:
        break;
    }
}

static uint32_t reg_read(BCM43455State *s, uint32_t addr)
{
    uint32_t val = 0;
    int i;

    if (addr - EROM_BASE < 0x1000) {
        return erom_read(addr - EROM_BASE);
    }
    for (i = 0; i < BCM43455_CORES; i++) {
        uint32_t offset = addr - cores[i].base;

        if (addr - cores[i].wrap < 0x1000) {
            offset = addr - cores[i].wrap;
            val = offset == WRAP_IOCTRL ? s->wrap[i].ioctrl :
                  offset == WRAP_RESETCTRL ? s->wrap[i].resetctrl : 0;
            break;
        }
        if (offset >= 0x1000) {
            continue;
        }
        if (i == CORE_CHIPCOMMON) {
            val = s->cc[offset / 4];
        } else if (i == CORE_SDIO) {
            val = sdio_core_read(s, offset);
        } else if (i == CORE_ARM) {
            val = offset == ARM_CAPABILITIES ? ARM_BANKS :
                  offset == ARM_BANK_INDEX ? s->arm_bank :
                  offset == ARM_BANK_INFO && s->arm_bank < ARM_BANKS ?
                  BCM43455_RAM_SIZE / ARM_BANKS / 0x2000 - 1 : 0;
        }
        break;
    }
    if (i == BCM43455_CORES) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: read at %08x, where "
                      "nothing is\n", addr);
    }
    trace_bcm43455_reg_read(addr, val);
    return val;
}

static void reg_write(BCM43455State *s, uint32_t addr, uint32_t val)
{
    int i;

    trace_bcm43455_reg_write(addr, val);
    if (addr == 0) {
        s->reset_vector = val;
        return;
    }
    for (i = 0; i < BCM43455_CORES; i++) {
        uint32_t offset = addr - cores[i].base;

        if (addr - cores[i].wrap < 0x1000) {
            offset = addr - cores[i].wrap;
            if (offset == WRAP_IOCTRL) {
                s->wrap[i].ioctrl = val;
            } else if (offset == WRAP_RESETCTRL) {
                s->wrap[i].resetctrl = stuck(s, "reset") ? 1 : val & 1;
            }
            if (i == CORE_ARM) {
                arm_update(s);
            }
            return;
        }
        if (offset >= 0x1000) {
            continue;
        }
        if (i == CORE_CHIPCOMMON) {
            if (offset != CC_CHIPID && offset != CC_CAPABILITIES &&
                offset != CC_EROM && offset != CC_PMU_CAPABILITIES) {
                s->cc[offset / 4] = val;
            }
        } else if (i == CORE_SDIO) {
            sdio_core_write(s, offset, val);
        } else if (i == CORE_ARM && offset == ARM_BANK_INDEX) {
            s->arm_bank = val;
        }
        return;
    }
    qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: write of %08x at %08x, where "
                  "nothing is\n", val, addr);
}

static void backplane_access(BCM43455State *s, uint32_t addr, uint8_t *buf,
                             size_t len, bool write)
{
    while (len) {
        uint32_t offset = addr - BCM43455_RAM_BASE;
        size_t n;

        if (offset < BCM43455_RAM_SIZE) {
            n = MIN(len, BCM43455_RAM_SIZE - offset);
            if (write) {
                memcpy(s->ram + offset, buf, n);
                if (offset == 0) {
                    s->image_len = n;       /* a new image begins */
                } else if (offset <= s->image_len) {
                    s->image_len = MAX(s->image_len, offset + n);
                }
            } else {
                memcpy(buf, s->ram + offset, n);
            }
        } else {
            uint8_t word[4];

            n = MIN(len, 4 - (addr & 3));
            if (n < 4) {
                /* The rest of the word must not get lost, or written */
                qemu_log_mask(LOG_UNIMP, "bcm43455: %s of %zu bytes at %08x, "
                              "a register\n", write ? "write" : "read", n,
                              addr);
            }
            if (!write) {
                stl_le_p(word, reg_read(s, addr & ~3u));
                memcpy(buf, word + (addr & 3), n);
            } else if (n == 4) {
                reg_write(s, addr, wlan_get32(buf));
            }
        }
        buf += n;
        addr += n;
        len -= n;
    }
}

/* ---------------------------------------------------------- function 1 */

static uint32_t window(BCM43455State *s)
{
    return s->misc[F1_WINDOW_HIGH] << 24 | s->misc[F1_WINDOW_MID] << 16 |
           (s->misc[F1_WINDOW_LOW] & 0x80) << 8;
}

static uint8_t misc_read(BCM43455State *s, unsigned reg)
{
    uint8_t val = s->misc[reg];

    switch (reg) {
    case F1_CLOCK:                  /* a clock is there as soon as wanted */
        if (stuck(s, "clock")) {
            break;
        }
        if (val & (CLOCK_FORCE_ALP | CLOCK_WANT_ALP |
                   CLOCK_FORCE_HT | CLOCK_WANT_HT)) {
            val |= CLOCK_HAS_ALP;
        }
        if (val & (CLOCK_FORCE_HT | CLOCK_WANT_HT)) {
            val |= CLOCK_HAS_HT;
        }
        break;
    case F1_SLEEP:                  /* nor does it take time to wake up */
        val |= val & SLEEP_KEEP_ON ? SLEEP_IS_ON : 0;
        break;
    case F1_READ_LEFT_LOW:
        val = wlan_fw_left(s);
        break;
    case F1_READ_LEFT_HIGH:
        val = wlan_fw_left(s) >> 8;
        break;
    case F1_FRAME_CONTROL:
    case F1_WRITE_LEFT_LOW:
    case F1_WRITE_LEFT_HIGH:
        val = 0;
        break;
    }
    return val;
}

static void misc_write(BCM43455State *s, unsigned reg, uint8_t val)
{
    switch (reg) {
    case F1_FRAME_CONTROL:
        if (val & FRAME_READ_END) {
            wlan_fw_drop(s, false);
        }
        if (val & FRAME_WRITE_END) {
            wlan_fw_drop(s, true);
        }
        break;
    case F1_CLOCK:
        s->misc[reg] = val & ~(CLOCK_HAS_ALP | CLOCK_HAS_HT);
        break;
    case F1_SLEEP:
        s->misc[reg] = val & ~SLEEP_IS_ON;
        break;
    default:
        s->misc[reg] = val;
        break;
    }
}

static void func1_access(BCM43455State *s, uint32_t addr, uint8_t *buf,
                         size_t len, bool write)
{
    size_t i;

    if (addr < 0x10000) {
        /* Bit 15 only says that the access is 32 bits wide */
        uint32_t offset = addr & 0x7fff;

        if (offset + len > 0x8000) {
            qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: access of %zu bytes "
                          "at %05x leaves the window\n", len, addr);
        }
        backplane_access(s, window(s) + offset, buf, len, write);
        return;
    }
    for (i = 0; i < len; i++) {
        unsigned reg = addr + i - 0x10000;

        if (reg >= sizeof(s->misc)) {
            qemu_log_mask(LOG_UNIMP, "bcm43455: %s of register %05x\n",
                          write ? "write" : "read", addr);
            if (!write) {
                buf[i] = 0;
            }
        } else if (write) {
            misc_write(s, reg, buf[i]);
        } else {
            buf[i] = misc_read(s, reg);
        }
    }
}

/* ---------------------------------------------------------- function 0 */

/*
 * What the card tells of itself, for all of it and for each function:
 * manufacturer 0x02d0, card 0xa9bf, block size, 1 s to get ready.
 */
#define CIS_WHO 0x20, 4, 0xd0, 0x02, 0xbf, 0xa9, 0x21, 2, 0x0c, 0x00
#define CIS_FUNCTION(blksize)                           \
    {                                                   \
        CIS_WHO, 0x22, 42, 1,                           \
        [24] = (blksize) & 0xff, [25] = (blksize) >> 8, \
        [40] = 100, [54] = 0xff,                        \
    }

static const uint8_t cis[4][0x40] = {
    { CIS_WHO, 0x22, 4, 0, 512 & 0xff, 512 >> 8, 0x32, 0xff },
    CIS_FUNCTION(64),
    CIS_FUNCTION(512),
    CIS_FUNCTION(512),
};

static uint8_t func0_read(BCM43455State *s, uint32_t addr)
{
    unsigned fn = addr >> 8, reg = addr & 0xff;

    if (addr - CIS_BASE < sizeof(cis)) {
        return ((const uint8_t *)cis)[addr - CIS_BASE];
    }
    if (fn > 3) {
        return 0;
    }
    switch (reg) {                          /* the same for all functions */
    case CCCR_CIS:
        return fn * sizeof(cis[0]);
    case CCCR_CIS + 1:
        return CIS_BASE >> 8;
    case CCCR_CIS + 2:
        return 0;
    case CCCR_BLKSIZE:
        return s->blksize[fn];
    case CCCR_BLKSIZE + 1:
        return s->blksize[fn] >> 8;
    }
    if (fn) {
        return reg == 0 && fn == 3 ? 2 : 0;     /* 2: Bluetooth */
    }
    switch (reg) {
    case CCCR_IO_READY:
        /* Function 2 is made ready by the firmware */
        return s->cccr[CCCR_IO_ENABLE] & (1 << 1 | (s->running ? 1 << 2 : 0));
    case CCCR_INT_PENDING:
        return irq_pending(s) && !stuck(s, "calls") ? 1 << 1 : 0;
    default:
        return s->cccr[reg];
    }
}

static void card_reset(BCM43455State *s)
{
    int i;

    s->rca = 0;
    s->selected = false;
    memset(&s->xfer, 0, sizeof(s->xfer));
    memset(s->cccr, 0, sizeof(s->cccr));
    s->cccr[CCCR_REVISION] = 0x43;          /* SDIO 3.0, CCCR 3.0 */
    s->cccr[CCCR_SD_REVISION] = 3;
    s->cccr[CCCR_CAPABILITY] = 0x17;        /* multi-block, not low speed */
    s->cccr[CCCR_SPEED] = 1;                /* knows high speed */
    for (i = 0; i < ARRAY_SIZE(s->blksize); i++) {
        s->blksize[i] = 0;
    }
    bcm43455_update_irq(s);
}

static void func0_write(BCM43455State *s, uint32_t addr, uint8_t val)
{
    unsigned fn = addr >> 8, reg = addr & 0xff;

    if (fn > 3) {
        return;
    }
    if (reg == CCCR_BLKSIZE) {
        s->blksize[fn] = (s->blksize[fn] & 0xff00) | val;
        return;
    }
    if (reg == CCCR_BLKSIZE + 1) {
        s->blksize[fn] = (s->blksize[fn] & 0xff) | (val & 0x0f) << 8;
        return;
    }
    if (fn) {
        return;
    }
    switch (reg) {
    case CCCR_IO_ENABLE:
        s->cccr[reg] = val & 0x0e;
        break;
    case CCCR_INT_ENABLE:
        s->cccr[reg] = val & 0x0f;
        bcm43455_update_irq(s);
        break;
    case CCCR_ABORT:
        if (val & CCCR_ABORT_RESET) {
            card_reset(s);
        } else {
            s->xfer.active = false;
        }
        break;
    case CCCR_SPEED:
        s->cccr[reg] = (val & 0x0e) | 1;
        break;
    case CCCR_BUS:
    case CCCR_POWER:
        s->cccr[reg] = val;
        break;
    default:
        if (reg >= CCCR_VENDOR) {
            s->cccr[reg] = val;
        }
        break;
    }
}

static void func0_access(BCM43455State *s, uint32_t addr, uint8_t *buf,
                         size_t len, bool write)
{
    size_t i;

    for (i = 0; i < len; i++) {
        if (write) {
            func0_write(s, addr + i, buf[i]);
        } else {
            buf[i] = func0_read(s, addr + i);
        }
    }
}

/*
 * Functions 0 and 1 have registers: bytes, and words behind the window. A
 * transfer that does not count its address up stays at one of them.
 */
static void register_access(BCM43455State *s, uint8_t *buf, size_t len,
                            bool write)
{
    uint32_t addr = s->xfer.addr;
    unsigned fn = s->xfer.fn;
    size_t step = s->xfer.increment ? len : fn && addr < 0x10000 ? 4 : 1;

    while (len) {
        size_t n = MIN(len, step);

        (fn ? func1_access : func0_access)(s, addr, buf, n, write);
        buf += n;
        len -= n;
    }
}

/* ----------------------------------------------------------- commands */

static bool function_usable(BCM43455State *s, unsigned fn)
{
    return fn == 0 || (func0_read(s, CCCR_IO_READY) & (1 << fn));
}

/* CMD52: one byte, in the response */
static uint32_t io_direct(BCM43455State *s, uint32_t arg)
{
    bool write = arg >> 31;
    unsigned fn = arg >> 28 & 7;
    bool read_back = arg >> 27 & 1;
    uint32_t addr = arg >> 9 & 0x1ffff;
    uint8_t val = arg;

    if (fn > 3) {
        return R5_STATE_CMD | R5_NO_FUNCTION;
    }
    if (fn > 1 || !function_usable(s, fn)) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: CMD52 for function %u, "
                      "which is not ready\n", fn);
        return R5_STATE_CMD | R5_ERROR;
    }
    if (write) {
        (fn ? func1_access : func0_access)(s, addr, &val, 1, true);
    }
    if (!write || read_back) {
        (fn ? func1_access : func0_access)(s, addr, &val, 1, false);
    }
    trace_bcm43455_cmd52(write ? "write" : "read", fn, addr, val);
    return R5_STATE_CMD | val;
}

/* CMD53: many bytes, on the data lines */
static uint32_t io_extended(BCM43455State *s, uint32_t arg)
{
    unsigned fn = arg >> 28 & 7;
    bool blocks = arg >> 27 & 1;
    uint32_t count = arg & 0x1ff;

    s->xfer.active = false;
    if (fn > 3) {
        return R5_STATE_CMD | R5_NO_FUNCTION;
    }
    if (fn > 2 || !function_usable(s, fn)) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: CMD53 for function %u, "
                      "which is not ready\n", fn);
        return R5_STATE_CMD | R5_ERROR;
    }
    if (blocks && !s->blksize[fn]) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: CMD53 with blocks, but "
                      "function %u has no block size\n", fn);
        return R5_STATE_CMD | R5_ERROR;
    }
    s->xfer.active = true;
    s->xfer.write = arg >> 31;
    s->xfer.fn = fn;
    s->xfer.increment = arg >> 26 & 1;
    s->xfer.addr = arg >> 9 & 0x1ffff;
    if (!blocks) {
        s->xfer.left = count ? count : 512;
    } else {
        s->xfer.left = count ? count * s->blksize[fn] : UINT32_MAX;
    }
    trace_bcm43455_cmd53(s->xfer.write ? "write" : "read", fn, s->xfer.addr,
                         s->xfer.left);
    if (fn == 2) {
        wlan_fw_begin(s, s->xfer.write);
    }
    return R5_STATE_CMD;
}

static size_t bcm43455_do_command(SDState *sd, SDRequest *req,
                                  uint8_t *resp, size_t respsz)
{
    BCM43455State *s = BCM43455(sd);
    uint32_t r;

    if (s->noise && g_random_int_range(0, 1000) < s->noise) {
        return 0;                           /* it did not get here */
    }
    switch (req->cmd) {
    case 5:                                 /* what are you, are you ready? */
        if (s->rca) {
            return 0;                       /* once is enough, until a reset */
        }
        /* 3 functions, no memory, 2.0 to 3.6 V */
        r = 3u << 28 | 0xffff00;
        if (req->arg & 0xffff00) {
            r |= 1u << 31;
        }
        break;
    case 3:                                 /* tell me your address */
        s->rca = 1;
        r = s->rca << 16;
        break;
    case 7:                                 /* only you get the next ones */
        s->selected = s->rca && req->arg >> 16 == s->rca;
        if (!s->selected) {
            return 0;
        }
        r = 0xf << 9;                       /* state: a card without memory */
        break;
    case 52:
        if (!s->selected) {
            return 0;
        }
        r = io_direct(s, req->arg);
        break;
    case 53:
        if (!s->selected) {
            return 0;
        }
        r = io_extended(s, req->arg);
        break;
    default:                                /* all others are for memory */
        return 0;
    }
    assert(respsz >= 4);
    stl_be_p(resp, r);
    return 4;
}

/* So much of a transfer is done. A write can also have ended it (reset) */
static void xfer_goes_on(BCM43455State *s, size_t n)
{
    if (s->xfer.active) {
        s->xfer.addr += s->xfer.increment ? n : 0;
        s->xfer.left -= n;
        s->xfer.active = s->xfer.left > 0;
    }
}

static size_t bcm43455_write_data(SDState *sd, const void *buf, size_t len)
{
    BCM43455State *s = BCM43455(sd);
    size_t n = MIN(len, s->xfer.left);

    if (!s->xfer.active || !s->xfer.write || n < len) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: the host sends %zu bytes "
                      "more than CMD53 has announced\n", len);
        n = s->xfer.active && s->xfer.write ? n : 0;
    }
    if (n) {
        if (s->xfer.fn == 2) {
            wlan_fw_write(s, buf, n);
        } else {
            register_access(s, (uint8_t *)buf, n, true);
        }
        xfer_goes_on(s, n);
    }
    return len;
}

static size_t bcm43455_read_data(SDState *sd, void *buf, size_t len)
{
    BCM43455State *s = BCM43455(sd);
    size_t n = MIN(len, s->xfer.left);

    memset(buf, 0, len);
    if (!s->xfer.active || s->xfer.write || n < len) {
        qemu_log_mask(LOG_GUEST_ERROR, "bcm43455: the host reads %zu bytes "
                      "more than CMD53 has announced\n", len);
        n = s->xfer.active && !s->xfer.write ? n : 0;
    }
    if (n) {
        if (s->xfer.fn == 2) {
            wlan_fw_read(s, buf, n);
        } else {
            register_access(s, buf, n, false);
        }
        xfer_goes_on(s, n);
        if (!s->xfer.active && s->xfer.fn == 2) {
            wlan_fw_read_end(s);
        }
    }
    return len;
}

static bool bcm43455_receive_ready(SDState *sd)
{
    BCM43455State *s = BCM43455(sd);

    return s->xfer.active && s->xfer.write;
}

static bool bcm43455_data_ready(SDState *sd)
{
    BCM43455State *s = BCM43455(sd);

    return s->xfer.active && !s->xfer.write;
}

static uint8_t bcm43455_get_dat_lines(SDState *sd)
{
    return BCM43455(sd)->irq ? 0b1101 : 0b1111;
}

static bool bcm43455_get_cmd_line(SDState *sd)
{
    return true;
}

static void bcm43455_set_voltage(SDState *sd, uint16_t millivolts)
{
}

static bool bcm43455_get_inserted(SDState *sd)
{
    return true;                            /* soldered */
}

static bool bcm43455_get_readonly(SDState *sd)
{
    return false;
}

/* ------------------------------------------------- network behind it all */

static bool bcm43455_can_receive(NetClientState *nc)
{
    return wlan_fw_can_receive(qemu_get_nic_opaque(nc));
}

static ssize_t bcm43455_receive(NetClientState *nc, const uint8_t *buf,
                                size_t len)
{
    if (len >= ETH_HLEN) {
        wlan_ap_from_wire(qemu_get_nic_opaque(nc), buf, len);
    }
    return len;
}

static NetClientInfo bcm43455_net_info = {
    .type = NET_CLIENT_DRIVER_NIC,
    .size = sizeof(NICState),
    .can_receive = bcm43455_can_receive,
    .receive = bcm43455_receive,
};

/* ---------------------------------------------------------- properties */

/* A change is only valid if the access point can be made from it */
static void changed(BCM43455State *s, Error **errp)
{
    if (qdev_is_realized(DEVICE(s))) {
        wlan_ap_configure(s, errp);
    }
}

static void set_text(BCM43455State *s, char **what, const char *value,
                     Error **errp)
{
    char *old = *what;
    Error *err = NULL;

    *what = g_strdup(value);
    changed(s, &err);
    if (err) {
        g_free(*what);
        *what = old;
        error_propagate(errp, err);
        return;
    }
    g_free(old);
}

static char *get_ssid(Object *obj, Error **errp)
{
    return g_strdup(BCM43455(obj)->ssid);
}

static void set_ssid(Object *obj, const char *value, Error **errp)
{
    BCM43455State *s = BCM43455(obj);

    set_text(s, &s->ssid, value, errp);
}

static char *get_passphrase(Object *obj, Error **errp)
{
    return g_strdup(BCM43455(obj)->passphrase);
}

static void set_passphrase(Object *obj, const char *value, Error **errp)
{
    BCM43455State *s = BCM43455(obj);

    set_text(s, &s->passphrase, value, errp);
}

static char *get_neighbours(Object *obj, Error **errp)
{
    return g_strdup(BCM43455(obj)->neighbours);
}

static void set_neighbours(Object *obj, const char *value, Error **errp)
{
    BCM43455State *s = BCM43455(obj);

    set_text(s, &s->neighbours, value, errp);
}

static char *get_bssid(Object *obj, Error **errp)
{
    return g_strdup_printf(MAC_FMT, MAC_ARG(BCM43455(obj)->bssid));
}

static void set_bssid(Object *obj, const char *value, Error **errp)
{
    BCM43455State *s = BCM43455(obj);
    uint8_t mac[ETH_ALEN] = { 0 };

    /* That function takes "" and a number too: they set the last 3 bytes */
    if (net_parse_macaddr(mac, value) < 0 || is_multicast_ether_addr(mac) ||
        buffer_is_zero(mac, 3)) {
        error_setg(errp, "'%s' is no address for an access point", value);
        return;
    }
    memcpy(s->bssid, mac, ETH_ALEN);
    changed(s, errp);
}

static bool get_hidden(Object *obj, Error **errp)
{
    return BCM43455(obj)->hidden;
}

static void set_hidden(Object *obj, bool value, Error **errp)
{
    BCM43455(obj)->hidden = value;
}

static bool get_up(Object *obj, Error **errp)
{
    return BCM43455(obj)->up;
}

static void set_up(Object *obj, bool value, Error **errp)
{
    BCM43455State *s = BCM43455(obj);

    if (value != s->up) {
        s->up = value;
        changed(s, errp);
    }
}

static void prop_channel(Object *obj, Visitor *v, const char *name,
                         void *opaque, Error **errp)
{
    BCM43455State *s = BCM43455(obj);
    uint8_t value = s->channel;

    if (!visit_type_uint8(v, name, &value, errp)) {
        return;
    }
    if (value < 1 || (value > 14 && value < 36) || value > 165) {
        error_setg(errp, "channel is 1 to 14 or 36 to 165");
        return;
    }
    if (value != s->channel) {
        s->channel = value;
        changed(s, errp);
    }
}

static void prop_signal(Object *obj, Visitor *v, const char *name,
                        void *opaque, Error **errp)
{
    BCM43455State *s = BCM43455(obj);
    int8_t value = s->signal;

    if (!visit_type_int8(v, name, &value, errp)) {
        return;
    }
    if (value < -100 || value > 0) {
        error_setg(errp, "signal is -100 to 0 dBm");
        return;
    }
    s->signal = value;                      /* nobody has to join again */
    s->network[0].signal = value;
}

static void prop_noise(Object *obj, Visitor *v, const char *name,
                       void *opaque, Error **errp)
{
    BCM43455State *s = BCM43455(obj);
    uint32_t value = s->noise;

    if (!visit_type_uint32(v, name, &value, errp)) {
        return;
    }
    if (value > 1000) {
        error_setg(errp, "noise is 0 to 1000");
        return;
    }
    s->noise = value;
    bcm43455_update_irq(s);
}

static void prop_rekey(Object *obj, Visitor *v, const char *name,
                       void *opaque, Error **errp)
{
    BCM43455State *s = BCM43455(obj);
    uint32_t value = s->rekey;

    if (visit_type_uint32(v, name, &value, errp) && value != s->rekey) {
        s->rekey = value;
        if (qdev_is_realized(DEVICE(s))) {
            wlan_ap_rekey_changed(s);
        }
    }
}

static void get_frames(Object *obj, Visitor *v, const char *name,
                       void *opaque, Error **errp)
{
    BCM43455State *s = BCM43455(obj);
    uint64_t value = opaque ? s->rx_frames : s->tx_frames;

    visit_type_uint64(v, name, &value, errp);
}

static char *get_firmware(Object *obj, Error **errp)
{
    return g_strdup(BCM43455(obj)->running ? "running" : "none");
}

static char *get_state(Object *obj, Error **errp)
{
    BCM43455State *s = BCM43455(obj);

    return g_strdup(!s->running ? "off" : !s->joined ? "idle" :
                    wlan_ap_online(s) ? "online" : "joined");
}

static char *get_refused(Object *obj, Error **errp)
{
    BCM43455State *s = BCM43455(obj);

    return g_strdup(s->refused ? s->refused : "");
}

static char *get_fault(Object *obj, Error **errp)
{
    BCM43455State *s = BCM43455(obj);

    return g_strdup(s->fault ? s->fault : "");
}

static char *get_arrived(Object *obj, Error **errp)
{
    BCM43455State *s = BCM43455(obj);
    GString *text = g_string_new("");
    int i;

    for (i = 0; i < WLAN_PARTS; i++) {
        if (s->arrived[i]) {
            g_string_append_printf(text, "%s%s", text->len ? "," : "",
                                   s->arrived[i]);
        }
    }
    return g_string_free(text, FALSE);
}

/* ------------------------------------------------------- life and death */

/* Power off and on. What the guest has loaded is gone */
static void bcm43455_reset(DeviceState *dev)
{
    BCM43455State *s = BCM43455(dev);
    int i;

    if (s->keeps_power && s->was_reset) {
        return;
    }
    s->was_reset = true;
    wlan_fw_stop(s);
    wlan_ap_reset(s);
    g_clear_pointer(&s->refused, g_free);
    g_clear_pointer(&s->fault, g_free);
    s->tx_frames = s->rx_frames = 0;
    s->tx_bytes = s->rx_bytes = 0;

    memset(s->ram, 0, BCM43455_RAM_SIZE);
    s->image_len = 0;
    for (i = 0; i < WLAN_PARTS; i++) {
        g_clear_pointer(&s->arrived[i], g_free);
    }
    s->reset_vector = 0;
    s->arm_on = false;
    s->arm_bank = 0;
    s->intstatus = s->hostintmask = 0;
    s->to_sb_data = s->to_host_data = 0;
    memset(s->misc, 0, sizeof(s->misc));
    s->misc[F1_WINDOW_HIGH] = cores[CORE_CHIPCOMMON].base >> 24;
    s->misc[F1_SLEEP] = SLEEP_KEEP_ON;

    memset(s->cc, 0, sizeof(s->cc));
    s->cc[CC_CHIPID / 4] = CHIPID;
    s->cc[CC_CAPABILITIES / 4] = CC_CAP_PMU;
    s->cc[CC_EROM / 4] = EROM_BASE;
    s->cc[CC_PMU_CAPABILITIES / 4] = 26;    /* the revision, not proven */

    for (i = 0; i < BCM43455_CORES; i++) {
        s->wrap[i].ioctrl = IOCTRL_CLOCK;
        s->wrap[i].resetctrl = 0;
    }
    s->wrap[CORE_ARM].ioctrl |= IOCTRL_ARM_HALT;
    s->wrap[CORE_D11].resetctrl = 1;

    card_reset(s);
}

static void bcm43455_realize(DeviceState *dev, Error **errp)
{
    BCM43455State *s = BCM43455(dev);

    wlan_ap_init(s);
    if (!wlan_ap_configure(s, errp)) {
        wlan_ap_finalize(s);
        return;
    }
    wlan_fw_init(s);
    s->ram = g_malloc0(BCM43455_RAM_SIZE);

    qemu_macaddr_default_if_unset(&s->conf.macaddr);
    s->nic = qemu_new_nic(&bcm43455_net_info, &s->conf,
                          object_get_typename(OBJECT(dev)), dev->id,
                          &dev->mem_reentrancy_guard, s);
    qemu_format_nic_info_str(qemu_get_queue(s->nic), s->conf.macaddr.a);
}

static void bcm43455_unrealize(DeviceState *dev)
{
    BCM43455State *s = BCM43455(dev);

    wlan_fw_finalize(s);
    wlan_ap_finalize(s);
    qemu_del_nic(s->nic);
    g_free(s->ram);
}

static void bcm43455_instance_init(Object *obj)
{
    BCM43455State *s = BCM43455(obj);

    s->ssid = g_strdup("flow-lab");
    s->passphrase = g_strdup("starry-night");
    s->neighbours = g_strdup("");
    memcpy(s->bssid, "\x00\x00\x5e\x00\x53\xa0", ETH_ALEN);
    s->channel = 6;
    s->signal = -48;
    s->up = true;
    s->rekey = 3600;
    s->rate = 65;                           /* the fastest in 20 MHz */
    object_property_add_uint32_ptr(obj, "rate", &s->rate,
                                   OBJ_PROP_FLAG_READWRITE);
    object_property_set_description(obj, "rate",
        "Mbit/s on the air for what the station sends; 0: no limit");
}

static void bcm43455_instance_finalize(Object *obj)
{
    BCM43455State *s = BCM43455(obj);
    int i;

    for (i = 0; i < WLAN_PARTS; i++) {
        g_free(s->arrived[i]);
    }
    g_free(s->ssid);
    g_free(s->passphrase);
    g_free(s->neighbours);
    g_free(s->refused);
    g_free(s->fault);
}

static const Property bcm43455_properties[] = {
    DEFINE_NIC_PROPERTIES(BCM43455State, conf),
    /*
     * "clock": it never comes. "reset": a core never leaves it. "calls": the
     * chip calls for the driver, but says that there is nothing
     */
    DEFINE_PROP_STRING("stuck", BCM43455State, stuck),
    /*
     * Whether the real one runs on while the computer starts again depends
     * on the first stages of the boot. A driver should cope with both.
     */
    DEFINE_PROP_BOOL("keeps-power", BCM43455State, keeps_power, false),
    /* See bcm43455_arrived() */
    DEFINE_PROP_STRING("firmware-sha256", BCM43455State, want[WLAN_FIRMWARE]),
    DEFINE_PROP_STRING("settings-sha256", BCM43455State, want[WLAN_SETTINGS]),
    DEFINE_PROP_STRING("clm-sha256", BCM43455State, want[WLAN_CLM]),
    /*
     * For which countries the real one has no rules is not known here. These
     * it refuses: two letters each, separated by commas.
     */
    DEFINE_PROP_STRING("unknown-countries", BCM43455State, unknown_countries),
};

static const VMStateDescription bcm43455_vmstate = {
    .name = TYPE_BCM43455,
    .unmigratable = 1,
};

static void bcm43455_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    SDCardClass *sc = SD_BUS_CARD_CLASS(oc);

    dc->desc = "Broadcom BCM43455 Wi-Fi chip with an access point";
    dc->realize = bcm43455_realize;
    dc->unrealize = bcm43455_unrealize;
    dc->vmsd = &bcm43455_vmstate;
    dc->user_creatable = false;             /* it belongs to a board */
    device_class_set_props(dc, bcm43455_properties);
    device_class_set_legacy_reset(dc, bcm43455_reset);
    set_bit(DEVICE_CATEGORY_NETWORK, dc->categories);

    sc->do_command = bcm43455_do_command;
    sc->write_data = bcm43455_write_data;
    sc->read_data = bcm43455_read_data;
    sc->receive_ready = bcm43455_receive_ready;
    sc->data_ready = bcm43455_data_ready;
    sc->set_voltage = bcm43455_set_voltage;
    sc->get_dat_lines = bcm43455_get_dat_lines;
    sc->get_cmd_line = bcm43455_get_cmd_line;
    sc->get_inserted = bcm43455_get_inserted;
    sc->get_readonly = bcm43455_get_readonly;

    object_class_property_add_str(oc, "ssid", get_ssid, set_ssid);
    object_class_property_set_description(oc, "ssid",
        "Name of the network");
    object_class_property_add_str(oc, "passphrase", get_passphrase,
                                  set_passphrase);
    object_class_property_set_description(oc, "passphrase",
        "Its password: 8 to 63 characters, or none for an open network");
    object_class_property_add_str(oc, "bssid", get_bssid, set_bssid);
    object_class_property_set_description(oc, "bssid",
        "Address of the access point");
    object_class_property_add(oc, "channel", "uint8", &uint8_type_info,
                              prop_channel, prop_channel, NULL, NULL);
    object_class_property_add(oc, "signal", "int8", &int8_type_info,
                              prop_signal, prop_signal, NULL, NULL);
    object_class_property_set_description(oc, "signal",
        "Strength at the station, in dBm");
    object_class_property_add_bool(oc, "up", get_up, set_up);
    object_class_property_set_description(oc, "up",
        "Is the access point on the air?");
    object_class_property_add_bool(oc, "hidden", get_hidden, set_hidden);
    object_class_property_set_description(oc, "hidden",
        "Does it tell its name only to who asks for it by name?");
    object_class_property_add_str(oc, "neighbours", get_neighbours,
                                  set_neighbours);
    object_class_property_set_description(oc, "neighbours",
        "Other networks: name:channel:signal, separated by commas");
    object_class_property_add(oc, "group-rekey", "uint32", &uint32_type_info,
                              prop_rekey, prop_rekey, NULL, NULL);
    object_class_property_set_description(oc, "group-rekey",
        "Seconds until the group key gets renewed; 0: never");
    object_class_property_add(oc, "noise", "uint32", &uint32_type_info,
                              prop_noise, prop_noise, NULL, NULL);
    object_class_property_set_description(oc, "noise",
        "Of 1000 commands so many get lost; 1000: a dead chip, no interrupt");

    object_class_property_add_str(oc, "firmware", get_firmware, NULL);
    object_class_property_add_str(oc, "fault", get_fault, NULL);
    object_class_property_set_description(oc, "fault",
        "Why the firmware did not start, or a file was not taken");
    object_class_property_add_str(oc, "arrived", get_arrived, NULL);
    object_class_property_set_description(oc, "arrived",
        "What the host has loaded: name:bytes:SHA-256, separated by commas");
    object_class_property_add_str(oc, "state", get_state, NULL);
    object_class_property_add_str(oc, "refused", get_refused, NULL);
    object_class_property_set_description(oc, "refused",
        "Why the last join failed");
    object_class_property_set_description(oc, "firmware-sha256",
        "The only firmware that it starts with; empty: any");
    object_class_property_set_description(oc, "settings-sha256",
        "The only settings (NVRAM) that it starts with; empty: any");
    object_class_property_set_description(oc, "clm-sha256",
        "The only table of channels that it takes; empty: any");
    object_class_property_set_description(oc, "unknown-countries",
        "Countries that it refuses: two letters each, separated by commas");
    object_class_property_set_description(oc, "keeps-power",
        "Does it run on while the computer starts again?");
    object_class_property_add(oc, "tx-frames", "uint64", &uint64_type_info,
                              get_frames, NULL, NULL, NULL);
    object_class_property_add(oc, "rx-frames", "uint64", &uint64_type_info,
                              get_frames, NULL, NULL, (void *)1);
}

static const TypeInfo bcm43455_types[] = {
    {
        .name = TYPE_BCM43455,
        .parent = TYPE_SD_BUS_CARD,
        .instance_size = sizeof(BCM43455State),
        .instance_init = bcm43455_instance_init,
        .instance_finalize = bcm43455_instance_finalize,
        .class_init = bcm43455_class_init,
    },
};

DEFINE_TYPES(bcm43455_types)
