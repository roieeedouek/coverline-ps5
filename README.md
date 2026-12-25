<img src="assets/icon.svg" width="64" height="64" alt="">

# Coverline: Pier 9

An arcade cover shooter in the Time Crisis style, aimed with the DualSense's motion sensors. Hold the controller like a gun, point it at the screen, step out, shoot, duck back in.

There are two versions:

- **PS5 homebrew** (`ps5/`): native, one or two players, for a jailbroken console.
- **Browser** (everything else): one player, Chrome or Edge on a computer, DualSense by USB or Bluetooth.

## PS5 homebrew

Needs a jailbroken console running [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) (home-screen app) or a homebrew loader such as [websrv](https://github.com/ps5-payload-dev/websrv). It uses only Sony's pad, video, audio and user libraries, and changes nothing on the system.

> Beta. Both versions start and run on a real PS5 (firmware 13.60). Full missions and co-op have only been tested by bots on a PC. If something misbehaves, `coverline.log` has the console's error codes.

**Build** (Linux or WSL, x86-64): `ps5/build.sh`. The first run downloads the toolchain into `ps5/.toolchain`; no root needed.

**Release:** `ps5/build.sh release` writes the game and source zips to `ps5/build/release`. The version is in `ps5/dist/VERSION`.

**Install for ShadowMount:** `ps5/build.sh install <ps5-ip>` (elfldr on port 9021), or copy the folder `ps5/build/shadowmount/PPSA97119` to `/data/homebrew/`. ShadowMount adds it to the home screen. Close the game before updating it.

**Install for websrv:** copy the folder `ps5/build/homebrew/Coverline` to `/data/homebrew/` on the console by FTP, or to a `homebrew` folder on a USB drive. Start it from the homebrew launcher, or open `http://<ps5-ip>:8080` on another device.

**Quick test without installing:** `ps5/build.sh send <ps5-ip>` (elfldr on port 9021).

### Two players

The second player needs their own signed-in user (a guest or offline one is fine) with a second DualSense. Either player pulls the trigger to join, even mid-mission.

- Each player has their own cover, lives, ammo, crosshair and trigger feel: P1 is orange, P2 is blue.
- Warning rings carry the colour of whoever is about to be hit.
- If your partner goes down, shoot the medkit that appears to bring them back.
- Hit the same enemy together for a **crossfire** bonus.

### Controls

| | |
|---|---|
| Fire | R2 or L2: whichever you use for the first calibration shot |
| Step out of cover | Hold the other trigger, L1, R1 or ✕. Let go to hide and reload |
| Re-centre aim | Point at the middle of the screen, press △ |
| Pause | OPTIONS |

Calibration asks you to hold still until a ring closes: that measures the gyro's drift. Press △ there to aim with a stick instead.

### Files

`src/game.cpp` is the game, `src/stage.cpp` the levels, `src/render.cpp` the software renderer (1080p, dropping to 900p or 720p if frames run late), `src/platform_ps5.cpp` everything console-specific. `./build.sh test` builds the same code for this PC with bots playing: `build/test/coverline-test coop normal`. Settings, best score and log are saved beside the game, or in `/data/coverline` for the ShadowMount app. `app/` holds what turns the game into an installed app.

Console API details and the framebuffer tiling come from ps5-payload-dev's SDL port (zlib licence); trigger packets from [duaLib](https://github.com/WujekFoliarz/duaLib).

# Browser version

## Play

1. Connect the DualSense to your computer by USB or Bluetooth. Close Steam and DS4Windows if they are running, because they compete for the controller.
2. Run `npm start` (Node 20 or newer; nothing to install).
3. Open http://localhost:5173 in **Chrome or Edge**. Firefox and Safari don't support WebHID.
4. Click **Connect DualSense**, pick the controller, then shoot the three calibration targets.

On WSL, run the server in WSL and open the page in the Windows browser.

## Controls

| | DualSense | Mouse and keyboard |
|---|---|---|
| Aim | Point the controller | Mouse |
| Fire | R2 | Left click |
| Step out of cover | Hold L2, L1, R1 or ✕ | Hold Space or right click |
| Hide and reload | Let go | Let go |
| Re-centre aim | △ | |
| Pause | OPTIONS | Esc |

Any grip works, because calibration learns how you hold it: flat in two hands, or on its side by one handle like a pistol. For one-handed play, use R1 or ✕ to step out. Left-handed trigger, toggle step-out, aim speed, trigger force and vibration are in Settings.

Gyros drift slowly. If the aim wanders, point at the middle of the screen and press △.

## How to survive

- A closing **red ring** marks a shot that will hit you. Duck, or drop the shooter first.
- Red shooters rarely miss. Orange ones are armoured: aim for the head. Green ones throw grenades you can shoot down.
- The yellow runner is worth 8 extra seconds.
- Green cases hold an SMG or shotgun. Red barrels explode.

## What the controller does

- **R2** has a different pull for each weapon: a crisp break for the sidearm, a motorised rattle for the SMG, a long heavy pull for the shotgun, and a hard wall when you're empty.
- **L2** pushes back like a foot pedal.
- **Vibration** covers recoil, reloads, footsteps, explosions, hits and incoming-shot warnings.
- **Light bar** shows health and flashes with gunfire. The player LEDs count your lives.

## Code

| File | Job |
|---|---|
| `src/dualsense.js` | WebHID driver: input, rumble, adaptive triggers, lights, USB and Bluetooth |
| `src/aim.js` | Sensor fusion, light-gun calibration, smoothing |
| `src/feel.js` | Maps game events to vibration, triggers and lights |
| `src/game.js`, `src/actors.js`, `src/stage.js` | Mission, enemies, level layout and waves |
| `src/weapons.js` | Weapon stats and trigger feel |
| `src/main.js`, `src/ui.js` | Menus, HUD, calibration, input wiring |

`npm test` runs the driver and aiming tests. Three.js (MIT) and Barlow Condensed (OFL) are bundled.

## Licence

The PS5 version links GPL startup code from ps5-payload-sdk and ps5-native-app-boilerplate, so it is distributed under the GNU GPL v3 or later. Texts and credits: `ps5/dist/LICENSES.txt`, `ps5/dist/GPL-3.0.txt`.
