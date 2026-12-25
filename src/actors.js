// Enemies, thrown/fired projectiles, and the gunship.
import * as THREE from '../vendor/three.module.min.js';
import { place } from './stage.js';

const rand = (a, b) => a + Math.random() * (b - a);
const ease = (now, goal, rate, dt) => now + (goal - now) * (1 - Math.exp(-rate * dt));
const V = (x = 0, y = 0, z = 0) => new THREE.Vector3(x, y, z);

export const KINDS = {
  grunt: { hp: 1, score: 100, suit: 0x1f6fd0, vest: 0x173a63, wait: [0.9, 2], hit: 0.3, burst: 2, speed: 5.5 },
  elite: { hp: 1, score: 300, suit: 0xd42a22, vest: 0x541012, wait: [0.4, 1], hit: 0.9, burst: 1, speed: 6.5 },
  heavy: { hp: 7, score: 600, suit: 0xe88a1a, vest: 0x3b3f46, wait: [0.6, 1.2], hit: 0.7, burst: 6, speed: 2.8, size: 1.34 },
  bomber: { hp: 1, score: 250, suit: 0x37a34a, vest: 0x1d4426, wait: [0.8, 1.6], speed: 5.5 },
  runner: { hp: 1, score: 500, suit: 0xffd21f, vest: 0xf2f2f2, speed: 6.8 },
};

const mats = new Map();
const mat = (color, extra) => {
  const key = color + JSON.stringify(extra ?? 0);
  if (!mats.has(key)) mats.set(key, new THREE.MeshStandardMaterial({ color, roughness: 0.7, ...extra }));
  return mats.get(key);
};
const geos = new Map();
const cached = (key, make) => { if (!geos.has(key)) geos.set(key, make()); return geos.get(key); };
const box = (w, h, d) => cached(`b${w},${h},${d}`, () => new THREE.BoxGeometry(w, h, d));
const pill = (r, l) => cached(`p${r},${l}`, () => new THREE.CapsuleGeometry(r, l, 4, 10));
const ball = (r) => cached(`s${r}`, () => new THREE.SphereGeometry(r, 16, 12));
const mesh = (geo, material, parent, x = 0, y = 0, z = 0) => {
  const m = new THREE.Mesh(geo, material);
  m.position.set(x, y, z);
  m.castShadow = true;
  parent.add(m);
  return m;
};
const ghost = new THREE.MeshBasicMaterial();
const hitbox = (geo, parent, x, y, z, data) => {
  const m = mesh(geo, ghost, parent, x, y, z);
  m.visible = false;
  m.userData = data;
  return m;
};

export class Enemy {
  state = 'wait';
  alive = true;
  gone = false;
  targets = [];
  #t = 0;
  #crouch = 0;
  #stride = 0;
  #aim = 0;
  #danger = false;
  #shots = 0;
  #flinch = 0;

