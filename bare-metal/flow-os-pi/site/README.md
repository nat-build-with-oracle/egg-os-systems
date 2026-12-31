# The page of Flow OS Pi

One static file: `dist/index.html` has the texts in Thai and English, the letters, the pictures and the style in it, and loads nothing from anywhere.
Beside it lies `og.jpg`, the picture that a chat shows for a link.

```bash
bun install --frozen-lockfile
bun run check     # the types
bun run test      # builds the page, then tries it
```

- `kit/` has the parts: React 19, Tailwind 4 and daisyUI 5. `kit/index.ts` lists what a page may use, `kit/theme.css` has the three looks (card, paper, night).
- `page/` is this page: `words.tsx` has every text, always in both languages, and `Landing.tsx` puts them in order.
- `bun build.tsx share` makes `dist/share.html`, 1200 x 630. A photo of it is `pictures/og.jpg`.
- The pictures are screens of the emulated Pi, as they were. The letters are made from IBM Plex Sans Thai (under another name, because signs are missing)
  and JetBrains Mono, both under the SIL Open Font License 1.1.
