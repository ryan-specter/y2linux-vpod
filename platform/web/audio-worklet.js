/* The vPod speaker: a small ring buffer fed from the guest's own DAC stream
 * (s16 stereo, 44.1 kHz). Starvation is reported back for the meters; the
 * guest's clicker ticks ride the same stream. */
class Speaker extends AudioWorkletProcessor {
  constructor() {
    super();
    this.cap = 16384;               /* frames */
    this.buf = new Float32Array(this.cap * 2);
    this.read = 0;
    this.write = 0;
    this.filled = 0;
    this.started = false;
    this.port.onmessage = (e) => {
      const data = e.data.pcm;
      if (!data) return;
      const s16 = new Int16Array(data);
      const frames = s16.length >> 1;
      for (let i = 0; i < frames; i++) {
        const at = ((this.write + i) % this.cap) * 2;
        this.buf[at] = s16[i * 2] / 32768;
        this.buf[at + 1] = s16[i * 2 + 1] / 32768;
      }
      this.write = (this.write + frames) % this.cap;
      this.filled += frames;
      if (this.filled > 2000 && !this.started) this.started = true;
    };
  }

  process(_inputs, outputs) {
    const out = outputs[0];
    const left = out[0], right = out[1];
    const frames = left.length;
    let starved = 0;
    for (let i = 0; i < frames; i++) {
      if (this.filled === 0) {
        starved++;
        left[i] = right[i] = 0;
        continue;
      }
      const at = this.read * 2;
      left[i] = this.buf[at];
      right[i] = this.buf[at + 1];
      this.read = (this.read + 1) % this.cap;
      this.filled--;
    }
    this.port.postMessage({ backlog: this.filled * 4, starved });
    return true;
  }
}

registerProcessor("vpod-speaker", Speaker);
