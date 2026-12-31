import type { ReactNode } from "react";

/** Every visible text exists twice. The page has both, and data-tongue at <html> says which one shows. */
export type Both = readonly [th: ReactNode, en: ReactNode];

export function T({ of: [th, en] }: { of: Both }) {
  return <><span data-only="th" lang="th">{th}</span><span data-only="en" lang="en">{en}</span></>;
}

/** Words that stay on one line together. */
export const Keep = ({ children }: { children: ReactNode }) => <span className="whitespace-nowrap">{children}</span>;

/** What the button at #tongue does. It remembers the choice under the name that our other page uses, too. */
export const tongueScript = `(() => {
  const html = document.documentElement, store = { get: () => { try { return localStorage.getItem("tongue") } catch { return null } }, set: t => { try { localStorage.setItem("tongue", t) } catch {} } };
  const speak = t => { html.lang = html.dataset.tongue = t; };
  speak(store.get() || (navigator.languages?.some(l => /^th\\b/i.test(l)) ? "th" : "en"));
  document.addEventListener("click", e => {
    if (e.target.closest?.("#tongue")) { const t = html.dataset.tongue === "th" ? "en" : "th"; speak(t); store.set(t); }
    for (const menu of document.querySelectorAll("details.dropdown[open]")) if (!menu.contains(e.target) || e.target.closest("a")) menu.open = false;
  });
})();`;

export function LanguageButton() {
  return (
    <button id="tongue" type="button" className="btn btn-ghost btn-sm h-11 text-base font-semibold">
      <span data-only="th" lang="en">English</span><span data-only="en" lang="th">ไทย</span>
    </button>
  );
}
