# Stereo 3D viewer (SPIKE, do not merge)

A throwaway spike. It lives on the `spike/stereo-viewer` branch only.

## The question

Can Tapestry turn XREAL One-family glasses into a 3D model viewer? When the user arms the mode
(`tapestry viewer`), the next plug of the glasses would show a model in real stereo
instead of the ultrawide canvas. The glasses would run in their side-by-side input mode
(3840x1080 at 60 Hz, 1920x1080 per eye), and the model would stay put in the room as the head
turns, using the glasses' own motion sensor.

This half covers what can be built and checked without glasses. Everything that needs them is in
the hardware checklist below.

## v2 (after the first hardware run, 2026-12-06)

What the first run on a One Pro showed, and what v2 changed because of it:

| Seen on the glasses | v2 |
| --- | --- |
| With `--no-imu` the knot stayed put in the room and followed XREAL's own recenter: in SBS mode the glasses do their own 3DoF anchoring. With host rotation on, the knot moved about opposite to the head. | The host no longer turns the view. `--imu-mode neck` (the default) uses the head's turn only for a neck model: the eyes' translation, for motion parallax. `--imu-mode rotate` keeps v1's behavior for reference; `--imu-mode off` (alias `--no-imu`) uses no IMU. |
| No depth, too far and too small (1.25 m, 0.5 m). | The model sits 0.7 m away, 0.25 m across, with real-scale disparity (about 150 px crossed per eye), over a 10 cm floor grid. |
| The first frame was 4800x1350 on the 3840x1080 DP-2 output at Hyprland scale 1.25: the scale was applied twice. | The fullscreen window asks for the display's logical size (3072x864 there) as borderless desktop fullscreen, so the framebuffer is the output's true 3840x1080; everything is sized from the window's pixels (`src/layout.hpp`, unit-tested). The log says `first frame out at WxH px` and warns when that differs from the output. |
| `sbs-on` flipped `ultrawide_enable` 1 -> 0 and `sbs-off` didn't restore it; the plugin only restores it once per plug-in. | `sbs-on` records `ultrawide_enable` and `display_configuration` in the before-state file. `sbs-off` turns a lost flag back on with 0x2826, restore only (see "The ultrawide flag" below); only when that fails does it exit 7 and the launcher notify to re-plug. |
| | The launcher always runs `sbs-off`: normal exit, Ctrl-C, SIGTERM (`timeout`, the unplug), SIGHUP, the viewer killed, and the launcher itself SIGKILLed (a guard process). |
| | Slow auto-spin (15 deg/s), mouse-drag orbit, wheel zoom. |

### What the motion capture showed

A 98 s raw capture of TCP 52998 (`captures/`, kept out of git) with scripted head moves:

- 1000 Hz of message `0x2836` with record type `0x0B` at byte 30: gyro x, y, z (rad/s) at byte
  34, then accel x, y, z (m/s^2). Also about 400 Hz of type `0x04` (magnetometer-like). Nothing
  else: **no recenter event**. When XREAL recenters (its button or its own logic) the stream shows
  nothing, so the viewer can't follow it; press R in the viewer to reset the neck origin.
- The sensor frame is right-handed and the gyro and accelerometer agree. Turning left is -y on the
  gyro, turning right +y, looking up +x (medium confidence), tilting toward the right shoulder +z
  (predicted from the frame, low confidence: no clean roll in the capture). At rest (reclined) the
  accelerometer read (+1.08, -3.37, +9.14) m/s^2: it reports the upward reaction to gravity.
- The default `--imu-axes x,-y,-z` (camera x = imu x, camera y = -imu y, camera z = -imu z) already
  matches this frame: no axis flip was needed or is supported.

### The neck model

Camera frame: x right, y up, z back (the eyes look down -z); at the neck origin it is the head's
frame and the frame the glasses hold the virtual screen in. The head turns about a pivot at the
base of the neck; the point between the eyes sits `--neck-up` (0.08 m) above it and
`--neck-forward` (0.10 m) ahead, so the eyes are at e = (0, up, -forward) from it. With R the
head's turn since the neck origin (in camera axes, through `--imu-axes`), the eyes moved by

    t = R e - e        (clamped to 0.3 m; a one-pole low-pass, --neck-smooth 0.015 s)

