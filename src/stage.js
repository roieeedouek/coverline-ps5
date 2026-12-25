// Builds Pier 9: container yard -> crane yard -> warehouse -> loading dock -> pier.
// Every combat stop has a local frame: r = metres right, f = metres forward, y = up.
import * as THREE from '../vendor/three.module.min.js';

const RAD = Math.PI / 180;
const EAST = -90 * RAD;

const g = (at, from, extra = {}) => ({ type: 'grunt', at, from, ...extra });
const e = (at, from, extra = {}) => ({ type: 'elite', at, from, ...extra });
const h = (at, from, extra = {}) => ({ type: 'heavy', at, from, ...extra });
const b = (at, from, extra = {}) => ({ type: 'bomber', at, from, ...extra });
const run = (at, from, extra = {}) => ({ type: 'runner', at, from, ...extra });
const duck = { duck: true };
const rise = { rise: true, duck: true };

export const STOPS = [
  {
    name: 'CONTAINER YARD', x: 0, z: 0, yaw: 0, side: 1, time: 45, via: [],
    waves: [
      [g([-3.4, 14], [-9, 16], duck), g([3.6, 15], [9.5, 16.5], { delay: 0.7, ...duck })],
      [e([5, 21, 2.6], null, rise), g([-1.6, 18], [-4, 27], { delay: 0.5 }), g([-3.4, 14], [-9, 16], { delay: 1.4, ...duck })],
      [run([12, 18], [-12, 18]), g([3.6, 15], [9.5, 16.5], { delay: 0.6, ...duck }), e([-5, 21, 2.6], null, { delay: 1, ...rise })],
    ],
  },
  {
    name: 'CRANE YARD', x: 0, z: -36, yaw: 0, side: -1, time: 45, via: [],
    waves: [
      [g([-4.2, 13], [-9, 15], duck), g([2.8, 16], [8.5, 17.5], { delay: 0.4 }), e([5.4, 23, 2.6], null, { delay: 1, ...rise })],
      [g([-1.5, 20], [-5, 29]), g([4.4, 12], [9, 14], { delay: 0.5, ...duck }), g([-4.2, 13], [-9, 15], { delay: 1, ...duck }), run([-12, 17], [12, 17], { delay: 1.6 })],
      [h([1.2, 17], [6, 28]), e([-5.4, 23, 2.6], null, { delay: 0.8, ...rise }), g([4.4, 12], [9, 14], { delay: 1.4, ...duck })],
    ],
  },
  {
    name: 'WAREHOUSE', x: 13, z: -72, yaw: EAST, side: 1, time: 50, via: [[0, -60], [1.5, -71]],
    waves: [
      [g([-3.6, 12], [-10, 13], duck), g([3.8, 14], [10, 15], { delay: 0.3, ...duck }), g([0, 20], [-7, 25], { delay: 0.9 })],
      [e([-5, 26, 3.6], [-12, 26, 3.6]), e([5, 26, 3.6], [12, 26, 3.6], { delay: 0.8 }), b([-1.8, 21], [-8, 24], { delay: 1.2 })],
      [b([3.8, 14], [10, 15], duck), g([-3.6, 12], [-10, 13], { delay: 0.4, ...duck }), h([0.4, 19], [7, 25], { delay: 0.9 }), run([12, 26, 3.6], [-12, 26, 3.6], { delay: 2 })],
    ],
  },
  {
    name: 'LOADING DOCK', x: 50, z: -72, yaw: EAST, side: -1, time: 50, via: [[32, -72]],
    waves: [
      [g([-4, 13], [-10, 14], duck), e([3.6, 12], [10, 13], { delay: 0.3, ...duck }), g([1, 19], [5, 28], { delay: 0.8 }), g([-1.6, 22], [-5, 29], { delay: 1.2 })],
      [h([-1.4, 17], [-9, 21]), b([6, 20, 1.25], [10, 22, 1.25], { delay: 0.6 }), e([3.6, 12], [10, 13], { delay: 1.3, ...duck })],
      [h([1.6, 15], [9, 19]), h([-2, 20], [-9, 21], { delay: 0.8 }), e([-4, 13], [-10, 14], { delay: 1.2, ...duck }), run([-13, 23.5], [13, 23.5], { delay: 1.8 })],
    ],
  },
  { name: 'PIER 9', x: 84, z: -72, yaw: EAST, side: 1, time: 80, via: [[66, -72]], boss: true, waves: [[]] },
];

