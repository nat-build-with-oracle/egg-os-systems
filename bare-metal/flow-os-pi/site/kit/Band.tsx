import type { ReactNode } from "react";
import { type Both, T } from "./language";

export type Tone = "card" | "paper" | "night";

/** A part of the page over the whole width. Its tone is a daisyUI theme. */
export function Band({ tone, id, children, className = "" }: { tone: Tone; id?: string; children: ReactNode; className?: string }) {
  return (
    <section id={id} data-theme={tone} className="scroll-mt-4 bg-base-100 text-base-content">
      <div className={`mx-auto w-full max-w-7xl px-5 py-14 sm:px-10 lg:px-16 lg:py-20 ${className}`}>{children}</div>
    </section>
  );
}

export function Heading({ of, more }: { of: Both; more?: Both }) {
  return (
    <div className="mb-8 max-w-3xl lg:mb-10">
      <h2 className="text-3xl leading-snug lg:text-[2.6rem] lg:leading-tight"><T of={of} /></h2>
      {more && <p className="mt-3 text-lg opacity-85"><T of={more} /></p>}
    </div>
  );
}

export function ButtonLink({ to, first = false, children }: { to: string; first?: boolean; children: ReactNode }) {
  return <a href={to} className={`btn h-14 px-7 text-lg font-semibold ${first ? "btn-primary" : "btn-outline"}`}>{children}</a>;
}