  constructor(game, stop, spec) {
    this.game = game;
    this.spec = spec;
    this.type = spec.type;
    this.kind = KINDS[spec.type];
    this.hp = this.kind.hp;
    this.goal = place(stop, ...this.#xyz(spec.at));
    this.start = spec.from ? place(stop, ...this.#xyz(spec.from)) : this.goal.clone();
    this.#t = spec.delay ?? 0;
    this.#build();
    this.root.position.copy(this.start);
    this.root.visible = false;
    game.scene.add(this.root);
  }
  #xyz([r, f, y = 0]) { return [r, f, y]; }

  #build() {
    const { suit, vest, size = 1.15 } = this.kind;
    const cloth = mat(suit);
    const dark = mat(vest);
    const black = mat(0x16181c, { roughness: 0.5 });
    const skin = mat(0xc98d68);
    this.root = new THREE.Group();
    this.root.scale.setScalar(size);
    this.upper = new THREE.Group();
    this.upper.position.y = 0.92;
    this.root.add(this.upper);
    this.legs = [-0.12, 0.12].map((x) => {
      const leg = new THREE.Group();
      leg.position.set(x, 0.92, 0);
      mesh(pill(0.095, 0.62), cloth, leg, 0, -0.4, 0);
      mesh(box(0.15, 0.12, 0.3), black, leg, 0, -0.85, 0.05);
      this.root.add(leg);
      return leg;
    });
    mesh(pill(0.2, 0.3), cloth, this.upper, 0, 0.27, 0).scale.set(1.15, 1, 0.75);
    mesh(box(0.48, 0.4, 0.33), dark, this.upper, 0, 0.32, 0);
    mesh(box(0.44, 0.08, 0.32), black, this.upper, 0, 0.03, 0);
    for (const x of [-0.13, 0, 0.13]) mesh(box(0.1, 0.13, 0.06), black, this.upper, x, 0.2, 0.18);
    this.head = new THREE.Group();
    this.head.position.y = 0.74;
    this.upper.add(this.head);
    mesh(ball(0.135), skin, this.head);
    if (this.type === 'runner') {
      mesh(box(0.3, 0.05, 0.3), cloth, this.head, 0, 0.1, 0);
      mesh(box(0.44, 0.34, 0.2), mat(0x9a5a28), this.upper, 0, 0.32, -0.26); // the loot
    } else {
      const lid = mesh(cached('lid', () => new THREE.SphereGeometry(0.17, 16, 10, 0, 7, 0, 1.75)), this.type === 'grunt' ? dark : cloth, this.head, 0, 0.02, -0.01);
      if (this.type === 'heavy') lid.scale.setScalar(1.15);
      mesh(box(0.23, 0.07, 0.08), black, this.head, 0, 0.0, 0.11);
      mesh(box(0.17, 0.08, 0.07), black, this.head, 0, -0.08, 0.09);
    }
    this.arms = new THREE.Group();
    this.arms.position.y = 0.46;
    this.upper.add(this.arms);
    for (const s of [-1, 1]) {
      mesh(ball(0.105), dark, this.arms, s * 0.27, 0, 0);
      const arm = mesh(pill(0.065, 0.42), cloth, this.arms, s * 0.18, -0.04, 0.26);
      arm.rotation.set(Math.PI / 2, 0, s * 0.38);
    }
    this.muzzle = new THREE.Object3D();
    this.muzzle.position.set(0, 0.02, 0.95);
    if (this.type === 'heavy') {
      mesh(box(0.16, 0.2, 0.5), black, this.arms, 0, -0.04, 0.5);
      mesh(cached('mg', () => new THREE.CylinderGeometry(0.06, 0.06, 0.6, 8).rotateX(Math.PI / 2)), mat(0x5a6068, { metalness: 0.7, roughness: 0.35 }), this.arms, 0, 0, 0.8);
      this.muzzle.position.z = 1.1;
    } else if (this.type === 'grunt' || this.type === 'elite') {
      mesh(box(0.06, 0.13, 0.62), black, this.arms, 0, 0, 0.56);
      mesh(box(0.045, 0.2, 0.08), black, this.arms, 0, -0.12, 0.55);
    } else if (this.type === 'bomber') {
      this.nade = mesh(ball(0.09), mat(0x20301c), this.arms, 0.12, 0.04, 0.5);
    }
    this.arms.add(this.muzzle);
    this.targets.push(
      hitbox(box(0.64, 0.78, 0.5), this.upper, 0, 0.24, 0.05, { enemy: this }),
      hitbox(ball(0.21), this.head, 0, 0.02, 0, { enemy: this, head: true }),
      hitbox(box(0.48, 0.92, 0.4), this.root, 0, 0.46, 0, { enemy: this, legs: true }),
    );
  }

  get muzzlePoint() { return this.muzzle.getWorldPosition(V()); }
  get chest() { return this.upper.localToWorld(V(0, 0.4, 0)); }

  update(dt) {
    const { game, spec, kind } = this;
    const eye = game.camera.position;
    this.#t -= dt;
    let crouch = 0;
    let aim = 0;
    let running = false;

    switch (this.state) {
      case 'wait':
        if (this.#t > 0) return;
        this.root.visible = true;
        this.state = spec.rise ? 'rise' : 'enter';
        this.#t = 0.4;
        if (spec.rise) this.#crouch = 1;
        break;
      case 'rise':
        if (this.#t <= 0) this.#rest(0.5);
        break;
      case 'enter': {
        running = true;
        const step = this.goal.clone().sub(this.root.position);
        const d = step.length();
        this.root.rotation.y = Math.atan2(step.x, step.z);
        if (d < kind.speed * dt * 1.1) {
          this.root.position.copy(this.goal);
          if (this.type === 'runner') { this.remove(); return; }
          this.#rest(0.55);
        } else this.root.position.addScaledVector(step, (kind.speed * dt) / d);
        break;
      }
      case 'rest':
        crouch = spec.duck ? 1 : 0;
        aim = 0.35;
        if (this.#t <= 0) {
          this.state = 'aim';
          const { hit, warn } = game.difficulty;
          this.#danger = this.type !== 'bomber' && Math.random() < kind.hit * hit && game.claimThreat(0.8 * warn);
          this.#t = (this.#danger ? 0.8 : 0.55) * warn;
          this.#shots = kind.burst ?? 1;
          if (this.#danger) game.warn(this, this.#t);
        }
        break;
      case 'aim':
        aim = 1;
        if (this.#t <= 0) this.#fire();
        break;
      case 'dead':
        this.#die(dt);
        return;
    }

    // Pose
    this.#crouch = ease(this.#crouch, crouch, 13, dt);
    this.#aim = ease(this.#aim, running ? 0.2 : aim, 14, dt);
    this.#flinch = Math.max(0, this.#flinch - dt * 5);
    if (!running) {
      const face = Math.atan2(eye.x - this.root.position.x, eye.z - this.root.position.z);
      let d = face - this.root.rotation.y;
      d = Math.atan2(Math.sin(d), Math.cos(d));
      this.root.rotation.y += d * Math.min(1, dt * 12);
    }
    this.#stride += dt * kind.speed * 2.3;
    const swing = running ? Math.sin(this.#stride) * 0.85 : 0;
    this.legs[0].rotation.x = ease(this.legs[0].rotation.x, swing, 20, dt);
    this.legs[1].rotation.x = ease(this.legs[1].rotation.x, -swing, 20, dt);
    for (const leg of this.legs) { leg.scale.y = 1 - this.#crouch * 0.78; leg.position.y = 0.92 - this.#crouch * 0.72; }
    this.upper.position.y = 0.92 - this.#crouch * 0.72 + (running ? Math.abs(Math.cos(this.#stride)) * 0.05 : 0);
    this.upper.rotation.x = (running ? 0.25 : 0.05) - this.#flinch * 0.5;
    this.arms.rotation.x = (1 - this.#aim) * 0.85;
  }

  #rest(scale = 1) {
    this.state = 'rest';
    this.#t = rand(...this.kind.wait) * scale;
  }

  #fire() {
    const { game } = this;
    if (this.type === 'bomber') {
      game.throwGrenade(this.arms.localToWorld(V(0.1, 0.3, 0.4)));
      this.#rest(2.2);
      return;
    }
    game.enemyFire(this, this.#danger);
    this.#danger = false; // only the first round of a burst is on target
    this.#shots--;
    if (this.#shots > 0) this.#t = 0.13;
    else this.#rest();
  }

  hurt(damage, head, from) {
    if (!this.alive) return;
    this.hp -= head ? damage * 3 : damage;
    this.#flinch = 1;
    if (this.hp > 0) return;
    this.alive = false;
    this.state = 'dead';
    this.#t = 0;
    this.fall = this.root.position.clone().sub(from).setY(0).normalize();
    this.spin = rand(-1.4, 1.4);
    if (this.nade) this.nade.visible = false;
  }

  #die(dt) {
    const age = -this.#t;
    const k = Math.min(1, age / 0.5);
    this.root.rotation.order = 'YXZ';
    this.root.rotation.x = -1.5 * (1 - (1 - k) ** 2);
    if (k < 1) {
      this.root.position.addScaledVector(this.fall, dt * 2.6 * (1 - k));
      this.root.rotation.y += this.spin * dt;
    }
    this.root.position.y = this.goal.y + Math.sin(k * Math.PI) * 0.35 + k * 0.15;
    for (const leg of this.legs) { leg.scale.y = 1; leg.position.y = 0.92; leg.rotation.x = -0.35 * k; }
    this.upper.position.y = 0.92;
    this.arms.rotation.x = 0.85 - k * 2.6;
    if (age > 1.6) { // blink out, arcade style
      this.root.visible = Math.floor(age * 16) % 2 === 0;
      if (age > 2.1) this.remove();
    }
  }

  remove() {
    this.gone = true;
    this.alive = false;
    this.game.scene.remove(this.root);
  }
}

/** Grenade or missile homing on the player. Can be shot out of the air. */
export class Projectile {
  alive = true;
  #t = 0;
  #puff = 0;

  constructor(game, from, { missile = false, time = 2.1, arc = 3.4, delay = 0 } = {}) {
    this.game = game;
    this.from = from.clone();
    this.time = time;
    this.arc = arc;
    this.missile = missile;
    this.#t = -delay;
    this.root = new THREE.Group();
    if (missile) {
      mesh(cached('msl', () => new THREE.CylinderGeometry(0.12, 0.12, 0.8, 10).rotateX(Math.PI / 2)), mat(0xe8e8e8), this.root);
      mesh(cached('tip', () => new THREE.ConeGeometry(0.12, 0.3, 10).rotateX(Math.PI / 2)), mat(0xe02a1c, { emissive: 0x801008 }), this.root, 0, 0, 0.55);
    } else mesh(ball(0.14), mat(0x35502c, { emissive: 0x401000 }), this.root);
    this.halo = new THREE.Sprite(new THREE.SpriteMaterial({ map: game.fx.red, blending: THREE.AdditiveBlending, depthWrite: false }));
    this.root.add(this.halo);
    this.targets = [hitbox(ball(missile ? 0.62 : 0.5), this.root, 0, 0, 0, { projectile: this })];
    this.root.position.copy(from);
    this.root.visible = false;
    game.scene.add(this.root);
  }

  update(dt) {
    this.#t += dt;
    if (this.#t < 0) return;
    if (!this.root.visible) {
      this.root.visible = true;
      if (this.missile) this.game.sound.enemyShot(0, true);
    }
    const k = this.#t / this.time;
    const goal = this.game.stand;
    const p = this.root.position;
    const old = p.clone();
    p.lerpVectors(this.from, goal, k);
    p.y += Math.sin(k * Math.PI) * this.arc;
    if (this.missile) this.root.lookAt(p.clone().multiplyScalar(2).sub(old));
    this.halo.scale.setScalar(0.9 + Math.sin(this.#t * 22) * 0.25);
    this.#puff -= dt;
    if (this.missile && this.#puff < 0) {
      this.#puff = 0.04;
      this.game.fx.sprite(p, { map: this.game.fx.smoke, additive: false, from: 0.25, to: 0.9, time: 0.5, opacity: 0.6 });
    }
    if (k >= 1) { this.remove(); this.game.blastPlayer(p); }
  }

  remove() { this.alive = false; this.game.scene.remove(this.root); }
}

/** End boss: a gunship that hovers beyond the pier. */
export class Gunship {
  max = 85;
  hp = 85;
  alive = true;
  gone = false;
  sustained = true; // the warning ring stays up for the whole burst
  state = 'arrive';
  targets = [];
  #t = 3;
  #time = 0;
  #shots = 0;
  #calls = [0.7, 0.4, 0.2];
  #next = 'guns';
  #flash = 0;

  constructor(game, stop) {
    this.game = game;
    this.stop = stop;
    this.#build();
    this.root.position.copy(place(stop, -30, 60, 24));
    this.goal = place(stop, 0, 25, 6.5);
    game.scene.add(this.root);
  }

  #build() {
    this.root = new THREE.Group();
    this.paint = new THREE.MeshStandardMaterial({ color: 0x4a5a4e, roughness: 0.5, metalness: 0.35 });
    const dark = mat(0x1c2023, { roughness: 0.4, metalness: 0.4 });
    const stripe = mat(0xd42a22);
    const glass = mat(0xffa040, { roughness: 0.05, metalness: 0.6, emissive: 0x5a2400 });
    const r = this.root;
    const body = mesh(pill(1.15, 3), this.paint, r);
    body.rotation.x = Math.PI / 2;
    body.scale.set(0.9, 1, 1.05);
    const nose = mesh(ball(0.95), glass, r, 0, 0.25, 1.95);
    nose.scale.set(0.8, 0.8, 1.05);
    mesh(box(1.5, 0.9, 2.2), this.paint, r, 0, 1.15, -0.3);
    for (const s of [-1, 1]) {
      mesh(box(0.5, 0.55, 1.5), dark, r, s * 0.7, 1.25, 0.2);
      mesh(box(1.9, 0.14, 0.9), this.paint, r, s * 1.75, -0.15, -0.2);
      const pod = mesh(cached('pod', () => new THREE.CylinderGeometry(0.32, 0.32, 1.5, 12).rotateX(Math.PI / 2)), dark, r, s * 2.3, -0.45, 0);
      mesh(cached('podtip', () => new THREE.CylinderGeometry(0.28, 0.28, 0.05, 12).rotateX(Math.PI / 2)), stripe, pod, 0, 0, 0.77);
      mesh(box(0.1, 0.1, 3), dark, r, s * 0.95, -1.5, 0.2);
      for (const z of [-0.6, 0.9]) mesh(box(0.08, 0.6, 0.08), dark, r, s * 0.9, -1.2, z);
      mesh(box(0.06, 0.3, 2.4), stripe, r, s * 1.04, 0.1, -0.5);
    }
    const tail = mesh(cached('tail', () => new THREE.CylinderGeometry(0.28, 0.6, 5, 10).rotateX(Math.PI / 2)), this.paint, r, 0, 0.45, -4.4);
    tail.rotation.x = Math.PI;
    mesh(box(0.14, 1.9, 1), stripe, r, 0, 1.3, -6.7);
    mesh(box(2.2, 0.1, 0.6), this.paint, r, 0, 0.5, -6.2);
    mesh(box(0.2, 0.7, 0.2), dark, r, 0, 1.9, -0.3);
    this.rotor = new THREE.Group();
    this.rotor.position.set(0, 2.25, -0.3);
    for (let i = 0; i < 2; i++) mesh(box(11, 0.05, 0.4), dark, this.rotor).rotation.y = (i * Math.PI) / 2;
    const disc = mesh(cached('disc', () => new THREE.CircleGeometry(5.5, 40).rotateX(-Math.PI / 2)), new THREE.MeshBasicMaterial({ color: 0x20242a, transparent: true, opacity: 0.18, side: THREE.DoubleSide, depthWrite: false }), this.rotor);
    disc.castShadow = false;
    r.add(this.rotor);
    this.gun = mesh(box(0.35, 0.35, 0.8), dark, r, 0, -1.15, 1.7);
    mesh(cached('gat', () => new THREE.CylinderGeometry(0.13, 0.13, 1.1, 8).rotateX(Math.PI / 2)), dark, this.gun, 0, 0, 0.8);
    this.muzzle = new THREE.Object3D();
    this.muzzle.position.set(0, 0, 1.4);
    this.gun.add(this.muzzle);
    this.targets.push(
      hitbox(box(2.4, 2.8, 5), r, 0, 0.3, 0, { boss: this }),
      hitbox(box(0.8, 1.6, 5), r, 0, 0.6, -4.6, { boss: this }),
      hitbox(box(5.2, 0.9, 1.6), r, 0, -0.3, 0, { boss: this }),
      hitbox(ball(1.05), r, 0, 0.25, 2.15, { boss: this, head: true }), // cockpit
    );
  }

  get muzzlePoint() { return this.muzzle.getWorldPosition(V()); }

  update(dt) {
    const { game } = this;
    this.#time += dt;
    this.#t -= dt;
    this.rotor.rotation.y += dt * 26;
    this.#flash = Math.max(0, this.#flash - dt * 8);
    this.paint.emissive.setRGB(this.#flash * 0.8, this.#flash * 0.5, this.#flash * 0.3);

    if (this.state === 'dead') { this.#crash(dt); return; }

    const bob = V(Math.sin(this.#time * 1.1) * 0.7, Math.sin(this.#time * 1.7) * 0.4, 0);
    const want = this.goal.clone().add(bob);
    const move = want.sub(this.root.position);
    this.root.position.addScaledVector(move, 1 - Math.exp(-1.6 * dt));
    const eye = game.camera.position;
    const p = this.root.position;
    this.root.rotation.order = 'YXZ';
    this.root.rotation.y = Math.atan2(eye.x - p.x, eye.z - p.z);
    this.root.rotation.x = 0.18;
    const side = move.dot(V(Math.cos(this.stop.yaw), 0, -Math.sin(this.stop.yaw)));
    this.root.rotation.z = ease(this.root.rotation.z, THREE.MathUtils.clamp(side * 0.07, -0.4, 0.4), 4, dt);

    if (this.hp / this.max < 0.35 && Math.random() < dt * 14) {
      game.fx.sprite(this.root.localToWorld(V(0.6, 1.4, -0.5)), { map: game.fx.smoke, additive: false, from: 0.6, to: 3, time: 1.1, rise: 2, opacity: 0.7 });
    }
    if (this.#t > 0) return;
    const { warn } = game.difficulty;
    switch (this.state) {
      case 'arrive':
      case 'move':
        this.state = this.#next;
        this.#next = this.#next === 'guns' ? 'missiles' : 'guns';
        if (this.state === 'guns') { this.#shots = 14; this.#t = 1.05 * warn; game.warn(this, this.#t, 2.2); }
        else { this.#shots = this.hp / this.max < 0.5 ? 4 : 3; this.#t = 0.5; }
        break;
      case 'guns':
        game.enemyFire(this, this.#shots % 5 === 4);
        this.#shots--;
        this.#t = 0.085;
        if (this.#shots <= 0) { game.ui.unmark(this); this.#reposition(); }
        break;
      case 'missiles':
        for (let i = 0; i < this.#shots; i++) {
          game.launch(this.root.localToWorld(V(i % 2 ? 2.3 : -2.3, -0.45, 1)), { missile: true, time: 2.5 * warn, arc: i % 2 ? 1.5 : 3, delay: i * 0.55 });
        }
        this.#reposition(1.6);
        break;
    }
  }

  #reposition(extra = 0) {
    this.state = 'move';
    this.goal = place(this.stop, rand(-9, 9), rand(19, 27), rand(4.5, 9));
    this.#t = rand(1.6, 2.4) + extra;
  }

  hurt(damage, cockpit) {
    if (!this.alive || this.state === 'arrive') return;
    this.hp -= cockpit ? damage * 1.5 : damage;
    this.#flash = 1;
    if (this.#calls.length && this.hp / this.max < this.#calls[0]) { this.#calls.shift(); this.game.reinforce(); }
    if (this.hp > 0) return;
    this.hp = 0;
    this.alive = false;
    this.state = 'dead';
    this.#t = 0;
    this.#shots = 0;
  }

  #crash(dt) {
    const age = -this.#t;
    this.root.rotation.y += dt * (2 + age * 3);
    this.root.rotation.z += dt * 0.25;
    this.root.position.y -= dt * age * 3.2;
    if (age > this.#shots * 0.22) {
      this.#shots++;
      this.game.boom(this.root.localToWorld(V(rand(-1, 1), rand(0, 1), rand(-3, 2))), 0.8);
    }
    if (this.root.position.y < 0.8 || age > 3) {
      this.game.boom(this.root.position, 2.4);
      this.remove();
    }
  }

  remove() { this.gone = true; this.alive = false; this.game.scene.remove(this.root); }
}
