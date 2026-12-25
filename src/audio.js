// All sound is synthesised, so there are no audio files to load.
export class Sound {
  voice = true;
  musicOn = true;
  #ctx = null;
  #noise;
  #next = 0;
  #step = 0;
  #mood = 'menu';

  /** Browsers need a key press or click before audio may start. */
  unlock() {
    if (this.#ctx) { if (this.#ctx.state === 'suspended') this.#ctx.resume().catch(() => {}); return; }
    const ctx = this.#ctx = new AudioContext({ latencyHint: 'interactive' });
    const squash = ctx.createDynamicsCompressor();
    squash.threshold.value = -14;
    squash.ratio.value = 5;
    squash.connect(ctx.destination);
    this.sfx = ctx.createGain();
    this.sfx.gain.value = 0.75;
    this.sfx.connect(squash);
    this.music = ctx.createGain();
    this.music.gain.value = 0.26;
    this.music.connect(squash);
    this.#noise = ctx.createBuffer(1, ctx.sampleRate, ctx.sampleRate);
    const d = this.#noise.getChannelData(0);
    for (let i = 0; i < d.length; i++) d[i] = Math.random() * 2 - 1;
  }

  #burst({ type = 'lowpass', from = 4000, to = from, q = 0.7, gain = 0.5, time = 0.2, at = 0, pan = 0, out = this.sfx }) {
    const ctx = this.#ctx;
    if (!ctx) return;
    const t = (at > 1 ? at : ctx.currentTime + at);
    const src = ctx.createBufferSource();
    src.buffer = this.#noise;
    const f = ctx.createBiquadFilter();
    f.type = type;
    f.Q.value = q;
    f.frequency.setValueAtTime(from, t);
    f.frequency.exponentialRampToValueAtTime(Math.max(30, to), t + time);
    const g = ctx.createGain();
    g.gain.setValueAtTime(gain, t);
    g.gain.exponentialRampToValueAtTime(0.001, t + time);
    const p = ctx.createStereoPanner();
    p.pan.value = Math.max(-1, Math.min(1, pan));
    src.connect(f).connect(g).connect(p).connect(out);
    src.start(t, Math.random() * 0.5, time + 0.05);
  }

