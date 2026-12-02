# omarchy-canvas

An infinite canvas workspace layout for stock [Omarchy](https://omarchy.org), packaged as a
Hyprland plugin. No Omarchy files are modified.

- **Map** (`SUPER+E`): every window on the workspace as a card on a scrolling, world-locked dotted
  canvas. Pan (three-finger swipe or a mouse wheel), drag, resize, and marquee-select windows.
  Every window keeps a card of its own. A dragged card floats over the others; when you let go,
  each card it lands on moves the least it can from where it was to clear it (out whichever side
  is nearest, so a card it passed more than halfway goes to the far side). Once settled, cards
  never overlap and stay at least 24 px apart on screen at any zoom. The selected cards have
  Omarchy's window border; the rest a 1 px hairline. Leave
  it with a three-finger swipe straight down, `SUPER+E`, Esc, or by picking a card.
- **Working mode**: the windows you select in Map are laid out as a row of columns that scrolls
  sideways with three fingers (below); the rest stay on the workspace, hidden, until you pick them
  in Map again. Three fingers up opens the Map; three fingers down do nothing on a canvas
  workspace (elsewhere they keep Omarchy's meaning: the Omarchy menu, switching workspace). With
  `laptop = false` in `canvas-glasses.lua`, the laptop tiles Working mode with dwindle instead.
- **Rounded corners**: every window on a canvas workspace has rounded corners (12 px), in
  Working mode and as a card in the Map, while the rest of Omarchy stays square. Set
  `hl.config({ plugin = { omarchy_canvas = { rounding = 16 } } })` for another radius, 0 for square;
  a window rule's own rounding wins.
- **Fourth layout**: `SUPER+L` cycles dwindle → scrolling → floating → canvas per workspace, saved
  in Omarchy's own layout files. Each workspace has its own canvas.
- **No dock**: Omarchy's dock never shows on a canvas workspace, not even at the screen edge;
  other workspaces keep it as set. `enable` installs `omarchy-canvas.dock`, a shell plugin that
  subclasses the built-in dock and only unmaps it on canvas workspaces; `disable` gives Omarchy's
  back. A window minimized on a canvas workspace comes back from the dock on any other workspace.
- **Omnibar**: on a canvas workspace, `SUPER+SPACE` (and the bar's menu button, and every
  `omarchy-menu` picker) opens the omnibar, a single search line near the bottom of the screen
  whose results can be ranked by a Jev server; anywhere else it opens Omarchy's own menu,
  unchanged. `enable` installs `omarchy-canvas.omnibar`, which replaces the built-in menu and
  holds both; `disable` gives Omarchy's back. See `shell/omnibar/CLAUDE.md`.

- **XREAL glasses**: plugging in XREAL glasses makes them the only display. The laptop panel turns
  off, and One, One Pro and 1S glasses switch to their 32:9 ultrawide mode (3840x1080 at 125%).
  Unplug them and the panel comes back.
- **Working mode on the glasses**: the same row, at the same window widths, so plugging the
  glasses in or out leaves every window as wide as it was.

## Requirements

Omarchy on the **rc** or **edge** channel, which ship Hyprland 0.57.2. Omarchy stable currently
ships Hyprland 0.56.2, whose internal plugin API differs; switch with `omarchy-channel-set rc`.

## ARM (aarch64)

The plugin builds and loads on aarch64 (Asahi on Apple Silicon), but Hyprland can install function
hooks only on x86_64: on any other CPU its `CFunctionHook::hook()` returns false without trying
([upstream issue draft](docs/upstream-hyprland-aarch64-hooks.md)). The plugin then loads without
its seven hooks, and only what needs them is off:

| Off | Hook it needs | Without it |
| --- | --- | --- |
| Map | `renderWindow`, `damageSurface`, `damageWindow`, `recheckSolitary` | `SUPER+E` and three fingers up show a notification instead of opening it. Nothing is hidden without the Map, so every window on a canvas workspace stays tiled. |
| Glasses island | `renderLayer` | The bar on XREAL glasses stays whole. |
| Aspect lock in fullscreen | `setPositionGlobal` | A window tagged `aspect:WxH` fills the screen when fullscreen or maximized; tiled, it still keeps its shape. |
| Rounded corners | `renderWindow` | Windows on canvas workspaces keep Omarchy's own corners. |
| Monitor hotplug crash guard | `invalidateMonitorGeometries` | Hyprland's own code runs, including the crash it guards against (unplugging XREAL glasses with the laptop panel off). |

Everything else works: the `canvas` layout, `SUPER+L`, Working mode as a row, XREAL glasses,
the dock and the notifications. At load the plugin shows one notification naming what's off, and
`omarchy-canvas status` prints it too:

```
disabled (no hooks on this CPU): Map, glasses island, aspect lock in fullscreen, rounded corners, monitor hotplug crash guard
```

The plugin writes that list to `~/.local/state/omarchy-canvas/disabled-features` at each load, and
removes it when every hook installs. To try this path on x86_64, start Hyprland with
`OMARCHY_CANVAS_SIMULATE_NO_HOOKS=1` in its environment: the plugin still looks every hooked
function up (a Hyprland it wasn't built for still fails to load), but installs none.

## Install

```sh
cd packaging && makepkg -si
omarchy-canvas enable     # once per user: loads the plugin, binds keys, adds Appearance > Workspace Layout > Canvas
omarchy-canvas status
omarchy-canvas disable    # undo; canvas workspaces tile like dwindle
```

## passkey-push

Sign in with your phone's passkeys by tapping a notification instead of scanning a QR code. It
ships as its own package, `passkey-push`, which `omarchy-canvas` depends on and the same
PKGBUILD builds. When a site asks for a passkey, [cable-uhid-bridge](https://github.com/baseman70/cable-uhid-bridge)
(a virtual USB security key) makes the phone's `FIDO:/` link, and `passkey-push` sends it to your
phone through [ntfy](https://ntfy.sh), [Bark](https://github.com/Finb/Bark) (iPhone), or both.

Installing it sets nothing up. Each user who wants it runs:

```sh
passkey-push pair                  # or "Connect phone for passkeys" in the app launcher
passkey-push unpair                # undo; --keep-settings keeps the topic and Bark keys
```

`pair` can run any number of times. It creates `~/.config/passkey-push/env` (mode 600) with an
ntfy topic, enables the `cable-uhid-bridge` and `passkey-push` user services, and adds
`--load-extension=/usr/share/passkey-push/chromium-extension` to `~/.config/chromium-flags.conf`.
Restart Chromium afterwards. With Omarchy, it also copies the "Connect your phone" panel into
`~/.config/omarchy/plugins/alex.passkey-push` and enables it, and adds a Passkeys row to the
Omarchy menu. It then connects a phone, in that panel or in the terminal
(`pair --terminal`). To share one phone subscription between laptops, pair the others with
`NTFY_TOPIC=<the first laptop's topic> passkey-push pair`. Remove the package only after
`passkey-push unpair` for each user.

Other commands: `passkey-push test` sends a test notification; `passkey-push check-extension`
tells you whether Chromium loaded the extension. Logs:
`journalctl --user -fu passkey-push -u cable-uhid-bridge`.

## The glasses' look

Plugging XREAL glasses in switches the desktop to Omarchy's own light Lupine theme (under the
glasses' black veil, so the switch isn't seen), gathers the bar into an island at the clock, and
draws the ground black with dots: black is unlit and see-through on the glasses. Taking them off
the head (parked) gives the laptop its bar back but keeps the theme, so apps aren't restarted for a
theme change each time; unplugging gives back the theme you had, unless you picked another one
meanwhile. Without glasses canvas leaves your theme alone, and the Map's dots sit on your theme's
background.

A theme can set the Map's colors itself, with these keys in its `colors.toml`:

```toml
canvas_map_bg = "#ececec"       # the ground (default: the theme's background)
canvas_map_dot = "#c6c6c6"      # its dots (default: the background, 12% toward the foreground)
canvas_titlebar_bg = "#ffffff"  # card titlebars (default: the theme's lighter_background)
canvas_titlebar_fg = "#212121"  # their text (default: the theme's foreground)
```

The plugin only loads into the exact Hyprland build it was compiled against, so it has to be
rebuilt after every Hyprland update. `enable` adds an Omarchy post-update hook
(`~/.config/omarchy/hooks/post-update.d/60-omarchy-canvas`) that does it during `omarchy update`:
`omarchy-canvas rebuild` compares Hyprland's build ID with the one compiled into the plugin and runs
`yay -S --rebuild omarchy-canvas` when they differ (`omarchy update` keeps sudo alive and runs the
hook after the system packages). The hook also runs `omarchy-canvas refresh`, which brings the
shell plugins copied into `~/.config/omarchy/plugins` up to date with the package; the plugin does
the same each time it loads. `packaging/.omarchy/package.json` declares `rebuild_on: ["hyprland"]`
for a package repository that rebuilds on Hyprland changes, as Omarchy's own does for its
titlebars plugin.
The package depends on `hyprland` without a version: an exact version would make pacman refuse
Hyprland upgrades, stopping `omarchy update` before anything could rebuild the plugin. Between a
Hyprland upgrade and the rebuild, the plugin's own build ID check keeps it from loading.

## XREAL glasses

The detection and the ultrawide switch come from HoloDesk (`holodesk-os`, `docs/xreal-glasses.md`),
where they were measured on a One Pro.

- **Detection**: a monitor whose EDID says manufacturer `MRG` (Nreal, XREAL's former name). One,
  One Pro and 1S are told apart by product code (`0x4100`-`0x4102`) or a name starting
  `XREAL One` or `XREAL 1S`. Other XREAL glasses, such as the Air line, only turn the panel off.
- **Panel off**: what Omarchy's `omarchy-hyprland-monitor-internal off` does (its toggle file and a
  reload), once per plug, without its "Laptop display disabled" notice, which would sit on the
  glasses as they come up. Turning the panel back on from Omarchy's menu sticks until you plug the
  glasses in again. Unplugging gives the panel back through Omarchy's monitor watcher. With the
  panel mirrored, Omarchy's own command decides.
- **Ultrawide**: the glasses start in 1920x1080 on every plug. `/usr/lib/omarchy-canvas/xreal-ultrawide`
  asks them for ultrawide over their USB network link (TCP 52999), once per plug. It waits until
  the glasses announce they have started (a mode change before that left a One Pro on software
  2.1.0 without working buttons, or off USB), then on software 2.x turns on the ultrawide flag,
  which takes them to curved 32:9 in one step. On software 1.x it sends the display configuration
  first, then the flag. It only sends settings their own menu uses, and only from a known regular
  mode. It never opens their HID interface, which carries firmware updates. Plug to 32:9 takes
  about 5 seconds on software 2.1.0.
- **Black until ready**: from the plug, the glasses stay black, cursor included, until they are
  back in ultrawide with the 125% scale applied and the bar's island in place, so the 1920x1080
  desktop, the bar finding its shape and the scale change happen out of sight. The glasses need a
  picture to start, so black is what can be hidden; without one they show their own "no signal"
  screen. It lifts after 12 s whatever happens, or at once when the switch has nothing to do.
  What happened at the last plug is in `~/.local/state/omarchy-canvas/xreal-plug.log`.
- **The re-plug**: changing mode drops the glasses' display for about 1.6 s while their USB stays.
  The plugin holds Omarchy's monitor-watcher lock until they come back, their USB goes, or 4 s pass,
  so the panel doesn't flash on in between. The ultrawide switch asks for that hold first
  (`hyprctl canvas-xreal-hold`), since the watcher is often still busy with the plug itself. If the
  panel lights anyway, it goes back off when the glasses return, as long as Omarchy's "laptop
  display off" toggle is still on. A logind lid-switch inhibitor covers the same gap.
- **Off the head, the laptop takes over**: `/usr/lib/omarchy-canvas/xreal-wear`, started by the
  plugin while One-family glasses are in, reads the glasses' wear sensor (on their control port) and
  motion sensor (TCP 52998, which streams with their display off), and tells the plugin
  `hyprctl canvas-xreal-worn on|off`. The sensor's "taken off" counts after a second, "put on" at
  once; motion is a slower safety net (still for a minute, or turned over, is off). Off, the plugin
  turns the glasses' output off and the panel on, and the bar goes back to the laptop's layout; on,
  the reverse, with your workspace carried across and the bar gathered again. Both screens are painted black before they go off, since each
  keeps showing its last frame and shows it again as it next lights, and the screen taking over is
  black until it has settled. The plugin restarts the watcher if it stops, and the watcher checks
  every 10 s that the plugin shows what it decided. Each second it saw is in
  `~/.local/state/omarchy-canvas/xreal-wear.log`.
- **Wear detection on or off**: Trigger > Toggle > Wear Detection Off in the Omarchy menu, or
  `omarchy-canvas wear off`, keeps the glasses on whether worn or not, and brings them back if
  they were off the head; Wear Detection On (`omarchy-canvas wear on`) turns it back on. The
  setting is kept across reloads and logins (a flag, `~/.local/state/omarchy-canvas/wear-switch-off`,
  that `canvas.lua` turns into `xreal_wear_switch = false`). Worn time is still counted either way.
- **Scale**: 125% in ultrawide, unless you saved a scale for the glasses in Omarchy's monitor panel.
- **Same workspaces as the laptop**: Omarchy gives each monitor its own block of ten workspace
  numbers. The plugin gives the glasses the panel's block in Omarchy's monitor state, so the
  laptop's workspace 2 is the glasses' workspace 2, with its saved layout, and SUPER+2 means the
  same on both. Workspaces Omarchy renumbered before (2 as 32) go back to their own numbers. While
  the glasses blink out to change mode, or have just been unplugged, only Hyprland's FALLBACK output
  is left; `canvas.lua` keeps Omarchy from renumbering everything into a block of FALLBACK's own
  then. The workspace showing on the screen that goes is shown again on the one that takes over.
- **A canvas keeps its layout if it is renumbered anyway**: the plugin carries the canvas layout to
  the new number while the workspace holds it, unless that number has a layout of its own.

Options, in `~/.config/hypr/hyprland.lua` or any file it loads:

```lua
hl.config({ plugin = { omarchy_canvas = {
  xreal_panel_off = true,          -- turn the laptop panel off while glasses are plugged in
  xreal_ultrawide = true,          -- switch One-family glasses to ultrawide
  xreal_ultrawide_scale = 1.25,    -- 0 leaves the scale to Omarchy
  xreal_share_workspaces = true,   -- the glasses use the laptop panel's workspaces
  xreal_veil = true,               -- keep the glasses black from the plug until ultrawide is ready
  xreal_wear_switch = true,        -- the laptop panel while the glasses are off the head
} } })
```

`omarchy-canvas xreal` reads the glasses' current mode without changing anything. The switch logs
to `journalctl --user -t omarchy-canvas-xreal`.

### Working mode as a row

A canvas workspace's Working mode lays out the windows you picked in the Map as a row of columns,
on the glasses and on the laptop alike (`laptop = false` gives the laptop dwindle back). Normal
workspaces (dwindle, scrolling, floating) and the Map are unchanged.

- **Widths**: a window alone is 40% of the glasses' view. From two on, each window is 30%, so two
  make a 60% row, three 90%, four 120%, and so on with no limit. A window you resize by hand keeps
  its width. The laptop uses the same widths in pixels (about 920 for a 30% window), not shares
  of its own narrower view, so plugging the glasses in or out leaves every window as wide as it
  was; only the height follows the screen. A column wider than the laptop's view is held to it.
  A window opened on the laptop is half the laptop's view wide instead, in a column of its own
  beside the focused one, so two fill the screen; it keeps that width on the glasses. The focused
  window goes down to half too when it is wider (sized for the glasses, or full width), so the two
  sit side by side. The other windows already in the row keep their widths.
- **Full width**: `SUPER+F` makes the focused window's column full width: the laptop's whole view,
  or half the glasses' (it follows the window between them). `SUPER+F` again gives it back the
  width it had. Elsewhere, the Map included, `SUPER+F` stays Omarchy's full screen.
  Before the glasses have been plugged in since login, the laptop assumes their ultrawide view
  at 125%.
- **Where it opens**: leaving the Map, the row opens where the windows you picked sat across it,
  their average center at the same share of the glasses' width. Pick a card on the right of the
  Map and its window opens on the right. A row narrower than the view opens wholly on it. An app
  launched from the Map opens centered. On the laptop a window alone always sits centered: at 40%
  of the glasses' view it is nearly as wide as the laptop's, so it neither opens off to one side
  nor scrolls.
- **Scrolling**: a three-finger sideways swipe scrolls the row, with any number of windows: a row
  narrower than the view from one edge of it to the other, a wider one far enough to center the
  leftmost or rightmost window. It settles on a stop (the row centered, a window centered, or
  either end), and a short swipe is enough to move on to the next one. Two-finger scrolling stays with the apps, and three fingers up still opens the
  Map. Focusing a window off screen scrolls to it.
- **Stacking**: at most two windows share a column. New windows go like dwindle's: beside the
  focused one, or under it when that one is taller than wide. `hl.dsp.window.move({ direction = "l" })`
  takes a window out of a shared column or into the neighbor's.
- **From and back to the laptop**: the row moves with the workspace, its windows at the same
  widths. With `laptop = false`, the Map's arrangement carries over from dwindle (side by side
  becomes columns, one above the other shares a column), and unplugging hands the row back to
  dwindle in the same order. The row stays in place through the ultrawide re-plug.

- **The bar and notifications**: while the glasses are plugged in and showing, the bar's left widgets (menu,
  workspaces) move in just before the clock and its right ones (tray, network, battery and the rest)
  just after it, with a 24 px spacer either side of the clock, on every screen, and notifications
  show under the clock instead of top-right. Unplugging, or taking the glasses off, puts back exactly the widgets that moved and
  keeps any other change made to the bar meanwhile. `omarchy-canvas bar glasses` and `bar laptop`
  do the same by hand, to try it without the glasses. The notifications are Omarchy's own: `enable`
  installs `omarchy-canvas.notifications`, a shell plugin that subclasses the built-in one and only
  moves the deck while the bar is gathered; `disable` gives Omarchy's back.
- **The bar as an island**: with the widgets gathered, the bar shows only around them, a pill with
  round ends, and the dotted ground carries on up either side of it. `bar glasses` puts
  an `omarchy-canvas.island` widget at each outer end of the group (a little padding), which
  reports where it is (`hyprctl canvas-island DP-3 start 1310`), and the plugin fills the bar
  beyond them right after Hyprland draws it. The bar keeps its own colors, text and popups.
  `enable` installs the widget; `disable` puts the bar back and removes it.
- **A dark ground**: on the glasses the ground is pure black (`#000000`, unlit and see-through on
  them) with bigger, brighter dots further apart (`#6e6964`, 36 px apart), whatever the theme; on the
  laptop the Map's ground follows the theme. The dots fade out toward the
  screen's edges, easing in so they stay visible most of the way out: over 40% of its height at
  the sides and bottom, around slightly rounded corners, and over 10% at the top, through the bar,
  so they show faintly beside its island and fade on into the ones below it.
- **Glasses time in the bar**: `enable` installs `omarchy-canvas.glasses-time`, a bar widget
  showing today's time in the glasses (in use; the tooltip adds connected) from the log below.
  Put it on the bar with `omarchy bar put omarchy-canvas.glasses-time`; `"show": false` on its
  entry in `~/.config/omarchy/shell.json` hides it and keeps its place, `true` brings it back.
- **Time with the glasses**: `~/.local/state/omarchy-canvas/glasses-time.tsv` keeps, per day in
  local time, how long the glasses were connected (plugged in, also while switched off because
  they're not worn) and in use (worn, by `xreal-wear`'s reading of their wear and motion sensors,
  with the session unlocked; glasses on the desk and the lock screen don't count). Glasses without
  the wear watcher count in use while their display is on. Sleep
  doesn't count either. It's a tab-separated file, one line a day (`date  connected  in_use`, as
  `h:mm:ss`), rewritten about once a minute while the glasses are in, so a crash loses at most a
  minute. Nothing leaves the computer.

Every setting is in `~/.config/hypr/canvas-glasses.lua`, which `omarchy-canvas enable` copies from
`/usr/share/omarchy-canvas/canvas-glasses.lua` when you don't have one. Hyprland reloads it on
save. `hyprctl canvas-status` shows each row's columns and scroll offset.

## Windows that keep their shape

A window tagged `aspect:<width>x<height>` keeps that shape when tiled, so a remote screen or a
video is never stretched. The app can tag its own window when it learns the size, and again when
the size changes:

```sh
hyprctl dispatch 'hl.dsp.window.tag({ tag = "+aspect:1512x982", window = "pid:12345" })'
```

For an app that doesn't tag itself, a window rule that adds the tag works the same way.

- **Every tiled layout**: the window is pseudo-tiled at its shape: as large as fits its tile,
  centered, with the rest of the tile left empty. Resizing it, or toggling pseudo-tiling off, is
  undone.
- **Fullscreen and maximized**: the window is as large as its shape allows on the monitor (or in
  the work area, maximized), centered. It is never stretched wider or taller than its shape, and
  it is still a fullscreen window: keys, focus and the bar behave as usual. The rest of the
  monitor (or work area) shows the Map's dotted ground, not the wallpaper, on any workspace.
- **Working mode on the glasses**: the window's column is as wide as its shape needs at the row's
  full height.
- **The Map**: cards are drawn at their window's size, so the card keeps the shape too.

Removing the tag (`-aspect:…`) tiles the window as usual again, and lets it fill the screen in
fullscreen. `omarchy-canvas disable` first runs `hyprctl canvas-aspect release`, which does that
for every window while the plugin is still running, so unloading the plugin touches no window.

## When Hyprland crashes

Every load and unload of the plugin adds a line to `~/.local/state/omarchy-canvas/loads.log`,
which a crash can't erase: Hyprland's process ID, the plugin's build ID, and the address range its
code was loaded at. The plugin is installed with its debug information, so a crash address names a
line of code:

1. `coredumpctl info Hyprland` shows the crashed Hyprland's PID and its stack. A plugin frame is
   either named `omarchy-canvas.so + 0x…` (that offset is the answer), or, if the plugin had
   already been unloaded, shown as a bare `0x7f…` address with `n/a`.
2. For a bare address, find the last `load` line for that PID in `loads.log` and subtract its
   `base` from the address.
3. `addr2line -Cfipe /usr/lib/omarchy-canvas/omarchy-canvas.so <offset>` prints the function and
   line. Check that `readelf -n` on that file shows the logged `build_id`: an update since the
   crash replaced it.

## Layout

| Path | What |
| --- | --- |
| `canvas-core/` | The canvas engine (pure C++20, from HoloDesk's layout core) and its tests |
| `src/` | The Hyprland plugin: `canvas` layout, Map session, input, rendering |
| `lua/canvas.lua` | Loaded through Omarchy's toggles folder; loads the plugin and binds keys |
| `shell/notifications/` | The notifications shell plugin: Omarchy's own, top-center in glasses mode |
| `shell/dock/` | The dock shell plugin: Omarchy's own, never shown on a canvas workspace |
| `shell/omnibar/` | The menu shell plugin: the omnibar on canvas workspaces, Omarchy's own menu elsewhere; also its Jev server (`server/`, not packaged) and plan |
| `config/canvas-glasses.lua` | Defaults for Working mode on XREAL glasses, copied to `~/.config/hypr/` |
| `bin/` | `omarchy-canvas` and the four-way `omarchy-canvas-layout-toggle` |
| `libexec/` | `xreal-ultrawide`, the one-shot that switches XREAL glasses to ultrawide |
| `passkey-push/` | The `passkey-push` package: the script, its user service, launcher entry, Chromium extension and pairing panel |
| `packaging/` | The split PKGBUILD (`omarchy-canvas`, `passkey-push`) and their install scripts |
| `ci/` | `check.sh` runs every check; Linux checks run in a linux/amd64 Arch container with Omarchy's Hyprland |

## Checks

```sh
ci/check.sh           # host CTest + CLI tests, then container: compile, CTest, symbol check, Lua, makepkg
ci/check.sh --host    # host only
bash tests/passkey_push/run.sh   # passkey-push, sealed (Linux; the container runs it too)
```

Not yet verified in a live Hyprland session.
