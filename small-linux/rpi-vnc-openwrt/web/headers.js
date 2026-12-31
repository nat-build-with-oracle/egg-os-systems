// A service worker, for servers that only hand out files (GitHub Pages, for example): it stands between the page and the network, and adds the
// headers without which a browser gives a page no threads. See the end of machine.js. It keeps nothing.
oninstall = () => skipWaiting();
onfetch = e => {
  if (new URL(e.request.url).origin !== location.origin) return;
  e.respondWith(fetch(e.request).then(r => {
    if (!r.body) return r;                                     // it only says "look there" or "nothing new"
    const headers = new Headers(r.headers);
    headers.set('Cross-Origin-Opener-Policy', 'same-origin');
    headers.set('Cross-Origin-Embedder-Policy', 'require-corp');
    headers.set('Cross-Origin-Resource-Policy', 'same-origin');
    return new Response(r.body, { status: r.status, statusText: r.statusText, headers });
  }));
};
