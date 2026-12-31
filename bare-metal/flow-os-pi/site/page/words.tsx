import type { ReactNode } from "react";
import { type Both, Keep, type MenuEntry } from "../kit";

export const REPO = "https://github.com/Soul-Brews-Studio/flow-os-pi";
export const WEB = "https://soul-brews-studio.github.io/flow-os-wasm/";
export const file = (name: string) => `${REPO}/blob/main/${name}`;

const c = (text: ReactNode) => <code className="font-mono text-[.95em]">{text}</code>;
const a = (to: string, text: ReactNode) => <a className="link" href={to}>{text}</a>;

export const menu: readonly MenuEntry[] = [
  { to: "#card", name: ["เขียนการ์ด", "Write the card"] },
  { to: "#inside", name: ["ข้างใน", "What is inside"] },
  { to: "#try", name: ["ลองก่อน", "Try it"] },
  { to: REPO, name: ["GitHub", "GitHub"] },
];

export const hero = {
  title: ["การ์ดใบเดียว Pi ทั้งเครื่องกลายเป็น orb", "One card turns a whole Pi into an orb"] as Both,
  lead: [
    "เสียบการ์ด เสียบไมค์ แล้วพูด orb ขยับตามเสียงคุณ แล้วเขียนที่พูดออกมาเป็นภาษาไทย ไม่มี Linux ไม่ต้องต่อเน็ต",
    "Put it into a Raspberry Pi, plug in a microphone, and speak. The orb moves with your voice, and the Pi writes down what you say in Thai. No Linux, no network.",
  ] as Both,
  code: ["เอาโค้ดไป build", "Get the code"] as Both,
  web: ["ลองในเบราว์เซอร์", "Try it in the browser"] as Both,
};

export const steps: { name: Both; with: string; text: Both }[] = [
  {
    name: ["build จาก source", "Build it from the source"], with: "just build",
    text: [<>ดึงโมเดลถอดเสียงมาก่อน ด้วย {c("tools/ears/get.sh ready")} แล้ว build จะได้ {c("flow-os-pi.img")} ขนาด 256 MB</>, <>First fetch the speech model with {c("tools/ears/get.sh ready")}. The build then gives you {c("flow-os-pi.img")}, 256 MB.</>],
  },
  {
    name: ["เขียนลง SD card", "Write it to an SD card"], with: "Raspberry Pi Imager",
    text: ["เลือกเป็น custom image พอถามเรื่อง settings ให้ตอบ no การ์ดใบเดียวกัน boot ได้ทั้ง Pi 4 กับ Pi 3 A+", "Choose it as a custom image, and say no to the settings it offers. The same card starts a Pi 4 and a Pi 3 A+."],
  },
  {
    name: ["เสียบไมค์ แล้วพูด", "Plug in a microphone, and speak"], with: "USB / ReSpeaker HAT",
    text: ["พูดจบประโยค รอไม่กี่วินาที ข้อความก็ขึ้นจอ", "Some seconds after the end of a sentence, its text is on the screen."],
  },
];

export const first = {
  title: [<>ยังไม่มีใครลองกับ<Keep>บอร์ดจริง</Keep> <Keep>คุณเป็นคนแรกได้</Keep></>, "Nobody has tried it on a real board yet. You could be the first."] as Both,
  text: [
    "ตอนนี้รันแค่ใน emulator (QEMU) เปิดครั้งแรกต้องดูอะไรก่อนหลัง แล้วสัญญาณแต่ละอย่างแปลว่าอะไร เขียนเรียงไว้ให้แล้ว",
    "So far it has only run in an emulator (QEMU). What to look at when you switch it on, in which order, and what each sign means, is written down.",
  ] as Both,
  button: [<>อ่าน FIRST-BOOT.md</>, <>Read FIRST-BOOT.md</>] as Both,
};

export const screens = {
  title: [<><Keep>หน้าจอของมันเอง</Keep> <Keep>ไม่ได้แต่งภาพ</Keep></>, "Its own screen, nothing retouched"] as Both,
  speaking: ["พูดจบ ข้อความก็ขึ้นจอ โมเดลถอดเสียงอยู่ใน SD card", "You finish a sentence, and its text appears. The speech model is on the SD card."] as Both,
  voice: [<>กด {c("V")} เปลี่ยนหน้าตา</>, <>{c("V")} shows the other look</>] as Both,
  shell: [<>กด {c("F1")} เปิด shell ของมันเอง</>, <>{c("F1")} opens its own shell</>] as Both,
  panic: ["ถ้าพัง log บรรทัดท้าย ๆ จะค้างบนจอให้อ่าน", "If it breaks, the last lines of its log stay on the screen"] as Both,
};

