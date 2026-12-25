// Mission flow, shooting, damage and the on-rails camera.
import * as THREE from '../vendor/three.module.min.js';
import { Stage, STOPS, place } from './stage.js';
import { Enemy, Gunship, Projectile } from './actors.js';
import { Effects } from './fx.js';
import { WEAPONS } from './weapons.js';

export const DIFFICULTY = {
  easy: { hit: 0.55, warn: 1.35, time: 1.3 },
  normal: { hit: 1, warn: 1, time: 1 },
  hard: { hit: 1.4, warn: 0.72, time: 0.85 },
};
const LIVES = 5;
const BULLET_TIME = 0.24; // seconds a marked shot takes to reach the player
const EYE = 1.62;
const HIDE_Y = 0.96;
const V = (x = 0, y = 0, z = 0) => new THREE.Vector3(x, y, z);
const smooth = (k) => k * k * (3 - 2 * k);

export class Game {
  phase = 'attract'; // attract | move | fight | clear | over | won
  difficulty = DIFFICULTY.normal;
  weapon = WEAPONS.pistol;
  weaponId = 'pistol';
  ammo = 9;
  lives = LIVES;
  out = 0; // 0 behind cover, 1 fully exposed
  enemies = [];
  projectiles = [];
  boss = null;
  stand = V(); // where the player's head is when exposed

  #stopIndex = 0;
  #wave = 0;
  #time = 0;
  #phaseTime = 0;
  #cooldown = 0;
  #safe = 0;
  #threat = 0;
  #shake = 0;
  #incoming = [];
  #path = null;
  #lastSecond = 99;
  #step = 0;
  #aim = [0.5, 0.5];
  #ray = new THREE.Raycaster();
  #wasHidden = true;
  #dryAt = 0;

  constructor(scene, camera, { sound, feel, ui }) {
    Object.assign(this, { scene, camera, sound, feel, ui });
    this.stage = new Stage(scene);
    this.fx = new Effects(scene);
    camera.rotation.order = 'YXZ';
    this.#ray.near = 2.1; // ignore the player's own cover
  }

  get stop() { return STOPS[this.#stopIndex]; }
  get playing() { return ['move', 'fight', 'clear'].includes(this.phase); }

  // ---------- mission flow ----------

  start(difficulty) {
    this.difficulty = DIFFICULTY[difficulty];
    this.#clearActors();
    this.stage.reset();
    this.stats = { score: 0, combo: 0, best: 0, shots: 0, hits: 0, heads: 0, seconds: 0, continues: 0 };
    this.lives = LIVES;
    this.feel.lives(LIVES);
    this.equip('pistol');
    this.#stopIndex = 0;
    this.out = 0;
    const s = this.stop;
    this.#travel([place(s, 0, -9, EYE), place(s, 0, -4, EYE), this.#hidePoint(s)], s.yaw, 2.6);
    this.ui.banner('PIER 9', 'They took the harbour. Take it back.', 2.4);
  }

  continueMission() {
    this.stats.continues++;
    this.stats.score = Math.floor(this.stats.score / 2);
    this.stats.combo = 0;
    this.lives = LIVES;
    this.feel.lives(LIVES);
    this.equip('pistol');
    this.#clearActors();
    for (const o of [...this.stage.barrels, ...this.stage.pickups]) if (o.stop === this.stop) { o.live = true; o.mesh.visible = true; }
    this.out = 0;
    this.#beginFight();
  }

  quit() {
    this.#clearActors();
    this.stage.reset();
    this.phase = 'attract';
    this.feel.idle();
  }

  #clearActors() {
    for (const a of [...this.enemies, ...this.projectiles]) a.remove();
    this.boss?.remove();
    this.enemies = [];
    this.projectiles = [];
    this.#incoming = [];
    this.boss = null;
    this.ui.clearMarks();
  }

  #hidePoint(s) { return place(s, s.side * 1.75, 0, HIDE_Y); }

  #travel(points, yaw, time) {
    this.phase = 'move';
    this.#phaseTime = 0;
    this.#path = { curve: new THREE.CatmullRomCurve3(points, false, 'centripetal'), yaw, time };
    this.sound.mood('move');
    this.feel.pedal(false);
  }

