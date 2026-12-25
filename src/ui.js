// HUD, menus and floating markers. Knows nothing about input devices.
import * as THREE from '../vendor/three.module.min.js';

const $ = (id) => document.getElementById(id);
const v = new THREE.Vector3();
const SCREENS = ['title', 'calibrate', 'settings', 'pause', 'over', 'results'];

const replay = (el, seconds) => {
  if (seconds) el.style.setProperty('--t', `${seconds}s`);
  el.classList.remove('on');
  void el.offsetWidth;
  el.classList.add('on');
};

export class UI {
  screen = null;
  #marks = new Map();
  #pops = [];
  #last = {};

  show(id) {
    this.screen = id;
    for (const s of SCREENS) $(s).hidden = s !== id;
    if (id) $('banner').classList.remove('on');
  }

  banner(text, sub, seconds) {
    const [b, s] = $('banner').children;
    b.textContent = text;
    s.textContent = sub;
    replay($('banner'), seconds);
  }
  toast(text) { $('toast').textContent = text; replay($('toast')); }
  damage() { replay($('hurt')); }
  recoil() { const c = $('cross'); c.classList.remove('kick'); void c.offsetWidth; c.classList.add('kick'); }
  nudgePedal() { const p = $('pedal'); p.classList.remove('nudge'); void p.offsetWidth; p.classList.add('nudge'); }

  /** Closing red ring: this shot will hit unless you duck or drop the shooter. */
  mark(actor, seconds, size) {
    this.unmark(actor);
    const el = document.createElement('div');
    el.className = 'mark';
    el.style.setProperty('--t', `${seconds}s`);
    el.append(document.createElement('i'));
    $('marks').append(el);
    this.#marks.set(actor, { el, size });
  }
  unmark(actor) { this.#marks.get(actor)?.el.remove(); this.#marks.delete(actor); }
  clearMarks() { for (const a of [...this.#marks.keys()]) this.unmark(a); }

  pop(at, text, big) {
    const el = document.createElement('div');
    el.className = big ? 'pop big' : 'pop';
    const s = document.createElement('span');
    s.textContent = text;
    el.append(s);
    $('marks').append(el);
    this.#pops.push({ el, at: at.clone(), end: performance.now() + 800 });
  }

  #pin(el, point, camera, scale = 1) {
    v.copy(point).project(camera);
    el.style.display = v.z < 1 ? '' : 'none';
    el.style.transform = `translate(${(v.x + 1) * 50}vw, ${(1 - v.y) * 50}vh) scale(${scale})`;
  }

  #set(key, value, apply) {
    if (this.#last[key] === value) return;
    this.#last[key] = value;
    apply(value);
  }

  hud(h) {
    this.#set('visible', h.visible, (on) => { $('hud').hidden = !on; });
    for (const [actor, m] of this.#marks) this.#pin(m.el, actor.muzzlePoint, h.camera, m.size);
    this.#pops = this.#pops.filter((p) => {
      if (performance.now() > p.end) { p.el.remove(); return false; }
      this.#pin(p.el, p.at, h.camera);
      return true;
    });
    if (!h.visible) return;
    this.#set('clock', h.time !== null, (on) => { $('clock').style.visibility = on ? '' : 'hidden'; });
    if (h.time !== null) {
      const c = Math.floor(h.time * 100);
      $('sec').textContent = String(Math.floor(c / 100)).padStart(2, '0');
      $('cent').textContent = String(c % 100).padStart(2, '0');
      this.#set('low', h.time <= 10, (on) => $('clock').classList.toggle('low', on));
    }
    this.#set('score', h.score, (n) => { $('score').textContent = n.toLocaleString('en-US'); });
    const mult = Math.min(5, 1 + Math.floor(h.combo / 6));
    this.#set('combo', h.combo > 1 ? `${h.combo} HITS${mult > 1 ? `  ×${mult}` : ''}` : '', (t) => { $('combo').textContent = t; });
    this.#set('lives', h.lives, (n) => {
      $('lives').replaceChildren(...Array.from({ length: 5 }, (_, i) => Object.assign(document.createElement('i'), { className: i < n ? '' : 'gone' })));
      $('lives').setAttribute('aria-label', `Lives: ${n}`);
    });
    this.#set('weapon', h.weapon.name, (t) => { $('weapon').textContent = t; });
    this.#set('ammo', `${h.weaponId}${h.ammo}`, () => {
      const box = $('rounds');
      box.classList.toggle('empty', h.ammo === 0);
      if (h.ammo === 0) box.textContent = 'RELOAD';
      else if (h.weapon.mag > 12) box.textContent = h.ammo;
      else box.replaceChildren(...Array.from({ length: h.weapon.mag }, (_, i) => Object.assign(document.createElement('i'), { className: i < h.ammo ? '' : 'gone' })));
    });
    this.#set('covered', h.covered, (on) => $('pedal').classList.toggle('on', on));
    this.#set('boss', h.boss !== null, (on) => { $('boss').hidden = !on; });
    if (h.boss !== null) this.#set('bosshp', h.boss, (k) => { $('bossbar').style.transform = `scaleX(${k})`; });
  }

  onGameOver = () => {};
  onResults = () => {};
  gameOver(reason) {
    this.clearMarks();
    $('overwhy').textContent = reason;
    this.onGameOver();
  }

  results(stats, lives) {
    this.clearMarks();
    const accuracy = stats.shots ? stats.hits / stats.shots : 0;
    const life = lives * 1000;
    const sharp = Math.round(accuracy * 10000);
    const total = stats.score + life + sharp;
    const rank = (accuracy > 0.75 ? 2 : accuracy > 0.5 ? 1 : 0) + (lives >= 4 ? 2 : lives >= 2 ? 1 : 0) + (stats.continues === 0 ? 1 : -1);
    $('grade').textContent = rank >= 5 ? 'S' : rank >= 4 ? 'A' : rank >= 2 ? 'B' : 'C';
    let best = 0;
    try {
      best = Number(localStorage.getItem('coverline.best')) || 0;
      if (total > best) localStorage.setItem('coverline.best', total);
    } catch { /* storage blocked */ }
    const minutes = Math.floor(stats.seconds / 60);
    const rows = [
      ['Accuracy', `${Math.round(accuracy * 100)}%`], ['Headshots', stats.heads], ['Longest combo', stats.best],
      ['Combat time', `${minutes}:${String(Math.floor(stats.seconds % 60)).padStart(2, '0')}`],
      ['Life bonus', life.toLocaleString('en-US')], ['Accuracy bonus', sharp.toLocaleString('en-US')],
      ['Final score', total.toLocaleString('en-US')], ['Best score', Math.max(best, total).toLocaleString('en-US')],
    ];
    $('tally').replaceChildren(...rows.flatMap(([k, val]) => [
      Object.assign(document.createElement('dt'), { textContent: k }), Object.assign(document.createElement('dd'), { textContent: val }),
    ]));
    this.onResults();
  }
}
