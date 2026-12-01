# omarchy-canvas

An infinite canvas workspace layout for stock [Omarchy](https://omarchy.org), packaged as a
Hyprland plugin. No Omarchy files are modified.

- **Map** (`SUPER+E`): every window on the workspace as a card on a scrolling, world-locked dotted
  canvas. Pan (three-finger swipe or a mouse wheel), drag, resize, and marquee-select windows.
  Every window keeps a card of its own: dropping one card on another doesn't stack them. Leave
  it with a three-finger swipe straight down, `SUPER+E`, Esc, or by picking a card.
- **Working mode**: the windows you select in Map are tiled by Hyprland's own dwindle; the rest stay
  on the workspace, hidden, until you pick them in Map again. Three fingers up opens the Map;
  three-finger swipes down or sideways do nothing on a canvas workspace (elsewhere they keep
  Omarchy's meaning: the Omarchy menu, switching workspace).
- **Fourth layout**: `SUPER+L` cycles dwindle → scrolling → floating → canvas per workspace, saved
  in Omarchy's own layout files. Each workspace has its own canvas.

- **XREAL glasses**: plugging in XREAL glasses makes them the only display. The laptop panel turns
  off, and One, One Pro and 1S glasses switch to their 32:9 ultrawide mode (3840x1080 at 125%).
  Unplug them and the panel comes back.
- **Working mode on the glasses**: a canvas workspace's Working mode tiles as a row that opens
  where you picked the windows in the Map and scrolls sideways with three fingers, instead of
  dwindle across the whole ultrawide view.

## Requirements

Omarchy on the **rc** or **edge** channel, which ship Hyprland 0.57.2. Omarchy stable currently
ships Hyprland 0.56.2, whose internal plugin API differs; switch with `omarchy-channel-set rc`.

## Install

```sh
cd packaging && makepkg -si
omarchy-canvas enable     # once per user: loads the plugin, binds keys, adds Appearance > Workspace Layout > Canvas
omarchy-canvas status
omarchy-canvas disable    # undo; canvas workspaces tile like dwindle
```

The plugin only loads into the exact Hyprland build it was compiled against, so rebuild it after
every Hyprland update. `packaging/.omarchy/package.json` declares `rebuild_on: ["hyprland"]`, the
same metadata Omarchy's titlebars plugin package uses.

## XREAL glasses

The detection and the ultrawide switch come from HoloDesk (`holodesk-os`, `docs/xreal-glasses.md`),
where they were measured on a One Pro.

- **Detection**: a monitor whose EDID says manufacturer `MRG` (Nreal, XREAL's former name). One,
  One Pro and 1S are told apart by product code (`0x4100`-`0x4102`) or a name starting
  `XREAL One` or `XREAL 1S`. Other XREAL glasses, such as the Air line, only turn the panel off.
- **Panel off**: Omarchy's own `omarchy-hyprland-monitor-internal off`, once per plug, so turning
  the panel back on from Omarchy's menu sticks until you plug the glasses in again. Unplugging
  gives the panel back through Omarchy's monitor watcher.
- **Ultrawide**: the glasses start in 1920x1080 on every plug. `/usr/lib/omarchy-canvas/xreal-ultrawide`
  asks them for ultrawide over their USB network link (TCP 52999), once per plug. It only sends
  the two settings their own menu uses, and only from a known regular mode. It never opens their
  HID interface, which carries firmware updates. Plug to 32:9 takes about 9 seconds.
- **The re-plug**: changing mode drops the glasses' display for about 1.6 s while their USB stays.
  The plugin holds Omarchy's monitor-watcher lock until they come back, their USB goes, or 4 s pass,
  so the panel doesn't flash on in between. The ultrawide switch asks for that hold first
  (`hyprctl canvas-xreal-hold`), since the watcher is often still busy with the plug itself. If the
  panel lights anyway, it goes back off when the glasses return, as long as Omarchy's "laptop
  display off" toggle is still on. A logind lid-switch inhibitor covers the same gap.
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
} } })
```

`omarchy-canvas xreal` reads the glasses' current mode without changing anything. The switch logs
to `journalctl --user -t omarchy-canvas-xreal`.

### Working mode on the glasses

On the glasses, a canvas workspace's Working mode lays out the windows you picked in the Map as a
row of columns instead of dwindle. Normal workspaces (dwindle, scrolling, floating), the Map, and
Working mode on the laptop are unchanged.

- **Widths**: a window alone is 40% of the view. From two on, each window is 30%, so two
  make a 60% row, three 90%, four 120%, and so on with no limit. A window you resize by hand keeps
  its width.
- **Where it opens**: leaving the Map, the row opens where the windows you picked sat across it,
  their average center at the same share of the glasses' width. Pick a card on the right of the
  Map and its window opens on the right. A row narrower than the view opens wholly on it. An app
  launched from the Map opens centered.
- **Scrolling**: a three-finger sideways swipe scrolls the row, with any number of windows: a row
  narrower than the view from one edge of it to the other, a wider one far enough to center the
  leftmost or rightmost window. It settles on a stop (the row centered, a window centered, or
  either end), and a short swipe is enough to move on to the next one. Two-finger scrolling stays with the apps, and three fingers up still opens the
  Map. Focusing a window off screen scrolls to it.
- **Stacking**: at most two windows share a column. New windows go like dwindle's: beside the
  focused one, or under it when that one is taller than wide. `hl.dsp.window.move({ direction = "l" })`
  takes a window out of a shared column or into the neighbor's.
- **From and back to the laptop**: the Map's arrangement carries over (side by side becomes
  columns, one above the other shares a column), and unplugging hands the row back to dwindle in
  the same order. The row stays in place through the ultrawide re-plug.

- **The bar and notifications**: while the glasses are plugged in, the bar's left widgets (menu,
  workspaces) move in just before the clock and its right ones (tray, network, battery and the rest)
  just after it, with a 24 px spacer either side of the clock, on every screen, and notifications
  show under the clock instead of top-right. Unplugging puts back exactly the widgets that moved and
  keeps any other change made to the bar meanwhile. `omarchy-canvas bar glasses` and `bar laptop`
  do the same by hand, to try it without the glasses. The notifications are Omarchy's own: `enable`
  installs `omarchy-canvas.notifications`, a shell plugin that subclasses the built-in one and only
  moves the deck while the bar is gathered; `disable` gives Omarchy's back.
- **Time with the glasses**: `~/.local/state/omarchy-canvas/glasses-time.tsv` keeps, per day in
  local time, how long the glasses were connected (plugged in and showing) and in use (connected,
  unlocked, with their display on, so idle blanking and the lock screen don't count). Sleep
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
| `config/canvas-glasses.lua` | Defaults for Working mode on XREAL glasses, copied to `~/.config/hypr/` |
| `bin/` | `omarchy-canvas` and the four-way `omarchy-canvas-layout-toggle` |
| `libexec/` | `xreal-ultrawide`, the one-shot that switches XREAL glasses to ultrawide |
| `packaging/` | PKGBUILD |
| `ci/` | `check.sh` runs every check; Linux checks run in a linux/amd64 Arch container with Omarchy's Hyprland |

## Checks

```sh
ci/check.sh           # host CTest + CLI tests, then container: compile, CTest, symbol check, Lua, makepkg
ci/check.sh --host    # host only
```

Not yet verified in a live Hyprland session.