  #beginFight() {
    const s = this.stop;
    this.phase = 'fight';
    this.#phaseTime = 0;
    this.#time = s.time * this.difficulty.time;
    this.#lastSecond = 99;
    this.#wave = -1;
    this.stand.copy(place(s, 0, 0, EYE));
    this.feel.pedal(true);
    this.sound.mood(s.boss ? 'boss' : 'fight');
    this.sound.go();
    this.sound.say('Action!');
    this.ui.banner('ACTION!', s.name, 1.1);
    if (s.boss) this.boss = new Gunship(this, s);
    this.#nextWave();
  }

  #nextWave() {
    this.#wave++;
    for (const spec of this.stop.waves[this.#wave] ?? []) this.enemies.push(new Enemy(this, this.stop, spec));
  }

  reinforce() {
    const cover = { duck: true };
    for (const [type, side, delay] of [['grunt', -1, 0.2], ['elite', 1, 1.2]]) {
      this.enemies.push(new Enemy(this, this.stop, { type, at: [side * 5, 10.4], from: [side * 11, 12.5], delay, ...cover }));
    }
  }

  #cleared() {
    this.projectiles.forEach((p) => p.remove());
    this.projectiles = [];
    const bonus = Math.round(this.#time) * 50;
    this.stats.score += bonus;
    this.phase = 'clear';
    this.#phaseTime = 0;
    this.feel.pedal(false);
    this.sound.pickup();
    if (this.stop.boss) this.ui.banner('GUNSHIP DOWN', `TIME BONUS ${bonus}`, 3);
    else this.ui.banner('AREA CLEAR', `TIME BONUS ${bonus}`, 1.5);
  }

  #advance() {
    if (this.stop.boss) {
      this.phase = 'won';
      this.feel.idle();
      this.ui.results(this.stats, this.lives);
      return;
    }
    const from = this.camera.position.clone();
    const prev = this.stop;
    this.#stopIndex++;
    const s = this.stop;
    this.#travel(
      [from, place(prev, 0, 3.5, EYE), ...s.via.map(([x, z]) => V(x, EYE, z)), place(s, 0, -2.5, EYE), this.#hidePoint(s)],
      s.yaw, s.via.length > 1 ? 7.5 : 5.5,
    );
    this.ui.banner('MOVE!', s.name, 1.6);
    this.sound.say('Move!');
  }

  #gameOver(reason) {
    this.phase = 'over';
    this.#phaseTime = 0;
    this.feel.pedal(false);
    this.feel.gun(null);
    this.sound.mood('menu');
    this.ui.gameOver(reason);
  }

  // ---------- player ----------

  equip(id) {
    this.weaponId = id;
    this.weapon = WEAPONS[id];
    this.ammo = this.weapon.mag;
    this.feel.gun(this.weapon, this.ammo);
  }

  /** Trigger broke at screen fraction (x, y). */
  pull(x, y) {
    if (!this.playing) return;
    if (this.phase !== 'fight') return;
    if (this.out < 0.55) { this.ui.nudgePedal(); return; }
    this.#shoot(x, y);
  }

  #shoot(x, y) {
    if (this.#cooldown > 0) return;
    if (this.ammo <= 0) {
      if (performance.now() - this.#dryAt < 250) return;
      this.#dryAt = performance.now();
      this.sound.dry();
      this.feel.dry();
      this.sound.say('Reload!');
      return;
    }
    const w = this.weapon;
    this.#cooldown = w.interval;
    this.ammo--;
    this.stats.shots++;
    this.sound.shot(this.weaponId);
    this.feel.shot(w);
    this.ui.recoil(this.weaponId);
    this.#shake = Math.max(this.#shake, w.kick[0] * 0.012);

    let connected = false;
    for (let i = 0; i < w.pellets; i++) {
      const a = Math.random() * 7;
      const s = w.spread * Math.sqrt(Math.random());
      connected = this.#trace(x * 2 - 1 + Math.cos(a) * s, 1 - y * 2 + Math.sin(a) * s * this.camera.aspect, w.damage) || connected;
    }
    if (connected) {
      this.stats.hits++;
      this.stats.combo++;
      this.stats.best = Math.max(this.stats.best, this.stats.combo);
    } else this.stats.combo = 0;

    if (this.ammo <= 0 && this.weaponId !== 'pistol') {
      this.equip('pistol');
      this.ui.toast('BACK TO SIDEARM');
    } else this.feel.gun(w, this.ammo);
    if (this.ammo <= 0) this.sound.say('Reload!');
  }

  #cast(nx, ny, targets) {
    this.#ray.setFromCamera({ x: nx, y: ny }, this.camera);
    return this.#ray.intersectObjects(targets, false)[0];
  }

  /** One bullet. Returns true if it hit something that counts. */
  #trace(nx, ny, damage) {
    const live = [
      ...this.enemies.filter((e) => e.alive && e.root.visible),
      ...this.projectiles.filter((p) => p.root.visible),
      ...(this.boss?.alive ? [this.boss] : []),
    ].flatMap((a) => a.targets);
    for (const o of [...this.stage.barrels, ...this.stage.pickups]) if (o.live) live.push(o.mesh);
    for (const t of live) t.updateWorldMatrix(true, false);
    const wall = this.#cast(nx, ny, this.stage.solids);
    let hit = this.#cast(nx, ny, live);
    if (!hit) { // slight forgiveness: hands are less steady than a mouse
      for (const [dx, dy] of [[1, 0], [-1, 0], [0, 1], [0, -1]]) {
        hit = this.#cast(nx + dx * 0.011, ny + dy * 0.02, live);
        if (hit && (!wall || hit.distance < wall.distance)) break;
      }
    }
    const pan = nx * 0.8;
    if (hit && (!wall || hit.distance < wall.distance)) {
      this.#resolve(hit, damage, pan);
      return true;
    }
    if (wall) {
      const n = wall.point.clone().addScaledVector(this.#ray.ray.direction, -0.05);
      this.fx.sparks(n, 7, [1, 0.8, 0.45], 3.5);
      this.fx.sprite(n, { from: 0.1, to: 0.35, time: 0.07 });
      this.fx.sprite(n, { map: this.fx.smoke, additive: false, from: 0.1, to: 0.6, time: 0.4, rise: 0.5, opacity: 0.6 });
      this.sound.ricochet(pan);
    }
    return false;
  }

  #resolve(hit, damage, pan) {
    const { enemy, boss, projectile, barrel, pickup, head, legs } = hit.object.userData;
    if (enemy) {
      if (!enemy.alive) return;
      this.fx.sparks(hit.point, 12, [1, 0.35, 0.15], 4);
      this.sound.thud(pan, head);
      enemy.hurt(legs ? damage * 0.75 : damage, head, this.camera.position);
      // One leg shot still drops anyone who isn't armoured.
      if (enemy.alive && enemy.kind.hp === 1) enemy.hurt(1, false, this.camera.position);
      if (!enemy.alive) this.#kill(enemy, head);
    } else if (boss) {
      this.fx.sparks(hit.point, 10, [1, 0.8, 0.4], 6);
      this.fx.sprite(hit.point, { from: 0.2, to: 0.8, time: 0.08 });
      this.sound.ricochet(pan);
      boss.hurt(damage, head);
      this.#score(head ? 60 : 30);
      if (!boss.alive) {
        this.ui.unmark(boss);
        this.#score(5000, hit.point, 'GUNSHIP');
        for (const e of this.enemies) if (e.alive) e.hurt(99, false, this.camera.position);
      }
    } else if (projectile) {
      if (!projectile.alive) return;
      projectile.remove();
      this.boom(projectile.root.position, 0.6);
      this.#score(200, projectile.root.position, 'INTERCEPT');
    } else if (barrel) this.#detonate(barrel);
    else if (pickup && pickup.live) {
      pickup.live = false;
      pickup.mesh.visible = false;
      this.fx.sparks(hit.point, 30, [0.3, 1, 0.6], 5);
      this.sound.pickup();
      this.equip(pickup.weapon);
      this.feel.pulse(0.3, 0.8, 0.2);
      this.ui.toast(`${this.weapon.name} ACQUIRED`);
    }
  }

  #kill(enemy, head) {
    if (head) this.stats.heads++;
    this.ui.unmark(enemy);
    this.#score(enemy.kind.score * (head ? 2 : 1), enemy.chest, head ? 'HEADSHOT' : '');
    if (enemy.type === 'runner') {
      this.#time += 8;
      this.ui.toast('TIME +8');
      this.sound.pickup();
    }
  }

  #score(points, at, label = '') {
    const mult = Math.min(5, 1 + Math.floor(this.stats.combo / 6));
    this.stats.score += points * mult;
    if (at) this.ui.pop(at, `${label ? `${label} ` : ''}${points * mult}`, label !== '');
  }

  #detonate(barrel) {
    if (!barrel.live) return;
    barrel.live = false;
    barrel.mesh.visible = false;
    const at = barrel.mesh.position.clone();
    this.boom(at, 1);
    for (const e of this.enemies) {
      if (e.alive && e.root.visible && e.root.position.distanceTo(at) < 3.6) {
        e.hurt(6, false, at);
        if (!e.alive) this.#kill(e, false);
      }
    }
    for (const o of this.stage.barrels) if (o.live && o.mesh.position.distanceTo(at) < 3.2) setTimeout(() => this.#detonate(o), 140);
  }

  boom(at, size) {
    this.fx.explosion(at, size);
    const d = at.distanceTo(this.camera.position);
    const power = Math.min(1, (size * 12) / Math.max(6, d));
    this.sound.explosion(0);
    this.feel.explosion(power);
    this.#shake = Math.max(this.#shake, power * 0.06);
  }

  // ---------- enemy attacks ----------

  warn(actor, time, size = 1) {
    this.sound.warn(this.#panOf(actor.muzzlePoint));
    this.feel.danger();
    this.ui.mark(actor, time + BULLET_TIME, size); // closes exactly as the shot lands
  }

  /** Only one marked shot at a time, with a gap after it to peek and return fire. */
  claimThreat(windup) {
    if (this.#threat > 0) return false;
    this.#threat = windup + BULLET_TIME + 0.7 * this.difficulty.warn;
    return true;
  }

  enemyFire(actor, danger) {
    const from = actor.muzzlePoint;
    this.fx.sprite(from, { map: danger ? this.fx.red : this.fx.fire, from: 0.3, to: danger ? 1.5 : 0.8, time: 0.08 });
    const to = this.camera.position.clone();
    if (!danger) to.add(V(Math.random() * 3 - 1.5, Math.random() * 1.6 - 0.2, Math.random() * 3 - 1.5));
    const time = danger ? BULLET_TIME : 0.14;
    this.fx.tracer(from, to, danger ? { color: 0xff2a1a, time, width: 0.09, length: 0.12 } : { time, length: 0.15 });
    this.sound.enemyShot(this.#panOf(from), danger);
    if (danger) this.#incoming.push({ t: time, actor });
  }

  throwGrenade(from) { this.launch(from, {}); }
  launch(from, options) { this.projectiles.push(new Projectile(this, from, options)); }

  blastPlayer(at) {
    this.boom(at.clone().addScaledVector(this.camera.getWorldDirection(V()), 1.5), 0.7);
    if (this.out > 0.35) this.#hurtPlayer();
  }

  #hurtPlayer() {
    if (this.#safe > 0 || this.phase !== 'fight') return;
    this.#safe = 1.6;
    this.lives--;
    this.stats.combo = 0;
    this.#shake = 0.09;
    this.sound.hurt();
    this.feel.lives(this.lives);
    this.feel.hurt();
    this.ui.damage();
    if (this.lives <= 0) this.#gameOver('YOU WENT DOWN');
  }

  #panOf(p) { return p.clone().project(this.camera).x * 0.8; }

  // ---------- frame ----------

  /** aim: screen fractions; pedal: stepping out; firing: trigger held (automatic weapons). */
  update(dt, { aim, pedal, firing }) {
    this.#aim = aim;
    this.#phaseTime += dt;
    this.#cooldown -= dt;
    this.#safe -= dt;
    this.#threat -= dt;
    this.#shake *= Math.exp(-9 * dt);
    const cam = this.camera;

    if (this.phase === 'attract') {
      const t = performance.now() / 1000;
      cam.position.set(-3.6 + Math.sin(t * 0.12) * 1.6, 1.9 + Math.sin(t * 0.2) * 0.2, 5.5);
      cam.rotation.set(0.04, -0.12 + Math.sin(t * 0.1) * 0.08, 0);
    } else if (this.phase === 'move') this.#ride(dt);
    else {
      const goal = this.phase === 'fight' && pedal ? 1 : this.phase === 'fight' ? 0 : this.out;
      this.out = THREE.MathUtils.clamp(this.out + Math.sign(goal - this.out) * Math.min(Math.abs(goal - this.out), dt / 0.17), 0, 1);
      this.#stance();
    }

    if (this.phase === 'fight') {
      this.stats.seconds += dt;
      this.#tickClock(dt);
      const hidden = this.out < 0.25;
      if (hidden && this.weaponId === 'pistol' && this.ammo < this.weapon.mag) this.#reload();
      if (!hidden && this.#wasHidden) this.feel.footstep(true);
      this.#wasHidden = hidden;
      if (firing && this.weapon.auto && this.out >= 0.55) this.#shoot(...aim);
      this.#incoming = this.#incoming.filter((b) => {
        b.t -= dt;
        if (b.t > 0) return true;
        if (!b.actor.sustained) this.ui.unmark(b.actor);
        if (b.actor.alive && this.out > 0.35) this.#hurtPlayer();
        return false;
      });
    }

    if (this.playing) {
      for (const a of [...this.enemies, ...this.projectiles]) a.update(dt);
      this.boss?.update(dt);
      this.enemies = this.enemies.filter((e) => !e.gone);
      this.projectiles = this.projectiles.filter((p) => p.alive);
    }

    if (this.phase === 'fight') {
      const left = this.enemies.filter((e) => e.alive).length;
      if (this.stop.boss) { if (this.boss.gone) this.#cleared(); }
      else if (this.#wave < this.stop.waves.length - 1) { if (left <= (this.#wave === 0 ? 0 : 1)) this.#nextWave(); }
      else if (left === 0) this.#cleared();
    } else if (this.phase === 'clear' && this.#phaseTime > (this.stop.boss ? 3.2 : 1.6)) this.#advance();

    this.fx.update(dt);
    this.stage.update(performance.now() / 1000, cam);
    this.ui.hud({
      visible: this.playing || this.phase === 'over',
      time: this.phase === 'fight' ? Math.max(0, this.#time) : null,
      score: this.stats?.score ?? 0, combo: this.stats?.combo ?? 0,
      lives: this.lives, ammo: this.ammo, weapon: this.weapon, weaponId: this.weaponId,
      covered: this.phase === 'fight' && this.out < 0.5,
      boss: this.boss ? this.boss.hp / this.boss.max : null,
      camera: cam,
    });
  }

  #reload() {
    this.ammo = this.weapon.mag;
    this.sound.reload();
    this.feel.reload();
    this.feel.gun(this.weapon, this.ammo);
  }

  #tickClock(dt) {
    if (this.stop.boss && this.boss && !this.boss.alive) return;
    this.#time -= dt;
    const second = Math.ceil(this.#time);
    if (second !== this.#lastSecond && second <= 10 && second > 0) { this.sound.tick(second <= 3); this.feel.tick(); }
    this.#lastSecond = second;
    if (this.#time <= 0) this.#gameOver('TIME UP');
  }

  #stance() {
    const s = this.stop;
    const k = smooth(this.out);
    const cam = this.camera;
    cam.position.lerpVectors(this.#hidePoint(s), place(s, 0, 0, EYE), k);
    const j = () => (Math.random() - 0.5) * this.#shake;
    cam.rotation.set(
      0.02 + (0.5 - this.#aim[1]) * 0.05 * k + j(),
      s.yaw - (this.#aim[0] - 0.5) * 0.08 * k + j(),
      -s.side * (1 - k) * k * 0.35 + j() * 0.5,
    );
  }

  #ride(dt) {
    const { curve, yaw, time } = this.#path;
    const k = Math.min(1, this.#phaseTime / time);
    const u = smooth(k);
    const cam = this.camera;
    curve.getPointAt(u, cam.position);
    const ahead = curve.getTangentAt(Math.min(0.999, u));
    const course = Math.atan2(-ahead.x, -ahead.z);
    const settle = smooth(THREE.MathUtils.clamp((k - 0.62) / 0.3, 0, 1));
    const lead = smooth(Math.min(1, k * 4));
    const turn = (a, b, f) => a + Math.atan2(Math.sin(b - a), Math.cos(b - a)) * f;
    const want = turn(course, yaw, settle);
    cam.rotation.y = turn(cam.rotation.y, want, Math.min(1, dt * 7 * lead + (k >= 0.97 ? 0.3 : 0)));
    cam.rotation.x += (0 - cam.rotation.x) * Math.min(1, dt * 5);
    const moving = Math.sin(k * Math.PI);
    const beat = this.#phaseTime * 8.5;
    cam.position.y += Math.abs(Math.sin(beat)) * 0.07 * moving;
    cam.rotation.z = Math.sin(beat) * 0.007 * moving;
    const step = Math.floor(beat / Math.PI);
    if (step !== this.#step && moving > 0.3) { this.#step = step; this.feel.footstep(step % 2 === 0); }
    this.out = 0;
    if (k >= 1) this.#beginFight();
  }
}