/** Local stop coordinates to world. */
export function place(stop, r, f, y = 0, out = new THREE.Vector3()) {
  const s = Math.sin(stop.yaw);
  const c = Math.cos(stop.yaw);
  return out.set(stop.x + c * r - s * f, y, stop.z - s * r - c * f);
}

// ---------- textures ----------

function canvas(w, h, draw, repeat) {
  const c = document.createElement('canvas');
  c.width = w;
  c.height = h;
  draw(c.getContext('2d'), w, h);
  const t = new THREE.CanvasTexture(c);
  t.colorSpace = THREE.SRGBColorSpace;
  t.anisotropy = 8;
  if (repeat) {
    t.wrapS = t.wrapT = THREE.RepeatWrapping;
    t.repeat.set(...repeat);
  }
  return t;
}
const speckle = (ctx, w, h, n, alpha) => {
  for (let i = 0; i < n; i++) {
    ctx.fillStyle = `rgba(${Math.random() < 0.6 ? '0,0,0' : '255,255,255'},${Math.random() * alpha})`;
    const s = 1 + Math.random() * 5;
    ctx.fillRect(Math.random() * w, Math.random() * h, s, s);
  }
};
const corrugated = (label) => canvas(1024, 256, (ctx, w, h) => {
  for (let x = 0; x < w; x += 32) {
    const grad = ctx.createLinearGradient(x, 0, x + 32, 0);
    grad.addColorStop(0, '#8c8c8c');
    grad.addColorStop(0.25, '#f4f4f4');
    grad.addColorStop(0.6, '#dcdcdc');
    grad.addColorStop(0.8, '#7a7a7a');
    grad.addColorStop(1, '#8c8c8c');
    ctx.fillStyle = grad;
    ctx.fillRect(x, 0, 32, h);
  }
  ctx.font = '800 italic 130px "Barlow Condensed", Impact, sans-serif';
  ctx.fillStyle = 'rgba(255,255,255,.88)';
  ctx.fillText(label, 70, 168);
  ctx.font = '600 24px "Barlow Condensed", sans-serif';
  ctx.fillText('PNXU 409 113 7   45G1', 720, 52);
  for (let i = 0; i < 26; i++) { // rust runs
    ctx.fillStyle = `rgba(92,42,16,${0.1 + Math.random() * 0.2})`;
    ctx.fillRect(Math.random() * w, 0, 2 + Math.random() * 7, 30 + Math.random() * 190);
  }
  ctx.fillStyle = 'rgba(0,0,0,.42)';
  ctx.fillRect(0, 0, w, 9);
  ctx.fillRect(0, h - 13, w, 13);
  speckle(ctx, w, h, 900, 0.14);
});

// ---------- stage ----------

export class Stage {
  solids = []; // bullets stop here
  barrels = [];
  pickups = [];
  spinners = [];

  constructor(scene) {
    this.scene = scene;
    this.mats = new Map();
    this.#lights();
    this.#ground();
    this.#yard();
    this.#warehouse();
    this.#dock();
    this.#pier();
    for (const stop of STOPS) this.#playerCover(stop);
  }

  mat(color, options = {}) {
    const key = color + JSON.stringify(options);
    if (!this.mats.has(key)) this.mats.set(key, new THREE.MeshStandardMaterial({ color, roughness: 0.85, ...options }));
    return this.mats.get(key);
  }

  add(geometry, material, x, y, z, { ry = 0, solid = true, cast = true, receive = true } = {}) {
    const m = new THREE.Mesh(geometry, material);
    m.position.set(x, y, z);
    m.rotation.y = ry;
    m.castShadow = cast;
    m.receiveShadow = receive;
    this.scene.add(m);
    if (solid) this.solids.push(m);
    return m;
  }
  box(w, h2, d, material, x, y, z, options) { return this.add(new THREE.BoxGeometry(w, h2, d), material, x, y, z, options); }
  /** Box positioned in a stop's local frame; y is its underside. */
  at(stop, r, f, y, w, h2, d, material, options = {}) {
    const p = place(stop, r, f, y + h2 / 2);
    return this.box(w, h2, d, material, p.x, p.y, p.z, { ...options, ry: stop.yaw + (options.turn ?? 0) });
  }

