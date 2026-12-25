// Everything the player feels: rumble envelopes, trigger profiles, light bar.
import { Trigger } from './dualsense.js';

const LIVES_LEDS = [0, 0x04, 0x0a, 0x15, 0x1b, 0x1f];

export class Feel {
  rumble = 1;
  trigger = 1;
  gunSide = 'right'; // swapped for left-handed play

  #pulses = [];
  #flash = null;
  #lowLife = false;
  #light = [0.1, 0.35, 1];
  #time = 0;

  constructor(pad) { this.pad = pad; }

  /** strong = heavy low motor, weak = light buzzy motor, both 0..1, decaying over `time`. */
  pulse(strong, weak, time, delay = 0) {
    this.#pulses.push({ strong, weak, time, age: -delay });
  }
  flash(r, g, b, time = 0.12) { this.#flash = { c: [r, g, b], time, age: 0 }; }

  shot(weapon) {
    this.pulse(...weapon.kick);
    this.flash(1, 0.85, 0.5, 0.08);
  }
  reload() { this.pulse(0, 0.5, 0.05); this.pulse(0.45, 0.3, 0.07, 0.13); }
  dry() { this.pulse(0, 0.3, 0.03); }
  hurt() { this.pulse(1, 1, 0.5); this.pulse(0.6, 0, 0.25, 0.55); this.flash(1, 0, 0, 0.6); }
  explosion(power = 1) { this.pulse(power, power * 0.6, 0.45); this.flash(1, 0.4, 0, 0.3); }
  danger() { this.pulse(0, 0.35, 0.06); this.flash(1, 0, 0, 0.12); }
  tick() { this.pulse(0, 0.25, 0.04); }
  footstep(left) { this.pulse(left ? 0.16 : 0.1, left ? 0 : 0.1, 0.06); }

  get pedalSide() { return this.gunSide === 'right' ? 'left' : 'right'; }

  /** R2: gun trigger, or a dead hard wall when the magazine is empty. */
  gun(weapon, ammo) {
    const k = this.trigger;
    if (!weapon) this.pad.setTrigger(this.gunSide, Trigger.weapon(2, 4, Math.round(3 * k)));
    else if (ammo <= 0) this.pad.setTrigger(this.gunSide, Trigger.resist(1, Math.round(8 * k)));
    else this.pad.setTrigger(this.gunSide, weapon.pull(k));
  }
  /** L2: springy foot pedal. */
  pedal(active) {
    this.pad.setTrigger(this.pedalSide, active ? Trigger.resist(3, Math.round(4 * this.trigger)) : Trigger.off());
  }

  lives(count) {
    this.pad.setPlayers(LIVES_LEDS[Math.max(0, Math.min(5, count))]);
    this.#lowLife = count === 1;
    this.#light = count > 3 ? [0.05, 0.5, 1] : count > 1 ? [1, 0.45, 0] : [1, 0, 0];
  }
  idle() {
    this.#pulses = [];
    this.#lowLife = false;
    this.#light = [1, 0.3, 0.02];
    this.pad.setPlayers(0);
    this.pedal(false);
    this.gun(null);
  }
  silence() { this.#pulses = []; }

  update(dt) {
    this.#time += dt;
    let strong = 0;
    let weak = 0;
    for (const p of this.#pulses) {
      p.age += dt;
      if (p.age < 0 || p.age > p.time) continue;
      const k = 1 - (p.age / p.time) ** 2;
      strong = Math.max(strong, p.strong * k);
      weak = Math.max(weak, p.weak * k);
    }
    this.#pulses = this.#pulses.filter((p) => p.age < p.time);
    this.pad.setRumble(strong * this.rumble, weak * this.rumble);

    let light = this.#light;
    if (this.#lowLife) light = light.map((c) => c * (0.35 + 0.65 * Math.abs(Math.sin(this.#time * 5))));
    if (this.#flash) {
      this.#flash.age += dt;
      const k = Math.max(0, 1 - this.#flash.age / this.#flash.time);
      light = light.map((c, i) => c + (this.#flash.c[i] - c) * k);
      if (!k) this.#flash = null;
    }
    // Quantise so a slow fade doesn't send a report every single frame.
    this.pad.setLight(...light.map((c) => Math.round(c * 24) / 24));
    this.pad.flush();
  }
}
