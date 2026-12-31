// A clock for the network cable. In a tab in the background the browser lets the page's own timers go only once in a second, or in a minute,
// and the Pi would believe that its server is gone; the timers of a worker go on. It ticks again only when the page has done its work.
onmessage = () => setTimeout(() => postMessage(0), 4);