  #lights() {
    this.scene.fog = new THREE.Fog(0xd98c62, 38, 190);
    this.scene.add(new THREE.HemisphereLight(0xc3d0ff, 0xb98672, 3.1));
    this.sun = new THREE.DirectionalLight(0xffb878, 4.2);
    this.sun.castShadow = true;
    this.sun.shadow.mapSize.set(2048, 2048);
    this.sun.shadow.bias = -0.0006;
    this.sun.shadow.normalBias = 0.04;
    Object.assign(this.sun.shadow.camera, { left: -32, right: 32, top: 32, bottom: -32, near: 1, far: 140 });
    this.scene.add(this.sun, this.sun.target);

    const sky = new THREE.Mesh(
      new THREE.SphereGeometry(400, 32, 20),
      new THREE.ShaderMaterial({
        side: THREE.BackSide, depthWrite: false, fog: false,
        uniforms: { sun: { value: new THREE.Vector3(0.93, 0.13, 0.34).normalize() } },
        vertexShader: 'varying vec3 d; void main(){ d = normalize(position); gl_Position = projectionMatrix * modelViewMatrix * vec4(position,1.); }',
        fragmentShader: `varying vec3 d; uniform vec3 sun;
          void main(){
            vec3 n = normalize(d); float h = max(n.y, 0.);
            vec3 c = mix(vec3(.98,.50,.25), vec3(.74,.29,.33), smoothstep(0.,.16,h));
            c = mix(c, vec3(.17,.16,.36), smoothstep(.10,.55,h));
            float s = max(dot(n, sun), 0.);
            c += vec3(1.,.55,.2) * pow(s, 18.) * .55 + vec3(1.,.85,.55) * smoothstep(.9965,.9975,s);
            float band = sin(n.y*70. + sin(n.x*5.+n.z*3.)*2.) * smoothstep(.02,.1,h) * smoothstep(.42,.16,h);
            c += vec3(.16,.06,.03) * smoothstep(.55,1.,band);
            gl_FragColor = vec4(c, 1.);
            #include <colorspace_fragment>
          }`,
      }),
    );
    sky.frustumCulled = false;
    sky.renderOrder = -1;
    this.sky = sky;
    this.scene.add(sky);
  }

  #ground() {
    const tar = canvas(512, 512, (ctx, w, h2) => {
      ctx.fillStyle = '#7d7672';
      ctx.fillRect(0, 0, w, h2);
      speckle(ctx, w, h2, 6000, 0.13);
      ctx.strokeStyle = 'rgba(30,24,24,.55)';
      ctx.lineWidth = 4;
      ctx.strokeRect(0, 0, w, h2);
      ctx.fillStyle = 'rgba(40,28,26,.25)';
      for (let i = 0; i < 6; i++) { ctx.beginPath(); ctx.ellipse(Math.random() * w, Math.random() * h2, 50, 26, Math.random() * 3, 0, 7); ctx.fill(); }
    }, [34, 24]);
    const ground = this.add(new THREE.PlaneGeometry(204, 144), new THREE.MeshStandardMaterial({ map: tar, roughness: 0.9 }), 2, 0, -50, { cast: false });
    ground.rotation.x = -Math.PI / 2;
    const sea = this.add(new THREE.PlaneGeometry(700, 700), new THREE.MeshStandardMaterial({ color: 0x31476b, roughness: 0.25, metalness: 0.5 }), 0, -2.5, -50, { cast: false, solid: false });
    sea.rotation.x = -Math.PI / 2;
    const paint = this.mat(0xe8b530);
    for (let z = 4; z > -66; z -= 6) for (const x of [-1.9, 1.9]) this.box(0.14, 0.02, 3.4, paint, x, 0.011, z, { solid: false, cast: false });
    for (let x = 52; x < 102; x += 6) for (const z of [-73.9, -70.1]) this.box(3.4, 0.02, 0.14, paint, x, 0.011, z, { solid: false, cast: false });
  }

  container(x, y, z, ry, color, long = 6.06) {
    this.skins ??= ['HALCYON', 'NORDVIK', 'TERN LINE', 'OKAPI'].map(corrugated);
    this.boxes ??= new Map();
    const skin = this.skins[Math.floor(Math.random() * this.skins.length)];
    const key = `${color}/${this.skins.indexOf(skin)}`;
    if (!this.boxes.has(key)) {
      const side = new THREE.MeshStandardMaterial({ color, map: skin, roughness: 0.7, metalness: 0.15 });
      const plain = this.mat(color, { roughness: 0.7 });
      this.doors ??= canvas(256, 256, (ctx, W, H) => {
        ctx.fillStyle = '#dcdcdc';
        ctx.fillRect(0, 0, W, H);
        ctx.strokeStyle = 'rgba(0,0,0,.45)';
        ctx.lineWidth = 8;
        ctx.strokeRect(4, 4, W - 8, H - 8);
        ctx.fillStyle = 'rgba(0,0,0,.5)';
        ctx.fillRect(W / 2 - 2, 0, 4, H);
        for (const x of [44, 92, 160, 208]) { ctx.fillStyle = '#8a8a8a'; ctx.fillRect(x, 8, 7, H - 16); ctx.fillStyle = '#444'; ctx.fillRect(x - 6, 150, 22, 9); }
        speckle(ctx, W, H, 300, 0.14);
      });
      const door = new THREE.MeshStandardMaterial({ color, map: this.doors, roughness: 0.7 });
      this.boxes.set(key, [door, door, plain, plain, side, side]);
    }
    const m = this.add(new THREE.BoxGeometry(long, 2.6, 2.44), this.boxes.get(key), x, y + 1.3, z, { ry });
    return m;
  }

  crate(stop, r, f, w = 1.5, h2 = 1.3, d = 1) {
    this.wood ??= new THREE.MeshStandardMaterial({
      roughness: 0.95,
      map: canvas(256, 256, (ctx, W, H) => {
        ctx.fillStyle = '#b98a52';
        ctx.fillRect(0, 0, W, H);
        for (let y = 0; y < H; y += 43) { ctx.fillStyle = `rgba(60,32,12,${0.08 + Math.random() * 0.2})`; ctx.fillRect(0, y, W, 40); ctx.fillStyle = '#4c3018'; ctx.fillRect(0, y + 40, W, 3); }
        ctx.strokeStyle = '#8a6236';
        ctx.lineWidth = 26;
        ctx.strokeRect(13, 13, W - 26, H - 26);
        speckle(ctx, W, H, 500, 0.15);
      }),
    });
    return this.at(stop, r, f, 0, w, h2, d, this.wood);
  }

  barrier(stop, r, f, w = 2.2) {
    this.at(stop, r, f, 0, w, 0.35, 0.8, this.mat(0xb9aea4));
    this.at(stop, r, f, 0.35, w, 0.75, 0.4, this.mat(0xcfc5ba));
    this.at(stop, r, f - 0.21, 0.72, w, 0.16, 0.02, this.mat(0xe0402a), { solid: false });
  }

  barrel(stop, r, f, y = 0) {
    const p = place(stop, r, f, y + 0.5);
    const m = this.add(new THREE.CylinderGeometry(0.33, 0.33, 1, 14), this.mat(0xd8281c, { roughness: 0.45, metalness: 0.3 }), p.x, p.y, p.z, { solid: false });
    for (const o of [-0.17, 0.17]) {
      const ring = new THREE.Mesh(new THREE.CylinderGeometry(0.35, 0.35, 0.05, 14), this.mat(0xffc21a));
      ring.position.y = o;
      m.add(ring);
    }
    m.userData.barrel = { mesh: m, stop, live: true };
    this.barrels.push(m.userData.barrel);
  }

  pickup(stop, r, f, y, weapon) {
    const p = place(stop, r, f, y);
    const m = this.box(0.9, 0.5, 0.45, this.mat(0x1fa36b, { emissive: 0x0c5a38, roughness: 0.4 }), p.x, p.y, p.z, { solid: false });
    const band = new THREE.Mesh(new THREE.BoxGeometry(0.94, 0.12, 0.49), this.mat(0xffffff, { emissive: 0xbbffdd, emissiveIntensity: 0.8 }));
    m.add(band);
    m.userData.pickup = { mesh: m, stop, weapon, live: true, y };
    this.pickups.push(m.userData.pickup);
  }

  #playerCover(stop) {
    const s = stop.side;
    // Not solid: the player's own cover must never eat their bullets.
    this.at(stop, s * 1.9, 2, 0, 2.2, 1.02, 0.8, this.mat(0x4a535c, { roughness: 0.7 }), { solid: false });
    this.at(stop, s * 1.9, 1.58, 0.84, 2.2, 0.1, 0.03, this.mat(0x262b30), { solid: false });
  }

  #yard() {
    const colors = [0xc4452f, 0x2f6fa8, 0xe09a2d, 0x3d8a72, 0x8a3b52, 0xd9d2c5];
    let n = 0;
    const next = () => colors[(n++ * 5 + 2) % colors.length];
    for (let z = 6; z > -84; z -= 6.4) {
      for (const side of [-1, 1]) {
        if (side > 0 && z < -56) continue; // way into the warehouse
        const tall = 1 + ((n * 7) % 3);
        for (let i = 0; i <= tall; i++) this.container(side * 11.6, i * 2.6, z, Math.PI / 2, next());
        this.container(side * 14.6, 0, z, Math.PI / 2, next());
        this.container(side * 14.6, 2.6, z, Math.PI / 2, next());
      }
    }
    for (let x = -10; x < 12; x += 6.4) for (let i = 0; i < 3; i++) this.container(x, i * 2.6, -88.5, 0, next());

    const [a, b2] = STOPS;
    // Wings: containers jutting in from both sides that enemies run out from behind
    for (const stop of [a, b2]) for (const r of [-9.4, 9.4]) {
      const p = place(stop, r, 10.5);
      this.container(p.x, 0, p.z, 0, next());
    }
    for (const [stop, f, r] of [[a, 21, 5.4], [b2, 23, 5.8]]) {
      for (const s of [-1, 1]) {
        const p = place(stop, s * r, f);
        this.container(p.x, 0, p.z, 0, next());
        this.at(stop, s * (r - 0.4), f - 1, 2.6, 1.3, 0.7, 0.4, this.mat(0x6b6f55)); // sandbags on top
      }
    }
    this.crate(a, -3.4, 13); this.crate(a, 3.6, 14, 1.7);
    this.barrel(a, -5, 13.6); this.barrel(a, 5.2, 15.4);
    this.barrier(b2, -4.2, 12); this.barrier(b2, 4.4, 11);
    this.barrel(b2, 2.6, 14.6); this.barrel(b2, -5.9, 13.5); this.barrel(b2, 6.2, 17);
    this.pickup(b2, -2.6, 9.5, 1.35, 'smg');
    this.at(b2, -2.6, 9.5, 0, 0.8, 1, 0.5, this.mat(0x4b5560));

    // Gantry cranes on the skyline
    for (const [x, z] of [[-30, -52], [28, -20], [62, -112], [100, -118]]) this.#crane(x, z);
    // Overhead gantry the player walks beneath
    const steel = this.mat(0xe8a020, { roughness: 0.6 });
    for (const x of [-9.6, 9.6]) this.box(0.6, 11, 0.6, steel, x, 5.5, -51, {});
    this.box(20.4, 0.9, 1, steel, 0, 11, -51, {});
    this.box(1.8, 1, 1.6, this.mat(0x2d3238), 2.5, 10.2, -51, {});
    this.box(0.05, 4, 0.05, this.mat(0x2d3238), 2.5, 7.8, -51, { solid: false });
    this.container(2.5, 3.9, -53.5, 0.12, 0xc4452f).castShadow = true;
    for (const z of [-2, -30, -58]) for (const x of [-9.4, 9.4]) if (!(x > 0 && z < -56)) this.#lamp(x, z);
  }

  #crane(x, z) {
    const m = this.mat(0x9c3a30);
    const o = { solid: false, cast: false };
    for (const dx of [-7, 7]) for (const dz of [-5, 5]) this.box(1.2, 34, 1.2, m, x + dx, 17, z + dz, o);
    this.box(16, 2, 1.4, m, x, 34, z - 5, o);
    this.box(16, 2, 1.4, m, x, 34, z + 5, o);
    this.box(56, 2, 3, m, x + 12, 37, z, o);
    this.box(1, 13, 1, m, x, 43, z, o);
    this.box(4, 3, 4, this.mat(0xd9d2c5), x + 6, 33.5, z, o);
  }

  #lamp(x, z) {
    this.box(0.16, 7, 0.16, this.mat(0x2d3238), x, 3.5, z, { solid: false });
    this.box(0.9, 0.14, 0.4, new THREE.MeshBasicMaterial({ color: 0xffe2a8 }), x - Math.sign(x) * 0.4, 7, z, { solid: false, cast: false });
  }

  #warehouse() {
    const s = STOPS[2];
    const wall = new THREE.MeshStandardMaterial({ color: 0x6f8590, map: corrugated(''), roughness: 0.8 });
    const trim = this.mat(0x2b343b);
    // Shell: x 11..47, z -86..-58, 9 m high, wide openings at both ends
    this.box(36, 9, 0.4, wall, 29, 4.5, -86, {});
    this.box(36, 9, 0.4, wall, 29, 4.5, -58, {});
    this.box(36.6, 0.4, 28.6, trim, 29, 9.1, -72, {});
    for (const x of [11, 47]) {
      for (const z of [-81.5, -62.5]) this.box(0.4, 9, 9, wall, x, 4.5, z, {});
      this.box(0.4, 3, 10, trim, x, 7.5, -72, {});
      for (const z of [-77, -67]) this.box(0.5, 6, 0.3, this.mat(0xffb31a), x, 3, z, {});
    }
    for (let x = 14; x < 47; x += 6) this.box(0.3, 0.5, 28, trim, x, 8.6, -72, { solid: false, cast: false });
    for (const x of [19, 31, 42]) {
      const light = new THREE.PointLight(0xffd7a0, 120, 30, 1.8);
      light.position.set(x, 7.6, -72);
      this.scene.add(light);
      this.box(2.6, 0.12, 0.5, new THREE.MeshBasicMaterial({ color: 0xfff0cf }), x, 8.1, -72, { solid: false, cast: false });
    }
    // Catwalk with railings
    this.at(s, 0, 26, 3.45, 26, 0.15, 1.8, trim);
    for (const y of [4.1, 4.6]) this.at(s, 0, 25.1, y, 26, 0.05, 0.05, this.mat(0xffb31a), { solid: false });
    for (let r = -12; r <= 12; r += 3) this.at(s, r, 25.1, 3.5, 0.06, 1.1, 0.06, this.mat(0xffb31a), { solid: false });
    for (const r of [-9, 9]) this.at(s, r, 26, 0, 0.3, 3.45, 0.3, trim);
    // Racks along the walls
    const load = [0xb98a52, 0xc4452f, 0x2f6fa8, 0xd9d2c5];
    let n = 0;
    for (const side of [-1, 1]) {
      for (let f = 5; f < 24; f += 6) {
        for (const o of [-2.4, 2.4]) this.at(s, side * 11.3, f + o, 0, 1.4, 6, 0.14, this.mat(0x2f6fa8));
        for (const y of [0.3, 2.3, 4.3]) {
          this.at(s, side * 11.3, f, y - 0.1, 1.5, 0.12, 4.9, this.mat(0xe0702a));
          for (const o of [-1.5, 0, 1.4]) if ((n++ * 7) % 5) this.at(s, side * 11.3, f + o, y + 0.02, 1.1, 0.8 + (n % 3) * 0.3, 1.1, this.mat(load[n % 4]));
        }
      }
    }
    this.crate(s, -3.6, 11, 1.8); this.crate(s, 3.8, 13, 1.8);
    for (const side of [-1, 1]) {
      for (const [w, y] of [[4, 0], [3.4, 1.3]]) this.crate(s, side * (10.6 - w / 2), 9.5, w, 1.3, 1.4).position.y += y;
      for (const y of [0, 1.2]) this.crate(s, side * 6, 22.5, 3, 1.2, 1.5).position.y += y;
    }
    this.barrel(s, -5.3, 12); this.barrel(s, 2.2, 18.4); this.barrel(s, -2.9, 22.6); this.barrel(s, 5.6, 14.4);
    this.pickup(s, 2.9, 9, 1.35, 'shotgun');
    this.at(s, 2.9, 9, 0, 0.8, 1, 0.5, this.mat(0x4b5560));
  }

  #dock() {
    const s = STOPS[3];
    for (const [r, f, color] of [[9.5, 21, 0xc4452f], [-7.8, 25, 0x2f6fa8]]) { // parked trailers
      this.at(s, r, f, 1.1, 2.5, 2.7, 8, this.mat(0xe6ded2));
      this.at(s, r, f - 5.6, 0.5, 2.4, 2.5, 2.1, this.mat(color, { roughness: 0.4 }));
      this.at(s, r, f - 6.68, 1.7, 2.1, 0.9, 0.05, this.mat(0x1a2330, { roughness: 0.1 }));
      this.at(s, r, f - 1, 0.7, 1.4, 0.4, 11, this.mat(0x22262b));
      for (const o of [-5.6, 1.8, 3.2]) for (const d of [-1.05, 1.05]) {
        const p = place(s, r + d, f + o, 0.5);
        const w = this.add(new THREE.CylinderGeometry(0.5, 0.5, 0.35, 16), this.mat(0x17181a), p.x, p.y, p.z, { ry: s.yaw });
        w.rotation.z = Math.PI / 2;
        w.rotation.order = 'YXZ';
      }
    }
    this.at(s, 6.4, 21.4, 0, 3, 1.25, 2.2, this.mat(0x8d8378));
    this.crate(s, -4, 12, 1.8); this.crate(s, 3.6, 11, 1.8);
    for (const [r, f, long, color] of [[-9.4, 10.2, 6.06, 0x3d8a72], [9.4, 10.2, 6.06, 0xe09a2d], [4.8, 27, 6.06, 0x8a3b52], [-3.9, 28, 4.6, 0xd9d2c5]]) {
      const p = place(s, r, f);
      this.container(p.x, 0, p.z, s.yaw, color, long);
    }
    this.barrel(s, -5.6, 14); this.barrel(s, 4.4, 17.5); this.barrel(s, -3.4, 20.6);
    this.pickup(s, -3, 8.6, 1.35, 'smg');
    this.at(s, -3, 8.6, 0, 0.8, 1, 0.5, this.mat(0x4b5560));
    const colors = [0x2f6fa8, 0xe09a2d, 0x3d8a72, 0xc4452f];
    let n = 0;
    for (let x = 56; x < 92; x += 6.4) {
      for (const z of [-58.5, -86]) for (let i = 0; i < 1 + (n % 3); i++) this.container(x, i * 2.6, z, 0, colors[n++ % 4]);
    }
  }

  #pier() {
    const s = STOPS[4];
    for (const r of [-5, 5]) { this.barrier(s, r, 9.5, 2.6); this.crate(s, r * 1.45, 11, 1.6, 1.5, 1.4); }
    for (const r of [-10.6, 10.6]) { const p = place(s, r, 9.8); this.container(p.x, 0, p.z, s.yaw, r < 0 ? 0x2f6fa8 : 0xc4452f); }
    this.barrel(s, -3.4, 13.4); this.barrel(s, 3.4, 13.4);
    this.pickup(s, -2.7, 7.5, 1.35, 'smg');
    this.at(s, -2.7, 7.5, 0, 0.8, 1, 0.5, this.mat(0x4b5560));
    this.pickup(s, 2.9, 8, 1.35, 'shotgun');
    this.at(s, 2.9, 8, 0, 0.8, 1, 0.5, this.mat(0x4b5560));
    for (let z = -100; z < -44; z += 5) this.add(new THREE.CylinderGeometry(0.28, 0.36, 0.8, 10), this.mat(0x23272b), 103.2, 0.4, z);
    // Freighter lying across the end of the pier
    const hull = this.mat(0x33262f);
    this.box(15, 9, 92, hull, 122, 1.4, -78, { cast: false });
    this.box(15.2, 0.7, 92.2, this.mat(0xb5432f), 122, -1.2, -78, { cast: false });
    this.box(12, 13, 12, this.mat(0xe6ded2), 122, 12, -112, { cast: false });
    this.box(12.3, 1.6, 12.3, this.mat(0x1a2330), 122, 15.5, -112, { cast: false });
    const colors = [0xc4452f, 0x3d8a72, 0xe09a2d, 0x2f6fa8, 0x8a3b52];
    let n = 0;
    for (let z = -98; z < -40; z += 6.6) for (let i = 0; i < 1 + (n % 3); i++) this.container(117.5, 5.9 + i * 2.6, z, Math.PI / 2, colors[n++ % 5]);
  }

  /** Restore barrels and weapon cases for a fresh run. */
  reset() {
    for (const o of [...this.barrels, ...this.pickups]) { o.live = true; o.mesh.visible = true; }
  }

  update(time, camera) {
    this.sky.position.copy(camera.position);
    this.sun.position.copy(camera.position).add(new THREE.Vector3(48, 30, 34));
    this.sun.target.position.copy(camera.position);
    for (const p of this.pickups) {
      if (!p.live) continue;
      p.mesh.rotation.y += 0.02;
      p.mesh.position.y = p.y + Math.sin(time * 3) * 0.06;
    }
  }
}
