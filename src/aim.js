// Turns gyro + accelerometer into a light-gun style screen position.
//
// Orientation is tracked as a full quaternion and calibrated by shooting three
// targets, so it does not matter how the controller is held: flat in two hands,
// rolled sideways like a pistol, or anything in between.
//
// Frames: controller X right, Y out of the face, Z toward the player.
//         world Y up; heading is arbitrary (there is no magnetometer).

const DEG = Math.PI / 180;
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const len = (a) => Math.hypot(a[0], a[1], a[2]);
const unit = (a) => { const l = len(a) || 1; return [a[0] / l, a[1] / l, a[2] / l]; };

export const qMul = (a, b) => [ // [x, y, z, w]
  a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
  a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
  a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
  a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
];
export const qConj = (q) => [-q[0], -q[1], -q[2], q[3]];
export const qRot = (q, v) => {
  const t = cross(q, v).map((n) => n * 2);
  const u = cross(q, t);
  return [v[0] + q[3] * t[0] + u[0], v[1] + q[3] * t[1] + u[1], v[2] + q[3] * t[2] + u[2]];
};
/** Rotation vector (axis * radians) to quaternion. */
export const qExp = (v) => {
  const a = len(v);
  const s = a < 1e-9 ? 0.5 : Math.sin(a / 2) / a;
  return [v[0] * s, v[1] * s, v[2] * s, Math.cos(a / 2)];
};
const qLog = (q) => {
  const sign = q[3] < 0 ? -1 : 1;
  const s = len(q);
  if (s < 1e-9) return [0, 0, 0];
  const k = (sign * 2 * Math.atan2(s, Math.abs(q[3]))) / s;
  return [q[0] * k, q[1] * k, q[2] * k];
};
const qNorm = (q) => { const l = Math.hypot(...q); return q.map((n) => n / l); };
const wrap = (a) => Math.atan2(Math.sin(a), Math.cos(a));

const UP = [0, 1, 0];

/** Where the three calibration targets sit, as fractions of the screen. */
export const TARGETS = [[0.5, 0.5], [0.12, 0.16], [0.88, 0.84]];

export class MotionAim {
  q = [0, 0, 0, 1];
  calibrated = false;
  sensitivity = 1;
  x = 0.5; // screen fractions, 0..1 on screen, can run past the edges
  y = 0.5;

  #bias = [0, 0, 0];
  #rest = { t: 0, n: 0, sum: [0, 0, 0], squares: 0 };
  #learned = 0; // seconds of evidence behind the offset
  #settled = false;
  #barrel = [0, 0, -1]; // aim direction in controller space
  #forward = [0, 0, -1];
  #right = [1, 0, 0];
  #gain = [1.4, 2.4]; // screen fractions per tan(angle)
  #offset = [0, 0]; // radians, set by recentre()
  #history = [];
  #clock = 0;
  #speed = 0;

