import { type Both, LanguageButton, T } from "./language";

export type MenuEntry = { to: string; name: Both };

/** One list of links, two ways to show it: a row, and on a phone a small menu that needs no script to open. */
export function MenuRow({ entries }: { entries: readonly MenuEntry[] }) {
  return (
    <ul className="hidden items-center md:flex" data-menu="row">
      {entries.map(e => <li key={e.to}><a className="btn btn-ghost btn-sm h-11 text-base font-semibold" href={e.to}><T of={e.name} /></a></li>)}
    </ul>
  );
}

export function MenuDrop({ entries }: { entries: readonly MenuEntry[] }) {
  return (
    <details className="dropdown dropdown-end md:hidden">
      <summary className="btn btn-ghost btn-sm h-11 text-base font-semibold"><T of={["เมนู", "Menu"]} /></summary>
      <ul className="menu dropdown-content z-10 mt-2 w-60 rounded-box bg-base-content p-2 text-lg text-base-100" data-menu="drop">
        {entries.map(e => <li key={e.to}><a className="py-3" href={e.to}><T of={e.name} /></a></li>)}
      </ul>
    </details>
  );
}

export function Header({ name, home, entries }: { name: string; home: string; entries: readonly MenuEntry[] }) {
  return (
    <header data-theme="card" className="bg-base-100 text-base-content">
      <nav className="navbar mx-auto min-h-18 w-full max-w-7xl justify-between px-5 sm:px-10 lg:px-16">
        <a className="text-xl font-bold" href={home}>{name}</a>
        <div className="-mr-3 flex items-center"><MenuRow entries={entries} /><MenuDrop entries={entries} /><LanguageButton /></div>
      </nav>
    </header>
  );
}
