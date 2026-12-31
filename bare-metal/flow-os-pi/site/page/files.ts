import { readFileSync } from "node:fs";
import type { Picture } from "../kit";

/** A file next to this folder, as a part of the page itself */
export const inside = (path: string, type: string) => `data:${type};base64,${readFileSync(new URL(`../${path}`, import.meta.url)).toString("base64")}`;

const picture = (name: string, width: number, alt: string): Picture => ({ src: inside(`pictures/${name}.webp`, "image/webp"), width, height: (width * 9) / 16, alt });

export const pictures = {
  calm: picture("porthole", 960, "The orb on the screen of the Pi: a round blue window with a golden ring"),
  flames: picture("flames", 960, "The same orb with flames around its ring"),
  speaking: picture("speaking", 1280, "The orb while somebody speaks, and under it two lines of Thai that the Pi has written down"),
  voice: picture("voice", 800, "The other look: a smaller orb with a soft glow"),
  shell: picture("shell", 960, "The shell on the screen, with the list of its commands"),
  panic: picture("panic", 960, "A screen in dark purple with the last lines of the log"),
};
