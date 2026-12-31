import { expect, test } from "bun:test";
import { readdirSync, readFileSync } from "node:fs";
import { renderToStaticMarkup } from "react-dom/server";
import * as kit from "../kit";
import { menu, REPO } from "../page/words";

const root = new URL("..", import.meta.url).pathname;
const page = readFileSync(`${root}dist/index.html`, "utf-8");                // the build comes first
const body = page.slice(page.indexOf("<body>")).replace(/="data:[^"]*"/g, '=""');
const all = (pattern: RegExp, text = body) => [...text.matchAll(pattern)].map(m => m[1] ?? "");
const sha = (text: string) => new Bun.CryptoHasher("sha256").update(text).digest("base64");

test("the kit exports what a page may use, and nothing else", () => {
  expect(Object.keys(kit).sort()).toEqual(["Band", "ButtonLink", "Columns", "Commands", "Compare", "Document", "Footer", "Header", "Heading", "Keep", "LanguageButton",
    "MenuDrop", "MenuRow", "Notes", "Screen", "SdCard", "Steps", "T", "Timeline"]);
});

test("the row and the small menu lead to the same places", () => {
  const places = (menu_: string) => all(/href="([^"]*)"/g, menu_);
  const row = places(renderToStaticMarkup(<kit.MenuRow entries={menu} />)), drop = places(renderToStaticMarkup(<kit.MenuDrop entries={menu} />));
  expect(row).toEqual(menu.map(m => m.to));
  expect(drop).toEqual(row);
});

test("every text is there in Thai and in English, and none is empty", () => {
  expect(all(/(data-only="th")/g).length).toBeGreaterThan(40);
  expect(all(/(data-only="th")/g).length).toBe(all(/(data-only="en")/g).length);
  expect(body).not.toMatch(/data-only="(th|en)" lang="(th|en)"><\/span>/);
});

test("links inside the page have a goal, and the others go to our own places", () => {
  const links = all(/<a [^>]*href="([^"]*)"/g), ids = new Set(all(/ id="([^"]*)"/g));
  for (const l of links.filter(l => l.startsWith("#"))) expect(ids).toContain(l.slice(1));
  for (const l of links.filter(l => !l.startsWith("#") && l !== "./")) expect(l.startsWith(REPO) || l.startsWith("https://soul-brews-studio.github.io/flow-os-wasm/")).toBe(true);
});

test("the page is one file: it loads nothing, and the browser would refuse to", () => {
  expect(page).not.toMatch(/<(link rel="stylesheet"|script [^>]*src|iframe|object|embed)/);
  for (const src of all(/<img[^>]* src="([^"]*)"/g, page)) expect(src).toStartWith("data:image/webp;base64,");
  expect(page).not.toMatch(/ on[a-z]+=| style="/);
  const policy = all(/http-equiv="Content-Security-Policy" content="([^"]*)"/gi, page)[0]!.replaceAll("&#x27;", "'");
  expect(policy).toStartWith("default-src 'none'");
  for (const part of ["style", "script"]) for (const text of all(new RegExp(`<${part}>([^]*?)</${part}>`, "g"), page)) expect(policy).toContain(`'sha256-${sha(text)}'`);
});

test("one h1, and a word for every picture that says something", () => {
  expect(all(/<(h1)[ >]/g)).toHaveLength(1);
  expect(all(/<img[^>]* alt="([^"]+)"/g)).toHaveLength(5);                    // the sixth is the same orb with flames, over the first
});

test("no file of ours is longer than 250 lines", () => {
  for (const folder of ["kit", "page", "test"]) for (const f of readdirSync(root + folder)) if (/\.(tsx?|css)$/.test(f)) expect(readFileSync(`${root}${folder}/${f}`, "utf-8").split("\n").length).toBeLessThanOrEqual(250);
});
