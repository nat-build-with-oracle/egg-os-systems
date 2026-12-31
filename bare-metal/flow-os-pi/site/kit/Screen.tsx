import type { ReactNode } from "react";
import { type Both, T } from "./language";

export type Picture = { src: string; width: number; height: number; alt: string };

/** What a monitor showed, and one line about it. */
export function Screen({ picture, children, className = "" }: { picture: Picture; children: Both; className?: string }) {
  return (
    <figure className={className}>
      <img {...picture} className="h-auto w-full rounded-box" decoding="async" />
      <figcaption className="mt-3"><T of={children} /></figcaption>
    </figure>
  );
}

/** An SD card. Its label has two pictures from the same place: the second one comes and goes over the first. */
export function SdCard({ calm, bright, children }: { calm: Picture; bright: Picture; children: ReactNode }) {
  return (
    <figure className="relative mx-auto aspect-[52/64] w-full max-w-[32.5rem]">
      <svg viewBox="0 0 520 640" className="absolute inset-0 size-full" aria-hidden="true">
        <path className="fill-base-content" d="M28 0H378c8 0 15 3 21 9l112 112c6 6 9 13 9 21v470c0 16-12 28-28 28H28c-16 0-28-12-28-28V28C0 12 12 0 28 0z" />
        <path className="fill-base-100" d="M50 32h30v92H50zM100 32h30v92h-30zM150 32h30v92h-30zM200 32h30v92h-30zM250 32h30v92h-30zM300 32h30v92h-30zM350 32h24v92h-24z" />
      </svg>
      <div className="absolute inset-x-[6%] top-[27%] bottom-[6%] flex flex-col justify-between">
        <div className="relative overflow-hidden rounded-md">
          <img {...calm} className="h-auto w-full" />
          <img {...bright} alt="" className="absolute inset-0 size-full animate-glow motion-reduce:animate-none" />
        </div>
        <figcaption className="font-mono text-base-100">{children}</figcaption>
      </div>
    </figure>
  );
}
