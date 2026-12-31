// The chip RT3070 in a Wi-Fi stick (USB 148f:3070): 2.4 GHz, 20 MHz, one antenna or two. What has to be written into which register, and when, is from
// OpenBSD's driver sys/dev/usb/if_run.c, version 1.141, whose notice follows. Left out: all other chips of the family, 5 GHz, 40 MHz, access points, WEP and TKIP.

/*-
 * Copyright (c) 2008-2010 Damien Bergamini <damien.bergamini@free.fr>
 * Copyright (c) 2013-2014 Kevin Lo
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
#include "ralink.h"
#include "ralink-reg.h"
#include <circle/devicenameservice.h>
#include <circle/usb/usbdevice.h>
#include <circle/usb/usbendpoint.h>
#include <circle/usb/usbhostcontroller.h>
#include <string.h>

using namespace ralink;

Ralink *stick_chip;
static u32 four(const void *p) { u32 v; memcpy(&v, p, 4); return v; }

// ---- plugged in and out

CUSBFunction *OwnUSBDevice(CUSBFunction *parent, const char *name)             // for Circle, see patches/40-usb.patch
{
    return !strcmp(name, "ven148f-3070") && !stick_chip ? new Ralink(parent) : NULL;
}

boolean Ralink::Configure(void)
{
    while (auto e = (const TUSBEndpointDescriptor *)GetDescriptor(DESCRIPTOR_ENDPOINT)) {
        if ((e->bmAttributes & 3) != 2) continue;
        CUSBEndpoint *&mine = e->bEndpointAddress & 0x80 ? from : to;          // it has a way out for each priority; the first one is enough
        if (!mine) mine = new CUSBEndpoint(GetDevice(), e);
    }
    if (!from || !to || !CUSBFunction::Configure()) {
        say("wifi stick: not the endpoints of an RT3070");
        return FALSE;
    }
    box = new u8[64];
    in = new u8[IN * IN_SIZE];
    out = new u8[OUT * OUT_SIZE];
    SetProperty(PropertyFunction, "Wi-Fi");
    CDeviceNameService::Get()->AddDevice("uwifi1", this, FALSE);
    stick_chip = this;
    if (stick_too_late) say("wifi stick: it was not there at the start, so the chip on the board goes on. \"reboot\", and the stick takes over");
    return TRUE;
}

// Its requests have ended before this: each of them with an error, and each new one is refused
Ralink::~Ralink(void)
{
    gone = true;
    if (stick_chip == this) {
        CDeviceNameService::Get()->RemoveDevice("uwifi1", FALSE);
        stick_chip = NULL;
    }
    for (int i = 0; inside || ((listening || sending) && i < 1000); i++) let_others(1);
    if (listening || sending) return;                          // then the controller may still write there: better lose this memory
    delete[] in;
    delete[] out;
    delete[] box;
    delete from;
    delete to;
}

// ---- registers

// How many bytes went is only looked at for a read: of a write the controller of a real Pi does not count them, only the emulated one does
bool Ralink::ask(u8 type, u8 request, u16 value, u16 index, void *data, unsigned n)
{
    if (bad || gone) return false;
    const uint32_t began = now();
    for (int i = 0; i < 10 && !gone && ago(began) < 1000; i++) {                // one disturbed packet is no reason to give up: the maker's driver asks ten times, too
        const int done = GetHost()->ControlMessage(GetEndpoint0(), type | REQUEST_VENDOR | REQUEST_TO_DEVICE, request, value, index, data, (u16)n);
        if (done >= 0 && (type == REQUEST_OUT || done == (int)n)) return true;
        let_others(5);
    }
    bad = true;
    if (!gone) say("wifi stick: no answer to request %u at %04x", request, index);
    return false;
}

// OpenBSD writes two bytes at a time, because more "is not stable on RT2860". Here each request takes 3 ms, and there are thousands of bytes. 64 is what fits into
// one packet of the slowest socket
void Ralink::write_all(u16 reg, const void *p, unsigned n)
{
    its turn(mine);
    for (unsigned at = 0; at < n; at += 64) {
        const unsigned piece = least(64, n - at);
        memcpy(box, (const u8 *)p + at, piece);
        ask(REQUEST_OUT, USB_WRITE_REGION_1, 0, (u16)(reg + at), box, piece);
    }
}

void Ralink::write(u16 reg, u32 value) { write_all(reg, &value, 4); }

void Ralink::clear(u16 reg, unsigned n)
{
    static const u8 nothing[2048] = { };
    write_all(reg, nothing, n);
}

u32 Ralink::read(u16 reg)
{
    its turn(mine);
    return ask(REQUEST_IN, USB_READ_REGION_1, 0, reg, box, 4) ? four(box) : ~0u;
}

bool Ralink::wait(u16 reg, u32 bits, bool set, int tries, unsigned ms)         // until one of the bits is set, or none of them
{
    for (; tries && !bad && !gone; tries--) {
        if (!!(read(reg) & bits) == set && !bad) return true;
        if (ms) let_others(ms);
    }
    if (!bad && !gone) say("wifi stick: waited in vain for %04x: %08x", reg, read(reg));
    bad = true;
    return false;
}

void Ralink::command(u8 what, u16 arg)                         // to the small processor in it
{
    if (!wait(H2M_MAILBOX, H2M_BUSY, false, 100, 0)) return;
    write(H2M_MAILBOX, H2M_BUSY | TOKEN_NO_INTR << 16 | arg);
    write(HOST_CMD, what);
}

void Ralink::bbp(u8 reg, u8 value)                             // the baseband: what makes waves out of bits
{
    if (wait(BBP_CSR_CFG, BBP_CSR_KICK, false, 10, 0)) write(BBP_CSR_CFG, BBP_CSR_KICK | reg << 8 | value);
}

u8 Ralink::bbp(u8 reg)
{
    if (!wait(BBP_CSR_CFG, BBP_CSR_KICK, false, 10, 0)) return 0;
    write(BBP_CSR_CFG, BBP_CSR_READ | BBP_CSR_KICK | reg << 8);
    for (int i = 0; i < 10; i++) {
        const u32 v = read(BBP_CSR_CFG);
        if (!(v & BBP_CSR_KICK)) return (u8)v;
    }
    bad = true;
    return 0;
}

void Ralink::rf(u8 reg, u8 value, bool even_if_same)           // the radio. Changing the channel is much faster when we remember what is there
{
    if (!even_if_same && rf_known >> reg & 1 && rf_is[reg] == value) return;
    if (!wait(RF_CSR_CFG, RF_KICK, false, 100, 0)) return;
    write(RF_CSR_CFG, RF_WRITE | RF_KICK | reg << 8 | value);
    rf_is[reg] = value;
    rf_known |= 1u << reg;
}

u8 Ralink::rf(u8 reg)
{
    if (rf_known >> reg & 1) return rf_is[reg];
    if (!wait(RF_CSR_CFG, RF_KICK, false, 100, 0)) return 0;
    write(RF_CSR_CFG, RF_KICK | reg << 8);
    for (int i = 0; i < 100; i++) {
        const u32 v = read(RF_CSR_CFG);
        if (v & RF_KICK) continue;
        rf_is[reg] = (u8)v;
        rf_known |= 1u << reg;
        return (u8)v;
    }
    bad = true;
    return 0;
}

// ---- what the maker has measured for this very stick, and burned into the chip or a small memory beside it

u16 Ralink::rom(int word)
{
    if (!efuse) return ask(REQUEST_IN, USB_EEPROM_READ, 0, (u16)(word * 2), box, 2) ? (u16)(box[0] | box[1] << 8) : 0xffff;
    const int at = word * 2;
    if (block != (at & ~15)) {                                 // 16 bytes at a time
        block = -1;
        const u32 v = read(EFUSE_CTRL) & ~(EFSROM_MODE_MASK | EFSROM_AIN_MASK);
        write(EFUSE_CTRL, v | (at & ~15) << EFSROM_AIN_SHIFT | EFSROM_KICK);
        if (!wait(EFUSE_CTRL, EFSROM_KICK, false, 100, 0)) return 0xffff;
        its turn(mine);
        empty = (four(box) & EFUSE_AOUT_MASK) == EFUSE_AOUT_MASK;              // nobody has written anything there
        if (!ask(REQUEST_IN, USB_READ_REGION_1, 0, EFUSE_DATA0, box, 16)) return 0xffff;
        for (int i = 0; i < 4; i++) words[i] = four(box + 4 * i);
        block = at & ~15;
    }
    if (empty) return 0xffff;
    return (u16)(words[3 - at % 16 / 4] >> (at & 2) * 8);      // the first ones are in the last register
}

void Ralink::read_rom(void)
{
    efuse = read(EFUSE_CTRL) & SEL_EFUSE;
    block = -1;
    for (int i = 0; i < 3; i++) {
        const u16 v = rom(EEPROM_MAC01 + i);
        mac[2 * i] = (u8)v;
        mac[2 * i + 1] = (u8)(v >> 8);
    }
    for (int i = 0; i < 8; i++) {
        const u16 v = rom(EEPROM_BBP_BASE + i);
        own[i] = { (u8)(v >> 8), (u8)v };
    }
    u16 v = rom(EEPROM_FREQ_LEDS);
    offset = (v & 0xff) != 0xff ? v & 0x7f : 0;
    if (v >> 8 != 0xff) {
        leds = (u8)(v >> 8);
        for (int i = 0; i < 3; i++) led[i] = rom(EEPROM_LED1 + i);
    }
    v = rom(EEPROM_ANTENNA);
    radio = v == 0xffff ? RF_3020 : v >> 8 & 15;
    senders = v == 0xffff ? 1 : v >> 4 & 15;
    receivers = v == 0xffff ? 1 : v & 15;
    v = rom(EEPROM_CONFIG);
    lna_outside = (v & 0xff) != 0xff && v & 4;
    for (int i = 0; i < 14; i++) {
        power1[i] = (u8)(rom(EEPROM_PWR2GHZ_BASE1 + i / 2) >> i % 2 * 8);
        power2[i] = (u8)(rom(EEPROM_PWR2GHZ_BASE2 + i / 2) >> i % 2 * 8);
        if (power1[i] > 31) power1[i] = 5;
        if (power2[i] > 31) power2[i] = 5;
    }
    for (int i = 0; i < 5; i++) power[i] = rom(EEPROM_RPWR + 2 * i) | (u32)rom(EEPROM_RPWR + 2 * i + 1) << 16;
    rssi = (s8)rom(EEPROM_RSSI1_2GHZ);
    if (rssi < -10 || rssi > 10) rssi = 0;
    v = rom(EEPROM_RSSI2_2GHZ);
    mixer = (v & 0xff) != 0xff ? v & 7 : 0;
    lna = (u8)rom(EEPROM_LNA);
}

// ---- the start

bool Ralink::load(void)                                        // the program for the small processor
{
    static u8 *program;                                        // stays: the stick may be plugged in again
    if (!program) {
        size_t n;
        char *all = card_read("firmware/rt2870.bin", &n);
        if (!all || n != 8192) {                               // two of them: the first one is for this chip
            say("wifi stick: firmware/rt2870.bin is not on the card, or not the one with 8192 bytes");
            delete[] all;
            return false;
        }
        program = (u8 *)all;
    }
    write_all(FW_BASE, program, 4096);
    write(H2M_MAILBOX_CID, ~0u);
    write(H2M_MAILBOX_STATUS, ~0u);
    ask(REQUEST_OUT, USB_RESET, 8, 0, NULL, 0);                // it runs
    let_others(10);
    write(H2M_BBPAGENT, 0);
    write(H2M_MAILBOX, 0);
    write(H2M_INTSRC, 0);
    command(MCU_CMD_RFRESET, 0);
    return wait(SYS_CTRL, MCU_READY, true, 1000, 1);
}

bool Ralink::bbp_start(void)
{
    u8 v = 0;
    for (int i = 0; i < 20 && (!v || v == 0xff); i++) v = bbp(0);
    if (!v || v == 0xff) return false;
    for (auto &d : def_bbp) bbp(d.reg, d.value);
    bbp(79, 0x13);
    bbp(80, 0x05);
    bbp(81, 0x33);
    return true;
}

// Sends itself tones that should pass the filter of the receiver, and such that should not, and makes it as wide as 20 MHz need
void Ralink::filter(void)
{
    enum { FIRST = 0x07, TARGET = 0x16 };
    u8 value = (rf(24) & 0xc0) | FIRST, pass = 0;
    rf(24, value);
    rf_change(22, 0, 1);                                       // hears itself
    bbp(24, 0);
    for (int i = 0; i < 100 && !pass && !bad; i++) {
        bbp(25, 0x90);
        let_others(1);
        pass = bbp(55);
    }
    if (pass) {
        bbp(24, 6);
        for (int i = 0; i < 100 && !bad; i++) {
            bbp(25, 0x90);
            let_others(1);
            if ((int)pass - (int)bbp(55) > TARGET) {           // with a sign: noise can make the second tone the louder one
                if (value != FIRST) value--;
                rf(24, value);
                narrow = value & 0x3f;
                break;
            }
            rf(24, ++value);
        }
    }
    bbp(24, 0);
    rf_change(22, 1, 0);
}

void Ralink::rf_start(void)
{
    const u8 v = rf(30);
    rf(30, v | 0x80);
    let_others(1);
    rf(30, v & 0x7f);
    for (auto &d : def_rf) rf(d.reg, d.value);
    if (revision < 0x0201) change(LDO_CFG0, 0x0f000000, 0x0d000000);           // 1.35 V instead of 1.2
    rf_change(31, 0x20, 0);
    filter();
    bbp(4, bbp(4) & ~0x18);                                    // 20 MHz
    if (revision < 0x0211) rf(27, 0x03);
    change(OPT_14, 0, 1);
    u8 r = rf(17) & ~8;
    if (!lna_outside) r |= 0x20;                               // "fix for long range Rx issue"
    if (mixer >= 1) r = (r & ~7) | mixer;
    rf(17, r);
    rf_change(27, 0x77, revision < 0x0211 ? 0x03 : 0);         // "fix Tx to Rx IQ glitch by raising RF voltage"
}

bool Ralink::open(void)                                        // from now on it sends and hears
{
    write(MAC_SYS_CTRL, MAC_TX_EN);
    if (!wait(WPDMA_GLO_CFG, TX_DMA_BUSY | RX_DMA_BUSY, false, 200, 1)) return false;
    change(WPDMA_GLO_CFG, 0, RX_DMA_EN | TX_DMA_EN | TX_WB_DDONE);
    write(USB_DMA_CFG, USB_TX_EN | USB_RX_EN | USB_RX_AGG_EN | 2 << 8 | 128);
    write(RX_FILTR_CFG, DROP_CRC_ERR | DROP_PHY_ERR | DROP_UC_NOME | DROP_DUPL | DROP_CTS | DROP_BA | DROP_ACK | DROP_VER_ERR | DROP_CTRL_RSV | DROP_CFACK
                        | DROP_CFEND | DROP_RTS | DROP_PSPOLL);
    write(MAC_SYS_CTRL, MAC_RX_EN | MAC_TX_EN);
    return !bad;
}

bool Ralink::start(const u8 *address)
{
    its turn(mine);
    const uint32_t began = now();
    bad = ready = false;
    rf_known = 0;
    {
        alone a(lock);
        put = sent + sending;                                  // what still waits is for the time before, and its key gets lost now
    }
    u32 id = 0;
    for (int i = 0; i < 100 && (!id || id == ~0u) && !gone && ago(began) < 3000; i++) {
        bad = false;
        id = read(ASIC_VER_ID);
    }
    revision = (int)(id & 0xffff);
    if (id >> 16 != 0x3070) {
        say("wifi stick: the chip is no RT3070, but says %08x", id);
        return false;
    }
    // It may still run from before: net-boot-pi has loaded us over this very stick. Nobody has fetched what it heard since, and it waits for that for ever
    change(WPDMA_GLO_CFG, RX_DMA_EN | TX_DMA_EN, 0);
    change(MAC_SYS_CTRL, MAC_RX_EN | MAC_TX_EN, 0);
    write(USB_DMA_CFG, 0);
    read_rom();
    if (address) memcpy(mac, address, 6);
    if (bad || !load()) {
        say("wifi stick: its program does not start");
        return false;
    }
    if (!(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) || mac[0] & 1) {
        say("wifi stick: it has no address of its own");
        return false;
    }
    const u32 us[2] = { four(mac), (u32)(mac[4] | mac[5] << 8 | 0xff << 16) };
    write_all(MAC_ADDR_DW0, us, 8);
    for (int i = 0; i < 100 && !bad && !gone && (read(WPDMA_GLO_CFG) & (TX_DMA_BUSY | RX_DMA_BUSY)); i++) let_others(1);     // the reset comes next in any case
    write(WPDMA_GLO_CFG, (read(WPDMA_GLO_CFG) & 0xff0) | TX_WB_DDONE);
    change(SYS_CTRL, PME_OEN, 0);                              // takes too much current otherwise
    write(MAC_SYS_CTRL, BBP_HRST | MAC_SRST);
    write(USB_DMA_CFG, 0);
    ask(REQUEST_OUT, USB_RESET, 1, 0, NULL, 0);
    write(MAC_SYS_CTRL, 0);
    for (int i = 0; i < 5; i++)
        if (power[i] != ~0u) write((u16)(TX_PWR_CFG + 4 * i), power[i]);
    for (auto &d : def_mac) write(d.reg, d.value);
    write(TX_SW_CFG0, 4 << DLY_PAPE_EN_SHIFT);
    if (!wait(MAC_STATUS_REG, RX_STATUS_BUSY | TX_STATUS_BUSY, false, 100, 1)) return false;
    write(H2M_BBPAGENT, 0);
    write(H2M_MAILBOX, 0);
    let_others(1);
    if (!bbp_start()) {
        say("wifi stick: its baseband does not wake up");
        return false;
    }
    change(BCN_TIME_CFG, BCN_TX_EN | TSF_TIMER_EN | TBTT_TIMER_EN, 0);
    clear(WCID_ENTRY, 2048);                                   // nobody is known, there are no keys
    clear(WCID_ATTR, 1024);
    clear(SKEY, 1024);
    clear(SKEY_MODE_0_7, 16);
    change(US_CYC_CNT, 0xff, 0x1e);
    write(TXOP_CTRL_CFG, 0x0000583f);
    write(WMM_TXOP0_CFG, 0);
    write(WMM_TXOP1_CFG, 48 << 16 | 96);
    for (auto &o : own)
        if (o.reg && o.reg != 0xff) bbp(o.reg, o.value);
    if (radio == RF_3020) {                                    // the main antenna
        command(MCU_CMD_ANTSEL, 1);
        change(GPIO_CTRL, 0x0808, 0);
    }
    for (int i = 0; i < 3; i++) command((u8)(MCU_CMD_LED1 + i), led[i]);
    rf_start();
    bbp(3, (bbp(3) & ~0x18) | (receivers == 2 ? 8 : receivers == 3 ? 16 : 0));
    if (senders == 1) bbp(1, bbp(1) & ~0x18);
    if (revision >= 0x0201) {
        bbp(103, 0xc0);                                        // a filter against direct current
        bbp(31, bbp(31) & ~3);                                 // needs less power
        write(TX_SW_CFG2, 0);
    } else {
        write(TX_SW_CFG1, 0);
        write(TX_SW_CFG2, 0x2c);
    }
    // for all channels of 2.4 GHz the same
    for (u8 r = 62; r <= 64; r++) bbp(r, 0x37 - lna);
    bbp(86, 0);
    bbp(82, lna_outside ? 0x62 : 0x84);
    bbp(75, lna_outside ? 0x46 : 0x50);
    change(TX_BAND_CFG, BAND_5G_SEL_N | BAND_5G_SEL_P, BAND_5G_SEL_N);
    write(TX_PIN_CFG, RFTR_EN | TRSW_EN | LNA_PE0_EN | PA_PE_G0_EN | (receivers > 1 ? +LNA_PE1_EN : 0u) | (senders > 1 ? +PA_PE_G1_EN : 0u));
    bbp(66, 0x1c + lna * 2);                                   // how much it amplifies
    // 12 Mbit/s, then 9, then 6: when nobody confirms a frame
    write(LG_FBK_CFG0, 0xedcba988);
    write(LG_FBK_CFG1, 0x00002100);
    write(LEGACY_BASIC_RATE, 0x15f);
    change(AUTO_RSP_CFG, CCK_SHORT_EN, 0);
    if (!tune(1)) return false;
    command(MCU_CMD_LEDS, LED_RADIO | (leds & 0x7f));
    if (!open()) return false;
    listen();
    ready = true;
    say("wifi stick: RT3070 %04x, %d x %d antennas, %02x:%02x:%02x:%02x:%02x:%02x, ready after %u ms", revision, senders, receivers, mac[0], mac[1], mac[2],
        mac[3], mac[4], mac[5], now() - began);
    return true;
}

bool Ralink::tune(int channel)
{
    if (channel < 1 || channel > 14) return false;
    its turn(mine);
    const int i = channel - 1;
    rf(2, freqs[i].n);
    rf_change(3, 0x0f, freqs[i].k);
    rf_change(6, 0x03, freqs[i].r);
    rf_change(12, 0x1f, power1[i]);
    rf_change(13, 0x1f, power2[i]);
    rf_change(1, 0xfc, (senders == 1 ? 0xa0 : senders == 2 ? 0x80 : 0) | (receivers == 1 ? 0x50 : receivers == 2 ? 0x40 : 0));             // which antennas are not there
    rf_change(23, 0x7f, offset);
    rf_change(24, 0x3f, narrow);
    rf_change(31, 0x3f, narrow);
    rf(7, rf(7) | 1, true);                                    // now it goes there
    let_others(1);
    const u8 v = rf(30);                                       // and measures itself there anew: Linux does that after each change of the channel, OpenBSD at the start only
    rf(30, v | 0x80, true);
    let_others(2);
    rf(30, v & 0x7f, true);
    return !bad;
}

// ---- the access point, and the keys. It is always the number 1 of those that the chip knows

bool Ralink::meet(const u8 *bssid, int interval, bool short_slot)
{
    its turn(mine);
    clear(WCID_ATTR, 8);
    clear(SKEY_MODE_0_7, 4);
    u8 a[8] = { };
    memcpy(a, bssid, 6);
    write_all(MAC_BSSID_DW0, a, 8);
    write_all(WCID_ENTRY + 8, a, 8);
    change(BKOFF_SLOT_CFG, 0xff, short_slot ? 9 : 20);
    change(BCN_TIME_CFG, 0x1fffff, (interval * 16 & 0xffff) | TSF_TIMER_EN | TBTT_TIMER_EN | TSF_SYNC_MODE_STA);           // its clock is that of the access point
    return !bad;
}

bool Ralink::leave(void)
{
    its turn(mine);
    change(BCN_TIME_CFG, TSF_TIMER_EN | TBTT_TIMER_EN, 0);
    clear(WCID_ATTR, 8);
    clear(SKEY_MODE_0_7, 4);
    clear(WCID_ENTRY + 8, 8);
    clear(PKEY + 32, 32);
    clear(SKEY, 128);
    clear(MAC_BSSID_DW0, 8);
    return !bad;
}

bool Ralink::key_ours(const u8 key[16], uint64_t number)
{
    its turn(mine);
    u8 iv[8] = { (u8)number, (u8)(number >> 8), 0, 0x20, (u8)(number >> 16), (u8)(number >> 24), (u8)(number >> 32), (u8)(number >> 40) };
    write_all(PKEY + 32, key, 16);
    write_all(IVEIV + 8, iv, 8);
    change(WCID_ATTR + 4, 15, WCID_MODE_CCMP << 1 | RX_PKEY_EN);
    memset(box, 0, 64);
    return !bad;
}

bool Ralink::key_all(int which, const u8 key[16])
{
    its turn(mine);
    write_all((u16)(SKEY + which * 32), key, 16);
    change(SKEY_MODE_0_7, 15u << which * 4, (u32)WCID_MODE_CCMP << which * 4);
    memset(box, 0, 64);
    return !bad;
}

int Ralink::confirmed(void)
{
    its turn(mine);
    const int in_vain = read(TX_STA_CNT0) & 0xffff, well = read((u16)(TX_STA_CNT0 + 4)) & 0xffff;      // each goes back to 0 when it is read
    return bad ? 0 : well ? well : -in_vain;
}

bool Ralink::all_sent(unsigned ms)
{
    const uint32_t began = now();
    while (!gone && !bad && ago(began) < ms) {
        if (put == sent && !(read(TXRXQ_PCNT) & TX2Q_PCNT_MASK)) return true;
        let_others(1);
    }
    return false;
}

// ---- frames out

bool Ralink::send(const void *header, unsigned hn, const void *body, unsigned n, speed s)
{
    auto h = (const u8 *)header;
    const unsigned all = sizeof(txwi) + ((hn + n + 3) & ~3u);
    if (!ready || gone || put - sent >= OUT || sizeof(txd) + all + 8 > OUT_SIZE) return false;
    const unsigned slot = put % OUT;
    u8 *p = out + slot * OUT_SIZE;
    const bool data = (h[0] & 0x0c) == 8;
    memset(p, 0, sizeof(txd) + sizeof(txwi));
    auto d = (txd *)p;
    auto w = (txwi *)(d + 1);
    d->len = (u16)all;
    d->flags = TX_QSEL_EDCA;
    w->txop = TX_TXOP_BACKOFF;
    w->phy = s == SLOW ? PHY_CCK | 0 : PHY_OFDM | 2;
    w->xflags = h[4] & 1 ? 0 : TX_ACK;                         // without TX_NSEQ: the chip would give each repetition a new number
    w->wcid = data ? 1 : 0xff;                                 // with the key of this one, if it has one and the frame says so
    w->len = (u16)(hn + n);
    u8 *f = (u8 *)(w + 1);
    memcpy(f, h, hn);
    f[22] = (u8)(count << 4), f[23] = (u8)(count >> 4);        // so we count
    count++;
    memcpy(f + hn, body, n);
    if (!(h[4] & 1)) {                                         // so long the others have to be quiet, for the confirmation
        f[2] = (u8)(s == SLOW ? 314 : 48);
        f[3] = (u8)(s == SLOW ? 314 >> 8 : 0);
    }
    unsigned size = sizeof(txd) + all + 4;
    memset(f + hn + n, 0, size + 4 - sizeof(txd) - sizeof(txwi) - hn - n);
    if (size % to->GetMaxPacketSize() == 0) size += 4;         // it knows the end by a packet that is not full
    length[slot] = size;
    put = put + 1;
    next();
    return true;
}

void Ralink::next(void)                                        // sends the next one, if none is on its way
{
    unsigned slot;
    {
        alone a(lock);
        if (sending || gone || put == sent) return;
        sending = true;
        slot = sent % OUT;
    }
    auto r = new CUSBRequest(to, out + slot * OUT_SIZE, length[slot]);
    r->SetCompletionRoutine(went, NULL, this);
    if (GetHost()->SubmitAsyncRequest(r)) return;
    delete r;
    sending = false;
}

void Ralink::went(CUSBRequest *r, void *, void *me)
{
    auto c = (Ralink *)me;
    delete r;
    c->sent = c->sent + 1;                                     // or it was lost: as on any network
    c->sending = false;
    c->next();
}

// ---- frames in

void Ralink::listen(void)
{
    unsigned slot;
    {
        alone a(lock);
        if (listening || gone || came_in - taken >= IN) return;
        listening = true;
        slot = came_in % IN;
    }
    auto r = new CUSBRequest(from, in + slot * IN_SIZE, IN_SIZE);
    r->SetCompletionRoutine(came, NULL, this);
    if (GetHost()->SubmitAsyncRequest(r)) return;
    delete r;
    listening = false;
}

void Ralink::came(CUSBRequest *r, void *, void *me)
{
    auto c = (Ralink *)me;
    const bool ok = r->GetStatus();
    if (ok) {
        c->got[c->came_in % IN] = r->GetResultLength();
        c->came_in = c->came_in + 1;
    }
    delete r;
    c->listening = false;
    if (ok) c->listen();                                       // after an error hear() tries it again: not from here, for ever
}

void Ralink::hear(void (*heard)(const u8 *frame, unsigned n, u32 flags, int dbm))
{
    for (; taken != came_in; taken = taken + 1) {
        const u8 *p = in + taken % IN * IN_SIZE;
        unsigned left = got[taken % IN];
        while (left >= 8) {                                    // several frames, each with its length before it and 4 bytes behind it
            const u32 n = four(p) & 0xffff;
            if (n < sizeof(rxwi) || n % 4 || n + 8 > left) break;
            auto w = (const rxwi *)(p + 4);
            const u32 flags = four(p + 4 + n);
            const unsigned size = w->len & 0xfff;
            if (size && size <= n - sizeof(rxwi) && !(flags & (RX_CRCERR | RX_ICVERR | RX_MICERR))) {
                heard((const u8 *)(w + 1), size, flags, -12 - (rssi - lna) - w->rssi[0]);
            }
            p += n + 8;
            left -= n + 8;
        }
    }
    if (ready) listen();
}
