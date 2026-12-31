// The network cable between the emulated Pi and the page. pi: the emulator, with the functions of page.c. over(): it does not run any more
import { Demo } from './demo.js';
import { Cable } from './cable.js';

export function network(pi, over) {
  const u8 = pi.HEAPU8, length = at => new DataView(u8.buffer, at, 4);
  const cable = new Cable(new Demo(), frame => {
    const at = Number(pi._page_frame_to_pi());
    if (!at) return false;
    length(at).setUint32(0, frame.length, true);
    u8.set(frame, at + 4);
    pi._page_frame_send();
    return true;
  });
  const ticker = new Worker('ticker.js');
  ticker.onmessage = () => {
    if (over()) return;
    ticker.postMessage(0);
    for (let at; (at = Number(pi._page_frame_from_pi()));) {
      const frame = u8.slice(at + 4, at + 4 + length(at).getUint32(0, true));
      pi._page_frame_done();
      cable.take(frame);
    }
    if (cable.waiting < 1e5) cable.demo.tick();
    cable.run();
  };
  ticker.postMessage(0);
  return cable;
}
