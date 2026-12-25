import { Trigger } from './dualsense.js';

// `pull` builds the adaptive trigger effect at a given strength multiplier (0..1).
// `breakAt` is the R2 travel where the shot fires; it sits inside each effect's
// break zone so the click in the finger and the shot on screen line up.
const level = (max, k) => Math.round(max * k);

export const WEAPONS = {
  pistol: {
    name: 'SIDEARM', mag: 9, damage: 1, pellets: 1, spread: 0, auto: false, interval: 0.1,
    breakAt: 0.5, kick: [0.55, 0.9, 0.11],
    pull: (k) => Trigger.weapon(2, 5, level(7, k)),
  },
  smg: {
    name: 'SMG', mag: 60, damage: 1, pellets: 1, spread: 0.012, auto: true, interval: 0.085,
    breakAt: 0.4, kick: [0.35, 0.6, 0.07],
    pull: (k) => Trigger.vibrate(3, level(7, k), 12),
  },
  shotgun: {
    name: 'SHOTGUN', mag: 8, damage: 1, pellets: 8, spread: 0.05, auto: false, interval: 0.45,
    breakAt: 0.62, kick: [1, 1, 0.24],
    pull: (k) => Trigger.weapon(3, 7, level(8, k)),
  },
};
