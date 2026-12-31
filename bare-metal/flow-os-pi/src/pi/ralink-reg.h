// The registers of the RT3070, as far as ralink.cpp needs them. Taken from OpenBSD's sys/dev/ic/rt2860reg.h, version 1.35, whose notice follows. Left out:
// all other chips of the family. The names are theirs without RT2860_, RT2870_ and RT3070_.

/*-
 * Copyright (c) 2007
 *	Damien Bergamini <damien.bergamini@free.fr>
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
#pragma once
#include <circle/types.h>

namespace ralink {

// requests to the USB endpoint 0
enum { USB_RESET = 1, USB_WRITE_2 = 2, USB_WRITE_REGION_1 = 6, USB_READ_REGION_1 = 7, USB_EEPROM_READ = 9 };

enum : u16 {
    OPT_14 = 0x0114, WPDMA_GLO_CFG = 0x0208, WMM_AIFSN_CFG = 0x0214, WMM_CWMIN_CFG = 0x0218, WMM_CWMAX_CFG = 0x021c, WMM_TXOP0_CFG = 0x0220,
    WMM_TXOP1_CFG = 0x0224, GPIO_CTRL = 0x0228, USB_DMA_CFG = 0x02a0, US_CYC_CNT = 0x02a4, SYS_CTRL = 0x0400, HOST_CMD = 0x0404, PBF_CFG = 0x0408,
    MAX_PCNT = 0x040c, BCN_OFFSET0 = 0x042c, TXRXQ_PCNT = 0x0438, RF_CSR_CFG = 0x0500, EFUSE_CTRL = 0x0580, EFUSE_DATA0 = 0x0590, LDO_CFG0 = 0x05d4,
    ASIC_VER_ID = 0x1000, MAC_SYS_CTRL = 0x1004, MAC_ADDR_DW0 = 0x1008, MAC_BSSID_DW0 = 0x1010, BBP_CSR_CFG = 0x101c, LED_CFG = 0x102c,
    XIFS_TIME_CFG = 0x1100, BKOFF_SLOT_CFG = 0x1104, BCN_TIME_CFG = 0x1114, MAC_STATUS_REG = 0x1200, PWR_PIN_CFG = 0x1204, TX_PWR_CFG = 0x1314,
    TX_PIN_CFG = 0x1328, TX_BAND_CFG = 0x132c, TX_SW_CFG0 = 0x1330, TX_SW_CFG1 = 0x1334, TX_SW_CFG2 = 0x1338, TXOP_CTRL_CFG = 0x1340,
    TX_RTS_CFG = 0x1344, TX_TIMEOUT_CFG = 0x1348, TX_RTY_CFG = 0x134c, TX_LINK_CFG = 0x1350, LG_FBK_CFG0 = 0x135c, LG_FBK_CFG1 = 0x1360,
    CCK_PROT_CFG = 0x1364, OFDM_PROT_CFG = 0x1368, MM20_PROT_CFG = 0x136c, MM40_PROT_CFG = 0x1370, GF20_PROT_CFG = 0x1374, GF40_PROT_CFG = 0x1378,
    EXP_ACK_TIME = 0x1380, RX_FILTR_CFG = 0x1400, AUTO_RSP_CFG = 0x1404, LEGACY_BASIC_RATE = 0x1408, HT_BASIC_RATE = 0x140c, TXOP_HLDR_ET = 0x1608,
    TX_STA_CNT0 = 0x170c,                                      // how many frames went in vain; in the next one, how many were confirmed
    WCID_ENTRY = 0x1800,                                       // 8 bytes for each: whom we know
    FW_BASE = 0x3000,                                          // the program of the small processor in it
    PKEY = 0x4000,                                             // 32 bytes for each WCID
    IVEIV = 0x6000,                                            // 8 bytes
    WCID_ATTR = 0x6800,                                        // 4 bytes
    SKEY = 0x6c00, SKEY_MODE_0_7 = 0x7000,                     // keys for all: 32 bytes for each; 4 bits
    H2M_MAILBOX = 0x7010, H2M_MAILBOX_CID = 0x7014, H2M_MAILBOX_STATUS = 0x701c, H2M_INTSRC = 0x7024, H2M_BBPAGENT = 0x7028
};

enum : u32 {
    TX_WB_DDONE = 1 << 6, RX_DMA_BUSY = 1 << 3, RX_DMA_EN = 1 << 2, TX_DMA_BUSY = 1 << 1, TX_DMA_EN = 1 << 0,              // WPDMA_GLO_CFG
    USB_TX_EN = 1 << 23, USB_RX_EN = 1 << 22, USB_RX_AGG_EN = 1 << 21,         // USB_DMA_CFG; bits 8..: KB together, bits 0..7: waits so many 33 ns for more
    PME_OEN = 1 << 13, MCU_READY = 1 << 7,                     // SYS_CTRL
    TX2Q_PCNT_MASK = 0x00ff0000,                               // TXRXQ_PCNT
    RF_KICK = 1 << 17, RF_WRITE = 1 << 16,                     // RF_CSR_CFG
    BBP_CSR_KICK = 1 << 17, BBP_CSR_READ = 1 << 16, // BBP_CSR_CFG
    SEL_EFUSE = 1u << 31, EFSROM_KICK = 1 << 30, EFSROM_AIN_MASK = 0x03ff0000, EFSROM_AIN_SHIFT = 16, EFSROM_MODE_MASK = 0xc0, EFUSE_AOUT_MASK = 0x3f,
    MAC_RX_EN = 1 << 3, MAC_TX_EN = 1 << 2, BBP_HRST = 1 << 1, MAC_SRST = 1 << 0,                                          // MAC_SYS_CTRL
    BCN_TX_EN = 1 << 20, TBTT_TIMER_EN = 1 << 19, TSF_SYNC_MODE_STA = 1 << 17, TSF_TIMER_EN = 1 << 16,                     // BCN_TIME_CFG
    RX_STATUS_BUSY = 1 << 1, TX_STATUS_BUSY = 1 << 0,          // MAC_STATUS_REG
    TRSW_EN = 1 << 18, RFTR_EN = 1 << 16, LNA_PE1_EN = 3 << 10, LNA_PE0_EN = 3 << 8, PA_PE_G1_EN = 1 << 3, PA_PE_G0_EN = 1 << 1,                         // TX_PIN_CFG
    BAND_5G_SEL_N = 1 << 2, BAND_5G_SEL_P = 1 << 1,            // TX_BAND_CFG
    DLY_PAPE_EN_SHIFT = 8,                                     // TX_SW_CFG0
    DROP_CTRL_RSV = 1 << 16, DROP_BA = 1 << 14, DROP_PSPOLL = 1 << 13, DROP_RTS = 1 << 12, DROP_CTS = 1 << 11, DROP_ACK = 1 << 10, DROP_CFEND = 1 << 9,
    DROP_CFACK = 1 << 8, DROP_DUPL = 1 << 7, DROP_VER_ERR = 1 << 4, DROP_UC_NOME = 1 << 2, DROP_PHY_ERR = 1 << 1, DROP_CRC_ERR = 1 << 0,                 // RX_FILTR_CFG
    CCK_SHORT_EN = 1 << 4,                                     // AUTO_RSP_CFG
    WCID_MODE_CCMP = 4, RX_PKEY_EN = 1 << 0,                   // WCID_ATTR: the mode from bit 1 on
    H2M_BUSY = 1 << 24, TOKEN_NO_INTR = 0xff                   // H2M_MAILBOX
};

// commands to the small processor: HOST_CMD
enum : u8 { MCU_CMD_LEDS = 0x50, MCU_CMD_LED1 = 0x52, MCU_CMD_LED2 = 0x53, MCU_CMD_LED3 = 0x54, MCU_CMD_RFRESET = 0x72, MCU_CMD_ANTSEL = 0x73 };
enum { LED_RADIO = 1 << 13 };                                  // for MCU_CMD_LEDS

enum { RF_3020 = 5 };                                          // the kind of radio: one antenna

// what the maker has measured for this one stick, in words of 16 bits
enum { EEPROM_MAC01 = 0x02, EEPROM_ANTENNA = 0x1a, EEPROM_CONFIG = 0x1b, EEPROM_FREQ_LEDS = 0x1d, EEPROM_LED1 = 0x1e, EEPROM_LNA = 0x22, EEPROM_RSSI1_2GHZ = 0x23,
       EEPROM_RSSI2_2GHZ = 0x24, EEPROM_PWR2GHZ_BASE1 = 0x29, EEPROM_PWR2GHZ_BASE2 = 0x30, EEPROM_RPWR = 0x6f, EEPROM_BBP_BASE = 0x78 };

// ---- what stands before and behind the frames

struct txd { u16 len; u8 pad, flags; } __attribute__((packed));                // len: of all that follows
enum { TX_QSEL_EDCA = 2 << 1 };
struct txwi { u8 flags, txop; u16 phy; u8 xflags, wcid; u16 len; u32 iv, eiv; } __attribute__((packed));                   // len: of the frame
enum { TX_TXOP_BACKOFF = 3, PHY_CCK = 0 << 14, PHY_OFDM = 1 << 14, TX_NSEQ = 1 << 1, TX_ACK = 1 << 0 };
struct rxwi { u8 wcid, keyidx; u16 len, seq, phy; u8 rssi[3], reserved1, snr[2]; u16 reserved2; } __attribute__((packed));
enum { RX_DEC = 1 << 16, RX_L2PAD = 1 << 14, RX_MICERR = 1 << 10, RX_ICVERR = 1 << 9, RX_CRCERR = 1 << 8 };                 // the 4 bytes behind it

// ---- values "from the reference driver"

struct wanted { u16 reg; u32 value; };
static const wanted def_mac[] = {                              // RT2870_DEF_MAC
    { BCN_OFFSET0, 0xf8f0e8e0 }, { LEGACY_BASIC_RATE, 0x0000013f }, { HT_BASIC_RATE, 0x00008003 }, { MAC_SYS_CTRL, 0x00000000 }, { BKOFF_SLOT_CFG, 0x00000209 },
    { TX_SW_CFG0, 0x00000000 }, { TX_SW_CFG1, 0x00080606 }, { TX_LINK_CFG, 0x00001020 }, { TX_TIMEOUT_CFG, 0x000a2090 }, { LED_CFG, 0x7f031e46 },
    { WMM_AIFSN_CFG, 0x00002273 }, { WMM_CWMIN_CFG, 0x00002344 }, { WMM_CWMAX_CFG, 0x000034aa }, { MAX_PCNT, 0x1f3fbf9f }, { TX_RTY_CFG, 0x47d01f0f },
    { AUTO_RSP_CFG, 0x00000013 }, { CCK_PROT_CFG, 0x05740003 }, { OFDM_PROT_CFG, 0x05740003 }, { PBF_CFG, 0x00f40006 }, { WPDMA_GLO_CFG, 0x00000030 },
    { GF20_PROT_CFG, 0x01744004 }, { GF40_PROT_CFG, 0x03f44084 }, { MM20_PROT_CFG, 0x01744004 }, { MM40_PROT_CFG, 0x03f44084 }, { TXOP_CTRL_CFG, 0x0000583f },
    { TXOP_HLDR_ET, 0x00000002 }, { TX_RTS_CFG, 0x00092b20 }, { EXP_ACK_TIME, 0x002400ca }, { XIFS_TIME_CFG, 0x33a41010 }, { PWR_PIN_CFG, 0x00000003 },
};
struct small { u8 reg, value; };
static const small def_bbp[] = {                               // RT2860_DEF_BBP
    { 65, 0x2c }, { 66, 0x38 }, { 68, 0x0b }, { 69, 0x12 }, { 70, 0x0a }, { 73, 0x10 }, { 81, 0x37 }, { 82, 0x62 }, { 83, 0x6a }, { 84, 0x99 }, { 86, 0x00 },
    { 91, 0x04 }, { 92, 0x00 }, { 103, 0x00 }, { 105, 0x05 }, { 106, 0x35 },
};
static const small def_rf[] = {                                // RT3070_DEF_RF
    { 4, 0x40 }, { 5, 0x03 }, { 6, 0x02 }, { 7, 0x60 }, { 9, 0x0f }, { 10, 0x41 }, { 11, 0x21 }, { 12, 0x7b }, { 14, 0x90 }, { 15, 0x58 }, { 16, 0xb3 },
    { 17, 0x92 }, { 18, 0x2c }, { 19, 0x02 }, { 20, 0xba }, { 21, 0xdb }, { 24, 0x16 }, { 25, 0x01 }, { 29, 0x1f },
};
static const struct { u8 n, r, k; } freqs[] = {                // RT3070_RF3052, channels 1 to 14
    { 0xf1, 2, 2 }, { 0xf1, 2, 7 }, { 0xf2, 2, 2 }, { 0xf2, 2, 7 }, { 0xf3, 2, 2 }, { 0xf3, 2, 7 }, { 0xf4, 2, 2 }, { 0xf4, 2, 7 }, { 0xf5, 2, 2 }, { 0xf5, 2, 7 },
    { 0xf6, 2, 2 }, { 0xf6, 2, 7 }, { 0xf7, 2, 2 }, { 0xf8, 2, 4 },
};

}
