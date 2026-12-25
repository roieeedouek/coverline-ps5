// DualSense driver over WebHID: full input (buttons, analog triggers, gyro,
// accelerometer) and output (rumble, adaptive triggers, light bar, player LEDs).
// Report layouts follow the Linux kernel's hid-playstation.c.

const SONY = 0x054c;
const PRODUCTS = [0x0ce6, 0x0df2]; // DualSense, DualSense Edge
const FILTERS = PRODUCTS.map((productId) => ({ vendorId: SONY, productId }));

// ---------- adaptive trigger effects (11 bytes each) ----------

const zones = (from, level) => {
  let active = 0;
  let packed = 0;
  for (let i = from; i < 10; i++) {
    active |= 1 << i;
    packed |= level << (3 * i);
  }
  return [active & 255, active >> 8, packed & 255, (packed >>> 8) & 255, (packed >>> 16) & 255, (packed >>> 24) & 255];
};
const effect = (...bytes) => Uint8Array.from({ length: 11 }, (_, i) => bytes[i] ?? 0);

export const Trigger = {
  off: () => effect(0x05),
  /** Constant resistance from `position` (0-9) onward, strength 1-8. */
  resist: (position, strength) =>
    strength < 1 ? Trigger.off() : effect(0x21, ...zones(position, strength - 1)),
  /** Gun trigger: resistance between start (2-7) and end (start+1..8), then it breaks. */
  weapon: (start, end, strength) => {
    if (strength < 1) return Trigger.off();
    const z = (1 << start) | (1 << end);
    return effect(0x25, z & 255, z >> 8, strength - 1);
  },
  /** Motorised kick while held past `position`, amplitude 1-8, frequency in Hz. */
  vibrate: (position, amplitude, hz) =>
    amplitude < 1 ? Trigger.off() : effect(0x26, ...zones(position, amplitude - 1), 0, 0, hz),
};

// ---------- CRC32 (Bluetooth output reports are signed) ----------

const CRC = Uint32Array.from({ length: 256 }, (_, n) => {
  for (let k = 0; k < 8; k++) n = n & 1 ? 0xedb88320 ^ (n >>> 1) : n >>> 1;
  return n;
});
export function crc32(...chunks) {
  let c = ~0;
  for (const chunk of chunks) for (const b of chunk) c = CRC[(c ^ b) & 255] ^ (c >>> 8);
  return ~c >>> 0;
}

// ---------- report encoding / decoding ----------

const BUTTONS = [
  [7, 0x10, 'square'], [7, 0x20, 'cross'], [7, 0x40, 'circle'], [7, 0x80, 'triangle'],
  [8, 0x01, 'l1'], [8, 0x02, 'r1'], [8, 0x10, 'create'], [8, 0x20, 'options'],
  [8, 0x40, 'l3'], [8, 0x80, 'r3'], [9, 0x01, 'ps'], [9, 0x02, 'touchpad'], [9, 0x04, 'mute'],
];

/** Parse the common input block. `o` is where it starts inside the DataView. */
export function parseInput(view, o, cal) {
  const buttons = {};
  for (const [byte, mask, name] of BUTTONS) buttons[name] = (view.getUint8(o + byte) & mask) !== 0;
  const axis = (at, c) => (view.getInt16(o + at, true) - c.bias) * c.scale;
  const status = view.getUint8(o + 52);
  return {
    buttons,
    l2: view.getUint8(o + 4) / 255,
    r2: view.getUint8(o + 5) / 255,
    gyro: [axis(15, cal.gyro[0]), axis(17, cal.gyro[1]), axis(19, cal.gyro[2])], // deg/s
    accel: [axis(21, cal.accel[0]), axis(23, cal.accel[1]), axis(25, cal.accel[2])], // g
    timestamp: view.getUint32(o + 27, true), // 1/3 microsecond ticks
    battery: Math.min(100, (status & 15) * 10 + 5),
    charging: status >> 4 === 1 || status >> 4 === 2,
  };
}