  /** gyro in deg/s, accel in g, dt in seconds from the controller's own clock. */
  update(gyro, accel, dt) {
    if (!(dt > 0)) return;
    this.#clock += dt;
    this.#trackBias(gyro, accel, dt);
    const w = [0, 1, 2].map((i) => (gyro[i] - this.#bias[i]) * DEG * dt);
    this.q = qMul(this.q, qExp(w));

    // Pull pitch/roll toward gravity. The correction axis is horizontal, so it
    // never touches yaw. Ignored while shaking (recoil rumble, fast swings).
    const g = len(accel);
    if (g > 0.5 && g < 2) {
      const error = cross(unit(qRot(this.q, accel)), UP);
      const trust = Math.max(0, 1 - Math.abs(g - 1) / 0.12);
      const rate = this.#settled ? 0.6 * trust : 40;
      const k = Math.min(1, rate * dt);
      this.q = qMul(qExp(error.map((n) => n * k)), this.q);
      if (!this.#settled && this.#clock > 0.4) this.#settled = true;
    }
    this.q = qNorm(this.q);
    this.#project(dt);
  }

  /**
   * Learn the gyro's zero offset from half seconds that went nowhere on average.
   * In the hand that only works until calibration: once there's a crosshair to
   * follow, players steer against drift without noticing, which hides it. After
   * that only a controller lying still, without any tremble, counts.
   */
  #trackBias(gyro, accel, dt) {
    const rest = this.#rest;
    rest.t += dt;
    rest.n++;
    for (let i = 0; i < 3; i++) rest.sum[i] += gyro[i];
    rest.squares += dot(gyro, gyro);
    if (Math.abs(len(accel) - 1) > 0.15) rest.t = 9; // being waved about: discard
    if (rest.t < 0.5) return;
    const mean = rest.sum.map((n) => n / rest.n);
    const tremble = Math.sqrt(Math.max(0, rest.squares / rest.n - dot(mean, mean)));
    const drift = [0, 1, 2].map((i) => mean[i] - this.#bias[i]);
    const flat = tremble < 0.5;
    if (rest.t < 9 && len(drift) < 3 && (flat || (tremble < 7 && !this.calibrated))) {
      const k = flat ? Math.max(0.5, rest.t / (this.#learned + rest.t)) : rest.t / (this.#learned + rest.t);
      this.#learned += rest.t;
      for (let i = 0; i < 3; i++) this.#bias[i] += drift[i] * k;
    }
    this.#rest = { t: 0, n: 0, sum: [0, 0, 0], squares: 0 };
  }

  #angles(q = this.q) {
    const d = qRot(q, this.#barrel);
    return [
      Math.atan2(dot(d, this.#right), dot(d, this.#forward)),
      Math.asin(Math.max(-1, Math.min(1, d[1]))),
    ];
  }

  #project(dt) {
    const limit = 75 * DEG;
    const clamp = (a) => Math.max(-limit, Math.min(limit, a));
    const [yaw, pitch] = this.#angles();
    let tx = 0.5 + Math.tan(clamp(wrap(yaw - this.#offset[0]))) * this.#gain[0] * this.sensitivity;
    // Pushing just past a side edge drags the picture along, slowly, so any drift
    // left over can be shoved back. Further out is pointing away: leave it alone.
    const past = Math.max(tx - 1.12, -0.12 - tx, 0);
    if (past > 0 && past < 0.5) {
      const k = Math.sign(tx - 0.5) * Math.sign(this.#gain[0]);
      this.#offset[0] += k * Math.min(12 * DEG * dt, past / Math.abs(this.#gain[0] * this.sensitivity));
      tx = 0.5 + Math.tan(clamp(wrap(yaw - this.#offset[0]))) * this.#gain[0] * this.sensitivity;
    }
    const ty = 0.5 - Math.tan(clamp(pitch - this.#offset[1])) * this.#gain[1] * this.sensitivity;
    // Speed-adaptive smoothing: steady when still, no lag when swinging.
    const v = Math.hypot(tx - this.x, ty - this.y) / dt;
    this.#speed += (v - this.#speed) * Math.min(1, dt * 30);
    const cutoff = 4 + this.#speed * 25;
    const a = 1 - Math.exp(-2 * Math.PI * cutoff * dt);
    this.x += (tx - this.x) * a;
    this.y += (ty - this.y) * a;
    this.#history.push([this.#clock, this.x, this.y, this.q]);
    while (this.#history.length > 2 && this.#history[0][0] < this.#clock - 0.12) this.#history.shift();
  }

  /** Aim from just before the trigger broke, so squeezing R2 can't drag the shot. */
  steady(seconds = 0.035) {
    const at = this.#clock - seconds;
    for (let i = this.#history.length - 1; i >= 0; i--) {
      if (this.#history[i][0] <= at) return [this.#history[i][1], this.#history[i][2]];
    }
    return [this.x, this.y];
  }

  /** Orientation from just before the trigger broke, for calibration shots. */
  steadyPose(seconds = 0.05) {
    return this.#history.find((h) => h[0] >= this.#clock - seconds)?.[3] ?? this.q;
  }

  /**
   * Solve the mapping from orientations captured on each of TARGETS.
   * Returns null when it worked, or a message for the player.
   */
  calibrate([centre, topLeft, bottomRight]) {
    const sweep = qLog(qMul(bottomRight, qConj(topLeft)));

    // Screen direction: the trigger edge points at the screen in every normal
    // grip, so flatten it onto the horizon. Held straight up there is nothing
    // to flatten; use the axis the player pitched around between the corners.
    const nose = qRot(centre, [0, 0, -1]);
    let forward = [nose[0], 0, nose[2]];
    if (len(forward) < 0.35) {
      const right = [-sweep[0], 0, -sweep[2]];
      if (len(right) < 3 * DEG) return 'Those shots were too close together. Aim at each target and try again.';
      forward = cross(UP, unit(right));
    }
    const saved = [this.#forward, this.#right, this.#barrel];
    this.#forward = unit(forward);
    this.#right = cross(this.#forward, UP);
    this.#barrel = qRot(qConj(centre), this.#forward);

    const [yawA, pitchA] = this.#angles(topLeft);
    const [yawB, pitchB] = this.#angles(bottomRight);
    const spanX = Math.tan(yawB) - Math.tan(yawA);
    const spanY = Math.tan(pitchA) - Math.tan(pitchB);
    const failed = Math.abs(yawA) > 1.2 || Math.abs(yawB) > 1.2
      ? 'That swing was too wide. Stand further back and try again.'
      : spanX < 0.07 || spanY < 0.035
        ? 'Those shots were too close together. Aim at each target and try again.'
        : null;
    if (failed) {
      [this.#forward, this.#right, this.#barrel] = saved;
      return failed;
    }
    this.#gain = [(TARGETS[2][0] - TARGETS[1][0]) / spanX, (TARGETS[2][1] - TARGETS[1][1]) / spanY];
    this.#offset = [0, 0];
    this.#history = [];
    this.calibrated = true;
    return null;
  }

  /** Make the current pose the centre of the screen. Cancels yaw drift mid-game. */
  recentre() {
    this.#offset = this.#angles();
    this.x = this.y = 0.5;
    this.#history = [];
  }
}
