// The web page of this Pi, in both networks, with its state and its log. It only shows how the system is: nobody can change anything there,
// and nobody sees or hears there what was said.
#include "pi.h"
#include <circle/net/httpdaemon.h>
#include <string.h>

enum { ROOM = LOG_LINES * LOG_LENGTH + 1, PATIENCE = 20 };     // bytes for the longest answer, the log; seconds for somebody who connects and says nothing

static const char page[] = R"(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>rpi-flow-baremetal</title><style>
body { margin: 0; background: #090e17; color: #f4ecd8; font: 16px/1.5 ui-monospace, Menlo, Consolas, monospace }
main { max-width: 640px; margin: 0 auto; padding: 32px 16px }
h1 { font-size: 22px; color: #ffd257; margin: 0 } p { margin: 0 0 24px; color: #8fa9c8 }
dl { display: grid; grid-template-columns: 120px 1fr; gap: 8px 16px; margin: 0 } dt { color: #9ee6ff } dd { margin: 0; overflow-wrap: anywhere }
a { color: #9ee6ff } #bar { height: 16px; background: #16233c; margin: 0 0 24px } #bar div { height: 100%; width: 0; background: #ffd257; transition: width .25s }
</style></head><body><main><h1>rpi-flow-baremetal</h1><p>a voice orb on a <span id="board">Raspberry Pi</span>, without an operating system below it</p>
<div id="bar"><div></div></div><dl id="all"></dl><p style="margin: 24px 0"><a href="/log">log</a></p></main><script>
const all = document.getElementById('all'), bar = document.querySelector('#bar div');
function show(s) {
  const rows = {
    Microphone: s.mic.there ? `${s.mic.name}, ${s.mic.rate} Hz, ${s.mic.channels} channels, gain ${s.mic.gain} dB` : 'none',
    Hears: `level ${s.sound.level.toFixed(2)}, strongest tone ${Math.round(s.sound.peak_hz)} Hz, voice ${Math.round(s.sound.voice * 100)}%`,
    Screen: `${s.screen.width} x ${s.screen.height}, ${s.screen.fps.toFixed(0)} pictures a second, ${s.screen.ms.toFixed(1)} ms each`,
    ...(s.ethernet.there && { Ethernet: s.ethernet.address || (s.ethernet.up ? 'asks for an address' : 'no cable') }),
    'Wi-Fi': !s.wifi.wanted ? 'off' : `${s.wifi.name}: ${s.wifi.address || s.wifi.state.toLowerCase()}` + (s.wifi.dbm ? `, ${s.wifi.dbm} dBm` : ''),
    ...(s.hat.there && { HAT: s.hat.name + (s.hat.button ? ', button pressed' : '') }),
    USB: s.usb.join('\n') || 'nothing',
    'SD card': s.card.works ? `${s.card.mb} MB, ${s.card.free} MB free` : 'none',
    Memory: `${s.memory_mb.all} MB, ${s.memory_mb.free} MB free`,
    Running: `${Math.round(s.up)} seconds, ${s.temperature} degrees`,
  };
  document.getElementById('board').textContent = s.board;
  bar.style.width = Math.min(100, s.sound.level * 100) + '%';
  all.replaceChildren(...Object.entries(rows).flatMap(([k, v]) => {
    const dt = document.createElement('dt'), dd = document.createElement('dd');
    dt.textContent = k; dd.textContent = v; dd.style.whiteSpace = 'pre-line';
    return [dt, dd];
  }));
}
async function ask() {
  try { show(await (await fetch('/state')).json()); } catch (e) { bar.style.width = 0; }
  setTimeout(ask, 500);
}
ask();
</script></body></html>
)";

class Web : public CHTTPDaemon
{
public:
    Web(CNetSubSystem *net, CSocket *socket = NULL) : CHTTPDaemon(net, socket, ROOM, HTTP_PORT, 0, PATIENCE) { }
    CHTTPDaemon *CreateWorker(CNetSubSystem *net, CSocket *socket) override { return new Web(net, socket); }
    THTTPStatus GetContent(const char *path, const char *, const char *, u8 *to, unsigned *n, const char **type) override
    {
        if (!strcmp(path, "/state")) {
            *type = "application/json";
            *n = state((char *)to, *n);
        } else if (!strcmp(path, "/log")) {                    // as the command shows it
            char line[LOG_LENGTH];
            size_t used = 0;
            unsigned end = log_count();
            for (unsigned i = end > LOG_LINES ? end - LOG_LINES : 0; i < end; i++)
                if (log_line(i, line)) used += (size_t)text((char *)to + used, *n - used, "%s\n", line);
            *type = "text/plain; charset=utf-8";
            *n = (unsigned)used;
        } else if (!strcmp(path, "/")) {
            static_assert(sizeof page <= ROOM);
            *n = sizeof page - 1;
            memcpy(to, page, *n);
        } else {
            return HTTPNotFound;
        }
        return HTTPOK;
    }
};

void web_start(CNetSubSystem *net) { new Web(net); }
