# omarchy-canvas

An infinite canvas workspace layout for stock [Omarchy](https://omarchy.org), packaged as a
Hyprland plugin. No Omarchy files are modified.

- **Map** (`SUPER+E`): every window on the workspace as a card on a scrolling, world-locked dotted
  canvas. Pan, drag, resize, stack, and marquee-select windows.
- **Working mode**: the windows you select in Map are tiled by Hyprland's own dwindle; the rest stay
  on the workspace, hidden, until you pick them in Map again.
- **Fourth layout**: `SUPER+L` cycles dwindle → scrolling → floating → canvas per workspace, saved
  in Omarchy's own layout files. Each workspace has its own canvas.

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

## Layout

| Path | What |
| --- | --- |
| `canvas-core/` | The canvas engine (pure C++20, from HoloDesk's layout core) and its tests |
| `src/` | The Hyprland plugin: `canvas` layout, Map session, input, rendering |
| `lua/canvas.lua` | Loaded through Omarchy's toggles folder; loads the plugin and binds keys |
| `bin/` | `omarchy-canvas` and the four-way `omarchy-canvas-layout-toggle` |
| `packaging/` | PKGBUILD |
| `ci/` | `check.sh` runs every check; Linux checks run in a linux/amd64 Arch container with Omarchy's Hyprland |

## Checks

```sh
ci/check.sh           # host CTest + CLI tests, then container: compile, CTest, symbol check, Lua, makepkg
ci/check.sh --host    # host only
```

Not yet verified in a live Hyprland session.
