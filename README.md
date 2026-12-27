<img src="assets/icon.svg" width="64" height="64" alt="">

# Coverline: Pier 9

An arcade cover shooter in the Time Crisis style, aimed with the DualSense's motion sensors. Hold the controller like a gun, point it at the screen, step out, shoot, duck back in.

There are two versions:

- **PS5 homebrew** (`ps5/`): native, one to four players, for a jailbroken console.
- **Browser** (everything else): one player, Chrome or Edge on a computer, DualSense by USB or Bluetooth.

## PS5 homebrew

Needs a jailbroken console running [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus). It changes nothing on the system.

> Beta. Version 2.0 has been played on a real PS5 (firmware 13.60) with two controllers and a phone, at 60 frames a second and 4K output. Three and four players have only been tested on a PC, by bots. If something misbehaves, `/data/coverline/coverline.log` has the console's error codes.

- **A window, not a screen.** Stand your phone below the TV and it follows your head: lean, and you see round the crates. Duck to hide, stand to fire, step aside to dodge, run on the spot to move up.
- **Rendered on the GPU** through Vulkan: physically based materials, baked bounce light, shadows, reflections, temporal upscaling to 4K.
- **7.1 sound.** Every shot, ricochet and footstep has a place in the room, with echo that changes between the yard and the warehouse. Gunshots also come from the controller.
- **DualSense throughout:** motion aiming, the gun turns with your wrist, flick up to reload, per-weapon triggers, touchpad, light bar.

**Install:** `ps5/build.sh install <ps5-ip>` (elfldr on port 9021), or copy the folder `ps5/build/PPSA97119` to `/data/homebrew/`. Close the game before updating it. How to play, and how to connect the phone: [`ps5/dist/INSTALL.txt`](ps5/dist/INSTALL.txt).

**Build** (Ubuntu 24.04 or WSL, x86-64, no root):

```
ps5/setup.sh --art     # compilers, GPU driver, art sources: several GB
ps5/build.sh assets    # models, textures, sounds, baked light
ps5/build.sh           # the app, in ps5/build/PPSA97119
ps5/build.sh release   # game and source zips, in ps5/build/release
```

### Up to four players

Each player needs their own signed-in user (a guest or offline one is fine) and a DualSense. Pull the trigger to join, even mid-mission. With the phone camera, stand side by side in player order, player 1 on the left, and turn the phone on its side.

- Each player has their own cover, lives, ammo, crosshair and trigger feel: P1 is orange, P2 blue, P3 pink, P4 lime.
- More players bring more enemies and a tougher gunship.
- Warning rings carry the colour of whoever is about to be hit.
- If someone goes down, shoot the medkit that appears: it brings back everyone who is down.
- Hit the same enemy together for a **crossfire** bonus.

### Phone camera

The game runs a small HTTPS server on port 8443. The phone's browser finds your body itself with [MediaPipe](https://github.com/google-ai-edge/mediapipe) and sends back a few numbers per frame, so the video never leaves the phone. The page isn't allowed to contact anything but the console. Browsers only give the camera to secure pages, so the console makes its own certificate the first time; that is why the phone shows a warning.

### Files

| | |
|---|---|
| `src/game.cpp` | The game: mission, weapons, enemies, menus |
| `src/render.cpp`, `src/shaders/` | Vulkan renderer |
| `src/actor.cpp` | Soldiers: poses, movement, falling |
| `src/stage.cpp` | The levels, and their baked light |
| `src/audio.cpp` | 7.1 mixer, echo, music |
| `src/track.cpp`, `web/index.html` | Phone camera: server, filtering, page |
| `src/aim.cpp` | Turns gyro readings into a light gun |
| `src/platform_ps5.cpp` | Everything specific to the console |
| `art/` | Fetches and packs the models, textures and sounds ([credits](ps5/art/CREDITS.md)) |

**Tests:** `./build.sh test` builds the same code for this PC with bots playing: `build/test/coverline-test four normal`. `test/track.cpp` checks the body tracking, `test/phone.cpp` runs only the phone server.

The GPU driver is [PS5_Mesa](https://github.com/mihawk-99/PS5_Mesa), linked with [PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan)'s tools. Console API details come from ps5-payload-dev's SDL port; trigger packets from [duaLib](https://github.com/WujekFoliarz/duaLib).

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

The PS5 version links GPL code and uses a GPL model, so it is distributed under the GNU GPL v3 or later. Texts and credits: `ps5/dist/LICENSES.txt`, `ps5/dist/GPL-3.0.txt`.