  #tone({ wave = 'sine', from = 440, to = from, gain = 0.3, time = 0.2, at = 0, pan = 0, cut = 0, out = this.sfx }) {
    const ctx = this.#ctx;
    if (!ctx) return;
    const t = (at > 1 ? at : ctx.currentTime + at);
    const o = ctx.createOscillator();
    o.type = wave;
    o.frequency.setValueAtTime(from, t);
    o.frequency.exponentialRampToValueAtTime(Math.max(20, to), t + time);
    const g = ctx.createGain();
    g.gain.setValueAtTime(gain, t);
    g.gain.exponentialRampToValueAtTime(0.001, t + time);
    const p = ctx.createStereoPanner();
    p.pan.value = Math.max(-1, Math.min(1, pan));
    let node = o;
    if (cut) {
      const f = ctx.createBiquadFilter();
      f.frequency.value = cut;
      node = o.connect(f);
    }
    node.connect(g).connect(p).connect(out);
    o.start(t);
    o.stop(t + time + 0.05);
  }

  shot(kind) {
    if (kind === 'shotgun') {
      this.#burst({ from: 5000, to: 200, gain: 1, time: 0.45 });
      this.#tone({ from: 130, to: 35, gain: 0.9, time: 0.3 });
      this.#burst({ type: 'bandpass', from: 1800, q: 3, gain: 0.35, time: 0.06, at: 0.26 });
      this.#burst({ type: 'bandpass', from: 1300, q: 3, gain: 0.35, time: 0.06, at: 0.36 });
    } else {
      const smg = kind === 'smg';
      this.#burst({ from: smg ? 5200 : 7000, to: 350, gain: smg ? 0.5 : 0.8, time: smg ? 0.12 : 0.24 });
      this.#tone({ from: smg ? 220 : 190, to: 45, gain: smg ? 0.45 : 0.7, time: 0.12 });
    }
  }
  dry() { this.#burst({ type: 'bandpass', from: 2600, q: 6, gain: 0.5, time: 0.04 }); }
  reload() {
    this.#burst({ type: 'bandpass', from: 1500, q: 4, gain: 0.6, time: 0.05 });
    this.#burst({ type: 'bandpass', from: 2400, q: 4, gain: 0.8, time: 0.06, at: 0.13 });
  }
  ricochet(pan) {
    this.#burst({ type: 'highpass', from: 3500, gain: 0.16, time: 0.05, pan });
    if (Math.random() < 0.4) this.#tone({ from: 2600 + Math.random() * 900, to: 900, gain: 0.05, time: 0.25, pan });
  }
  thud(pan, head) {
    this.#burst({ from: 1100, to: 200, gain: 0.45, time: 0.09, pan });
    if (head) this.#tone({ wave: 'triangle', from: 1250, to: 1900, gain: 0.25, time: 0.12, pan });
  }
  enemyShot(pan, near) {
    this.#burst({ from: near ? 4200 : 2600, to: 250, gain: near ? 0.55 : 0.25, time: 0.18, pan });
    if (near) this.#burst({ type: 'bandpass', from: 4200, to: 900, q: 5, gain: 0.4, time: 0.2, at: 0.1, pan: -pan });
  }
  warn(pan) { this.#tone({ wave: 'square', from: 1150, to: 1500, gain: 0.09, time: 0.14, pan }); }
  explosion(pan = 0) {
    this.#burst({ from: 2600, to: 60, gain: 1, time: 1, pan });
    this.#tone({ from: 95, to: 26, gain: 0.9, time: 0.7, pan });
  }
  hurt() {
    this.#burst({ from: 900, to: 120, gain: 0.9, time: 0.25 });
    this.#tone({ wave: 'sawtooth', from: 210, to: 60, gain: 0.35, time: 0.4, cut: 900 });
  }
  pickup() { [660, 880, 1320].forEach((from, i) => this.#tone({ wave: 'triangle', from, gain: 0.25, time: 0.16, at: i * 0.07 })); }
  tick(high) { this.#tone({ wave: 'square', from: high ? 1400 : 950, gain: 0.08, time: 0.05 }); }
  go() { [523, 784].forEach((from, i) => this.#tone({ wave: 'sawtooth', from, gain: 0.16, time: 0.22, at: i * 0.1, cut: 3000 })); }

  say(text) {
    if (!this.voice || !('speechSynthesis' in globalThis)) return;
    try {
      speechSynthesis.cancel();
      const u = new SpeechSynthesisUtterance(text);
      u.lang = 'en-US';
      u.rate = 1.25;
      u.pitch = 0.7;
      u.volume = 0.9;
      speechSynthesis.speak(u);
    } catch { /* no voices installed */ }
  }

  mood(name) { this.#mood = name; }

  /** Small step sequencer, scheduled slightly ahead of the clock. */
  update() {
    const ctx = this.#ctx;
    if (!ctx || ctx.state !== 'running') return;
    if (this.#next < ctx.currentTime - 0.5) this.#next = ctx.currentTime + 0.05;
    while (this.#next < ctx.currentTime + 0.12) {
      if (this.musicOn) this.#play(this.#step, this.#next);
      this.#step++;
      this.#next += 60 / (this.#mood === 'boss' ? 148 : 136) / 4;
    }
  }

  #play(step, at) {
    const out = this.music;
    const s = step % 16;
    const bar = Math.floor(step / 16) % 8;
    const roots = this.#mood === 'boss' ? [36, 36, 37, 37, 36, 36, 39, 38] : [40, 40, 43, 45, 40, 40, 36, 38];
    const root = roots[bar];
    const hz = (n) => 440 * 2 ** ((n - 69) / 12);
    const fight = this.#mood === 'fight' || this.#mood === 'boss';
    if (this.#mood !== 'menu' || bar >= 4) {
      if (s % 4 === 0) this.#tone({ from: 150, to: 42, gain: 1, time: 0.18, at, out });
      if (s % 4 === 2) this.#burst({ type: 'highpass', from: 8000, gain: 0.22, time: 0.05, at, out });
    }
    if (fight && (s === 4 || s === 12)) this.#burst({ type: 'bandpass', from: 1900, q: 0.6, gain: 0.8, time: 0.16, at, out });
    if ([0, 3, 6, 8, 11, 14].includes(s)) {
      this.#tone({ wave: 'sawtooth', from: hz(root + (s === 11 ? 12 : 0)), gain: 0.55, time: 0.17, at, cut: fight ? 900 : 420, out });
    }
    if (this.#mood !== 'move') {
      const arp = [0, 7, 12, 15, 12, 7, 10, 12];
      if (s % 2 === 0) this.#tone({ wave: 'square', from: hz(root + 24 + arp[(s / 2 + bar) % 8]), gain: fight ? 0.14 : 0.09, time: 0.12, at, cut: 2600, out });
    }
    if (s === 0 && bar % 2 === 0) {
      for (const n of [24, 31, 36]) this.#tone({ wave: 'sawtooth', from: hz(root + n), gain: 0.08, time: 1.5, at, cut: 1300, out });
    }
  }
}
