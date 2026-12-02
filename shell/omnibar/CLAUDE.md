# omarchy-omnibar

An Omarchy shell plugin that reskins the super menu (SUPER+SPACE) as a
horizontal text box lifted off the bottom of the screen, with the same menu
options as the built-in `omarchy.menu`.

## rstack

This repo is planned and built with rstack (https://github.com/alxrod/rstack),
linked from `~/git/rstack`. Its always-applied rules:

@~/git/rstack/plugins/rstack/rules/requirements-first.mdc
@~/git/rstack/plugins/rstack/rules/build-and-check-hygiene.mdc

- The plan is the requirements register `plan/register.json`, sectioned by the
  component IDs in `plan/arch.json`. Each state/question/delete round is a
  commit, so `git log -p plan/` is the round history.
- Render it: `bash plan/render.sh` (writes `plan/out/`, which is gitignored).
- rstack is used straight from one local clone at `~/git/rstack`, never copied
  into this repo, so `git -C ~/git/rstack pull` updates it everywhere. This repo
  keeps no skill links because the plugin root allows no symlinks. If
  `~/git/rstack` is missing (a new device) or a rule or script above does not
  resolve, do not copy rstack files in. Clone rstack on its own, outside this
  repo: `git clone https://github.com/alxrod/rstack ~/git/rstack`.

## Plugin dev loop

- The plugin is `shell/omnibar/` in omarchy-canvas, id `omarchy-canvas.omnibar`:
  `MenuSwitch.qml` (the menu entry point: the omnibar on canvas workspaces, the stock menu
  elsewhere), `Omnibar.qml` (placement, skin, `shape()` blocks at the top), `BarWidget.qml`,
  `glow-bridge.py`, `i18n/`, `manifest.json` (`omarchy.clonedFrom: omarchy.menu`).
  `plan/` and `server/` live here but are not packaged. `omarchy plugin validate shell/omnibar`
  before committing; no symlinks allowed.
- Installed as a copy: the package puts the files in `/usr/share/omarchy-canvas/omnibar`, and
  `omarchy-canvas enable` copies them to `~/.config/omarchy/plugins/omarchy-canvas.omnibar`.
  Never edit that copy. Adding a file means adding it to `OMNIBAR_FILES` in `bin/omarchy-canvas`,
  the CMake install list and the CI package list.
- To try a change without a package build: `OMARCHY_CANVAS_OMNIBAR=$PWD/shell/omnibar
  omarchy-canvas enable` (it also reloads Hyprland), then `omarchy restart shell`
  (Quickshell 0.3.2 never clears its QML cache). Never symlink the plugin folder to the repo.
- After a package upgrade the copies stay old until `omarchy-canvas enable` and
  `omarchy restart shell`. Machines get the package through omarchy-setup's `canvas`
  component, which runs `enable` when its pin moves.
- Only one plugin may replace `omarchy.menu`: an enabled `alex.omnibar` (the old standalone
  repo) must be disabled and removed first.
- `omarchy-canvas disable` restores the stock menu everywhere.
