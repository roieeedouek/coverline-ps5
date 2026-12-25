import test from 'node:test';
import assert from 'node:assert/strict';
import { MotionAim, TARGETS, qMul, qConj, qRot, qExp } from '../src/aim.js';

const DEG = Math.PI / 180;
const HALF_W = 20 * DEG; // the simulated TV spans +-20 x +-12 degrees
const HALF_H = 12 * DEG;

/** Physical controller. `grip` is how it sits in the hand, `heading` where the TV is. */
class Rig {
  constructor(grip, heading = 0, bias = [0, 0, 0]) {
    this.aim = new MotionAim();
    this.grip = grip;
    this.heading = heading;
    this.bias = bias;
    this.pose = this.at(0.5, 0.5);
    this.hold(1.5);
  }
  at(x, y, roll = 0) {
    const yaw = Math.atan((x - 0.5) * 2 * Math.tan(HALF_W));
    const pitch = Math.atan((0.5 - y) * 2 * Math.tan(HALF_H));
    let q = qMul(qExp([0, this.heading - yaw, 0]), qExp([pitch, 0, 0]));
    q = qMul(q, qExp([0, 0, roll]));
    return qMul(q, this.grip);
  }
  step(next, dt) {
    let d = qMul(qConj(this.pose), next);
    if (d[3] < 0) d = d.map((n) => -n);
    const s = Math.hypot(d[0], d[1], d[2]);
    const k = s < 1e-12 ? 0 : (2 * Math.atan2(s, d[3])) / s / dt / DEG;
    this.pose = next;
    this.aim.update([0, 1, 2].map((i) => d[i] * k + this.bias[i]), qRot(qConj(next), [0, 1, 0]), dt);
  }
  hold(t) { for (let i = 0; i < t * 250; i++) this.step(this.pose, 1 / 250); }
  move(x, y, roll = 0, t = 0.4) {
    const [x0, y0, r0] = this.last ?? [0.5, 0.5, 0];
    const n = Math.round(t * 250);
    for (let i = 1; i <= n; i++) {
      const k = i / n;
      this.step(this.at(x0 + (x - x0) * k, y0 + (y - y0) * k, r0 + (roll - r0) * k), 1 / 250);
    }
    this.last = [x, y, roll];
    this.hold(0.3);
  }
  calibrate() {
    const shots = TARGETS.map(([x, y]) => { this.move(x, y); return this.aim.q; });
    return this.aim.calibrate(shots);
  }
}

const GRIPS = {
  'two hands, flat': [0, 0, 0, 1],
  'tilted up 30 degrees': qExp([30 * DEG, 0, 0]),
  'pistol: rolled 90 degrees, grip down': qMul(qExp([40 * DEG, 0, 0]), qExp([0, 0, 90 * DEG])),
  'pistol, left hand': qMul(qExp([35 * DEG, 0, 0]), qExp([0, 0, -90 * DEG])),
  'held bolt upright': qExp([88 * DEG, 0, 0]),
};

for (const [name, grip] of Object.entries(GRIPS)) {
  test(`aims true with grip: ${name}`, () => {
    const rig = new Rig(grip, 1.1);
    assert.equal(rig.calibrate(), null);
    for (const [x, y] of [[0.5, 0.5], [0.1, 0.1], [0.9, 0.2], [0.25, 0.8], [0.7, 0.6]]) {
      rig.move(x, y);
      assert.ok(Math.abs(rig.aim.x - x) < 0.02, `x ${rig.aim.x} wanted ${x}`);
      assert.ok(Math.abs(rig.aim.y - y) < 0.025, `y ${rig.aim.y} wanted ${y}`);
    }
  });
}

test('twisting the wrist does not move the aim', () => {
  const rig = new Rig(GRIPS['two hands, flat'], -0.4);
  rig.calibrate();
  rig.move(0.7, 0.4);
  rig.move(0.7, 0.4, 35 * DEG);
  assert.ok(Math.abs(rig.aim.x - 0.7) < 0.02 && Math.abs(rig.aim.y - 0.4) < 0.02);
});

test('a constant gyro offset is learned while the controller rests', () => {
  const rig = new Rig(GRIPS['two hands, flat'], 0, [0.4, 0.7, -0.3]);
  rig.hold(6);
  rig.calibrate();
  rig.move(0.5, 0.5);
  const before = rig.aim.x;
  rig.hold(20);
  assert.ok(Math.abs(rig.aim.x - before) < 0.03, `drifted ${rig.aim.x - before}`);
});

test('recentre puts the current pose mid-screen', () => {
  const rig = new Rig(GRIPS['two hands, flat']);
  rig.calibrate();
  rig.move(0.8, 0.3);
  rig.aim.recentre();
  rig.hold(0.2);
  assert.ok(Math.abs(rig.aim.x - 0.5) < 0.01 && Math.abs(rig.aim.y - 0.5) < 0.01);
});

test('calibration rejects three shots at the same spot', () => {
  const rig = new Rig(GRIPS['two hands, flat']);
  assert.match(rig.aim.calibrate([rig.aim.q, rig.aim.q, rig.aim.q]), /too close/);
  assert.equal(rig.aim.calibrated, false);
});

test('a trembling hand with a drifting gyro stays on target for a whole mission', () => {
  const rig = new Rig(GRIPS['tilted up 30 degrees'], 0.3, [0.5, -0.6, 0.4]);
  const tremble = (t) => [Math.sin(t * 25) * 0.002, Math.sin(t * 41 + 1) * 0.002];
  let t = 0;
  const go = (x, y, seconds) => {
    const [x0, y0] = rig.last ?? [0.5, 0.5];
    for (let i = 1; i <= seconds * 250; i++, t += 1 / 250) {
      const k = Math.min(1, i / 60);
      const [a, b] = tremble(t);
      rig.step(rig.at(x0 + (x - x0) * k + a, y0 + (y - y0) * k + b), 1 / 250);
    }
    rig.last = [x, y, 0];
  };
  go(0.5, 0.5, 2);
  rig.calibrate();
  let worst = 0;
  for (let i = 0; i < 240; i++) {
    const x = 0.2 + 0.6 * ((i * 0.618) % 1);
    go(x, 0.3 + 0.4 * ((i * 0.38) % 1), 0.8);
    worst = Math.max(worst, Math.abs(rig.aim.x - x));
  }
  assert.ok(worst < 0.05, `drifted ${worst}`);
});

test('pushing past the edge pulls a drifted aim back, turning away does not', () => {
  const rig = new Rig(GRIPS['two hands, flat']);
  rig.calibrate();
  rig.move(1.3, 0.5, 0, 0.3);
  rig.hold(1);
  assert.ok(rig.aim.x < 1.15, `still at ${rig.aim.x}`);
  const away = new Rig(GRIPS['two hands, flat']);
  away.calibrate();
  away.move(3, 0.5, 0, 0.3);
  away.hold(2);
  away.move(0.5, 0.5, 0, 0.3);
  assert.ok(Math.abs(away.aim.x - 0.5) < 0.05, `came back at ${away.aim.x}`);
});