Both eye cameras move by t and do **not** turn; the off-axis frusta are re-skewed so they still
pass through the same virtual-screen rectangle (head-coupled perspective). Turning 30 degrees left
moves the eyes 5 cm left (forward * sin 30) and 1.3 cm back; a near model then slides right on the
screen, the far grid left, which is the parallax a real object 0.7 m away would show. The origin
is set when the IMU's calibration ends (keep the head still and straight for 1.5 s after start)
and by R. The math is `src/neck.hpp`, tested by `tests/neck_test.cpp`.

### Depth, size and the screen distance

`--screen-distance` (4 m) is where identical pixels in the two halves meet: it should be where the
glasses' optics put their virtual image (XREAL quote the One Pro as a 171" screen at 4 m, which is
also where its 57 degree diagonal comes from; `--fov 57` is the default now, use 50 for a One).
With that right, the model at `--distance` gets the vergence of a real object there; at 0.7 m that
is about 150 px of crossed disparity per 1920 px eye. If it's hard to fuse, try
`--screen-distance 1.5`; `--screen-distance 0.7` puts the model's center at zero parallax
(easy to fuse, but it then reads as far away with stretched depth).

### The ultrawide flag (restore only)

The only setter for `ultrawide_enable` is the one the plugin uses: `libexec/xreal-ultrawide`
`SETTERS = {..., 'ultrawide_enable': 0x2826}`, sent by `switch()` as
`control.set('ultrawide_enable', FLAG_ON)` through `Control.set`, body `1a 02 08 01`. The owner
approved (2026-12-06 22:08 America/New_York) sending it for one thing only: turning the flag back
ON after a viewer run. In `xreal_ctl.py`:

- 0x2826 is `RESTORE_ONLY_ID`, kept off the allowlist. The load-time guard (`check_ids`) fails if
  it, 0x2711 or 0x275F is ever on `ALLOWED_IDS`, and `SafeControl._exchange` refuses it like
  anything else, so `status`, `sbs-on` and every allowlisted call can't send it.
- `restore_ultrawide()` is the only sender, with the one fixed body `RESTORE_BODY` (value 1; no
  value argument, so 0 is never sent). Only `sbs-off` calls it, after the input mode is back.
