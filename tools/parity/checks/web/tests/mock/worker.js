/* Mock worker: answers the same message shapes as the real vPod web worker. */
'use strict';
let active = false;
self.onmessage = (event) => {
  const msg = event.data || {};
  if (msg.type === "boot") {
    const staged = (msg.disk && msg.disk.staged) || [];
    const request = staged.some((s) => /play-launcher\/(request|active)$/.test(String(s.volume || "")));
    active = msg.mode === "play" && request;
    self.postMessage({ type: "status", text: "compiling the runner" });
    setTimeout(() => self.postMessage({ type: "up" }), 120);
    if (active) {
      setTimeout(() => self.postMessage({ type: "event", kind: 7, value: 1 }), 450);
    }
  } else if (msg.type === "input") {
    const bytes = msg.bytes || [];
    if (bytes[0] === 0x40) self.postMessage({ type: "event", kind: 1, value: 0 });
    if (bytes[0] === 0x4d && active) {
      active = false;
      setTimeout(() => self.postMessage({ type: "event", kind: 7, value: 0 }), 300);
    }
  }
};
