// Wires controller, mouse, menus and game together.
import * as THREE from '../vendor/three.module.min.js';
import { DualSense } from './dualsense.js';
import { MotionAim, TARGETS } from './aim.js';
import { Feel } from './feel.js';
import { Sound } from './audio.js';
import { UI } from './ui.js';
import { Game } from './game.js';

const $ = (id) => document.getElementById(id);

// ---------- settings ----------

const OPTIONS = [
  ['difficulty', 'Difficulty', { easy: 'Easy', normal: 'Normal', hard: 'Hard' }],
  ['hand', 'Trigger', { right: 'R2 fires', left: 'L2 fires' }],
  ['pedal', 'Step-out', { hold: 'Hold', toggle: 'Toggle' }],
  ['sensitivity', 'Aim speed', { 0.8: 'Slow', 1: 'As calibrated', 1.25: 'Fast' }],
  ['cross', 'Crosshair', { full: 'Ring', dot: 'Dot', off: 'Off' }],
  ['trigger', 'Trigger force', { 1: 'Full', 0.5: 'Light', 0: 'Off' }],
  ['rumble', 'Vibration', { 1: 'Full', 0.5: 'Light', 0: 'Off' }],
  ['music', 'Music', { on: 'On', off: 'Off' }],
  ['voice', 'Voice', { on: 'On', off: 'Off' }],
];
const settings = { difficulty: 'normal', hand: 'right', pedal: 'hold', sensitivity: '1', cross: 'full', trigger: '1', rumble: '1', music: 'on', voice: 'on' };
try {
  const saved = JSON.parse(localStorage.getItem('coverline.settings') ?? '{}');
  for (const [key, , values] of OPTIONS) if (saved[key] in values) settings[key] = saved[key];
} catch { /* first run, or storage blocked */ }

// ---------- setup ----------

await document.fonts.load('800 italic 40px "Barlow Condensed"').catch(() => {});
const renderer = new THREE.WebGLRenderer({ canvas: $('view'), antialias: true, powerPreference: 'high-performance' });
renderer.shadowMap.enabled = true;
renderer.shadowMap.type = THREE.PCFSoftShadowMap;
renderer.toneMapping = THREE.ACESFilmicToneMapping;
renderer.toneMappingExposure = 1.05;
const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(44, 1, 0.1, 600);

const pad = new DualSense();
const motion = new MotionAim();
const sound = new Sound();
const feel = new Feel(pad);
const ui = new UI();
const game = new Game(scene, camera, { sound, feel, ui });

const input = { source: 'mouse', x: 0.5, y: 0.5, firing: false, mousePedal: false, padPedal: false, padFire: false, prev: {} };
let paused = false;
let returnTo = 'title';
let calibration = null;
let overTimer = 0;

function resize() {
  renderer.setPixelRatio(Math.min(devicePixelRatio, 1.75));
  renderer.setSize(innerWidth, innerHeight, false);
  camera.aspect = innerWidth / innerHeight;
  camera.updateProjectionMatrix();
}
addEventListener('resize', resize);
resize();

function applySettings() {
  const side = settings.hand;
  if (feel.gunSide !== side) {
    feel.gunSide = side;
    feel.idle();
  }
  feel.trigger = Number(settings.trigger);
  feel.rumble = Number(settings.rumble);
  motion.sensitivity = Number(settings.sensitivity);
  sound.musicOn = settings.music === 'on';
  sound.voice = settings.voice === 'on';
  input.padPedal = false;
  $('cross').classList.toggle('dot', settings.cross === 'dot');
  try { localStorage.setItem('coverline.settings', JSON.stringify(settings)); } catch { /* storage blocked */ }
  labels();
}

function drawOptions() {
  $('options').replaceChildren(...OPTIONS.map(([key, label, values]) => {
    const b = document.createElement('button');
    b.append(label, Object.assign(document.createElement('span'), { textContent: values[settings[key]] }));
    b.onclick = () => {
      const keys = Object.keys(values);
      settings[key] = keys[(keys.indexOf(settings[key]) + 1) % keys.length];
      applySettings();
      b.lastChild.textContent = values[settings[key]];
      if (key === 'rumble') feel.pulse(1, 1, 0.3);
      if (key === 'trigger') feel.gun(null);
    };
    return b;
  }));
}

function labels() {
  const on = pad.connected;
  const pedalKey = settings.hand === 'right' ? 'L2' : 'R2';
  $('connect').hidden = on || !DualSense.supported;
  $('connect').classList.toggle('main', !on);
  $('start').classList.toggle('main', on || !DualSense.supported);
  $('start').textContent = on ? 'Start mission' : 'Play with mouse';
  $('recal').hidden = $('pausecal').hidden = !on;
  $('pedalkey').textContent = on ? pedalKey : 'SPACE';
  $('padstate').textContent = on
    ? `DualSense connected over ${pad.bluetooth ? 'Bluetooth' : 'USB'}. Point it at the screen like a gun.`
    : DualSense.supported
      ? 'Point your DualSense at the screen like a gun.'
      : 'This browser can’t talk to a DualSense. Open the game in Chrome or Edge.';
  $('hint').textContent = on
    ? `${settings.hand === 'right' ? 'R2' : 'L2'} fires. Hold ${pedalKey}, L1, R1 or ✕ to step out of cover; let go to hide and reload. △ re-centres the aim. OPTIONS pauses. Press F for full screen.`
    : 'Mouse: click to fire, hold Space or right button to step out, Esc to pause, F for full screen.';
}

