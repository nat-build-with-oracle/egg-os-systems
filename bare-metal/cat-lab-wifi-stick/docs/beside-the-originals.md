# Our stick driver beside the originals

Made on 28 December 2026 by reading: our driver of the RT3070 and Circle's USB host, beside OpenBSD, FreeBSD, Linux and the maker's own driver. Four readers wrote the
findings, four others tried to refute each one. **Nothing here is mended, and no fix was built or run.** "Confirmed" means: the difference in the code is certain.
It does not mean that the fault has been seen on a board.

**Since then in the driver (#29):** a stick that still runs is switched off first, a request is asked up to ten times, the filter compares with a sign, and we count
the frames ourselves. Everything else here is open. The wait in `open()` after the reset still ends the start.

Ours is the state of 14:13 on that day: line numbers may have moved. Several findings stand here twice, because two readers came upon them. Where the
second reader gives another fix, take that one. `ours/`, `openbsd/`, `freebsd/`, `linux-ralink/`, `linux-dwc2/` and `vendor/` were folders for the comparison
and are not in git.


## Start

### start() never switches off a stick that is still running, and gives up when its transfer engine is busy: loaded by net-boot-pi over this very stick, after "reboot" or the watchdog, or started again by watch(), it does not start

**unsure, important**

**Ours:** ours/driver/ralink.cpp:370 `if (!wait(WPDMA_GLO_CFG, TX_DMA_BUSY | RX_DMA_BUSY, false, 100, 1)) return false;` and :329 in open() `if (!wait(WPDMA_GLO_CFG, TX_DMA_BUSY | RX_DMA_BUSY, false, 200, 1)) return false;`. Before line 360 (`if (bad || !load())`) nothing clears RX_DMA_EN, TX_DMA_EN, MAC_RX_EN, MAC_TX_EN or USB_DMA_CFG.

**The original:** All four originals switch the engine off, or go on when it stays busy.
- FreeBSD, freebsd/if_run.c:6122 `run_stop(sc);` stands before 6124 `if (run_load_microcode(sc) != 0)`. run_stop, 6365-6409: `tmp &= ~(RT2860_RX_DMA_EN | RT2860_TX_DMA_EN);`, wait, `tmp &= ~(RT2860_MAC_RX_EN | RT2860_MAC_TX_EN);`, `run_write(sc, RT2860_USB_DMA_CFG, 0);`.
- Linux, linux-ralink/rt2800lib.c:752 and 778 `rt2800_disable_wpdma(rt2x00dev);` before and after the firmware; 572 `Some devices are really slow to respond here. Wait a whole second`; 10882 `/* Wait for DMA, ignore error */`.
- Maker's driver (Linux 2.6.36 staging), vendor/common_rtmp_init.c:1384-1399: `} while (i < 100);`, then `GloCfg.word &= 0xff0;` and on, without an error. common_cmm_mac_usb.c:715-733 does the same with 200 tries.
- OpenBSD, openbsd/if_run.c:4761-4795: run_stop() at each stop and each failed start; its time-out is only printed. The wait in its run_init (4532-4544) is as fatal as ours.

**On a real board:** 1. The stick still runs from before: its receiver and its transfer engine are on. net-boot-pi leaves it so: it only clears the port power bit and resets the USB controller of the Pi.
2. Nobody fetches what it hears, so its buffers fill up and RX_DMA_BUSY stays 1.
3. Our start() reads the chip number and the ROM and loads the program, all of that works. Then line 370 waits 100 tries, about 0.4 s, in vain.
4. stick_look() returns NULL, and the chip on the board is used for this boot. Loaded by net-boot-pi there are no files for that chip, so there is no network at all.
Sign on the monitor: "There is a Wi-Fi stick, but it does not start: waited in vain for 0208: 0000007d". The last hex digit is 8 to f when the receiver is busy.

The same in operation: one failed request sets `bad`, watch() sets ready = false, and hear() stops asking for frames (line 627). After 8 buffers nothing is fetched any more. The first new start may still get through; the later ones, 10 s apart, find a full stick and all fail.

Not affected: a start from its own card after power-on. The lab's log says that this driver did that on the real board on 28 Dec at 14:29.

Why the emulator does not show it: its handle_reset() wipes the whole stick at each USB bus reset, so every start is a cold one, and WPDMA_GLO_CFG is plain memory there whose busy bits are never set.

Not known: whether the USB reset, or the port power bit that net-boot-pi clears, frees the stick on a real 3 A+. If the 5 V really goes away, the start is a cold one and this does not strike there.

**Second reader:** The code difference is confirmed. Ours clears no DMA or MAC enable bit before load(), and wait() at lines 370 and 329 sets bad and ends the start. FreeBSD runs run_stop() before the firmware (6122). Linux calls rt2800_disable_wpdma() before and after the firmware (752, 778). The maker's driver goes on after 100 or 200 tries. The emulator wipes the stick at every bus reset (handle_reset -> switched_on), so it cannot show this.

Not proven is that RX_DMA_BUSY stays set for the whole wait on a real RT3070 after a bus reset. Three things speak against 'blocker':
- OpenBSD's run_init (4499-4544) does the same as ours: no stop first, and a fatal wait. A PC that restarts with the stick still powered takes that path.
- Linux's own wait at enable_radio is fatal too (10795, rt2800usb.c:300), though it lasts at least 1 s.
- A start after power-on is not affected.

What decides it on the board: load this system through net-boot-pi over the stick, or type reboot, and look for 'waited in vain for 0208: ...' on the monitor. If that never appears in several warm starts, the finding does not strike. The fix is cheap and right either way: the same registers are touched by FreeBSD on a cold stick, and wait_until-bad is still caught because later requests fail and tune() returns !bad.

**Proposed:**

In ralink.cpp, start(), directly before line 360 `if (bad || !load()) {`:
```cpp
    // It may still run from before: the Pi has started anew, or net-boot-pi has loaded us over it. FreeBSD and Linux stop it first, too
    change(WPDMA_GLO_CFG, RX_DMA_EN | TX_DMA_EN, 0);
    change(MAC_SYS_CTRL, MAC_RX_EN | MAC_TX_EN, 0);
    write(USB_DMA_CFG, 0);
```
In place of line 370:
```cpp
    for (int i = 0; i < 100 && !bad && !gone && (read(WPDMA_GLO_CFG) & (TX_DMA_BUSY | RX_DMA_BUSY)); i++) let_others(1);           // still busy? The maker's driver goes on, too: the reset comes next
```
In place of line 329, in open():
```cpp
    for (int i = 0; i < 200 && !bad && !gone && (read(WPDMA_GLO_CFG) & (TX_DMA_BUSY | RX_DMA_BUSY)); i++) let_others(1);
```

### One disturbed control request ends the whole start, and later the whole connection: nobody asks a second time

**confirmed, important**

**Ours:** ours/driver/ralink.cpp:83-87 `const int done = GetHost()->ControlMessage(...); if (done >= 0 && (!n || done == (int)n)) return true; bad = true;`. Circle does not repeat it either, ours/circle/lib/usb/dwhcidevice.cpp:1283-1285 `if ((nStatus & DWHCI_HOST_CHAN_INT_XACT_ERROR) && pURB->GetEndpoint ()->GetType () == EndpointTypeBulk && pStageData->IsRetryOK ())`: bulk only.

**The original:** - Maker's driver, vendor/rt2870_common_rtusb_io.c:874-906: `retryCount++; if (ret < 0) { ... RTMPusecDelay(5000); } } while ((ret < 0) && (retryCount < MAX_RETRY_COUNT));` with 10 tries of 100 ms each.
- FreeBSD, freebsd/if_run.c:1328-1347: `int ntries = 10; while (ntries--) { ... "Control request failed, %s (retrying)\n" ... run_delay(sc, 10); }`.
- Linux, linux-ralink/rt2x00usb.c:61-73, repeats until its time is over.
- Linux dwc2, linux-dwc2/hcd_intr.c:1641-1657, repeats a transaction error of a control transfer up to 3 times below the driver.

**On a real board:** 1. A start makes several hundred requests (counted in the code), and each change of channel and each key makes more.
2. One packet gets disturbed, by a weak supply, a long cable or a hub. The controller reports a transaction error, Circle ends the request, and ask() sets `bad`.
3. From then on nothing reaches the chip. During the start the stick is not used for this boot (see the finding about begin()). In operation the connection is dropped and the stick has to start anew, which leads into the first finding.
Sign: "no answer to request 7 at ...." or "no answer to request 6 at ....".
The emulated stick never fails a control request, so this path was never taken there.

**Second reader:** Seen in all places. ask() (80-88) tries once and sets bad. ControlMessage() submits once and only calls ResetPID(). ChannelInterruptHandler retries transaction errors for bulk only (1283-1285), and TransactionComplete also returns early for non-bulk. The maker's driver tries 10 times, 5 ms apart. FreeBSD's run_do_request tries 10 times. Linux repeats until its time is over. OpenBSD does not repeat in its own driver.

How often such errors happen at this port is not known. One start on the real board (net-boot-pi, 28 Dec) went through all of its several hundred requests, so it is not frequent there.

The fix is sound:
- box keeps its contents between tries.
- Register writes may be repeated.
- The time limit stops after the first 3 s time-out.
- The mutex is already held across let_others() in wait().

I only renamed the counter, because `tries` hides the member of the same name. The patch in net-boot-pi/src/ralink.patch changes the same `if (done >= 0 ...)` line and must be made anew.

**Proposed:**

In ralink.cpp, in place of lines 82-85 (lines 86-88 stay):
```cpp
    if (bad || gone) return false;
    const uint32_t began = now();
    for (int i = 0; i < 10 && !gone && ago(began) < 1000; i++) {                   // one disturbed packet is no reason to give up: the maker's driver asks ten times, too
        const int done = GetHost()->ControlMessage(GetEndpoint0(), type | REQUEST_VENDOR | REQUEST_TO_DEVICE, request, value, index, data, (u16)n);
        if (done >= 0 && (!n || done == (int)n)) return true;  // without data it counts something else
        let_others(5);
    }
    bad = true;
```

### One failed start at boot, and the stick is not used until the next boot

**confirmed, important**

**Ours:** ours/driver/ralink-air.cpp:144 `if (!c || !c->start(NULL)) return false;` and :136-138 `if (stick_chip && stick->begin()) return stick; stick_too_late = true; return NULL;`, then ours/driver/wifi.cpp:113-120 `chip = stick_look(); air.failed = !chip; ... air.way = air::AIR_BOARD;`

**The original:** - Maker's driver, vendor/common_rtmp_init.c:1424-1430: `if (NICInitializeAsic(pAd, bHardReset) != NDIS_STATUS_SUCCESS) { if (j++ == 0) { NICLoadFirmware(pAd); goto retry; } return NDIS_STATUS_FAILURE; }`: it loads the program again and starts a second time.
- OpenBSD, openbsd/if_run.c:4731-4732: the failure path calls run_stop(), and the interface can be brought up again at any time.

**On a real board:** Any single hiccup in start() (a request, a wait that lasts too long, the radio) sends the system to the chip on the board for the whole boot. watch() would start the stick again up to five times, but it only runs after a first success, because AddNetDevice() and `new Watch` come after start(). So a second chance exists for a stick that worked once, and none for the first try. In the emulator the first start never fails, except in a test build made for it.
net-boot-pi is not affected: it tries again by itself.

**Second reader:** Stick::begin() calls start() once. On false, stick_look() sets stick_too_late and returns NULL, and wifi.cpp:113-125 goes to the chip on the board. AddNetDevice() and new Watch come only after a success, so watch() never retries a first failure. The maker's driver loads the firmware again and starts a second time (common_rtmp_init.c:1424-1430).

The fix compiles against holds (operator-> and operator bool are const) and is complete. A stick that is pulled out during it is safe, because `inside` keeps the object alive and `gone` ends the loop. A missing firmware file costs about 1 s more. The current stick-chip.cpp in the repository clears the first message when a later try succeeds.

**Proposed:**

In ralink-air.cpp, Stick::begin(), in place of lines 143-144:
```cpp
    holds c;
    const uint32_t began = now();
    bool ok = false;
    for (int i = 0; c && !c->gone && !ok && i < 3 && ago(began) < 5000; i++) {             // the maker's driver tries it twice
        if (i) let_others(500);
        ok = c->start(NULL);
    }
    if (!ok) return false;
```

### A small processor or baseband that is busy a little longer than usual makes the whole start fail, even when only a lamp was meant

**confirmed, minor**

**Ours:** ours/driver/ralink.cpp:129 `if (!wait(H2M_MAILBOX, H2M_BUSY, false, 100, 0)) return;` (wait() sets `bad` when the time is over), used in lines 401, 404 and 430 for the antenna and the lamps. Also :136 and :141 `wait(BBP_CSR_CFG, BBP_CSR_KICK, false, 10, 0)` and :143 `for (int i = 0; i < 10; i++)`.

**The original:** - Maker's driver, vendor/common_rtmp_mcu.c:287-302: `"H2M_MAILBOX still hold by MCU. command fail\n"`, `return FALSE;`, and none of its callers looks at that.
- Linux, linux-ralink/rt2800lib.c:533, leaves the command out without an error. Its baseband gets 100 tries (2241-2262).
- OpenBSD, openbsd/if_run.c:4661-4663, `(void)run_mcu_cmd(...)` for the lamps, and run_set_rx_antenna (3617) ignores the result.

**On a real board:** If the small processor still holds the mailbox after 100 reads (about 0.3 s), a command for a lamp sets `bad`. Every later request is refused, tune(1) returns false and the start is over. Each original goes on without that lamp. For the baseband ours allows 10 reads, as OpenBSD does, where Linux allows 100. The emulated stick clears both busy bits at once, so the limits are never reached there.

**Second reader:** The difference is there. command() uses wait(), which sets bad. OpenBSD casts the lamp commands to void (4661-4663) and ignores the antenna command. Linux and the maker's driver leave the command out.

The limits themselves are no shorter than the originals:
- The mailbox gets 100 reads in OpenBSD and in the maker's driver as well.
- The baseband gets 10 reads in OpenBSD, for reading and for writing, and ours equals that.
- Each of our reads takes at least about 0.3 ms.

The real stick got through this part on 28 Dec. There is no evidence that an RT3070 reaches these limits, so it is minor. The fix is right: load() still notices a dead processor by MCU_READY, and command() is only called from start() and load(), under the mutex.

**Proposed:**

In ralink.cpp, in place of lines 127-132:
```cpp
void Ralink::command(u8 what, u16 arg)                         // to the small processor in it
{
    for (int i = 0; i < 100 && !bad && !gone; i++) {
        if (read(H2M_MAILBOX) & H2M_BUSY) continue;
        write(H2M_MAILBOX, H2M_BUSY | TOKEN_NO_INTR << 16 | arg);
        write(HOST_CMD, what);
        return;
    }                                                          // it has no time: a lamp stays as it is, and that is no reason to give up
}
```
and 10 -> 100 in lines 136, 141 and 143.

### The filter calibration compares without a sign: if the second tone measures one unit stronger than the first, it ends at once with a filter that is far too wide

**confirmed, minor**

**Ours:** ours/driver/ralink.cpp:293 `if ((u8)(pass - bbp(55)) > TARGET) {`

**The original:** - Maker's driver, vendor/chips_rt30xx.c:237 `if ((R55x - value) < FilterTarget) {`, in int, so with a sign.
- Linux, linux-ralink/rt2800lib.c:7368 `if ((passband - stopband) <= filter_target) {`, with a sign.
- OpenBSD, openbsd/if_run.c:4207-4209, has the same flaw as ours: `delta = bbp55_pb - bbp55_sb; if (delta > target)` in 8 bits.

**On a real board:** At the first step the filter is still wide open, so both tones measure nearly the same, and noise can put the second one above the first. Example: 0x50 - 0x51 = 0xff in 8 bits, and 0xff > 0x16 ends the search at its first step, with the start value 7. The stick then works, but lets neighbouring channels in and hears poorly. That depends on noise, so it can differ from start to start. The emulated stick never measures the second tone above the first.

**Second reader:** Ours, line 293, compares in u8. Linux (7368) and the maker's driver (chips_rt30xx.c, `(R55x - value) < FilterTarget`) compare in int. OpenBSD (4207-4208) has the same 8-bit wrap as ours. With pass 0x50 and stop 0x51 ours leaves the loop at the first step with narrow = 7.

One correction: the effect of ending at value 7 is not shown. 7 is where the search starts, and both originals only count upwards from it until the second tone is weak enough. So the result is a filter that was not calibrated. Whether that means 'far too wide' is an inference. Whether a real chip ever measures so is not known. The fix is harmless and compiles.

**Proposed:**

ralink.cpp line 293:
```cpp
            if (pass - (int)bbp(55) > TARGET) {
```

### At 12 Mbit/s (usbspeed=full) the stick still packs several frames into one transfer, which the maker's driver avoids at that speed

**confirmed, minor**

**Ours:** ours/driver/ralink.cpp:331 `write(USB_DMA_CFG, USB_TX_EN | USB_RX_EN | USB_RX_AGG_EN | 2 << 8 | 128);`

**The original:** - Maker's driver, vendor/common_cmm_mac_usb.c:737-739 `/* usb version is 1.1,do not use bulk in aggregation */ if (pAd->BulkInMaxPacketSize == 512) UsbCfg.field.RxBulkAggEn = 1;`.
- Linux switches it off at every speed. OpenBSD has it on at every speed, as ours.

**On a real board:** The lab's README recommends `usbspeed=full` exactly for a stick that does not start or falls out. In that case the chip runs in a mode that its maker leaves out at 12 Mbit/s. What goes wrong then (cut or mixed-up frames would be the likely signs) is not written anywhere I found. The emulated stick packs frames at any speed without trouble.

**Second reader:** common_cmm_mac_usb.c:737-739 sets RxBulkAggEn only if BulkInMaxPacketSize is 512, and rt2800usb.c:304 sets it to 0 always. OpenBSD (4451) sets it always, as ours does. The effect at 12 Mbit/s on a real stick is not known. hear() handles one frame per transfer as well as several, so switching it off is safe. The fix compiles: the unary plus is already used the same way in line 422.

**Proposed:**

ralink.cpp line 331:
```cpp
    write(USB_DMA_CFG, USB_TX_EN | USB_RX_EN | (from->GetMaxPacketSize() == 512 ? +USB_RX_AGG_EN : 0u) | 2 << 8 | 128);         // packed only at 480 Mbit/s, as in the maker's driver
```

### Two time-outs say nothing, so the monitor shows no reason when the baseband or the radio does not answer

**confirmed, minor**

**Ours:** ours/driver/ralink.cpp:147 (baseband) and :172 (radio): `bad = true;` without a word

**The original:** none for the message. OpenBSD and Linux return an error there that the caller prints.

**On a real board:** The monitor then says only "There is a Wi-Fi stick, but it does not start", without anything after it, and the person at the board has nothing to go by. Nobody sees the serial port there. In the emulator these time-outs never happen.

**Second reader:** Lines 147 and 172 set bad without a word. The report overlooks one case: if the baseband is silent from the beginning, bbp_start() returns false and start() says 'its baseband does not wake up' (line 386). The wait() before each access also speaks. What is really silent is a read that hangs later, in rf_start(), filter() or after bbp_start(): then tune(1) or open() returns false without a message. The fix is right.

**Proposed:**

ralink.cpp, before line 147:
```cpp
    if (!bad && !gone) say("wifi stick: waited in vain for %04x", BBP_CSR_CFG);
```
and before line 172:
```cpp
    if (!bad && !gone) say("wifi stick: waited in vain for %04x", RF_CSR_CFG);
```

### The voltage of the radio is raised on revision 0x0201 too, where the maker and Linux leave it

**confirmed, minor**

**Ours:** ours/driver/ralink.cpp:317 `if (revision < 0x0211) rf(27, 0x03);` and :323 `rf_change(27, 0x77, revision < 0x0211 ? 0x03 : 0);`

**The original:** - Maker's driver, vendor/chips_rt3070.c:118-120 `/* Raising RF voltage is no longer needed for RT3070(F) */ if ((IS_RT3070(pAd)) && ((pAd->MACVersion & 0xffff) < 0x0201)) {` and 158-162.
- Linux, linux-ralink/rt2800lib.c:7480 and 7677 `rt2x00_rt_rev_lt(rt2x00dev, RT3070, REV_RT3070F)`, with rt2800.h:82 `#define REV_RT3070F 0x0201`.
- Ours follows OpenBSD if_run.c:4010-4011 and 4047-4048 `sc->mac_rev < 0x0211`, which is the limit for the RT3071.

**On a real board:** On a stick with revision 0x0201 the radio gets a setting that its maker needs only for older chips. The effect is not known; it may be a little more current, and no harm. The emulated stick is always revision 0x0201, but its radio is only memory.

**Second reader:** The maker's driver writes R27 = 3 only for RT3070 below 0x0201. From 0x0201 on it clears the bits 0x77 (chips_rt3070.c:118-120, 158-162). Linux does the same (7480-7487 and 7677 with REV_RT3070F). OpenBSD uses 0x0211 for all, and ours follows it.

The title is not quite exact: for 0x0201 the maker does not leave the register, it clears the bits. The proposed change does exactly that, because rf_change(27, 0x77, 0) then runs. No failure is known; the BSDs run these chips with our value.

**Proposed:**

ralink.cpp line 317:
```cpp
    if (revision < 0x0201) rf(27, 0x03);
```
and line 323:
```cpp
    rf_change(27, 0x77, revision < 0x0201 ? 0x03 : 0);         // "fix Tx to Rx IQ glitch by raising RF voltage": only before revision F
```

### The four eFuse registers are read with one request of 16 bytes, which no original does

**unsure, minor**

**Ours:** ours/driver/ralink.cpp:189 `if (!ask(REQUEST_IN, USB_READ_REGION_1, 0, EFUSE_DATA0, box, 16)) return 0xffff;`

**The original:** - Maker's driver, vendor/common_ee_efuse.c:117-120 `efuseDataOffset = EFUSE_DATA3 - (Offset & 0xC); ... RTMP_IO_READ32(pAd, efuseDataOffset, &data);`: one register, 4 bytes.
- Linux rt2800lib.c from 10907 on and OpenBSD if_run.c:1040-1075 read one register per request, too.

**On a real board:** Probably right: OpenBSD reads three counters with one such request (if_run.c:2084), so the chip does go on by itself there. If it did not at the eFuse registers, a stick with eFuses would get a wrong address, antenna and power. Sign: the address in the line "ready after" differs from the one printed on the stick. In the emulator this request is a plain memory copy. The stick that worked on 28 Dec may have eFuses or an EEPROM; that is not known.

**Second reader:** True as a difference: OpenBSD (1069-1070), Linux (10940-10948) and the maker's driver read one register of 4 bytes per request. But request 7 is the one for a region, and OpenBSD reads several registers at once with it elsewhere. Nothing shows that these four registers behave differently.

What decides it on the board: the address in the line 'ready after' against the one printed on the stick. If it is equal and the stick has eFuses, this is refuted. A stick with an EEPROM never comes here. The fix is correct if wanted: `empty` is computed before box is used again, and the mutex may be taken again by the same task, as start() already does.

**Proposed:**

Optional. ralink.cpp, in place of lines 189-190:
```cpp
        for (int i = 0; i < 4; i++) words[i] = read((u16)(EFUSE_DATA0 + 4 * i));
        if (bad) return 0xffff;
```

### Added by the second reader: The program is written into the stick without asking whether it already runs one of its own (AutoRun mode), as Linux does

**possible, minor**

**Ours:** ours/driver/ralink.cpp:251 `write_all(FW_BASE, program, 4096);`, always

**The original:** linux-ralink/rt2800usb.c:176-203 rt2800usb_autorun_detect(): request 1 (USB_DEVICE_MODE) IN, value USB_MODE_AUTORUN (0x11), index 0, 4 bytes, `if ((fw_mode & 0x00000003) == 2) return 1;`, and 234-244: then the program is not written, but the mailbox writes and the mode request 8 still follow. OpenBSD's run_load_microcode (821-886) does not ask, as ours.

**On a real board:** 1. Some sticks of this family start a program from their own ROM.
2. Linux leaves the upload out for them; ours writes 4096 bytes over it.
3. What a chip in that mode does with the upload is not known. OpenBSD writes it always. The stick that joined a network on the real board on 28 Dec was started by this same code, so it is not affected.
If it struck, the sign would be 'waited in vain for 0400' or 'its program does not start'. The emulated stick has no such mode.

**Proposed:**

Only if a stick stops at that place. ralink.cpp, in place of line 251:
```cpp
    const bool runs = ask(REQUEST_IN, USB_RESET, 0x11, 0, box, 4) && (four(box) & 3) == 2;         // some have a program of their own, says Linux
    if (!runs) write_all(FW_BASE, program, 4096);
```


## Radio

### A late or repeated answer ends the join, and the first message of the handshake can be thrown away

**confirmed, important**

**Ours:** ours/driver/ralink-air.cpp L380-389 ask(): `got = -1; ... return got == answer && !status;`; L420 `joined = ask(...)`; L487-496: every AUTH, ASSOC_ANSWER, LEAVES or THROWN_OUT sets got, whichever one we wait for; L500 `if (!joined || !its ...) return;`. The present code (cat-lab-wifi-stick/patches/stick.patch) is a little worse: it has `c->confirmed()` between `got = -1` and the first speak(). That waits for the USB, so a late answer can end ask() before it has sent anything.

**The original:** openbsd/if_run.c L2310 `ieee80211_inputm(ifp, m, ni, &rxi, ml);`: each frame goes to a state machine that knows what it waits for. Our supplicant would keep an early first message (wpa_supplicant.c L5604-5650, events.c L4378-4396), but it never gets it.

**On a real board:** (a) The access point sends message 1 a few ms after our ACK of the association answer. `joined` becomes true only after the nap in ask(). If the network task calls hear() in that nap, message 1 is dropped, and we wait for its repetition (100 ms with hostapd, about 1 s with others). (b) If an ACK gets lost, the chip repeats our AUTH with a new sequence number (see the finding about numbers), so the access point may answer twice. The second answer arrives while we wait for the association answer: got = AUTH, the join fails, and about 9 s pass (5 s + 1 s + 3 s scan) before the next try. (c) A deauth that belongs to the time before a power cut does the same. Not in the emulator: it waits 10 ms before message 1, answers each request exactly once, and loses nothing.

**Second reader:** Seen in both. ask() L385: after hear() has set got, the loop still runs let_others(2) before it looks at got, and joined is set only after ask() returns (L420). Anything the network task hears in that nap reaches heard() L500 with joined == false and is dropped; so is a message 1 in the same bulk transfer as the association answer. Our supplicant would keep it (wpa_supplicant.c wpa_supplicant_rx_eapol queues it while the state is below ASSOCIATED, events.c uses it if it is younger than 200 ms). That costs one repetition of message 1, not the join. The second path does end the join: a second AUTH answer (we ask again after 200 ms, or the chip repeats our frame with another number) that comes while we wait for ASSOC_ANSWER sets got = AUTH, ask() returns false, and the supplicant only notices through its 5 s timeout (wpa_supplicant.c L4595-4627). OpenBSD hands every frame to a state machine. In stick.patch c->confirmed() stands behind got = -1 and waits for the USB, so the remark about the present code is right, too. I ran the new logic as a small model: AUTH,AUTH then AUTH,ASSOC_ANSWER joins; an association answer with a deauth right behind it ends as not joined, because got is overwritten while waits is still set. So 'joined = ask(...)' in join() may stay. How often a real router triggers it is not measured.

**Proposed:**

```
// ralink-air.cpp, members of Stick, instead of `int got = -1;`
    int got = -1, waits = -1;                                  // which answer has come, and which one we wait for

// ask(), complete, for the version with patches/stick.patch (without that patch leave out the two uses of confirmed())
bool Stick::ask(Ralink *c, int kind, int answer, const u8 *body, unsigned n)   // three times, if need be. False: no answer, or no
{
    c->confirmed();                                            // what was before does not count. It waits for the USB, so it comes before the next line
    got = -1, waits = answer;
    for (int tries = 0; tries < 3 && got < 0; tries++) {
        if (!speak(c, kind, bssid, body, n)) break;
        for (const uint32_t began = now(); got < 0 && !c->gone && ago(began) < 200; let_others(2)) c->hear(::heard);
    }
    waits = -1;
    if (got == answer && status) say("wifi stick: the access point says no, for reason %u", status);
    else if (got >= 0 && got != answer) say("wifi stick: the access point sends us away");
    else if (got < 0) {
        const int yes = c->confirmed();
        say("wifi stick: the access point does not answer%s", yes > 0 ? ", but confirms what we send" : yes < 0 ? ", and does not confirm what we send" : "");
    }
    return got == answer && !status;
}

// heard(), instead of the three branches AUTH, ASSOC_ANSWER and LEAVES/THROWN_OUT (L487-496)
        } else if (ours && f[0] == waits && got < 0 && n >= HEAD + 6 && (waits != AUTH || two(body + 2) == 2)) {
            status = two(body + (waits == AUTH ? 4 : 2));
            got = waits;
            if (waits == ASSOC_ANSWER && !status) joined = true, called = now();       // the handshake may begin at once
        } else if ((f[0] == LEAVES || f[0] == THROWN_OUT) && (ours || f[4] & 1)) {
            if (waits == ASSOC_ANSWER) got = f[0];             // also an answer. Before that it is about the time before
            if (joined) lost(f[0] == LEAVES ? ether_event_disassoc : ether_event_deauth);
        }
```

### The oscillator is tuned only when the channel changes; Linux repeats it periodically for this radio

**unsure, minor**

**Ours:** ours/driver/ralink.cpp L453 `rf(7, rf(7) | 1, true);`: only in tune(), so once per join; ralink-air.cpp L163-167 watch() never repeats it

**The original:** linux-ralink/rt2800lib.c L5539-5562 rt2800_vco_calibration(): "Maybe the temperature will affect the frequency of oscillation to be shifted. The VCO calibration will be called periodically", for RF3020 it sets RFCSR7_RF_TUNING. L11959-11978 sets CAPABILITY_VCO_RECALIBRATION for RF3020. OpenBSD does not repeat it.

**On a real board:** A cold stick is tuned at the join and warms up afterwards. If the frequency leaves the range, frames in both directions get lost although we look joined, until 10 s without a beacon lead to a new join. One observation would fit, but does not prove it: the project log says that in the first run on the real board nothing arrived at the server after the TCP connection stood (14:29:30), while a new try at 14:29:54 worked, and a later fetch (14:30:42) lost nothing. A router that steers clients to another band, or plain interference, would look the same. The emulator has no temperature and no frequency.

**Second reader:** The difference is real: Linux rt2800_vco_calibration() sets RFCSR7_RF_TUNING for RF3020 and sets CAPABILITY_VCO_RECALIBRATION for it; ours writes R7 only in tune(). But OpenBSD drives the same chip without any repetition, so an ordinary stick works without it. The quoted observation speaks against it: the retry 24 s later succeeded although nothing tuned the radio in between (the loader only opens a new connection, main.cpp fetch()), and the log says that the next try always worked. A drifted oscillator would not come back by itself, and it would also lose the beacons. What would decide it: loss that grows over minutes while the stick gets warm, ended by a new join. The proposed fix has a fault: tuned starts at 0, so it tunes in the middle of the first handshake. join() has to set it. The interval of 10 s is from memory in both our heads; rt2x00link.c is not among the files.

**Proposed:**

```
Not urgent. If it is taken:
// ralink-air.cpp, member of Stick
    uint32_t tuned = 0;                                        // when, the last time
// join(), after the line with c->tune(channel) and c->meet(...)
    tuned = now();
// watch(), after `if (joined && ago(called) > SILENT) lost(ether_event_disassoc);`
        if (joined && paired && ago(tuned) > 10000) {          // warmth shifts the oscillator. Only register 7 is written: the others are known
            its turn(air);
            tuned = now();
            if (joined) c->tune(here = channel);
        }
```

### A frame that never leaves the USB stops all sending, and nobody notices

**confirmed, important**

**Ours:** ours/driver/ralink.cpp L558-564: `if (sending || gone || put == sent) return; sending = true; ... SubmitAsyncRequest(r)` without a time limit; ralink.h L34 `bool stuck(void) const { return bad; }`

**The original:** openbsd/if_run.c L2519-2520 (RUN_TX_TIMEOUT, 5000 ms in if_runvar.h L34); linux-ralink/rt2x00usb.c L526-555: "TX queue %d DMA timed out, invoke forced reset"

**On a real board:** While its transmit side hangs, the chip answers NAK and the controller repeats for ever. `sending` stays true, the ring of 16 fills, and nothing goes out any more. Beacons still come in, so lost() is not called and the monitor goes on showing a joined network until somebody restarts. The emulated stick takes every OUT at once.

**Second reader:** The path is certain: next() submits without a time limit, sending is reset only in went(), stuck() looks only at bad, and beacons keep called fresh, so watch() never acts. OpenBSD gives each bulk OUT 5000 ms (RUN_TX_TIMEOUT), Linux has a watchdog that flushes the queue. Our README names it as open, too. That this stick really hangs so is not shown; on the board it would be: ping stops for good, the address stays green, beacons still come. The fix is complete: ago() is known in ralink.h through pi.h in all three systems; since is set before sending, so an interrupt between cannot give a false alarm; start() keeps the slot of the frame that still hangs (put = sent + sending), and since = now() there gives it 5 s more. 5 s for one frame is as patient as OpenBSD.

**Proposed:**

```
// ralink.h, instead of the present stuck()
    bool stuck(void) const { return bad || (sending && ago(since) > 5000); }    // something went wrong, or a frame does not get out. Only start() helps
// ralink.h, private, beside `volatile bool listening = false, sending = false;`
    volatile uint32_t since = 0;                               // when the frame that is on its way was handed over
// ralink.cpp, next(), instead of `sending = true;`
        since = now();
        sending = true;
// ralink.cpp, start(), before `ready = true;`
    since = now();                                             // one from before may still be on its way
```

### A network without 802.11b rates may not hear us: login and handshake always go at 1 Mbit/s

**unsure, minor**

**Ours:** ours/driver/ralink-air.cpp L377 `Ralink::SLOW`, L466, L286 `rates[] = { 1, 4, 0x02, 0x04, 0x0b, 0x16 }`; ralink.cpp L533 `s == SLOW ? PHY_CCK | 0 : PHY_OFDM | 2`

**The original:** openbsd/if_run.c L2434-2439 does the same. Linux (mac80211, from memory, not among the files) takes the lowest rate that the access point names.

**On a real board:** If the minimum rate of a router or controller is 6 or 12 Mbit/s and it ignores slower frames, AUTH gets no answer and we never join. Many access points still answer, and an ordinary home router with b/g/n is not affected. The emulated access point never looks at the rate.

**Second reader:** The code is as described, and OpenBSD does the same (run_tx: RT2860_RIDX_CCK1 for every frame that is no data), so with an ordinary b/g/n router nothing is wrong; the real stick has joined such a network. Whether an access point with 802.11b switched off ignores CCK frames depends on its radio, neither file proves it. What decides it on the board: the monitor says 'does not answer, and does not confirm what we send' at a network that is loud, and the beacon has no rate 2, 4, 11 or 22. The fix is right: 60 is lp_ack_dur of 6 Mbit/s in OpenBSD's table, body[64] is needed (2 + 32 + 16 = 50 bytes), and old_rates() has to stand inside the unnamed namespace, directly after piece(), because pi.h has another struct network.

**Proposed:**

```
// ralink.h
    enum speed { SLOW, NORMAL, SURE };                         // 1 Mbit/s, which reaches the furthest, 12, or 6 where 1 is not allowed
// ralink.cpp send()
    w->phy = s == SLOW ? PHY_CCK | 0 : PHY_OFDM | (s == SURE ? 0 : 2);
        f[2] = (u8)(s == SLOW ? 314 : s == SURE ? 60 : 48);
// ralink-air.cpp, directly after piece(), inside the unnamed namespace
static bool old_rates(const struct network &s)                 // of 802.11b
{
    const u8 *p = piece(s.list, s.n, 1);
    for (int i = 2; p && i < 2 + p[1]; i++) {
        const int r = p[i] & 0x7f;
        if (r == 2 || r == 4 || r == 11 || r == 22) return true;
    }
    return !p;
}
// member of Stick
    Ralink::speed low = Ralink::SLOW;                          // for what has to arrive
// join(), after `channel = here = best->channel;`
    low = old_rates(*best) ? Ralink::SLOW : Ralink::SURE;
// speak(), last line
    return c->send(h, HEAD, body, n, kind == PROBE ? Ralink::SLOW : low);
// SendFrame(), last argument
    handshake(f + 12) ? low : Ralink::NORMAL
// look_around(): `u8 body[64], *p = body;` and
    static const u8 rates[] = { 1, 8, 0x02, 0x04, 0x0b, 0x16, 0x0c, 0x12, 0x18, 0x24, 50, 4, 0x30, 0x48, 0x60, 0x6c };
```

### What a network says behind byte 600 is lost; with WPA2/WPA3 mixed that can end every handshake

**confirmed, minor**

**Ours:** ours/driver/ralink-air.cpp L27 `u8 list[600];` and L327-328, which keeps only whole pieces up to that size

**The original:** ours/circle/wlan/hostap/src/rsn_supp/wpa.c L2180-2193: a different RSNXE in the beacon and in message 3 leads to wpa_sm_deauthenticate()

**On a real board:** A WPA2/WPA3 mixed router names its RSNXE (element 244) in beacons and in message 3. If a long beacon (Wi-Fi 6E/7, WPS) has it behind byte 600, the supplicant sees none in the scan result, one in message 3, and gives up each time: such a router can never be joined. Usually the element stands earlier. The emulated beacon has less than 200 bytes and no RSNXE.

**Second reader:** remember() keeps whole pieces up to sizeof list = 600, and wpa.c L2180-2193 gives up with wpa_sm_deauthenticate() if the RSNXE is in message 3 but not in the scan result (no #ifdef around it, ap_rsnxe comes from the scan result in events.c). That a router has it behind byte 600 is not shown and will be rare. The larger size fits: I compiled the struct, 12 + 128 bytes before the list, so 1540 of the 1600 bytes of a frame buffer. 32 places cost 26 KB more, in an object from new.

**Proposed:**

```
struct network { u8 bssid[6]; int channel, dbm, interval, can; char name[33]; int name_n, n; bool told; u8 list[1400]; };                  // list: what it says about itself. 12 + 128 + 1400 fit into a buffer of 1600
```

### Each repetition of a frame gets a new number, so the other side cannot see that it is one

**confirmed, important**

**Ours:** ours/driver/ralink.cpp L534 `w->xflags = TX_NSEQ | (h[4] & 1 ? 0 : TX_ACK);`

**The original:** linux-ralink/rt2x00queue.c L188-204: "rt2800 has a H/W (or F/W) bug, device incorrectly increase seqno on retransmitted data (non-QOS) and management frames. To workaround the problem let's generate seqno in software." OpenBSD (if_run.c L2466) does as we do.

**On a real board:** When an ACK gets lost, the access point takes the repetition for a new frame: two AUTH or association answers (this feeds the first finding), and packets that arrive twice. The emulator neither loses an ACK nor looks at the number.

**Second reader:** Ours sets TX_NSEQ in every frame (L534), as OpenBSD does. Linux clears it for this family and counts in software, with the reason in rt2x00queue.c L188-204: the device wrongly increases the number on retransmitted data (non-QoS) and management frames. All our frames are of these two kinds. So a lost ACK gives two AUTH answers, which feeds the first finding, and packets twice. I rate it higher than the report for one more possible effect: if the chip's own counter does not follow its repetitions, a later new frame that is itself repeated can carry the number and the Retry bit of one that was already accepted; the access point then confirms it and throws it away, and neither side sees a loss. That part is not proven. The project knows a real fault that would look so (the first request over Wi-Fi gets lost in 2 of 3 starts), but nothing ties it to this. A second radio that records our frames would decide it. The fix is five lines and does what Linux does. Header bytes 22-23 are number << 4, checked; send() does not yield, so the counter needs no lock.

**Proposed:**

```
// ralink.h, private
    u16 count = 0;                                             // of the frames, in their headers
// ralink.cpp send(), instead of L534
    w->xflags = h[4] & 1 ? 0 : TX_ACK;
// after `memcpy(f, h, hn);`
    f[22] = (u8)(count << 4), f[23] = (u8)(count >> 4);        // we count: the chip gives each repetition a new number
    count++;
```

### A stick whose antenna is at the second connector is listened to at the first

**confirmed, minor**

**Ours:** ours/driver/ralink.cpp L400-403 `command(MCU_CMD_ANTSEL, 1); change(GPIO_CTRL, 0x0808, 0);`: always the main antenna

**The original:** linux-ralink/rt2800lib.c L11244-11262: for RT3070 the value 3 in EEPROM_NIC_CONF1_ANT_DIVERSITY (0x1800) selects ANTENNA_B; L2299-2318 shows how. OpenBSD's run_set_rx_antenna(sc, 1), if_run.c L3598, writes the same values, but run_init never uses it.

**On a real board:** If the maker has noted 3 there, the stick would be nearly deaf and find only very close networks. Probably rare. The emulated stick has no antennas.

**Second reader:** Seen: Linux sets default_ant.rx = ANTENNA_B for RT3070 when bits 0x1800 of NIC_CONF1 are 3, and rt2800_config_ant() uses it with one receiver through rt2800_set_ant_diversity(): MCU_ANT_SELECT with 0, GPIO 3 as output and high. OpenBSD's run_set_rx_antenna(sc, 1) writes the same: ANTSEL 0 and (GPIO & ~0x0808) | 0x08. Ours always takes the first. For an unwritten word (0xffff) Linux uses 0, and the fix does so, too. The place for it in read_rom() is right: v is the word EEPROM_CONFIG there. The one stick that was tried joined, so it does not concern that one.

**Proposed:**

```
// ralink.h, private
    bool second = false;                                       // the antenna is at the other connector
// ralink.cpp read_rom(), after `lna_outside = ...`
    second = v != 0xffff && (v >> 11 & 3) == 3;
// ralink.cpp start(), instead of the two lines within `if (radio == RF_3020)`
        command(MCU_CMD_ANTSEL, second ? 0 : 1);
        change(GPIO_CTRL, 0x0808, second ? 0x08 : 0);
```

### With an unwritten LNA byte the signal is shown 256 dB too high

**confirmed, minor**

**Ours:** ours/driver/ralink.cpp L233 `lna = (u8)rom(EEPROM_LNA);` and L621 `-12 - (rssi - lna) - w->rssi[0]` as an int

**The original:** openbsd/if_run.c L3781 `int8_t run_rssi2dbm(...)`: lna is unsigned there too (if_runvar.h L168), but the result is cut to a signed byte, which puts it right

**On a real board:** If the byte is 0xff (nobody wrote it), the monitor shows about +190 dBm instead of -66. The choice of network does not change, because all values shift alike, and the baseband registers get the right values since they are cut to 8 bits. The emulated stick has a written byte.

**Second reader:** Calculated with a small program: lna = 0xff, raw 66 gives +177 now and -79 in OpenBSD, whose int8_t result wraps. (The report's -66 is only another example value.) The proposed cast of the whole result repairs it but can wrap at the other end: lna 0 and raw 120 gives +124 instead of -132, a very weak network as the loudest. Making only lna signed avoids both. The same line has a second gap, see 'missed': raw 0 means no measurement.

**Proposed:**

```
// ralink.cpp hear(), instead of L621
                heard((const u8 *)(w + 1), size, flags, w->rssi[0] ? -12 - (rssi - (s8)lna) - w->rssi[0] : -128);        // 0: it has not measured
```

### A packet with padding behind its header loses its last two bytes

**confirmed, minor**

**Ours:** ours/driver/ralink-air.cpp L506 `if (flags & ralink::RX_L2PAD) head += 2;` and L515 `n -= head + 6;`

**The original:** openbsd/if_run.c L2233-2237 and L2255: it moves the header over the padding and then still copies `len` bytes, so the length does not count the padding

**On a real board:** The chip pads only headers that are not a multiple of 4 bytes, that is QoS data. We ask for no WMM, so routers should send none; one that does all the same would have each such packet dropped as too short. The emulator sends no QoS data.

**Second reader:** OpenBSD moves the header over the padding and then copies len bytes from the new begin; Linux's rt2800usb.c draws the padding inside the DMA length, and rt2x00queue_remove_l2pad() pulls it off, while size is the MPDU length alone. So the padding is not counted, and ours, with head += 2 and n unchanged, cuts two bytes. It needs QoS data, which a router should not send to a station without WMM: we name none. The fix compiles (n is a parameter by value); the two bytes lie inside the transfer, at worst they are the 4 bytes behind the frame.

**Proposed:**

```
// ralink-air.cpp heard(), instead of L506
    if (flags & ralink::RX_L2PAD) head += 2, n += 2;           // the length does not count them
```

### How long the chip waits before it sends is left at its default

**confirmed, minor**

**Ours:** ours/driver/ralink.cpp L396-397: only WMM_TXOP0/1 are written, never 0x1300 (EDCA_AC0_CFG)

**The original:** openbsd/if_run.c L1878-1884 (RT2860_EDCA_AC_CFG); linux-ralink/rt2800lib.c L12228-12235

**On a real board:** If the default window is smaller than that of other stations, there are more collisions in a busy network; nothing fails outright. The emulator has no collisions.

**Second reader:** Ours writes only the WMM_* registers of the DMA side, never 0x1300. Linux rt2800_conf_tx() writes both, OpenBSD run_updateedca_cb() too (it is only called when net80211 asks for it, not in run_init). The fields fit: CWmax << 16, CWmin << 12, AIFSN << 8, TXOP in the low byte; 10, 4, 3 are the values that our own def_mac has for the same queue in WMM_CWMAX/CWMIN/AIFSN (the lowest digit of 0x34aa, 0x2344, 0x2273). The chip's default is not known to me either, so the effect is open: at most more collisions. The stick has joined and loaded a program with the default.

**Proposed:**

```
// ralink.cpp start(), after `write(WMM_TXOP1_CFG, 48 << 16 | 96);`
    write(0x1300, 10 << 16 | 4 << 12 | 3 << 8);                // EDCA_AC0_CFG: CWmax 1023, CWmin 15, AIFSN 3, as WMM_* above say it for this queue
```

### Added by the second reader: A frame without a signal measurement counts as the loudest of all

**possible, minor**

**Ours:** ours/driver/ralink.cpp L621: `heard((const u8 *)(w + 1), size, flags, -12 - (rssi - lna) - w->rssi[0]);` and ralink-air.cpp L326 `if (known && to->dbm > dbm) dbm = to->dbm;`, which keeps the highest value

**The original:** linux-ralink/rt2800lib.c L881-886: "If the value in the descriptor is 0, it is considered invalid and the default (extremely low) rssi value is assumed", `rssi0 = (rssi0) ? (base_val - offset0 - rt2x00dev->lna_gain - rssi0) : -128;`. OpenBSD does not look.

**On a real board:** The chip delivers a beacon with rssi 0. We make -12 dBm plus the LNA gain of it, remember() keeps the highest value, and for this scan a far network stands above all others: with several access points of one name the wrong one can be taken, the monitor shows about -10 dBm, and in a full list it keeps its place. The emulated stick always gives a measured value.

**Proposed:**

```
// ralink.cpp L621, together with the finding about the LNA byte
                heard((const u8 *)(w + 1), size, flags, w->rssi[0] ? -12 - (rssi - (s8)lna) - w->rssi[0] : -128);        // 0: it has not measured
```

### Added by the second reader: The receiver stays at its highest amplification next to a strong access point

**possible, minor**

**Ours:** ours/driver/ralink.cpp L423 `bbp(66, 0x1c + lna * 2);`: once in start(), never again

**The original:** linux-ralink/rt2800lib.c L5785-5828 rt2800_link_tuner(): "When RSSI is better than a certain threshold, increase VGC ... to improve the balance between sensibility and noise isolation"; RT3070 falls under default: `if (qual->rssi > -80) vgc += 0x10;`. OpenBSD does as we do.

**On a real board:** In a flat with many networks the receiver also starts on weak foreign frames and noise while ours are strong; frames get lost and sending waits longer. Nothing fails outright. The emulator has no noise.

**Proposed:**

```
Take it only if a measurement on the board shows loss beside a loud access point.
// ralink.h, public
    bool loud(bool yes);                                       // the access point is near: hears less of all others
// ralink.cpp
bool Ralink::loud(bool yes)
{
    its turn(mine);
    bbp(66, (u8)(0x1c + lna * 2 + (yes ? 0x10 : 0)));
    return !bad;
}
// ralink-air.cpp look_around(), after `its turn(air);`: everything has to be heard there
    c->loud(false);
// join(), after the line with c->tune(channel) and c->meet(...). -60 instead of Linux's -80, because we do not follow the signal afterwards
    c->loud(best->dbm > -60);
```


## USB host

### One lost packet in a control request ends the whole start of the stick (and its enumeration)

**confirmed, important**

**Ours:** ours/driver/ralink.cpp:80-88, ask(): `const int done = GetHost()->ControlMessage(...); if (done >= 0 && (!n || done == (int)n)) return true; bad = true;` (one try, then nothing reaches the chip any more).
ours/circle/lib/usb/dwhcidevice.cpp:1283-1285: `if ((nStatus & DWHCI_HOST_CHAN_INT_XACT_ERROR) && pURB->GetEndpoint ()->GetType () == EndpointTypeBulk && pStageData->IsRetryOK ())` and dwhcixferstagedata.cpp:232-234: `if (!(nStatus & DWHCI_HOST_CHAN_INT_XACT_ERROR) || m_pEndpoint->GetType () != EndpointTypeBulk || ++m_nErrorCount > MAX_BULK_TRIES) return;` (only bulk is repeated).
ours/driver/ralink-air.cpp:144: `if (!c || !c->start(NULL)) return false;` (the first start has one try).

**The original:** linux-dwc2/hcd_intr.c:1641-1658, dwc2_hc_xacterr_intr(): `case USB_ENDPOINT_XFER_CONTROL: case USB_ENDPOINT_XFER_BULK: qtd->error_count++; ... dwc2_hcd_save_data_toggle(...); dwc2_halt_channel(hsotg, chan, qtd, DWC2_HC_XFER_XACT_ERR);` = started again, given up only at line 699 `if (qtd && qtd->error_count >= 3)`.
linux-ralink/rt2x00usb.c, rt2x00usb_vendor_request(): `do { status = usb_control_msg(...); if (status >= 0) return 0; if (rt2x00usb_check_usb_error(rt2x00dev, status)) {... break;} } while (time_before(jiffies, expire));` = the whole request again until its time is over.

**On a real board:** 1. A packet or its confirmation gets lost on the wire, or the stick misses one while its small processor starts. In DMA mode the controller then halts the channel with CHHLTD|XACTERR, and the driver has to repeat (USB allows three tries).
2. Circle repeats this for bulk only. The control request fails at once, ask() sets bad, start() returns false.
3. At switch-on that was the only try: the Air takes the chip on the board until the next reboot. Later it costs a restart of the chip and the connection.
4. The start has well over a thousand requests, so even a small loss rate shows as "works sometimes". The enumeration has the same weakness, but gets three attempts.
The emulator never loses a packet. It sets XACTERR only when nobody is at the address (dwc2_nobody_there in 60-pi3.patch), or by "glitch" for interrupt endpoints.

**Second reader:** Seen in both. Ours: the retry after XACT_ERROR in ChannelInterruptHandler is only for EndpointTypeBulk (dwhcidevice.cpp, newest tree 1320-1322), TransactionComplete returns early for everything but bulk (dwhcixferstagedata.cpp 232-237), and Ralink::ask() (ralink.cpp 80-88) sets bad after one failed request; Stick::begin() (ralink-air.cpp 144) then gives the stick up. Originals: Linux dwc2 retries control and bulk alike up to 3 errors (hcd_intr.c xacterr 1641-1658), rt2x00usb_vendor_request repeats until a timeout, FreeBSD run_do_request and the maker's driver try 10 times. Not a blocker: the same driver and the same controller paths have already started, joined WPA2 and got an address on a real Pi 3 A+ with a real 148f:3070 (net-boot-pi README). How often a packet is lost there is not known. The emulator raises XACT_ERROR only when nobody has the address. All four parts are needed together: without the SkipPID guard a lost SETUP would be repeated with the wrong PID. By reading only, not compiled.

**Proposed:**

```
1) lib/usb/dwhcidevice.cpp, ChannelInterruptHandler, StageStateNoSplitTransfer (snapshot 1284, newest 1321): replace
		    && pURB->GetEndpoint ()->GetType () == EndpointTypeBulk
with
		    && !pStageData->IsPeriodic ()

2) lib/usb/dwhcixferstagedata.cpp:233: replace
		    || m_pEndpoint->GetType () != EndpointTypeBulk
with
		    || IsPeriodic ()

3) lib/usb/dwhcixferstagedata.cpp:271-275: replace with
	if (   m_bSplitTransaction
	     ? m_bSplitComplete
	     :    nPacketsTransfered > 0
	       || (nStatus & DWHCI_HOST_CHAN_INT_XFER_COMPLETE))
	{
		m_pEndpoint->SkipPID (nPacketsTransfered, m_bStatusStage);
	}

4) ralink.cpp, ask(): instead of lines 83-85
    const uint32_t began = now();
    for (int i = 0; i < 4 && !gone && ago(began) < 500; i++) {  // a real wire loses a packet now and then
        const int done = GetHost()->ControlMessage(GetEndpoint0(), type | REQUEST_VENDOR | REQUEST_TO_DEVICE, request, value, index, data, (u16)n);
        if (done >= 0 && (!n || done == (int)n)) return true;  // without data it counts something else
    }
    bad = true;

5) ralink-air.cpp:144
    if (!c || !(c->start(NULL) || c->start(NULL))) return false;
```

### A packet with the wrong data toggle ends our read, although the controller reads on: the stick can stay deaf

**confirmed, important**

**Ours:** ours/circle/lib/usb/dwhcixferstagedata.cpp:531-533, GetStatusMask(): `u32 nMask = DWHCI_HOST_CHAN_INT_XFER_COMPLETE | DWHCI_HOST_CHAN_INT_HALTED | DWHCI_HOST_CHAN_INT_ERROR_MASK;` (the error mask contains DATA_TOGGLE_ERROR, dwhci.h:216-221).
ours/circle/lib/usb/dwhcidevice.cpp:1298-1303 and 1369-1374: `else if (nStatus & DWHCI_HOST_CHAN_INT_ERROR_MASK) { ... pURB->SetStatus (0); ...} ... delete pStageData; m_pStageData[nChannel] = 0; FreeChannel (nChannel); CompleteRequest (pURB);` (the channel is given away while it still runs).

**The original:** linux-dwc2/hcd_intr.c:1717-1733, dwc2_hc_datatglerr_intr(): `if (chan->ep_is_in) qtd->error_count = 0; ... disable_hc_int(hsotg, chnum, HCINTMSK_DATATGLERR);` = no halt, no end of the request.
linux-dwc2/hcd.c:573-608, dwc2_hc_enable_dma_ints(): normally only `HCINTMSK_CHHLTD` and `HCINTMSK_AHBERR`; line 599 enables DATATGLERR only after another error.

**On a real board:** 1. The controller's ACK for a received packet gets lost. The stick sends the same packet again with the old toggle. (The same can happen after more than 8 errors in one read, or perhaps when the chip is started a second time with USB_RESET 1.)
2. The controller sets DATATGLERR, throws the packet away and goes on reading by itself. That is all it should be.
3. Ours ends the request with an error and frees the channel, which still runs and still writes into the same slot of `in`.
4. hear() starts the next read up to 20 ms later. If the old channel took a frame in between, our toggle is one behind the stick: the next frame is a toggle error again, and so on.
5. If the old channel still runs, StartTransaction stops it in a way that may never end (next finding).
The result is a stick that hears little or nothing. stuck() stays false, so watch() never restarts the chip: after 10 s the network is "lost", and scans find nothing.
The emulated controller does not check toggles at all, so this path never ran.

**Second reader:** Ours: DATA_TOGGLE_ERROR is in ERROR_MASK, so it is unmasked for every channel (GetStatusMask 529-550), and ChannelInterruptHandler 1335-1341 ends the request as failed. Linux: in DMA mode only CHHLTD and AHBERR are unmasked in normal operation (hcd.c 573-608), and datatglerr (hcd_intr.c 1717-1733) neither halts nor ends the transfer; the controller throws the packet away and goes on. Ours frees the channel while it is still enabled, which leads into finding 3. It needs a lost ACK, or a chip whose toggle was reset at a restart, so it is rare; but it can be lasting. The emulator never raises this bit. The proposed TransactionComplete condition with '|| !IsCompleteOnNAK()' is only right together with the else-if of finding 4: otherwise a halt after a NAK in the middle would count as success.

**Proposed:**

```
lib/usb/dwhcixferstagedata.cpp, GetStatusMask(), before 'return nMask;':
	if (   !m_bSplitTransaction
	    && !IsPeriodic ())
	{
		nMask &= ~DWHCI_HOST_CHAN_INT_DATA_TOGGLE_ERROR;	// the controller throws such a packet away and reads on
	}

TransactionComplete(), instead of lines 207-212 (ONLY together with the else-if of finding 4):
	if (   !m_bSplitTransaction
	    && !IsPeriodic ()
	    && (   (nStatus & DWHCI_HOST_CHAN_INT_XFER_COMPLETE)
	        || !m_pURB->IsCompleteOnNAK ()))
	{
		nStatus &= ~(  DWHCI_HOST_CHAN_INT_NAK
			     | DWHCI_HOST_CHAN_INT_NYET
			     | DWHCI_HOST_CHAN_INT_DATA_TOGGLE_ERROR);
	}
```

### A channel that still runs is stopped with one bit only, and then we wait for a halt that may never come

**unsure, minor**

**Ours:** ours/circle/lib/usb/dwhcidevice.cpp:1063-1073, StartTransaction(): `if (Character.IsSet (DWHCI_HOST_CHAN_CHARACTER_ENABLE)) { pStageData->SetSubState (StageSubStateWaitForChannelDisable); Character.And (~DWHCI_HOST_CHAN_CHARACTER_ENABLE); Character.Or (DWHCI_HOST_CHAN_CHARACTER_DISABLE); Character.Write (); ...`
ReleaseChannel() at line 443 already does it right, with both bits; this place was left.

**The original:** linux-dwc2/hcd.c:735-764, comment of dwc2_hc_halt(): "If there is no free request queue entry, sets only the Channel Disable bit of the HCCHARn register to flush requests for this channel. ... In DMA mode, always sets the Channel Enable and Channel Disable bits of the HCCHARn register." Code at 856 and 861: `hcchar |= HCCHAR_CHENA;` `hcchar |= HCCHAR_CHDIS;`. The same in dwc2_core_host_init(): first DISABLE alone ("Flush out any leftover queued requests"), then at 2239-2243 both bits ("Halt all channels").

**On a real board:** 1. A channel is free for us but still enabled in the controller: after the toggle error above, after an AHB error, or after pulling the stick out, when a dead port did not finish the halt within the 2 ms of ReleaseChannel.
2. The next transaction gets this channel, writes DISABLE without ENABLE, and waits for the HALTED interrupt.
3. DISABLE alone only empties the request queue. The halt can stay away, or come only when the old transfer ends by itself.
4. A bulk read has no time limit: the stick stays deaf. A control request fails after 3 s and sets bad. After plugging in again, the stick may not be found.
The emulator reports HALTED for every write with the DISABLE bit, whether ENABLE is set or not (hcd-dwc2.c with 60-pi3.patch: `if (disflg) { dwc2_stop_chan(...); ... |= HCINTMSK_CHHLTD;`).

**Second reader:** The difference in the code is confirmed: StartTransaction (newest 1095-1097, snapshot 1067-1069) clears ENABLE and sets DISABLE, then waits for HALTED without a time limit. Linux says 'In DMA mode, always sets the Channel Enable and Channel Disable bits' (hcd.c 758-760, 849-861) and uses DISABLE alone only to flush queued requests at start (2227-2237), after which it sets both bits and waits. Our own ReleaseChannel already sets both. Whether the halt really never comes with one bit is hardware behaviour that neither file proves; the emulator always answers with a halt. Once finding 2 is fixed, a channel is hardly ever freed while it still runs, hence minor. What decides it on the board: after 'WaitForChannelDisable' is entered, whether HCINT of that channel ever shows HALTED. The change is right in any case and costs nothing.

**Proposed:**

```
lib/usb/dwhcidevice.cpp, StartTransaction (newest 1095-1096): replace
		Character.And (~DWHCI_HOST_CHAN_CHARACTER_ENABLE);
		Character.Or (DWHCI_HOST_CHAN_CHARACTER_DISABLE);
with
		Character.Or (DWHCI_HOST_CHAN_CHARACTER_ENABLE | DWHCI_HOST_CHAN_CHARACTER_DISABLE);
```

### At full speed (usbspeed=full, our own advice when the stick fails) a write that the stick answers with NAK counts as done

**confirmed, important**

**Ours:** ours/circle/lib/usb/dwhcixferstagedata.cpp:216-238, TransactionComplete(): with NAK or NYET and no XFER_COMPLETE it returns before pointer, packet count and toggle move on.
ours/circle/lib/usb/dwhcidevice.cpp:1319-1354: NAK is handled only `&& pStageData->IsPeriodic ()`, everything else falls into `else { ... pURB->SetResultLen (pStageData->GetResultLen ()); pURB->SetStatus (1); }`. It is never asked whether the stage is complete.

**The original:** linux-dwc2/hcd_intr.c:1818-1824: `if (hsotg->hw_params.snpsid >= DWC2_CORE_REV_2_71a) { if (chan->speed == USB_SPEED_HIGH && !chan->ep_is_in && ...) out_nak_enh = 1; }` = only at high speed the controller repeats by itself.
Lines 1898-1907: "Handle nak here for BULK/CONTROL OUT transfers, which halt on a NAK to allow rewinding the buffer pointer." `dwc2_hc_nak_intr(...)`, which counts the packets sent, saves the toggle and starts again (1231-1259). Lines 1943-1965 do the same for a halt without a reason.

**On a real board:** With cmdline.txt "usbspeed=full", or behind a full-speed hub:
1. A frame goes out in packets of 64 bytes. The stick's buffer is full for a moment, and it answers NAK. The channel halts with CHHLTD|NAK, without XFERCOMPL.
2. Circle reports success with 0 bytes, although some packets did go out. The rest is never sent, and the toggle does not move on.
3. went() takes the next frame. The stick still waits for the rest of the first one, so the frames run into each other, or it throws a packet away because of the toggle. The handshake or the DHCP request gets lost without a word.
4. If it hits the data of a control write, ask() sees 0 instead of n: "no answer to request 6", and the start is over.
So the way out that README.md and the message to the tester give can fail for a reason of its own. At 480 Mbit/s the controller (2.80a) repeats by itself.
The emulated stick never answers a write with NAK.

**Second reader:** Ours: a halt with NAK and without XFER_COMPLETE on a bulk or control write passes none of the branches (no error, not periodic) and lands in the last else of StageStateNoSplitTransfer (1383-1391): SetStatus(1). Linux: hcd_intr.c 1889-1907 'Handle nak here for BULK/CONTROL OUT transfers, which halt on a NAK to allow rewinding the buffer pointer', and the nak handler starts it again from where it was; the automatic repetition (out_nak_enh, 1818-1824) is for high speed only. So nothing happens at 480 Mbit/s, which is what the real board has shown so far, but usbspeed=full (README line 63) or a full-speed hub can lose firmware blocks or frames silently. The emulator does not halt on a NAK there. The else-if alone is not enough: TransactionComplete returns early on NAK without counting packets, so finding 2's block and the SkipPID guard of finding 1 belong to it.

**Proposed:**

```
Needs the TransactionComplete block of finding 2 and the SkipPID block (part 3) of finding 1. Then lib/usb/dwhcidevice.cpp, ChannelInterruptHandler, StageStateNoSplitTransfer, before the last 'else' (snapshot 1346, newest 1383):
		else if (   !pStageData->IsPeriodic ()
			 && !(nStatus & DWHCI_HOST_CHAN_INT_XFER_COMPLETE)
			 && !pStageData->IsStageComplete ()
			 && !pURB->IsCompleteOnNAK ())
		{
			// halted in the middle, as after a NAK to a write at full speed: go on from there, in the next frame
#ifndef USE_USB_SOF_INTR
			StartTransaction (pStageData);
#else
			m_pStageData[nChannel] = 0;
			FreeChannel (nChannel);

			QueueTransaction (pStageData);
#endif

			break;
		}
```

### A write that never ends, or reads that only fail, are never noticed, so the chip is not started again

**confirmed, important**

**Ours:** ours/driver/ralink.h:34: `bool stuck(void) const { return bad; }`, and bad is set by register requests only.
ours/driver/ralink.cpp:553-576, next()/went(): no time limit, the status of the request is not looked at. 596-607, came(): an error is neither counted nor told.
ours/driver/ralink-air.cpp:155: `if (c && c->ready && c->stuck())` is the only way to a restart.

**The original:** openbsd/if_run.c:2519-2520: `usbd_setup_xfer(..., RUN_TX_TIMEOUT, run_txeof);` with `#define RUN_TX_TIMEOUT 5000 /* ms */` (if_runvar.h); 2336-2337 and 2391-2392: `if (status == USBD_STALLED) usbd_clear_endpoint_stall_async(...)`.
linux-ralink/rt2x00usb.c:526-553: rt2x00usb_watchdog(), "TX queue %d DMA timed out, invoke forced reset".

**On a real board:** 1. The sending side of the chip gets stuck, and it answers every packet with NAK. Linux has its watchdog for this case.
2. The controller repeats for ever by itself, and bulk writes have no time limit in Circle. `sending` stays true.
3. After 16 frames room() says no. send() also refuses the frames of a new join, so "lost" and joining again do not help.
4. stuck() stays false: no restart. Only pulling the stick out or a reboot helps. The same goes for reads that end with an error each time.
The emulated stick takes every write at once and never gets stuck.

**Second reader:** Ours: stuck() returns only bad (ralink.h 34), and bad is set only by control requests. next() sets sending without any time, went() ignores the status, came() drops an error and hear() just submits again. If the one write hangs, room() becomes false and nothing is sent any more. Originals: OpenBSD and FreeBSD give the bulk write 5000 ms and clear a stall on error; Linux rt2x00usb has a watchdog that kills the URBs and restarts the queue (rt2x00usb.c 526-554). OpenBSD's own run_watchdog only prints; its transfer timeout does the work. Partly limited in ours: lost beacons for 10 s report a disconnect to wpa_supplicant, but the chip is not restarted by that. Limit of the fix: start() cannot cancel the hanging request, so if the reset of the chip does not let it finish, sending stays true and the restart repeats, at most every 10 s, 5 tries each time.

**Proposed:**

```
ralink.h:34 (newest 35)
    bool stuck(void) const { return bad || failed > 50 || (sending && ago(since) > 5000); }
ralink.h, after 'volatile bool listening = false, sending = false;'
    volatile uint32_t since = 0;                               // when the write that is on its way began
    volatile unsigned failed = 0;                              // so many reads one after the other
ralink.cpp, start(), in the block with the lock, after 'put = sent + sending;'
        since = now(), failed = 0;
ralink.cpp, next(), after 'sending = true;'
        since = now();
ralink.cpp, came(), after 'const bool ok = r->GetStatus();'
    c->failed = ok ? 0 : c->failed + 1;
```

### A disconnect interrupt during the port reset makes us take a working stick away and set it up again

**unsure, minor**

**Ours:** ours/circle/lib/usb/dwhcidevice.cpp:683, EnableRootPort(): `m_bDisconnected = FALSE;` stands before the 100 ms of waiting and the reset. Lines 1667-1678: every disconnect interrupt sets `m_bDisconnected = TRUE;`, whatever the port says by then. HasDisconnected() (469) believes the flag.

**The original:** linux-dwc2/hcd.c:1782-1799, dwc2_hcd_disconnect(): "This can happen if: 1. hardware sees connect 2. hardware sees disconnect 3. hardware sees connect ..." and then `hprt0 = dwc2_readl(hsotg, HPRT0); if (!(hprt0 & HPRT0_CONNDET) && (hprt0 & HPRT0_CONNSTS)) dwc2_hcd_connect(hsotg);` = it looks at the port once more.

**On a real board:** 1. The contacts bounce while the stick goes in, or it leaves the bus for a moment after power-on: connect, disconnect, connect within the 170 ms of EnableRootPort().
2. The enumeration works all the same, but the flag stays set.
3. The queued port event finds HasDisconnected() true, removes the stick and sets it up again: about a second lost, and a "removed" in the log. At switch-on this happens before usb_looked is set, so the network still finds the stick.
The emulator plugs in without bouncing, and its patch takes back the disconnect interrupt that QEMU raises at a port reset (`dwc2_lower_global_irq(s, GINTSTS_DISCONNINT); /* it only did so here */`). If the real controller raised it there too, the stick would be set up again and again. I do not expect that, because Linux would not work then either, but nobody has measured it here.

**Second reader:** The code path is as described: InterruptHandler sets m_bDisconnected = TRUE at every DISCONNECT interrupt (newest 1704-1708), while EnableRootPort clears it before the 100 ms wait and the reset (snapshot 683). Whether the interrupt really comes during an ordinary reset, neither file proves. Against it: Linux's dwc2_hcd_disconnect kills all URBs and reports a changed connection without asking whether a reset is running, so enumeration there would never work if each reset raised it. So only a bouncing plug in those 170 ms is likely. What decides it on the board: the log. If 'Device ven148f-3070 removed' is followed by finding it again, over and over with nobody touching the plug, it comes at each reset, and then this is a blocker. The fix is safe either way: a stick that is really gone is still seen by the check of ENABLE in HasDisconnected().

**Proposed:**

```
lib/usb/dwhcidevice.cpp, EnableRootPort(): remove line 683 (snapshot)
	m_bDisconnected = FALSE;	// see HasDisconnected()
and put it directly before the last 'return TRUE;' of the same function (snapshot 710):
	m_bDisconnected = FALSE;	// see HasDisconnected(). What came during the reset does not count

	return TRUE;
```

### Added by the second reader: The controller's timeout is not lengthened for the delay of the PHY (TOUTCAL)

**possible, minor**

**Ours:** lib/usb/dwhcidevice.cpp, InitCore(), snapshot 597-600: USBConfig.Read (); ... HNP_CAPABLE, SRP_CAPABLE cleared; USBConfig.Write (); bits 0-2 of the register are never set anywhere in the file

**The original:** Linux dwc2 hcd.c 2150-2160: 'Set HS/FS Timeout Calibration to 7 (max available value)' usbcfg |= GUSBCFG_TOUTCAL(7); (hw.h 93-96: bits 0-2)

**On a real board:** The controller waits a fixed time for the answer to a packet. Linux adds the most it can, because the delay of the PHY differs. Without it, an answer that comes late (long cable, hub) could count as lost: XACT_ERROR, which today ends a control request at once (finding 1). The emulator has no time on the wire. That it matters on this board is not proven: the same code without it has already worked there at 480 Mbit/s.

**Proposed:**

```
lib/usb/dwhcidevice.cpp, InitCore(), before the last 'USBConfig.Write ();' (snapshot 600):
	USBConfig.Or (7);		// timeout calibration: the most, as Linux does
```

### Added by the second reader: A bulk endpoint that has answered STALL is never cleared

**possible, minor**

**Ours:** ralink.cpp 569-576 went() ignores the status; 596-607 came() only notes the failure, and hear() submits the same read again. No CLEAR_FEATURE / ENDPOINT_HALT anywhere in the driver

**The original:** OpenBSD if_run.c 2336-2337 and 2391-2392: usbd_clear_endpoint_stall_async (...) on an error of a read or write; FreeBSD does the same with usbd_xfer_set_stall. Linux rt2x00usb does not do it

**On a real board:** If the chip halts an endpoint, it answers STALL to every packet until the host clears that. Our reads would then fail again and again, or all our writes be lost, without a word. The restart from finding 5 may not clear the halt either. The emulator's stick never halts an endpoint. That a real RT3070 does it in ordinary use is not shown; Linux lives without it.

**Proposed:**

```
ralink.cpp, start(), directly before the final reads begin (after the chip has answered), from a task and not from the interrupt:
    for (CUSBEndpoint *e : { from, to }) {
        if (failed && e && GetHost()->ControlMessage(GetEndpoint0(), REQUEST_OUT | REQUEST_TO_ENDPOINT, CLEAR_FEATURE, ENDPOINT_HALT, e->GetNumber() | (e == from ? 0x80 : 0), NULL, 0) >= 0) e->ResetPID();
    }
with 'failed' from finding 5, which start() must then set to 0 only after this loop. Look at it only if the board shows reads that fail for ever; do not put it in untested before that.
```


## What the emulator cannot show

### A stick that still runs from before (Pi restarted, or handed over by net-boot-pi) can fail its start: the receive DMA is never stopped

**unsure, important**

**Ours:** ralink.cpp L358-370: read_rom(); ... load(); ... `if (!wait(WPDMA_GLO_CFG, TX_DMA_BUSY | RX_DMA_BUSY, false, 100, 1)) return false;` Nothing before it switches DMA or MAC off.

**The original:** openbsd/if_run.c L4737ff run_stop(): clears RX_DMA_EN | TX_DMA_EN, waits, and only prints 'timeout waiting for DMA engine'. linux-ralink/rt2800lib.c L714-793 rt2800_load_firmware(): rt2800_disable_wpdma() before the firmware is written, and again after it. L10876-10890 disable_radio: 'Wait for DMA, ignore error'.

**On a real board:** 1. The stick has been running: net-boot-pi has used it, or the Pi was restarted without taking its power away. 2. net-boot-pi's silence() clears the port power bit in the controller and resets the controller. Whether this really cuts the 5 V at the socket of a 3 A+ is not shown anywhere; if it does not, the chip goes on receiving. 3. Nobody empties the bulk IN pipe, so its buffer fills and RX_DMA_BUSY may stay set. 4. Our start loads the program over the running DMA, then waits 100 times at L370 and gives up. Monitor: 'There is a Wi-Fi stick, but it does not start: waited in vain for 0208: ...'. The text is honest, but does not say that taking the power away for some seconds helps. The emulator clears the whole chip at each USB bus reset, and prove has no Pi restart with a stick that stays powered. This matters now, because Cat Lab OS is meant to be loaded by net-boot-pi over the same stick.

**Second reader:** The missing step is confirmed. start() goes from the ID to read_rom(), load() and the wait at L370, and that wait is fatal. OpenBSD's run_stop() switches the DMA off, waits without giving up, then switches the MAC off and sets USB_DMA_CFG to 0. Linux calls rt2800_disable_wpdma() before and after the firmware. net-boot-pi's silence() only touches the port and the controller, never the chip. Whether RX_DMA_BUSY really stays set after a USB bus reset, and whether the 3 A+ socket loses its 5 V, neither file proves. What decides it on the board: load Cat Lab OS with net-boot-pi over the stick. 'waited in vain for 0208: ...' means the finding is right; a normal start means the reset or the power cut is enough. The fix does no harm, so make it anyway. One correction: the proposal writes 0 into the whole of MAC_SYS_CTRL before the firmware is there, which neither original does. Clear only the two enable bits, in the order of run_stop().

**Proposed:**

```
ralink.cpp, start(), directly before read_rom():
    change(WPDMA_GLO_CFG, RX_DMA_EN | TX_DMA_EN, 0);           // it may still run from before: a restart of the Pi does not have to take its power away
    change(MAC_SYS_CTRL, MAC_RX_EN | MAC_TX_EN, 0);
    write(USB_DMA_CFG, 0);
and in place of L370 (the wait for WPDMA_GLO_CFG in start(), not the one in open()):
    for (int i = 0; i < 100 && !bad && !gone && read(WPDMA_GLO_CFG) & (TX_DMA_BUSY | RX_DMA_BUSY); i++) let_others(1);     // the reset below follows in any case
    if (bad || gone) return false;
```

### One failed control request out of about 1500 ends the start, and the start at power on is tried only once

**confirmed, important**

**Ours:** ralink.cpp L80-88 ask(): `const int done = GetHost()->ControlMessage(...); if (done >= 0 && ...) return true; bad = true;`. ralink-air.cpp L144: `if (!c || !c->start(NULL)) return false;`. dwhcidevice.cpp L1283-1296 repeats a transaction error only for EndpointTypeBulk.

**The original:** linux-ralink/rt2x00usb.c L45-80 rt2x00usb_vendor_request(): repeats until a time-out. linux-dwc2/hcd_intr.c L1640-1660: USB_ENDPOINT_XFER_CONTROL and BULK alike: `qtd->error_count++` and restart; L699 gives up at `error_count >= 3`.

**On a real board:** A bit error, a weak contact or a voltage dip spoils one transaction. Linux repeats it twice below the driver and again in the driver. Here ask() sets bad, each later request is refused, and start() returns false. Monitor: 'There is a Wi-Fi stick, but it does not start: no answer to request 7 at ....', and the Pi's own Wi-Fi takes over until the next power on. The text is honest, but does not say that trying again helps. The emulated stick never makes an error. The real start in net-boot-pi on 28 Dec went through, so this is occasional and not the rule.

**Second reader:** Seen in the code. ask() sets bad after one failure and every later request is refused. begin() calls start(NULL) once. The channel handler repeats a transaction error for EndpointTypeBulk only. Linux repeats below the driver (CONTROL and BULK alike, error_count) and again in rt2x00usb_vendor_request(). ControlMessage() resets the PID after an error, so a repeat is safe, and the writes can be repeated without harm. It is occasional: the same start passed several times on the real Pi in net-boot-pi. Two corrections to the fix. A loop bounded only by 100 ms repeats a STALL some hundred times, and LogTransactionFailed writes a line for each, so limit the count too. Three full starts of a dead stick would cost 9 s instead of the 3 s that patches/stick.patch was made for, so limit the time as well. The success line clears stick_trouble in the current src/stick-chip.cpp, so nothing old stays on the monitor.

**Proposed:**

```
ralink.cpp, ask(), in place of the two lines with 'const int done' and 'if (done >= 0 ...':
    const uint32_t began = now();
    for (int i = 0; i < 5 && !gone && (!i || ago(began) < 100); i++) {             // an error on the wire happens now and then: Linux repeats a request, too
        const int done = GetHost()->ControlMessage(GetEndpoint0(), type | REQUEST_VENDOR | REQUEST_TO_DEVICE, request, value, index, data, (u16)n);
        if (done >= 0 && (!n || done == (int)n)) return true;  // without data it counts something else
    }
ralink-air.cpp, Stick::begin(), in place of 'if (!c || !c->start(NULL)) return false;':
    bool ok = false;
    const uint32_t began = now();
    for (int i = 0; c && !c->gone && !ok && i < 3 && ago(began) < 3000; i++) ok = c->start(NULL);
    if (!ok) return false;
```

### Data never goes slower than 6 Mbit/s: at a weak signal the join works and then DHCP or TCP does not. Fits the one real fault seen so far, but is not proven to be its cause

**confirmed, important**

**Ours:** ralink.cpp L533: `w->phy = s == SLOW ? PHY_CCK | 0 : PHY_OFDM | 2;` (12 Mbit/s), L425: `write(LG_FBK_CFG0, 0xedcba988);` (12, 9, 6, then 6 for ever). ralink-air.cpp L466: only handshake frames go SLOW.

**The original:** openbsd/if_run.c L2077-2105 run_calibrate_cb(): counts failed frames each second and ieee80211_amrr_choose() goes down, as far as 1 Mbit/s. Linux leaves the rate to mac80211. LG_FBK_CFG0 has the same value there, so the way below 6 is the software's job.

**On a real board:** Beacons, login and handshake go at 1 Mbit/s and still pass where 6 Mbit/s no longer does. The monitor then shows a joined network and later 'No address from the network', which sends the person to the router instead of closer to it. Real evidence, net-boot-pi with this driver, 28 Dec 14:29:30: the server accepted the connection, then saw nothing on it for 60 s. TCP here repeats after 1, 3 and 7 s, so several copies were lost. They were not merely delayed: a blocked queue would have delivered them later, while the server's side was still open until 14:30:30. A second connection at 14:29:54 worked. A link too weak for 6 Mbit/s (a hand near the antenna is enough) explains this. So could a router that drops our packet numbers for a while, or something in the network; the record cannot decide between them. The emulator delivers every frame at every rate.

**Second reader:** The first half is confirmed. Data starts at OFDM 2 (12 Mbit/s), and LG_FBK_CFG0 0xedcba988 goes 12, 9, 6 and then 6 for ever. OpenBSD has the same table (run_enable_mrr), but run_calibrate_cb() and AMRR choose the rate in software and can go down to 1 Mbit/s. That this explains the net-boot-pi fault is not shown and looks doubtful: DHCP and the TCP handshake went over the same 12/9/6 Mbit/s a moment before, and the loss came at the first request in 2 of 3 starts, always followed by a good second try. The proposed threshold of -70 dBm would do damage: that is an ordinary level in a flat, and a VNC desktop would then run at 1 Mbit/s. 6 Mbit/s stops only a few dB before 1 Mbit/s does, near the edge. Use a value around -82; that number is an estimate too, and the level that the driver computes has not been calibrated. What decides it on the board: the dBm on the 'joined' line together with Ralink::confirmed(). A negative value means that frames are sent in vain.

**Proposed:**

```
ralink-air.cpp, class Stick, beside 'called': int loud = 0;                                              // how loud the access point is, in dBm
in heard(), in place of 'if (its) called = now();':
            if (its) called = now(), loud = dbm;
in SendFrame(), the last line:
    return stick_chip->send(h, sizeof h, f + 12, n - 12, handshake(f + 12) || loud < -82 ? Ralink::SLOW : Ralink::NORMAL);     // 6 Mbit/s does not reach as far as 1
```

### With usbspeed=full, the way out that the README offers, a refusal (NAK) of an OUT packet counts as 'sent, 0 bytes'

**confirmed, important**

**Ours:** dwhcidevice.cpp L1247: only `ChanInterrupt.Read () == DWHCI_HOST_CHAN_INT_HALTED` starts again. HALTED|NAK reaches dwhcixferstagedata.cpp L216-236, which returns before counting, and then dwhcidevice.cpp L1346-1354: `SetResultLen (...)`, `SetStatus (1)`.

**The original:** linux-dwc2/hcd_intr.c L1815-1823: the controller deals with OUT refusals itself (out_nak_enh) only for `chan->speed == USB_SPEED_HIGH`. L1899-1908: 'Handle nak here for BULK/CONTROL OUT transfers, which halt on a NAK to allow rewinding the buffer pointer', and the transfer starts again.

**On a real board:** At 12 Mbit/s the stick refuses an OUT packet while it is busy, for instance during the 4096 bytes of the firmware or a run of data. The channel halts with HALTED|NAK. Circle takes that for success with length 0. ask() then compares the length: 'no answer to request 6 at ...', and the start fails. A data frame is lost without a word. So the setting meant to help may make it worse. The emulated stick never refuses, so the 'yes, in the emulator' for 12 Mbit/s says nothing about this. At 480 Mbit/s it does not happen.

**Second reader:** Followed by hand. The restart at dwhcidevice.cpp L1247 is taken only if HCINT is exactly HALTED. HALTED|NAK goes into TransactionComplete(), which returns before it counts. Then the handler finds no error bit and no periodic endpoint, and sets SetResultLen(0) and SetStatus(1). ask() sees 0 of 64 bytes and gives up; went() counts a lost frame as sent. Linux sets out_nak_enh only for USB_SPEED_HIGH; for full speed the comment and the call of dwc2_hc_nak_intr() say that BULK/CONTROL OUT halts on a NAK. That the core of the Pi does so rests on Linux alone. At 480 Mbit/s, the default, this path is not taken. I checked the proposed fix: IsPeriodic() is public and used there already; SkipPID(0) changes nothing for DATA0/DATA1; the frame scheduler for full speed gives a new frame number on each QueueTransaction(), the same path as the repeat after a transaction error; a refusal that never ends is stopped by the 3 s limit in TransferStage(). The fix is right as proposed.

**Proposed:**

```
dwhcixferstagedata.cpp, TransactionComplete(), directly after 'm_nTransactionStatus = nStatus;':
	// At full speed the channel halts when the device refuses a packet. What went before counts, and the caller starts it again
	boolean bRefused =    (nStatus & DWHCI_HOST_CHAN_INT_NAK)
			   && !(nStatus & (DWHCI_HOST_CHAN_INT_ERROR_MASK | DWHCI_HOST_CHAN_INT_XFER_COMPLETE))
			   && !m_bSplitTransaction
			   && !IsPeriodic ()
			   && !m_pURB->IsCompleteOnNAK ();
and the condition after it:
	if (   !bRefused
	    && (nStatus
		& (  DWHCI_HOST_CHAN_INT_ERROR_MASK
		   | DWHCI_HOST_CHAN_INT_NAK
		   | DWHCI_HOST_CHAN_INT_NYET)))
dwhcidevice.cpp, case StageStateNoSplitTransfer, the first condition:
		if (   (   (nStatus & DWHCI_HOST_CHAN_INT_XACT_ERROR)
			&& pURB->GetEndpoint ()->GetType () == EndpointTypeBulk
			&& pStageData->IsRetryOK ())
		    || (   (nStatus & DWHCI_HOST_CHAN_INT_NAK)
			&& !(nStatus & (DWHCI_HOST_CHAN_INT_ERROR_MASK | DWHCI_HOST_CHAN_INT_XFER_COMPLETE))
			&& !pStageData->IsPeriodic ()
			&& !pURB->IsCompleteOnNAK ()))
```

### What a network says about itself is cut at 600 bytes: a Wi-Fi 6/7 or WPA2/WPA3 router can then never be joined

**confirmed, minor**

**Ours:** ralink-air.cpp L27: `u8 list[600];` and L328 in remember(): keeps only whole pieces up to sizeof to->list.

**The original:** wpa_supplicant, hostap/src/rsn_supp/wpa.c L2180-2194: `(!sm->ap_rsnxe && ie->rsnxe)` gives 'RSNXE mismatch between Beacon/ProbeResp and EAPOL-Key msg 3/4' and wpa_sm_deauthenticate(WLAN_REASON_IE_IN_4WAY_DIFFERS).

**On a real board:** Newer routers send long lists, and the RSNXE (element 244) can stand behind the first 600 bytes. It is cut off here, but the router repeats it in the third message of the handshake. wpa_supplicant sees a difference and leaves, each time anew. This reason does not count as a wrong password (events.c L4517-4520), so the monitor goes round between looking and joining. The emulated access point sends about 130 bytes and no RSNXE. The network used on 28 Dec was joined, so it is not affected.

**Second reader:** The mechanism is confirmed. remember() keeps whole pieces up to 600 bytes, and wpa.c L2180-2194 leaves the network if the RSNXE is in message 3 but not in the beacon, or the other way round. It hits only routers that send an RSNXE at all (WPA3 or mixed) and also place it behind byte 600. The RSNE itself stands far in front. An ordinary WPA2 router is not affected, and nobody has shown a router that is, hence minor. The larger list fits: the result with its head (about 140 bytes) stays below the 1600 bytes of buf in driver_circle.cpp, which checks the lengths itself. It costs about 26 KB.

**Proposed:**

```
ralink-air.cpp, struct network: u8 list[1400]; in place of u8 list[600];
```

### A bulk OUT that never ends is noticed by nobody: sending is dead while the monitor stays green

**confirmed, minor**

**Ours:** ralink.cpp L553-567 next(): `sending = true; ... SubmitAsyncRequest(r)` without a time-out. ralink.h L34: `bool stuck(void) const { return bad; }`

**The original:** openbsd/if_runvar.h L34 `RUN_TX_TIMEOUT 5000`, if_run.c L2520, and L2392 clears a stall. linux-ralink/rt2x00usb.c L526-555: watchdog, 'TX queue %d DMA timed out, invoke forced reset'.

**On a real board:** If the chip's transmitter hangs, for which Linux has a watchdog, it refuses further data and the controller repeats for ever. The 16 places fill up and send() returns false from then on. Beacons still come in, so 'joined' stays true and the address stays green, but nobody reaches the Pi. The emulated stick takes every frame at once.

**Second reader:** Confirmed by code. next() submits without a time limit, stuck() returns bad only, and the beacons keep 'joined' alive. OpenBSD gives each transfer 5 s (RUN_TX_TIMEOUT). There is no sign that it has happened, hence minor. The proposed fix is not complete. If the chip takes the data after no restart either, start() succeeds and clears tries, 'sending' is still true and 'left' is old, so stuck() is true again at once. watch() then sets tries to 5 and starts the chip every 10 s for ever; stick_dead() never becomes true and the monitor never says 'does not answer'. start() itself has to fail in that case.

**Proposed:**

```
ralink.h, private, beside 'sending': volatile uint32_t left = 0;                                // when the frame that is on its way was given to the controller
ralink.h: bool stuck(void) const { return bad || (sending && ago(left) > 5000); }
ralink.cpp, next(), in place of 'sending = true;':
        sending = true;
        left = now();
ralink.cpp, start(), directly after 'if (!open()) return false;':
    for (int i = 0; i < 200 && sending; i++) let_others(1);    // one from before, which the chip did not take
    if (sending) {
        say("wifi stick: it takes no data any more");
        return false;
    }
```

### The first message of the handshake is thrown away if it comes directly after the association answer, and a late second login answer ends the join

**confirmed, minor**

**Ours:** ralink-air.cpp L385: `for (...; got < 0 && ...; let_others(2)) c->hear(::heard);`, L420: `joined = ask(c.c, ASSOC, ASSOC_ANSWER, ...)`, L500 in heard(): `if (!joined || ...) return;`, L487: an AUTH answer sets got at any time.

**The original:** hostap/src/ap/wpa_auth.c L78-79: first repeat after 100 ms, later ones after 1000 ms.

**On a real board:** joined becomes true only when ask() has come back, at least 2 ms after the answer was heard. A quick access point has sent the first handshake message by then, and it is dropped. Usually this costs 0.1 to 1 s, since the router repeats it. A second AUTH answer that comes while we wait for the association answer makes ask() return false, and the join fails for nothing. The emulated access point waits 10 ms before that message and answers each question once.

**Second reader:** Confirmed. joined is set only after ask() has returned. Until then heard() drops all data frames, also those in the same USB transfer as the answer, and hear() empties the whole ring at one go. An AUTH answer sets got at any time, and while we wait for ASSOC_ANSWER that ends ask() with false. Routers repeat the first message, so it costs 0.1 to 1 s as a rule. The fix is sound: SendFrame() lets only handshake frames out without a key, and a THROWN_OUT that follows directly goes through lost(). Beside patches/stick.patch, which changes ask() too, it has to read as below. With 'expects' no wrong answer can set got, and the sentence 'sends us away' stays right.

**Proposed:**

```
ralink-air.cpp, class Stick, beside 'got': int expects = -1;                                          // the answer that ask() waits for
ask(): in place of 'got = -1;':
    got = -1, expects = answer;
in its loop: if (!speak(c, kind, bssid, body, n)) { expects = -1; return false; }
directly after the loop: expects = -1;
heard(), the two answers:
        } else if (f[0] == AUTH && ours && expects == AUTH && n >= HEAD + 6 && two(body + 2) == 2) {
            status = two(body + 4);
            got = AUTH;
        } else if (f[0] == ASSOC_ANSWER && ours && expects == ASSOC_ANSWER && n >= HEAD + 6) {
            status = two(body + 2);
            got = ASSOC_ANSWER;
            if (!status) joined = true, called = now();        // the first word of the handshake may follow at once
join(), in place of its last three lines:
    if (!ask(c.c, ASSOC, ASSOC_ANSWER, body, p - body)) {
        joined = tell = false;
        return false;
    }
    return joined;
```

### A busy mailbox ends the start, although only the lights and the antenna switch depend on it

**confirmed, minor**

**Ours:** ralink.cpp L127-129 command(): `if (!wait(H2M_MAILBOX, H2M_BUSY, false, 100, 0)) return;`, and wait() sets bad when the time is over.

**The original:** openbsd/if_run.c L3738 and L4661-4663: `(void)run_mcu_cmd(...)`. linux-ralink/rt2800lib.c L515-547: the command is just left out when the mailbox stays busy.

**On a real board:** The small processor needs time for each command. Five of them come close together, and 100 looks without a pause last only about 50 ms on the board (300 ms in QEMU, where each request takes 3 ms). If it is slower once, the start ends with 'waited in vain for 7010: ...', where both originals go on. The emulated mailbox is free at once.

**Second reader:** Confirmed. command() uses wait(), which sets bad after 100 reads without a pause. OpenBSD ignores the result for the LED commands; Linux leaves the command out. A small correction: for RFRESET in run_load_microcode() OpenBSD does return the error. That does no harm here, because load() then waits for MCU_READY itself. The real board has passed this place several times. The fix is right: read() gives ~0 when bad or gone, so the loop ends by itself.

**Proposed:**

```
ralink.cpp, command(), in place of the line with wait():
    for (int i = 0; read(H2M_MAILBOX) & H2M_BUSY; i++) {
        if (bad || gone || i == 100) return;                   // the lights and the antenna: Linux goes on without them, too
        if (i) let_others(1);
    }
```

### A chip that wakes up slowly gets 50 ms instead of 3 s, and the text then speaks of a wrong chip

**confirmed, minor**

**Ours:** ralink.cpp L349: `for (int i = 0; i < 100 && (!id || id == ~0u) && !gone && ago(began) < 3000; i++)`, L355: `the chip is no RT3070, but says %08x`

**The original:** linux-ralink/rt2800lib.c L549-564 rt2800_wait_csr_ready(): 100 times with msleep(1), 'Unstable hardware'.

**On a real board:** A request takes about 0.5 ms at 480 Mbit/s, so 100 looks are over after 50 ms (300 ms in QEMU). A stick plugged in later may not be ready by then. Monitor: 'the chip is no RT3070, but says 00000000', which makes a person buy another stick. In the emulator the number is there from the first moment.

**Second reader:** Confirmed: 100 reads without a pause, then the sentence about a wrong chip with 00000000. Linux waits 100 times with msleep(1). OpenBSD waits even less than we do (DELAY(10) = 10 us each), and the chip has already answered the whole enumeration with its 50 ms pause after SET_CONFIGURATION, so the case is rare. The misleading text is the better reason for the change. A pause of 5 ms would let a stick that fails at once write some hundred lines to the serial port in 3 s; 20 ms is enough.

**Proposed:**

```
ralink.cpp, start(), the loop:
    for (int i = 0; (!id || id == ~0u) && !gone && ago(began) < 3000; i++) {
        if (i) let_others(20);
        bad = false;
        id = read(ASIC_VER_ID);
    }
    if (!id || id == ~0u) {
        say("wifi stick: the chip does not wake up");
        return false;
    }
```

### An error at the receiving pipe is repeated for ever, without clearing a stall

**confirmed, minor**

**Ours:** ralink.cpp L596-607 came(): after an error only `listening = false`, and hear() L627 `if (ready) listen();`

**The original:** openbsd/if_run.c L2337: usbd_clear_endpoint_stall_async(sc->rxq.pipeh).

**On a real board:** If the endpoint stalls once, each new request fails at once. The stick is deaf, the beacons stop, and the monitor goes to 'Looking for the network' and stays there until the stick is pulled out. The emulated stick never stalls.

**Second reader:** Confirmed. came() drops the reason, hear() asks again, and nobody sends CLEAR_FEATURE(ENDPOINT_HALT). OpenBSD calls usbd_clear_endpoint_stall_async(). The proposed fix restarts the chip but leaves the stall in place, as its author says. Circle has the missing step already as a pattern (CUSBEndpoint::Recover(), for interrupt endpoints only). Done in start(), the restart really helps. ResetPID() is allowed for bulk. There is no sign that a real RT3070 stalls here.

**Proposed:**

```
ralink.h, private: volatile unsigned failed = 0;                              // so many times in a row nothing could be heard
ralink.cpp, came(), after 'const bool ok = r->GetStatus();':
    c->failed = ok ? 0 : c->failed + 1;
    if (c->failed > 50) c->bad = true;                         // watch() starts it again
ralink.cpp, start(), directly before 'listen();':
    if (failed && !listening) {                                // the pipe may be stalled
        GetHost()->ControlMessage(GetEndpoint0(), REQUEST_OUT | REQUEST_TO_ENDPOINT, CLEAR_FEATURE, ENDPOINT_HALT, from->GetNumber() | 0x80, 0, 0);
        from->ResetPID();
        failed = 0;
    }
```

### Frames with the padding of the chip lose their last two bytes

**confirmed, minor**

**Ours:** ralink-air.cpp L506 `if (flags & ralink::RX_L2PAD) head += 2;` and L515 `n -= head + 6;`

**The original:** linux-ralink/rt2800usb.c L481-577: the length in the RXWI does not contain the L2 pad.

**On a real board:** Only data frames with a QoS header of 26 bytes get this pad. We announce no WMM, so an ordinary router sends none. If one does, each packet from it lacks its last two bytes and is thrown away by IP. The emulator never sets RX_L2PAD.

**Second reader:** Confirmed. OpenBSD moves the header forward by 2 and then copies len bytes from there, so len does not contain the pad. Ours moves head by 2 and leaves n, so the last two bytes are missing. It needs a QoS header of 26 bytes. We ask for no WMM, so an ordinary router sends none. The fix reads at most 2 bytes further, within the transfer.

**Proposed:**

```
ralink-air.cpp, heard(): if (flags & ralink::RX_L2PAD) head += 2, n += 2;           // the length does not count them
```

### The filter calibration stops at once when the stopband reads louder than the passband

**confirmed, minor**

**Ours:** ralink.cpp L293: `if ((u8)(pass - bbp(55)) > TARGET) {`

**The original:** linux-ralink/rt2800lib.c L7318-7381 rt2800_init_rx_filter(): the difference is a signed int, and a negative one goes on. openbsd/if_run.c L4168 compares in uint8_t, as ours does.

**On a real board:** Noise can make the first stopband value one higher than the passband. As u8 the difference is 255, the loop ends at its first step, and the receive filter stays narrow: the stick hears worse. The emulated filter is ideal and never gives that.

**Second reader:** Confirmed. Linux compares (passband - stopband) as int and goes on when it is negative; ours and OpenBSD's compare as u8, so -1 becomes 255 and ends the loop at the first step. Then value stays FIRST (0x07) and the filter is narrow. OpenBSD has run like this for years. The fix changes nothing else.

**Proposed:**

```
ralink.cpp, filter(): if ((int)pass - (int)bbp(55) > TARGET) {
```

### Added by the second reader: How long the stick waits before it sends (EDCA_AC0_CFG, 0x1300) is never written: we rely on whatever the chip has there after its reset

**possible, minor**

**Ours:** ralink-reg.h, def_mac[]: WMM_AIFSN_CFG, WMM_CWMIN_CFG and WMM_CWMAX_CFG (0x0214 to 0x021c) are there, 0x1300 to 0x130c are not. A search for 'EDCA' and '0x1300' in our driver finds only TX_QSEL_EDCA. ralink.cpp L532 sends each frame with TX_TXOP_BACKOFF.

**The original:** openbsd/if_run.c L1871-1883 run_updateedca_cb(): 'run_write(sc, RT2860_EDCA_AC_CFG(aci), ac_ecwmax << 16 | ac_ecwmin << 12 | ac_aifsn << 8 | ac_txoplimit)', under the comment 'update MAC TX configuration registers', separately from the 'SCH/DMA registers'. linux-ralink/rt2800lib.c L12228-12235 rt2800_conf_tx(): writes EDCA_AC0_CFG for each queue as well.

**On a real board:** 1. start() resets the MAC and writes the WMM_* registers, which belong to the DMA, but not those of the MAC that decide how long a frame waits and how the wait grows after a collision. 2. The chip then uses its own default, which is in none of our files. If that is a sensible one, nothing happens. If the window is very small, the stick sends into other people's frames and its repeats collide again. In a flat with 20 networks frames get lost, while in a quiet room all is well. 3. The emulator has no other senders and does not look at the register. The real joins on 28 Dec show that the default is not useless. To decide it, log read(0x1300) once after the MAC reset: 0x000a43xx or 0x000a42xx is fine.

**Proposed:**

```
ralink-reg.h, at the end of def_mac[]:
    { 0x1300, 0x000a4300 }, { 0x1304, 0x000a4300 }, { 0x1308, 0x000a4300 }, { 0x130c, 0x000a4300 },         // EDCA_AC_CFG: waits 3 slots and 0 to 15 more, up to 1023 after collisions
```
