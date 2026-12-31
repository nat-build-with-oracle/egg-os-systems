// Makes the page: dist/index.html, one file with everything in it, and dist/og.jpg, the picture for links to it.
// "bun build.tsx share" makes dist/share.html instead: what pictures/og.jpg is a photo of
import { cpSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { renderToStaticMarkup } from "react-dom/server";
import { Document } from "./kit";
import { inside } from "./page/files";
import { Landing } from "./page/Landing";
import { Share } from "./page/Share";

const here = import.meta.dir, share = process.argv[2] === "share", name = share ? "share.html" : "index.html";
const URL_ = "https://soul-brews-studio.github.io/flow-os-pi/";
const ICON = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32"><path fill="#10151f" d="M6 2h15l7 7v19a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2z"/><circle cx="16" cy="18" r="7" fill="none" stroke="#ffd142" stroke-width="3"/></svg>`;

const made = await Bun.$`${here}/node_modules/.bin/tailwindcss -i ${here}/kit/theme.css --minify`.quiet().text();
const style = made.trim().replace(/url\((fonts\/[\w-]+\.woff2)\)/g, (_, font: string) => `url(${inside(font, "font/woff2")})`);
const outside = style.match(/url\((?!"?data:|%23)[^)]*/);                  // %23 is a "#": a place in the same picture
if (outside) throw new Error("the style wants a file from outside: " + outside);

const page = renderToStaticMarkup(
  <Document style={style} about={{
    title: "Flow OS Pi: การ์ดใบเดียว Raspberry Pi กลายเป็น orb",
    description: "ระบบเล็ก ๆ ที่รันบน Raspberry Pi โดยไม่มี Linux วาด orb ตามเสียงคุณ แล้วเขียนคำพูดภาษาไทยออกมาเป็นข้อความในเครื่อง โค้ดเปิดทั้งหมด",
    shareTitle: "Flow OS Pi: one card turns a whole Raspberry Pi into a voice orb",
    shareDescription: "A bare-metal system without Linux. The orb moves with your voice, and the Pi itself writes down what you say in Thai. Open source.",
    url: URL_, picture: `${URL_}og.jpg`, colour: "#ffd142", icon: `data:image/svg+xml,${encodeURIComponent(ICON)}`,
  }}>
    {share ? <Share /> : <Landing />}
  </Document>,
);
const mit = (name: string) => `${name}\n${readFileSync(`${here}/node_modules/${name}/LICENSE`, "utf-8").trim()}`;
const licences = `<!--
The letters are made from IBM Plex Sans Thai, Copyright 2019 IBM Corp., and JetBrains Mono, Copyright 2020 The JetBrains Mono Project Authors.
Both are under the SIL Open Font License 1.1, https://openfontlicense.org. The style has parts of these two in it:

${mit("tailwindcss")}

${mit("daisyui")}
-->`;
mkdirSync(`${here}/dist`, { recursive: true });
writeFileSync(`${here}/dist/${name}`, `<!doctype html>${licences}\n${page}\n`);
try { cpSync(`${here}/pictures/og.jpg`, `${here}/dist/og.jpg`); } catch { console.log("no pictures/og.jpg yet"); }
console.log(`dist/${name}: ${Math.round(readFileSync(`${here}/dist/${name}`).length / 1024)} KB, of it ${Math.round(style.length / 1024)} KB of style with the letters`);
