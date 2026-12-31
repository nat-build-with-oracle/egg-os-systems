// One file as it comes in. When its connection breaks, or is silent for 15 seconds, it goes on from there: 25 MB are a lot for a bad line, and a
// large web host may stumble over the first visitor after a change. Five more tries without a new byte, and it gives up; the pauses between them
// grow, so that a line may be gone for half a minute.
// Two things that GitHub Pages does. It may need more than 15 seconds to answer when it has to fetch the file itself first, and that is so for the
// rest of a file, even when it has just sent the whole: so there is more time for an answer, and every second try asks for the whole file again.
// And it gives the same file two dates. That the parts belong together, gzip proves at the end
// lost(e) hears why it gives up: who reads the file through a Response only hears "Failed to fetch", whatever it was
export async function come(f, lost = () => {}) {
  let at = 0, left = 5, skip = 0, stop, reader;
  const wait = async (what, seconds) => {
    const t = setTimeout(() => stop.abort(new Error(`${f}: nothing comes any more`)), seconds * 1000);
    try { return await what; } finally { clearTimeout(t); }
  };
  const ask = async cache => {
    stop = new AbortController();
    const r = await wait(fetch(f, { cache, signal: stop.signal, headers: at && left % 2 === 0 ? { Range: `bytes=${at}-` } : {} }), 30);
    const whole = r.status === 416 && at > 0;                  // "there is no more": it was all there, only its end was missing
    if (!r.ok && !whole) {
      if (r.status < 500) left = 0;                            // that does not get better
      throw new Error(`${f}: ${r.status}`);
    }
    skip = r.status === 206 ? 0 : at;                          // this is there already. A server that does not know ranges sends it once more, too
    reader = (whole ? new Response('') : r).body.getReader();
    return r;
  };
  const again = async e => {                                   // after a trouble: the next answer, or the trouble itself
    for (;;) {
      if (--left < 0) { lost(e); throw e; }
      await new Promise(r => setTimeout(r, 1000 * 2 ** (4 - left)));
      try { return await ask('no-store'); } catch (next) { e = next; }     // in the cache it would wait behind the one that hangs
    }
  };
  const { headers } = await ask('default').catch(again);
  return { headers, body: new ReadableStream({
    async pull(to) {
      for (;;) {
        let part;
        try { part = await wait(reader.read(), 15); } catch (e) { await again(e); continue; }
        if (part.done) return to.close();
        const news = part.value.subarray(Math.min(skip, part.value.length));
        skip -= part.value.length - news.length;
        if (!news.length) continue;
        at += news.length;
        left = 5;
        return to.enqueue(news);
      }
    },
  }) };
}
