import type { ReactNode } from "react";
import { type Both, T } from "./language";

/** One, two, three: what to do, in this order. */
export function Steps({ steps }: { steps: readonly { name: Both; with: string; text: Both }[] }) {
  return (
    <ol className="grid gap-12 md:grid-cols-3 md:gap-9">
      {steps.map((s, i) => (
        <li key={i} className="grid content-start gap-3">
          <span className="text-[7.5rem] leading-none font-bold text-primary" aria-hidden="true">{i + 1}</span>
          <h3 className="text-2xl leading-snug"><T of={s.name} /></h3>
          <p className="font-mono text-primary">{s.with}</p>
          <p className="text-lg opacity-90"><T of={s.text} /></p>
        </li>
      ))}
    </ol>
  );
}

/** Things beside each other that belong together, each with a sign of its own. */
export function Columns({ items }: { items: readonly { sign: string; text: Both }[] }) {
  return (
    <ul className="grid border-t-2 border-base-300 sm:grid-cols-2 lg:grid-cols-4">
      {items.map(c => (
        <li key={c.sign} className="flex gap-6 py-5 pr-6 sm:grid sm:content-start sm:gap-2 sm:py-7">
          <span className="w-10 flex-none font-mono text-5xl leading-none text-primary">{c.sign}</span>
          <p className="text-lg"><T of={c.text} /></p>
        </li>
      ))}
    </ul>
  );
}

/** Moments between power on and ready. On a wide screen their distances are true to scale; `columns` says how wide each one is. */
export function Timeline({ moments, columns }: { moments: readonly { at: string; text: Both }[]; columns: string }) {
  return (
    <ol className={`grid border-l-4 border-accent pl-5 md:border-l-0 md:pl-0 ${columns}`}>
      {moments.map((m, i) => (
        <li key={m.at} className={`relative py-2.5 md:pt-9 ${i === moments.length - 1 ? "md:text-right" : ""}`}>
          <span className="absolute hidden h-3 bg-accent md:inset-x-0 md:top-3 md:block" aria-hidden="true" />
          <span className={`absolute top-[1.4rem] -left-[1.6rem] size-3 bg-base-content md:top-0.5 md:h-8 md:w-1 ${i === moments.length - 1 ? "md:right-0 md:left-auto" : "md:left-0"}`} aria-hidden="true" />
          <b className="mr-2 font-mono font-normal">{m.at}</b><span className="md:block"><T of={m.text} /></span>
        </li>
      ))}
    </ol>
  );
}

/** Two things side by side: only what is different. */
export function Compare({ names, rows }: { names: readonly [string, string]; rows: readonly { what: Both; a: Both; b: Both }[] }) {
  return (
    <table className="table table-fixed rounded-none border-y-2 border-base-content text-[1.0625rem] leading-relaxed">
      <thead className="whitespace-normal text-base-content">
        <tr className="border-b-2 border-base-content text-[1.0625rem]"><td className="w-[27%] px-0 sm:w-1/3" /><th scope="col" className="align-bottom font-bold">{names[0]}</th><th scope="col" className="align-bottom font-bold">{names[1]}</th></tr>
      </thead>
      <tbody>
        {rows.map((r, i) => (
          <tr key={i} className="border-base-300 align-top"><th scope="row" className="px-0 font-normal opacity-80"><T of={r.what} /></th><td><T of={r.a} /></td><td><T of={r.b} /></td></tr>
        ))}
      </tbody>
    </table>
  );
}

/** Commands to copy, with a sign in front that is not copied. */
export function Commands({ lines }: { lines: readonly string[] }) {
  return (
    <div className="mockup-code w-full rounded-box bg-base-content text-base-100" tabIndex={0} role="region" aria-label="Commands">
      {lines.map(l => <pre key={l} data-prefix="$"><code>{l}</code></pre>)}
    </div>
  );
}

export function Notes({ notes }: { notes: readonly Both[] }) {
  return <ul className="grid gap-x-12 gap-y-4 md:grid-cols-2">{notes.map((n, i) => <li key={i} className="border-t-2 border-base-300 pt-4 text-lg"><T of={n} /></li>)}</ul>;
}

export function Footer({ links, children }: { links: readonly { to: string; name: ReactNode }[]; children: ReactNode }) {
  return (
    <footer data-theme="night" className="bg-base-100 text-base-content">
      <div className="mx-auto grid w-full max-w-7xl gap-5 px-5 py-12 sm:px-10 lg:px-16">
        <ul className="flex flex-wrap gap-x-7 gap-y-2">{links.map(l => <li key={l.to}><a className="link py-1.5 font-semibold text-primary" href={l.to}>{l.name}</a></li>)}</ul>
        <div className="max-w-3xl opacity-85">{children}</div>
      </div>
    </footer>
  );
}