// ---------- screens ----------

function goto(screen) {
  ui.show(screen);
  if (screen === 'settings') drawOptions();
  labels();
}

function pause(reason = '') {
  if (!game.playing || paused) return;
  paused = true;
  input.firing = input.padFire = input.mousePedal = false;
  feel.silence();
  feel.pedal(false);
  feel.gun(null);
  sound.mood('menu');
  $('pausewhy').textContent = reason;
  goto('pause');
}

function resume() {
  paused = false;
  goto(null);
  feel.gun(game.weapon, game.ammo);
  feel.pedal(game.phase === 'fight');
  sound.mood(game.phase === 'fight' ? (game.boss ? 'boss' : 'fight') : 'move');
}

const actions = {
  async connect() {
    try {
      if (!(await pad.request()) && !pad.connected) $('padstate').textContent = 'No controller chosen. Plug it in by USB or pair it over Bluetooth, then try again.';
    } catch (error) {
      console.warn(error);
      $('padstate').textContent = 'The controller is in use by another program. Close Steam or DS4Windows, reconnect it and try again.';
    }
  },
  start() {
    if (pad.connected && input.source === 'pad' && !motion.calibrated) { beginCalibration('title'); return; }
    paused = false;
    goto(null);
    input.padPedal = false;
    game.start(settings.difficulty);
  },
  calibrate() { beginCalibration(ui.screen); },
  settings() { returnTo = ui.screen; goto('settings'); },
  back() { goto(returnTo); },
  resume,
  quit() { paused = false; game.quit(); sound.mood('menu'); goto('title'); },
  continue() { goto(null); input.padPedal = false; game.continueMission(); },
};
document.addEventListener('click', (e) => {
  const name = e.target.closest('[data-do]')?.dataset.do;
  if (name) { sound.tick(true); actions[name](); }
});
ui.onGameOver = () => {
  overTimer = 9.99;
  input.firing = false;
  setTimeout(() => { if (game.phase === 'over') goto('over'); }, 900); // so a stray shot can't pick a button
};
ui.onResults = () => goto('results');

// ---------- calibration: shoot three targets ----------

const STEPS = [
  ['Shoot the centre target', 'Hold the controller like a gun with its trigger edge toward the screen. Any grip works, flat or on its side. Then squeeze the trigger.'],
  ['Now the top left', 'Swing your whole hand, as if it were a real barrel.'],
  ['And the bottom right', 'Last one.'],
];
function beginCalibration(from) {
  calibration = { from: from === 'calibrate' ? 'title' : from ?? 'title', shots: [] };
  $('calerror').textContent = '';
  goto('calibrate');
  drawCalibration();
}
function drawCalibration() {
  const n = calibration.shots.length;
  const [x, y] = TARGETS[n];
  $('target').style.left = `${x * 100}%`;
  $('target').style.top = `${y * 100}%`;
  [$('calhead').textContent, $('caltext').textContent] = STEPS[n];
  document.querySelector('.calib').classList.toggle('high', n > 0);
}
function calibrationShot() {
  calibration.shots.push(motion.steadyPose());
  $('calerror').textContent = '';
  sound.shot('pistol');
  feel.pulse(0.55, 0.9, 0.11);
  if (calibration.shots.length === TARGETS.length) {
    const problem = motion.calibrate(calibration.shots);
    if (!problem) {
      const { from } = calibration;
      calibration = null;
      sound.pickup();
      goto(from);
      return;
    }
    $('calerror').textContent = problem;
    calibration.shots = [];
  }
  drawCalibration();
}

// ---------- controller ----------

const pressed = (name, now) => now && !input.prev[name];

pad.onStatus = (status) => {
  if (status === 'connected') {
    input.source = 'pad';
    motion.calibrated = false;
    applySettings();
    feel.idle();
    feel.pulse(0.4, 0.8, 0.2);
    if (ui.screen === 'title') beginCalibration('title');
    else if (ui.screen === 'pause') beginCalibration('pause');
  } else {
    input.source = 'mouse';
    input.padFire = input.padPedal = input.firing = false;
    if (calibration) { const { from } = calibration; calibration = null; goto(from); }
    pause('The controller disconnected. Reconnect it to carry on.');
    labels();
  }
};