export const DEFAULT_CAL = {
  gyro: [0, 1, 2].map(() => ({ bias: 0, scale: 2000 / 32768 })),
  accel: [0, 1, 2].map(() => ({ bias: 0, scale: 1 / 8192 })),
};

/** Factory calibration, feature report 0x05 (byte 0 is the report id). */
export function parseCalibration(view) {
  const s = (o) => view.getInt16(o, true);
  const speed = s(19) + s(21);
  const cal = {
    // The firmware already removes the zero-rate offset, so bias stays 0 here.
    gyro: [7, 11, 15].map((o) => ({ bias: 0, scale: speed / (Math.abs(s(o)) + Math.abs(s(o + 2))) })),
    accel: [23, 27, 31].map((o) => {
      const range = s(o) - s(o + 2);
      return { bias: s(o) - range / 2, scale: 2 / range };
    }),
  };
  const sane = cal.gyro.every((c) => c.scale > 0.02 && c.scale < 0.2) &&
    cal.accel.every((c) => c.scale > 5e-5 && c.scale < 5e-4);
  return sane ? cal : DEFAULT_CAL;
}

/** Build the 47-byte output block. Triggers are only flagged when they changed. */
export function encodeOutput({ strong = 0, weak = 0, right, left, light = [0, 0, 0], players = 0, init = false }) {
  const b = new Uint8Array(47);
  b[0] = 0x03 | (right ? 0x04 : 0) | (left ? 0x08 : 0);
  b[1] = 0x04 | 0x10; // light bar + player LEDs
  b[2] = weak; // right motor: light, high frequency
  b[3] = strong; // left motor: heavy, low frequency
  if (right) b.set(right, 10);
  if (left) b.set(left, 21);
  if (init) { // stop the firmware's blue pairing animation from owning the LEDs
    b[1] = 0x08;
    b[38] = 0x02;
    b[41] = 0x02;
  }
  b[43] = players;
  b.set(light, 44);
  return b;
}

export function wrapBluetooth(common, seq) {
  const b = new Uint8Array(77); // report id 0x31 is passed separately
  b[0] = (seq & 15) << 4;
  b[1] = 0x10;
  b.set(common, 2);
  new DataView(b.buffer).setUint32(73, crc32([0xa2, 0x31], b.subarray(0, 73)), true);
  return b;
}

// ---------- device ----------

export class DualSense {
  static supported = typeof navigator !== 'undefined' && 'hid' in navigator;

  device = null;
  bluetooth = false;
  onInput = () => {};
  onStatus = () => {};

  #cal = DEFAULT_CAL;
  #lastStamp = null;
  #seq = 0;
  #out = { strong: 0, weak: 0, light: [0, 0, 0], players: 0 };
  #pending = { right: null, left: null };
  #current = { right: '', left: '' };
  #dirty = false;
  #busy = false;
  #lastSend = 0;
  #usbLength = 47;
  #opening = false;

  constructor() {
    if (!DualSense.supported) return;
    navigator.hid.addEventListener('disconnect', ({ device }) => {
      if (device !== this.device) return;
      this.device = null;
      this.onStatus('disconnected');
    });
    navigator.hid.addEventListener('connect', () => this.reconnect());
  }

  get connected() { return this.device !== null; }

  /** Must be called from a real click the first time: the browser shows a picker. */
  async request() {
    const found = await navigator.hid.requestDevice({ filters: FILTERS });
    return this.#openFirst(found);
  }

  /** Re-open a controller the user already allowed. No prompt. */
  async reconnect() {
    if (!DualSense.supported || this.device) return false;
    const known = await navigator.hid.getDevices();
    return this.#openFirst(known.filter((d) => d.vendorId === SONY && PRODUCTS.includes(d.productId)));
  }

