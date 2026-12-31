import type { ReactNode } from "react";
import { tongueScript } from "./language";

export type About = { title: string; description: string; shareTitle: string; shareDescription: string; url: string; picture: string; colour: string; icon: string };

const hash = (text: string) => `'sha256-${new Bun.CryptoHasher("sha256").update(text).digest("base64")}'`;

/** The whole file. Nothing in it comes from another place, and the browser is told to refuse anything that would. */
export function Document({ about, style, children }: { about: About; style: string; children: ReactNode }) {
  const allowed = `default-src 'none'; img-src data:; font-src data:; style-src ${hash(style)}; script-src ${hash(tongueScript)}; base-uri 'none'; form-action 'none'`;
  return (
    <html lang="th" data-tongue="th" data-theme="card">
      <head>
        <meta charSet="utf-8" />
        <meta httpEquiv="Content-Security-Policy" content={allowed} />
        <meta name="viewport" content="width=device-width, initial-scale=1" />
        <title>{about.title}</title>
        <meta name="description" content={about.description} />
        <meta name="theme-color" content={about.colour} />
        <meta property="og:type" content="website" />
        <meta property="og:title" content={about.shareTitle} />
        <meta property="og:description" content={about.shareDescription} />
        <meta property="og:url" content={about.url} />
        <meta property="og:image" content={about.picture} />
        <meta property="og:image:width" content="1200" />
        <meta property="og:image:height" content="630" />
        <meta name="twitter:card" content="summary_large_image" />
        <link rel="icon" type="image/svg+xml" href={about.icon} />
        <style dangerouslySetInnerHTML={{ __html: style }} />
        <script dangerouslySetInnerHTML={{ __html: tongueScript }} />
      </head>
      <body>{children}</body>
    </html>
  );
}