pad.onInput = (s) => {
  motion.update(s.gyro, s.accel, s.dt);
  const right = settings.hand === 'right';
  const trigger = right ? s.r2 : s.l2;
  const other = right ? s.l2 : s.r2;
  const breakAt = ui.screen ? 0.45 : game.weapon.breakAt;
  const fire = trigger > (input.padFire ? breakAt - 0.12 : breakAt);
  const pedal = other > 0.3 || s.buttons.l1 || s.buttons.r1 || s.buttons.cross;
  const firePressed = fire && !input.padFire;
  const pedalPressed = pressed('pedal', pedal);

  if (firePressed || pedalPressed) { input.source = 'pad'; sound.unlock(); }
  if (settings.pedal === 'toggle') { if (pedalPressed && !ui.screen) input.padPedal = !input.padPedal; }
  else input.padPedal = pedal;
  input.padFire = fire;

  if (pressed('triangle', s.buttons.triangle) && motion.calibrated) { motion.recentre(); feel.tick(); }
  if (pressed('options', s.buttons.options)) {
    if (paused && ui.screen === 'pause') resume();
    else if (!ui.screen) pause();
  }
  input.prev = { pedal, triangle: s.buttons.triangle, options: s.buttons.options };

  if (input.source !== 'pad') return;
  input.x = motion.x;
  input.y = motion.y;
  input.firing = fire;
  if (firePressed) {
    if (calibration) calibrationShot();
    else if (!motion.calibrated) beginCalibration(ui.screen);
    else shoot(...motion.steady());
  }
};

function shoot(x, y) {
  if (ui.screen) {
    const hit = document.elementFromPoint(x * innerWidth, y * innerHeight)?.closest('button');
    sound.shot('pistol');
    feel.pulse(0.4, 0.7, 0.09);
    ui.recoil();
    hit?.click();
  } else game.pull(x, y);
}

// ---------- mouse and keyboard ----------

addEventListener('pointermove', (e) => {
  // A knocked desk shouldn't steal aim from the controller; a deliberate move should.
  if (input.source === 'pad' && Math.hypot(e.movementX, e.movementY) < 12) return;
  input.source = 'mouse';
  input.x = e.clientX / innerWidth;
  input.y = e.clientY / innerHeight;
});
addEventListener('pointerdown', (e) => {
  sound.unlock();
  if (ui.screen) return;
  input.source = 'mouse';
  input.x = e.clientX / innerWidth;
  input.y = e.clientY / innerHeight;
  if (e.button === 0) { input.firing = true; game.pull(input.x, input.y); }
  if (e.button === 2) input.mousePedal = true;
});
addEventListener('pointerup', (e) => {
  if (e.button === 0) input.firing = false;
  if (e.button === 2) input.mousePedal = false;
});
addEventListener('contextmenu', (e) => e.preventDefault());
addEventListener('keydown', (e) => {
  sound.unlock();
  if (e.repeat) return;
  if (e.code === 'Space' && !ui.screen) { e.preventDefault(); input.mousePedal = true; }
  if (e.code === 'KeyF') {
    if (document.fullscreenElement) document.exitFullscreen();
    else document.documentElement.requestFullscreen().catch(() => {});
  }
  if (e.code === 'Escape' || e.code === 'KeyP') {
    if (ui.screen === 'pause') resume();
    else if (ui.screen === 'settings') goto(returnTo);
    else if (calibration) { const { from } = calibration; calibration = null; goto(from); }
    else pause();
  }
});
addEventListener('keyup', (e) => { if (e.code === 'Space') input.mousePedal = false; });
document.addEventListener('visibilitychange', () => { if (document.hidden) { pause(); feel.update(0.016); } });
addEventListener('pagehide', () => pad.release());

// ---------- main loop ----------

let last = performance.now();
let aimed = null;
function frame(now) {
  requestAnimationFrame(frame);
  const dt = Math.min(0.05, (now - last) / 1000);
  last = now;
  const usingPad = input.source === 'pad' && pad.connected;

  if (!paused) {
    game.update(dt, { aim: [input.x, input.y], pedal: input.mousePedal || input.padPedal, firing: input.firing });
  }
  if (ui.screen === 'over') {
    overTimer -= dt;
    $('count').textContent = Math.max(0, Math.ceil(overTimer) - 1);
    if (overTimer <= 0) actions.quit();
  }

  const cross = $('cross');
  const visible = usingPad ? motion.calibrated && !calibration && (ui.screen || settings.cross !== 'off') : !ui.screen && settings.cross !== 'off';
  cross.hidden = !visible;
  cross.style.transform = `translate(${input.x * innerWidth}px, ${input.y * innerHeight}px)`;
  document.body.classList.toggle('nocursor', usingPad || !ui.screen);
  const over = usingPad && ui.screen && visible ? document.elementFromPoint(input.x * innerWidth, input.y * innerHeight)?.closest('button') : null;
  if (over !== aimed) {
    aimed?.classList.remove('aimed');
    over?.classList.add('aimed');
    if (over) feel.tick();
    aimed = over;
  }

  sound.update();
  feel.update(dt);
  renderer.render(scene, camera);
}

applySettings();
goto('title');
requestAnimationFrame(frame);
pad.reconnect().catch((error) => console.warn(error));
if (new URLSearchParams(location.search).has('debug')) globalThis.coverline = { game, pad, motion, input, ui, feel, renderer };