  async #openFirst(devices) {
    // Some systems list several HID interfaces; the gamepad one is usage page 1, usage 5.
    const device = devices.find((d) => d.collections.some((c) => c.usagePage === 1 && c.usage === 5)) ?? devices[0];
    if (!device || this.device || this.#opening) return false;
    this.#opening = true;
    try {
      if (!device.opened) await device.open();
      const outputs = device.collections.flatMap((c) => c.outputReports ?? []);
      this.bluetooth = !outputs.some((r) => r.reportId === 0x02);
      const usb = outputs.find((r) => r.reportId === 0x02);
      const bits = (usb?.items ?? []).reduce((n, i) => n + i.reportSize * i.reportCount, 0);
      this.#usbLength = Math.max(47, bits / 8 || 0);
      // Reading calibration also switches Bluetooth from basic to full input reports.
      try {
        this.#cal = parseCalibration(await device.receiveFeatureReport(0x05));
      } catch {
        this.#cal = DEFAULT_CAL;
      }
      this.device = device;
      this.#lastStamp = null;
      this.#current = { right: '', left: '' };
      device.addEventListener('inputreport', this.#receive);
      if (this.bluetooth) await this.#send(encodeOutput({ init: true }));
      this.#dirty = true;
      this.setTrigger('right', Trigger.off());
      this.setTrigger('left', Trigger.off());
      this.onStatus('connected');
      return true;
    } finally {
      this.#opening = false;
    }
  }

  #receive = ({ device, reportId, data }) => {
    if (device !== this.device) return;
    let offset;
    if (reportId === 0x01 && data.byteLength >= 60) offset = 0;
    else if (reportId === 0x31 && data.byteLength >= 60) offset = 1;
    else return; // Bluetooth basic report: no motion data
    const input = parseInput(data, offset, this.#cal);
    const ticks = this.#lastStamp === null ? 0 : (input.timestamp - this.#lastStamp) >>> 0;
    this.#lastStamp = input.timestamp;
    input.dt = Math.min(ticks / 3e6, 0.05);
    this.onInput(input);
  };

  setRumble(strong, weak) {
    const s = Math.round(Math.min(1, Math.max(0, strong)) * 255);
    const w = Math.round(Math.min(1, Math.max(0, weak)) * 255);
    if (s === this.#out.strong && w === this.#out.weak) return;
    this.#out.strong = s;
    this.#out.weak = w;
    this.#dirty = true;
  }

  setTrigger(side, bytes) {
    const key = bytes.join();
    if (this.#current[side] === key) return;
    this.#current[side] = key;
    this.#pending[side] = bytes;
    this.#dirty = true;
  }

  setLight(r, g, b) {
    const next = [r, g, b].map((v) => Math.round(Math.min(1, Math.max(0, v)) * 255));
    if (next.join() === this.#out.light.join()) return;
    this.#out.light = next;
    this.#dirty = true;
  }

  /** Five LEDs under the touchpad, as a bit mask. */
  setPlayers(mask) {
    if (mask === this.#out.players) return;
    this.#out.players = mask;
    this.#dirty = true;
  }

  /** Call once per frame. Coalesces changes so the link is never flooded. */
  flush() {
    const now = performance.now();
    if (!this.device || !this.#dirty || this.#busy || now - this.#lastSend < (this.bluetooth ? 14 : 6)) return;
    this.#lastSend = now;
    this.#dirty = false;
    const block = encodeOutput({ ...this.#out, ...this.#pending });
    this.#pending = { right: null, left: null };
    this.#send(block);
  }

  /** Leave the controller quiet when the page closes. */
  release() {
    if (!this.device) return;
    this.#send(encodeOutput({ right: Trigger.off(), left: Trigger.off(), light: [0, 0, 0.25 * 255] }));
  }

  async #send(common) {
    const device = this.device;
    if (!device) return;
    this.#busy = true;
    try {
      if (this.bluetooth) {
        await device.sendReport(0x31, wrapBluetooth(common, this.#seq++));
      } else {
        const b = new Uint8Array(this.#usbLength);
        b.set(common);
        await device.sendReport(0x02, b);
      }
    } catch (error) {
      if (this.device) console.warn('DualSense output failed', error);
    } finally {
      this.#busy = false;
    }
  }
}