export const inside = {
  title: [<>เปิดไฟแล้ว <Keep>2 วินาที</Keep> <Keep>ก็พร้อมฟัง</Keep></>, "Two seconds after power on, it listens"] as Both,
  note: ["วัดใน emulator บอร์ดจริงมี firmware ของ Pi เองมาก่อนอีกหลายวินาที", "Measured in the emulator. On a real board the Pi's own firmware comes first and takes some seconds more."] as Both,
  moments: [
    { at: "0 s", text: ["ไฟเข้า", "Power on"] as Both },
    { at: "0.3 s", text: ["โค้ดของเราเริ่ม", "Our code begins"] as Both },
    { at: "0.7 s", text: ["ภาพแรกขึ้นจอ", "The first picture"] as Both },
    { at: "2.0 s", text: ["ไมค์กับเน็ตใช้ได้", "Microphone and network work"] as Both },
  ],
  cores: ["สี่ core แบ่งงานกันเอง GPU ไม่ได้ช่วยเลย", "Four cores share the work. The GPU does nothing."] as Both,
  jobs: [
    { sign: "0", text: ["USB เน็ต SD card shell แล้วก็งานที่เหลือทั้งหมด", "USB, network, SD card, shell, and everything else"] as Both },
    { sign: "1", text: ["ฟังเสียง แล้วคุมจังหวะภาพ", "Listens to the sound, and leads the picture"] as Both },
    { sign: "2", text: ["วาด orb", "Draws the orb"] as Both },
    { sign: "3", text: ["วาด orb ด้วย พอมีคนพูดก็ไปถอดเสียงเป็นข้อความ", "Draws it, too. When somebody has spoken, it writes that down instead"] as Both },
  ],
};

export const boards = {
  title: ["สองบอร์ด ต่างกันตรงไหน", "Two boards, and what is different"] as Both,
  names: ["Raspberry Pi 4 Model B", "Raspberry Pi 3 Model A+"] as const,
  rows: [
    { what: ["เน็ต", "Network"], a: ["สาย LAN กับ Wi-Fi 2.4 GHz", "Cable and Wi-Fi, 2.4 GHz"], b: ["Wi-Fi 2.4 GHz", "Wi-Fi, 2.4 GHz"] },
    { what: ["ช่อง USB", "USB sockets"], a: ["4 ช่อง", "Four"], b: ["1 ช่อง ถ้าจะใช้ไมค์กับคีย์บอร์ดพร้อมกัน ต่อ hub", "One. For a microphone and a keyboard together, take a hub"] },
    { what: ["จอ", "Monitor"], a: ["micro HDMI ช่องที่ติดกับช่องไฟ", "micro HDMI, the socket next to the power"], b: ["HDMI", "HDMI"] },
    { what: ["ภาพ", "Picture"], a: ["ละเอียดกว่า", "Finer"], b: ["น่าจะหยาบกว่า เพราะ CPU ช้ากว่า", "Probably coarser, its processor is slower"] },
  ] as { what: Both; a: Both; b: Both }[],
};

export const tryIt = {
  title: ["ยังไม่มี Pi ก็ลองได้", "No Pi at hand?"] as Both,
  web: ["โค้ด C ชุดเดียวกัน รันอยู่ในเบราว์เซอร์ เปิดหน้าเว็บแล้วพูดได้เลย", "The same C code runs in your browser. Open the page, and speak."] as Both,
  linux: [<>หรือเปิด Pi 4 ทั้งเครื่องใน QEMU พร้อมจอ ไมค์ แล้วก็สาย LAN ครั้งแรกนานหน่อย เพราะต้อง build QEMU ด้วย ต้องมี Linux บน <Keep>x86-64</Keep> กับ docker</>, <>Or start a whole Pi 4 in QEMU, with a screen, a microphone and a network cable. The first build takes a while, because it also makes QEMU. You need Linux on <Keep>x86-64</Keep>, and docker.</>] as Both,
  lines: [`git clone ${REPO}`, "cd flow-os-pi", "tools/ears/get.sh ready", "just build", "just up", "just say test/moon.wav"],
};

export const notes: Both[] = [
  ["ถอดเสียงได้แค่ภาษาไทย", "It writes down Thai, and no other language."],
  [<>ไม่มี image สำเร็จรูปให้โหลด ต้อง build เอง เหตุผลอยู่ใน {a(file("LICENCES.md"), "LICENCES.md")}</>, <>There is no finished image to download. You build it yourself, and {a(file("LICENCES.md"), "LICENCES.md")} says why.</>],
  ["emulator ใน repo ไม่มีชิป Wi-Fi จำลอง จะลอง Wi-Fi ต้องใช้บอร์ดจริง", "The emulator in the repository has no Wi-Fi chip. To try Wi-Fi, you need a real board."],
  [<>เสียงกับข้อความอยู่ในเครื่อง ไม่ส่งไปไหน จนกว่าคุณจะเขียนที่อยู่คอมพิวเตอร์ลงใน {c("flow.txt")}</>, <>Sound and text stay in the Pi, until you write the address of a computer into {c("flow.txt")}.</>],
];
export const notesTitle: Both = ["รู้ไว้ก่อน", "Good to know"];

export const foot = {
  licence: ["GPL-3.0-or-later สร้างบน Circle ซึ่งเป็น library C++ สำหรับ Raspberry Pi ที่ไม่มีระบบปฏิบัติการ", "GPL-3.0-or-later. Built on Circle, a C++ library for a Raspberry Pi without an operating system."] as Both,
  not: ["ไม่ใช่ผลิตภัณฑ์ของ Raspberry Pi Ltd, Samson Technologies หรือ Seeed Studio", "Not a product of Raspberry Pi Ltd, Samson Technologies or Seeed Studio."] as Both,
};
