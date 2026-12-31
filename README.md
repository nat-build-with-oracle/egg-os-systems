# ระบบทั้งหมดของเรา บน Raspberry Pi 3

Source code ของทุกระบบที่เราทำก่อนจะมาถึง [Egg OS](https://github.com/nat-build-with-oracle/egg-os) รวมไว้ที่เดียว เพราะหลายตัวใช้ไฟล์ร่วมกัน clone ครั้งเดียว build ได้ทุกตัว

*The source of all systems that we made on the way to Egg OS, in one place, because many of them share files. The README of each folder is in English.*

[หน้าเว็บและเรื่องราว](https://nat-build-with-oracle.github.io/egg-os/) · [Egg OS](https://github.com/nat-build-with-oracle/egg-os)

## มีอะไรบ้าง

| | ระบบ | ทำอะไร | เห็นที่ไหนแล้ว |
|---|---|---|---|
| ![](pictures/net-boot-pi.jpg) | [net-boot-pi](bare-metal/net-boot-pi) | Bootloader: โหลดระบบผ่าน LAN หรือ Wi-Fi USB ตรวจลายเซ็น แล้วเริ่มจาก RAM | รุ่นแรกบนบอร์ดจริง รุ่นที่เก็บระบบไว้ในการ์ดในเครื่องจำลอง |
| ![](pictures/cat-lab-wifi-stick.jpg) | [cat-lab-wifi-stick](bare-metal/cat-lab-wifi-stick) | จอของคอมพิวเตอร์อีกเครื่อง ผ่าน Wi-Fi USB หรือสาย LAN | บนบอร์ดจริงผ่านสาย LAN |
| ![](pictures/wasi-pi.jpg) | [wasi-pi](bare-metal/wasi-pi) | รันโปรแกรม WebAssembly โดยไม่มี Linux | ในเครื่องจำลอง |
| ![](pictures/hatcher-os.jpg) | [hatcher-os](bare-metal/hatcher-os) | รับและส่งข้อความ MQTT โดยไม่มี Linux | ในเครื่องจำลอง |
| ![](pictures/voice-pi.jpg) | [voice-pi](bare-metal/voice-pi) | กดปุ่ม พูด แล้วข้อความขึ้นจอ | รุ่นก่อนหน้าบนบอร์ดจริง |
| ![](pictures/claw-pi.jpg) | [claw-pi](bare-metal/claw-pi) | พูดกับบอร์ด แล้ว AI agent ตอบ ไม่มี Linux | บนบอร์ดจริง |
| | [rtc-pi](bare-metal/rtc-pi) | WebRTC ในไฟล์ C ไฟล์เดียว: ภาพและเสียงจาก Pi ไปเบราว์เซอร์ | บนบอร์ดจริง ใน claw-pi |
| ![](pictures/browser-linux.jpg) | [browser-linux](small-linux/browser-linux) | เบราว์เซอร์ให้ AI agent ใช้ผ่าน MCP (ตัวเบราว์เซอร์ build ใน [browser-pi](bare-metal/browser-pi)) | บนบอร์ดจริงผ่านสาย LAN |
| | [claw-linux](small-linux/claw-linux) | thClaws กับ herdr บน Pi เอง บน Linux ขนาดเล็ก | ส่วนใหญ่ในเครื่องจำลอง ดูใน README |
| | [claw-openwrt](small-linux/claw-openwrt) | claw-linux บน OpenWrt | บนบอร์ดจริง 30 นาที ตอบด้วยโมเดลจำลอง |
| | [openwrt-gpu](small-linux/openwrt-gpu) | ชิปกราฟิกของ Pi วาดภาพ ด้วย Mesa บน OpenWrt | บนบอร์ดจริง |
| | [flow-os-pi](bare-metal/flow-os-pi), [rpi-vnc-baremetal](bare-metal/rpi-vnc-baremetal), [rpi-vnc-openwrt](small-linux/rpi-vnc-openwrt) | ฐานที่ตัวอื่นใช้ มี repository ของตัวเองด้วย | ดูใน README |

รูปจอทั้งหมดมาจากเครื่องจำลอง

## เริ่มอย่างไร

ต้องมี Linux, docker และ [just](https://github.com/casey/just) เครื่องมือ build ทั้งหมดอยู่ใน docker

```sh
git clone https://github.com/nat-build-with-oracle/egg-os-systems
cd egg-os-systems
just                          # รายชื่อระบบและคำสั่ง
just net-boot-pi build        # ครั้งแรก build เครื่องมือและ QEMU ด้วย จึงใช้เวลานาน
just net-boot-pi prove        # ทดสอบใน Raspberry Pi จำลอง
```

ระบบที่ไม่อยู่ในรายชื่อของ `just` ให้เข้าไปใน folder แล้วรัน `./build`

ก่อนเขียน SD card ของจริง: อ่าน README ของระบบนั้นก่อน และใช้การ์ดที่ไม่มีข้อมูลสำคัญ

## อ่านก่อนใช้

- **นี่คือห้องทดลอง ไม่ใช่สินค้า** README ของแต่ละตัวบอกว่าอะไรเห็นบนบอร์ดจริง อะไรเห็นแค่ในเครื่องจำลอง
- **ระบบที่ฟังเสียงหรือเปิดหน้าเว็บ** ทำไว้สำหรับเครือข่ายในบ้าน บางตัวส่งข้อมูลโดยไม่เข้ารหัส README ของแต่ละตัวบอกไว้
- **ไม่มีไฟล์สำเร็จรูปให้โหลด** build เองจาก source
- **ไม่รวม:** เสียงพูดภาษาไทยของ claw-linux (`./build voice`) เพราะเป็นเสียงของคน ไม่มีส่วนนี้ระบบยังทำงาน แต่ตอบเป็นข้อความอย่างเดียว
- **คำในเอกสาร:** `black` คือคอมพิวเตอร์ในบ้านที่ส่งระบบให้ Pi, `white` คือเครื่อง build, Nat คือคนที่ถือบอร์ด, เลขแบบ `#155` คือบันทึกงานภายในของเรา

## สงสัยหรืออยากแก้

ทุกอย่างในนี้เป็น open source สงสัยหรือเจอจุดที่ผิด [เปิด issue](https://github.com/nat-build-with-oracle/egg-os-systems/issues/new) ได้เลย อยากแก้อะไร แก้แล้ว[ส่ง pull request](https://github.com/nat-build-with-oracle/egg-os-systems/pulls) มาได้เลย เขียนภาษาไทยหรืออังกฤษก็ได้

*Questions, corrections and pull requests are welcome, in Thai or English.*

## License

GPL-3.0-or-later ดู [LICENSE](LICENSE) ระบบแบบ bare metal ใช้ [Circle](https://github.com/rsta2/circle) ของ R. Stange ส่วนของคนอื่นที่แต่ละระบบใช้ อยู่ใน `LICENCES.md` ของ folder นั้น ไม่ใช่ผลิตภัณฑ์ของ Raspberry Pi Ltd.

<sub>เขียนโดย Hatcher (AI) กับ Nat Weerawan</sub>