- It sends only when the before-state says `ultrawide_enable` 1 and fresh getters say the flag is
  0, the input mode flat and `display_configuration` the before-state's. It lets the glasses
  settle first (the plugin's 5 s), arms the panel hold, sends once, waits up to 10 s for the
  connector to offer 3840x1080, then re-reads 0x2825 and 0x275E.
- Restored (the flag reads 1, or 3840x1080 is back): `sbs-off` exits 0 and the launcher says
  nothing. Refused, an error, or still 0 after the wait: exit 7 (`off-ultrawide-lost`), and the
  launcher notifies to unplug and re-plug the glasses (the plugin's one-shot then sets it again).

## What's here

| Path | What it is |
| --- | --- |
| `src/main.cpp` | The viewer: SDL3 + GLES 3.0, side by side, anaglyph, mono, test card, screenshots |
| `src/stereo.hpp` | The per-eye cameras: off-axis frusta through one shared virtual screen, re-skewed for the neck's eye shift |
| `src/neck.hpp` | v2: the IMU axis mapping and the neck model (quaternion -> the eyes' translation) |
| `src/layout.hpp` | v2: window points vs framebuffer pixels, and the side-by-side halves |
| `src/model.{hpp,cpp}` | glTF/GLB (cgltf + stb_image) and OBJ (tinyobjloader) into flat triangle lists |
| `src/imu.{h,c}` | Reads the motion stream on TCP 52998, records 0x0B, gyro bias calibration, 3DoF with gravity-corrected pitch and roll |
| `xreal_ctl.py` | `status`, `sbs-on` and `sbs-off`. Uses `libexec/xreal-ultrawide`'s framing, behind an allowlist |
| `launch` | What the plugin runs: once per attach, sbs-on (or flat on refusal), the viewer, sbs-off on exit |
| `models/` | `knot.glb` and `steps.obj`/`.mtl`, generated by `tools/make_models.py` (CC0) |
| `vendor/` | cgltf 1.14 (MIT), stb_image 2.30 and stb_image_write 1.16 (public domain), tinyobjloader 2.0.0rc13 (MIT) |
| `tests/` | IMU parser and filter, stereo projection, sizes and model loading, the neck model, `xreal_ctl.py` against fake glasses, the launcher against fakes, the built viewer offscreen |
| `captures/` | Not in git (ignored): the 2026-12-06 raw IMU capture and its analysis scripts |
| `tools/check.sh` | Builds, tests and renders screenshots in a Linux arm64 container (Debian SDL3 and Mesa llvmpipe under Xvfb) |

The rest of the spike is outside this folder:

- `bin/tapestry viewer` arms the mode. It takes a model path, or opens `omarchy-file-select`, or
  falls back to zenity through the portal.
- `lua/tapestry.lua` sets the plugin flag.
- The plugin hook is in `src/xreal_policy.hpp` and `src/xreal.cpp`, with tests in
  `tests/plugin_core_tests.cc` (`TestXrealViewer`) and `tests/cli_test.sh`.

## How it fits together

1. `tapestry viewer [MODEL]` writes `~/.local/state/tapestry/viewer/{model,armed}` and reloads.
   `tapestry.lua` turns `armed` into `plugin:tapestry:xreal_viewer = true`. It only sets the key
   while the mode is armed, so a plugin built without the spike never sees it.
2. When X1-chip glasses are plugged in while armed, the connection state machine
   (`Connection::arrived`) sends `start_viewer` instead of `start_ultrawide_switch`. Some steps
   are skipped and some still run:

   | Skipped | Still runs |
   | --- | --- |
   | the 125% scale (also in `xreal_monitor_rules`) | the panel turning off |
   | the edge fade | the hold through the mode change's re-plug |
   | the glasses bar and theme | the veil, with a longer deadline: `kViewerVeilMs`, 20 s |
   | the wear watcher (the viewer reads the same motion stream) | |

   The connection latches the viewer from the plug to the unplug. The 1.6 s re-plug that the
   side-by-side switch causes returns to `arrived` still connected, so the viewer doesn't start
   twice.
3. The plugin runs `tapestry viewer launch <connector>`, which runs `launch`. The launcher
   - takes a lock and a stamp for this USB attach;
   - runs `xreal_ctl.py sbs-on`, which asks the plugin for the hold and then sends `0x2822 = 1`.
     It waits for the connector to offer 3840x1080 and reads back `0x2821 == 1`;
   - starts the viewer fullscreen. The viewer's first frame runs `hyprctl tapestry-xreal-unveil`.
   - If the glasses refuse (or don't change), it starts the viewer with `--mono` and shows a
     notification.
4. When the glasses are unplugged (`removed` without USB, or a hold that runs out), the
   connection sends `stop_viewer`, and the plugin runs `tapestry viewer stop`. The launcher stops
   the viewer and runs `sbs-off`. With the glasses gone, `sbs-off` keeps the before-state file
   for later.
5. When the user quits the viewer (Esc or Q), the launcher runs `sbs-off`, and the glasses re-plug
   in flat 1920x1080. The canvas doesn't come back on its own: run `tapestry viewer off`, then
   re-plug the glasses.

## Build and run

On Omarchy (Arch, Asahi or x86_64):

```sh
sudo pacman -S --needed sdl3 cmake pkgconf         # Mesa and libglvnd are already there
cmake -S spikes/stereo-viewer -B spikes/stereo-viewer/build
cmake --build spikes/stereo-viewer/build
ctest --test-dir spikes/stereo-viewer/build        # imu + stereo/model tests
```

### Laptop-only check (no glasses)

```sh
v=spikes/stereo-viewer/build/stereo-viewer
$v spikes/stereo-viewer/models/knot.glb --preview --no-imu              # 1920x540 px window, L|R
$v spikes/stereo-viewer/models/knot.glb --preview --anaglyph --no-imu   # red/cyan glasses
$v --test-card --preview --no-imu
```

Keys and mouse: see the flags below.

On any machine with Docker (the build, every test and screenshots in `screenshots/`):

```sh
spikes/stereo-viewer/tools/check.sh
```

Headless on the laptop (no display needed; screenshots never open the motion stream):

```sh
SDL_VIDEODRIVER=offscreen $v spikes/stereo-viewer/models/knot.glb --window 3840x1080 \
  --screenshot spikes/stereo-viewer/screenshots/v2-knot-default-sbs.png
SDL_VIDEODRIVER=offscreen $v spikes/stereo-viewer/models/knot.glb --window 3840x1080 \
  --neck-debug yaw=20 --screenshot spikes/stereo-viewer/screenshots/v2-knot-neck-yaw20-sbs.png
```

`ctest` runs every test: `imu`, `stereo` (projection, framebuffer sizes, models), `neck`,
`xreal_ctl` (Python, fake glasses), `launch` (the launcher against fakes) and `viewer` (the built
viewer offscreen: signals, the 3840x1080 frame, the debug pose).

### The flags

| Flag | Default | What it does |
| --- | --- | --- |
| `--ipd M` | 0.063 | The distance between the eyes (a value over 1 is taken as mm, v1's unit) |
| `--fov DEG` | 57 | The per-eye diagonal field of view. The One Pro is about 57, the One about 50 |
| `--screen-distance M` | 4 | Where both eyes' pixels meet: the zero-parallax plane (see above) |
| `--distance M` | 0.7 | How far ahead the model sits (the wheel and +/- change it) |
| `--size M` | 0.25 | The model's largest bounding-box side, after auto-scaling |
| `--spin DEG_PER_S` | 15 | Auto-spin about the model's vertical axis; 0 for still (Space toggles) |
| `--imu-mode MODE` | `neck` | `neck`: eyes translate with the neck model; `rotate`: v1's head-rotated view; `off`: no IMU |
| `--no-imu` | | Same as `--imu-mode off` |
| `--neck-forward M` / `--neck-up M` | 0.10 / 0.08 | Where the eyes sit from the neck's pivot |
| `--neck-smooth S` | 0.015 | Low-pass time constant of the eyes' translation; 0 for none |
| `--neck-debug yaw=D,pitch=D,roll=D` | | A fixed head pose instead of the IMU (degrees; yaw + is left, pitch + up, roll + right shoulder) |
| `--imu-axes x,-y,-z` | `x,-y,-z` | Maps the motion sensor's axes to the camera's (matches the capture) |
| `--output NAME` | | The display to go fullscreen on |
| `--mono` | | One 1920x1080 image |
| `--window WxH` | | The window size, in pixels |
| `--first-frame-cmd CMD` | | A command to run once the first frame is out |
| `--screenshot PNG --frames N` | | Saves frame N to a PNG and exits (the spin holds still, the IMU stays closed) |

Keys: Esc or Q quits, R (or C) recenters the neck origin and resets the model, the arrow keys
turn the model, Space starts and stops the spin, +/- zoom. Mouse: a left drag turns the model, the
wheel zooms. SIGINT, SIGTERM and SIGHUP end the viewer's loop cleanly, like Esc.

The viewer picks its display in this order: `--output` (matched against SDL's display name), then
a 3840x1080 display, then the primary one.

### The launcher, and putting the glasses back

`launch [--again] CONNECTOR MODEL [-- VIEWER-ARGS...]`. `--again` skips the once-per-attach
check (for runs by hand); VIEWER-ARGS go to the viewer. After `sbs-on` it always runs `sbs-off`
once the viewer is gone:

| How it ends | What runs sbs-off |
| --- | --- |
| Esc/Q, a crash, the viewer SIGKILLed | the launcher's EXIT trap, after `wait` returns |
| Ctrl-C, SIGTERM (`timeout`, `tapestry viewer stop`), SIGHUP | the trap stops the viewer (SIGTERM, SIGKILL after 3 s), then sbs-off, ignoring further signals |
| the launcher SIGKILLed | a guard started before sbs-on in its own session: it waits for the launcher to go, takes the lock, stops the orphaned viewer, then sbs-off |
| everything killed at once (the cgroup, a power cut) | nothing: run `xreal_ctl.py sbs-off` by hand |

## What's verified, and what isn't

Verified away from the glasses:

- The viewer builds with no warnings against Debian's SDL3 3.2 and runs on Mesa's GLES 3.2
  (llvmpipe), on arm64.
- Screenshots of the side-by-side, anaglyph, mono and test-card modes look right:
  - The test card shows the L only in the left half and the R only in the right.
  - The anaglyph's red (left eye) image of a near model sits to the right of the cyan one, which
    is crossed disparity, as expected.
- The unit tests pass:
  - zero parallax on the virtual screen, no vertical parallax, the expected pixel disparity;
  - head-turn direction;
  - gyro bias, integration and tilt correction;
  - both bundled models load.
- `xreal_ctl.py` against fake glasses:
  - It only ever sends the getters and `0x2822` with `1a020801` or `1a020800`.
  - The allowlist refuses `0x2826`, `0x2711`, `0x275F` and any other body before sending.
  - `0x2826` goes out only from `sbs-off`'s restore, with `1a020801` (the plugin's own bytes),
    only for a before-state 1 and a current 0; a refusal or a timeout exits 7. The load-time
    guard fails with `0x2826`, `0x2711` or `0x275F` on the allowlist.
  - The hold is asked for before the setter.
  - The before-state survives a repeated `sbs-on`. `sbs-off` restores it and deletes the file.
  - A refusal, an unknown mode and missing glasses all leave the mode alone.
- The launcher against fakes: one run per attach, mono and a notification on refusal, `sbs-off`
  on exit and on SIGTERM, and the veil lifted on every early exit.
- The policy (`TestXrealViewer`) and `tapestry viewer` (`tests/cli_test.sh`) are covered by tests.
- The plugin compiles against Hyprland's headers in the CI image.

Verified for v2, away from the glasses (2026-12-06, offscreen on the Omarchy laptop):

- The neck math: no turn no shift; 30 degrees left moves the eyes forward * sin 30 left; looking
  up moves them up and back; the right-shoulder tilt; the origin is relative; the clamp; the
  filter fed a -y gyro turn moves the eyes left; `--neck-debug` matches a real turn.
- Head-coupled frusta: the screen's corners stay the image's corners, points on the screen don't
  move, a near point slides against the head's motion, a far one with it.
- The defaults: 0.7 m gives ~150 px crossed disparity per 1920 px eye; a 0.25 m model spans ~38%
  of the eye's width. The screenshots measure 153 px, and the knot is centered.
- The framebuffer: 3072x864 pt at 1.25 gives 3840x1080 px (v1's 3840x1080 pt gave 4800x1350);
  the offscreen 3840x1080 frame is 3840x1080.
- `xreal_ctl.py`: the before-state holds input_mode, ultrawide_enable and display_configuration
  as read before the setter; sbs-off restores the mode first, then reads the flag; 0x2826 (0 and 1)
  and 0x275F stay refused on the general path before a byte is sent; the allowlist is unchanged
  (the restore-only send that follows came later, see "The ultrawide flag").
- The launcher: every way out in the table above, against fakes.

Not verified (v2 hasn't touched glasses or a live Hyprland; no session was available for
`--preview` either):

- Whether the fullscreen fix gives exactly 3840x1080 on DP-2 at scale 1.25 under Wayland (the
  log line and its WARNING will say).
- Whether the neck parallax and the 0.7 m disparity feel right, and whether `--screen-distance 4`
  is where the One Pro's halves converge.
- The look-up and roll signs on the glasses (from the capture: medium and low confidence), and
  the neck's latency (the IMU runs at 1000 Hz; the low-pass adds about 15 ms).
- Whether the glasses' motion stream accepts a second reader. The viewer is meant to be the only
  one: the wear watcher isn't started in viewer mode.
- That the plugin hook behaves live: the veil lifting on the first frame, the hold through the
  re-plug, and the stop on unplug.
- Whether 60 fps holds on Asahi AGX. The frame log prints fps and the worst frame every 5 s.

Seen on the One Pro in the v1 run (2026-12-06): `0x2822` with `1a 02 08 01`/`00` switches side by
side on and off; SDL's display name contains the connector (`Nreal XREAL One Pro  (DP-2)`); 60 fps
with a worst frame of about 18 ms.

## Hardware checklist (v2)

Run these on the Omarchy laptop with the glasses on DP-2 (`hyprctl monitors` names the output).
Leave XREAL's Follow / Stabilizer off. If anything goes wrong,
`python3 spikes/stereo-viewer/xreal_ctl.py sbs-off` puts the glasses back.

```sh
cd ~/git/tapestry-stereo-viewer
git pull --ff-only origin spike/stereo-viewer
cmake -S spikes/stereo-viewer -B spikes/stereo-viewer/build
cmake --build spikes/stereo-viewer/build
ctest --test-dir spikes/stereo-viewer/build

python3 spikes/stereo-viewer/xreal_ctl.py status     # input_mode 0, note ultrawide_enable

# sbs-on, the knot on DP-2 with the v2 defaults, and sbs-off however it ends (Esc, Ctrl-C):
spikes/stereo-viewer/launch --again DP-2 spikes/stereo-viewer/models/knot.glb

python3 spikes/stereo-viewer/xreal_ctl.py status     # input_mode 0, before_state_file null
```

- [ ] **T1: depth.** The knot floats about 0.7 m away, about 25 cm across, clearly in front of the
  screen plane, comfortably fused, spinning slowly. If it doesn't fuse, try
  `... knot.glb -- --screen-distance 1.5`.
- [ ] **T2: the eyes.** `launch --again DP-2 spikes/stereo-viewer/models/knot.glb -- --test-card`:
  the left eye sees only the red L, the right eye only the blue R.
- [ ] **T3: the frame size.** The log says `first frame out at 3840x1080 px` and no WARNING.
- [ ] **T4: neck parallax.** Keep still for 1.5 s at the start (the log says `neck origin set`).
  Turning the head left, the knot stays anchored (XREAL does that), shifts a little against the
  far grid, and you see a little more of its left side; R resets the origin after XREAL recenters. If it slides the
  wrong way, `-- --imu-mode off` is the baseline to compare with.
- [ ] **T5: mouse and keys.** A left drag turns the knot, the wheel and +/- zoom, Space stops
  the spin.
- [ ] **T6: always restored.** Quit with Esc, then again with Ctrl-C, then with
  `timeout 20 spikes/stereo-viewer/launch --again DP-2 spikes/stereo-viewer/models/knot.glb`:
  each time the glasses come back flat (`status`: input_mode 0, no before-state file).
- [ ] **T7: the ultrawide flag.** After each exit, `status` shows `ultrawide_enable` 1 again
  and the glasses offer 3840x1080, with no re-plug: the launcher's log shows `restoring
  ultrawide_enable 0 -> 1` and `sbs-off: exit 0`. If it is 0 (the launcher notified "ultrawide
  mode did not come back"), unplug and re-plug the glasses to get the ultrawide canvas back.

By hand, the pieces separately (the launcher does all of this for you):

```sh
python3 spikes/stereo-viewer/xreal_ctl.py sbs-on
spikes/stereo-viewer/build/stereo-viewer spikes/stereo-viewer/models/knot.glb --output DP-2
python3 spikes/stereo-viewer/xreal_ctl.py sbs-off
```
