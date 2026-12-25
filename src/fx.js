// Pooled sparks, sprites and tracers.
import * as THREE from '../vendor/three.module.min.js';

const SPARKS = 700;
const v = new THREE.Vector3();

function glow(stops) {
  const c = document.createElement('canvas');
  c.width = c.height = 128;
  const ctx = c.getContext('2d');
  const grad = ctx.createRadialGradient(64, 64, 0, 64, 64, 64);
  for (const [o, color] of stops) grad.addColorStop(o, color);
  ctx.fillStyle = grad;
  ctx.fillRect(0, 0, 128, 128);
  const t = new THREE.CanvasTexture(c);
  t.colorSpace = THREE.SRGBColorSpace;
  return t;
}

export class Effects {
  #i = 0;
  #sprites = [];
  #tracers = [];

  constructor(scene) {
    this.scene = scene;
    this.pos = new Float32Array(SPARKS * 3).fill(-999);
    this.col = new Float32Array(SPARKS * 3);
    this.vel = new Float32Array(SPARKS * 3);
    this.life = new Float32Array(SPARKS);
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.BufferAttribute(this.pos, 3));
    geo.setAttribute('color', new THREE.BufferAttribute(this.col, 3));
    this.points = new THREE.Points(geo, new THREE.PointsMaterial({ size: 0.09, vertexColors: true, blending: THREE.AdditiveBlending, transparent: true, depthWrite: false }));
    this.points.frustumCulled = false;
    scene.add(this.points);
    this.fire = glow([[0, 'rgba(255,255,235,1)'], [0.25, 'rgba(255,214,110,.95)'], [0.6, 'rgba(255,96,20,.5)'], [1, 'rgba(120,20,0,0)']]);
    this.smoke = glow([[0, 'rgba(70,58,58,.8)'], [0.5, 'rgba(50,42,46,.45)'], [1, 'rgba(30,26,30,0)']]);
    this.red = glow([[0, 'rgba(255,255,255,1)'], [0.18, 'rgba(255,90,70,1)'], [0.5, 'rgba(255,10,10,.45)'], [1, 'rgba(255,0,0,0)']]);
  }

  sparks(at, count, color = [1, 0.75, 0.35], speed = 5, up = 1.5) {
    for (let n = 0; n < count; n++) {
      const i = this.#i = (this.#i + 1) % SPARKS;
      v.randomDirection().multiplyScalar(speed * (0.3 + Math.random() * 0.7));
      this.pos.set([at.x, at.y, at.z], i * 3);
      this.vel.set([v.x, v.y + up, v.z], i * 3);
      this.col.set(color, i * 3);
      this.life[i] = 0.25 + Math.random() * 0.45;
    }
  }

  sprite(at, { map = this.fire, from = 0.3, to = 1, time = 0.1, additive = true, rise = 0, delay = 0, opacity = 1 } = {}) {
    const m = new THREE.SpriteMaterial({ map, transparent: true, depthWrite: false, opacity: 0, rotation: Math.random() * 6, blending: additive ? THREE.AdditiveBlending : THREE.NormalBlending });
    const s = new THREE.Sprite(m);
    s.position.copy(at);
    s.scale.setScalar(from);
    this.scene.add(s);
    this.#sprites.push({ s, from, to, time, rise, opacity, age: -delay });
    return s;
  }

  explosion(at, size = 1) {
    const j = () => v.randomDirection().multiplyScalar(0.7 * size).add(at).clone();
    this.sprite(at, { from: size, to: 6 * size, time: 0.28 });
    for (let i = 0; i < 6; i++) this.sprite(j(), { from: 0.8 * size, to: 3.2 * size, time: 0.35 + Math.random() * 0.25, delay: Math.random() * 0.1 });
    for (let i = 0; i < 6; i++) this.sprite(j(), { map: this.smoke, additive: false, from: 1.2 * size, to: 5 * size, time: 1.3 + Math.random() * 0.6, rise: 1.8, delay: 0.12, opacity: 0.8 });
    this.sparks(at, 70, [1, 0.6, 0.2], 13 * size, 4);
  }

  tracer(from, to, { color = 0xffe0a0, time = 0.09, width = 0.03, length = 0.35 } = {}) {
    const m = new THREE.Mesh(new THREE.BoxGeometry(width, width, 1), new THREE.MeshBasicMaterial({ color, blending: THREE.AdditiveBlending, transparent: true, depthWrite: false, fog: false }));
    m.lookAt(v.copy(to).sub(from));
    this.scene.add(m);
    this.#tracers.push({ m, from: from.clone(), to: to.clone(), time, age: 0, length });
  }

  update(dt) {
    for (let i = 0; i < SPARKS; i++) {
      if (this.life[i] <= 0) continue;
      this.life[i] -= dt;
      const o = i * 3;
      if (this.life[i] <= 0) { this.pos[o + 1] = -999; continue; }
      this.vel[o + 1] -= 14 * dt;
      for (let a = 0; a < 3; a++) this.pos[o + a] += this.vel[o + a] * dt;
      if (this.pos[o + 1] < 0.03) { this.pos[o + 1] = 0.03; this.vel[o + 1] *= -0.4; }
      for (let a = 0; a < 3; a++) this.col[o + a] *= 1 - 2.2 * dt;
    }
    this.points.geometry.attributes.position.needsUpdate = true;
    this.points.geometry.attributes.color.needsUpdate = true;

    this.#sprites = this.#sprites.filter((p) => {
      p.age += dt;
      if (p.age < 0) return true;
      const k = p.age / p.time;
      if (k >= 1) { this.scene.remove(p.s); p.s.material.dispose(); return false; }
      p.s.scale.setScalar(p.from + (p.to - p.from) * (1 - (1 - k) ** 2));
      p.s.material.opacity = (1 - k * k) * p.opacity;
      p.s.position.y += p.rise * dt;
      return true;
    });
    this.#tracers = this.#tracers.filter((t) => {
      t.age += dt;
      const k = t.age / t.time;
      if (k >= 1) { this.scene.remove(t.m); t.m.geometry.dispose(); t.m.material.dispose(); return false; }
      t.m.scale.z = Math.max(0.5, t.from.distanceTo(t.to) * t.length);
      t.m.position.lerpVectors(t.from, t.to, k);
      return true;
    });
  }
}
