# omarchy-omnibar

An Omarchy shell plugin that reskins the super menu (SUPER+SPACE) as a
horizontal text box lifted off the bottom of the screen, with the same menu
options as the built-in `omarchy.menu`.

## rstack

This repo is planned and built with rstack (https://github.com/alxrod/rstack),
linked from `~/git/rstack`. Its always-applied rules:

@~/git/rstack/plugins/rstack/rules/requirements-first.mdc
@~/git/rstack/plugins/rstack/rules/build-and-check-hygiene.mdc

- Its rstack registers and round history are local design scratch in the gitignored `plan/`,
  never committed. Decisions and their reasons go in commit messages and PR descriptions (see
  the repo root's AGENTS.md).
- rstack is used straight from one local clone at `~/git/rstack`, never copied
  into this repo, so `git -C ~/git/rstack pull` updates it everywhere. This repo
  keeps no skill links because the plugin root allows no symlinks. If
  `~/git/rstack` is missing (a new device) or a rule or script above does not
  resolve, do not copy rstack files in. Clone rstack on its own, outside this
  repo: `git clone https://github.com/alxrod/rstack ~/git/rstack`.

## Plugin dev loop

- The plugin is `shell/omnibar/` in tapestry, id `tapestry.omnibar`:
  `MenuSwitch.qml` (the menu entry point: the omnibar on tapestries, the stock menu
  elsewhere), `Omnibar.qml` (placement, skin, `shape()` blocks at the top), `BarWidget.qml`,
  `glow-bridge.py`, `i18n/`, `manifest.json` (`omarchy.clonedFrom: omarchy.menu`).
  `server/` lives here but is not packaged. `omarchy plugin validate shell/omnibar`
  before committing; no symlinks allowed.
- Installed as a copy: the package puts the files in `/usr/share/omarchy-tapestry/omnibar`, and
  `tapestry enable` copies them to `~/.config/omarchy/plugins/tapestry.omnibar`.
  Never edit that copy. Adding a file means adding it to `OMNIBAR_FILES` in `bin/tapestry`,
  the CMake install list and the CI package list.
- To try a change without a package build: `OMARCHY_CANVAS_OMNIBAR=$PWD/shell/omnibar
  tapestry enable` (it also reloads Hyprland), then `omarchy restart shell`
  (Quickshell 0.3.2 never clears its QML cache). Never symlink the plugin folder to the repo.
- Machines get the package from the release installer (`install.sh`, the one-liner in the
  README), which runs `tapestry enable` after installing. Tapestry's post-update hook
  (`tapestry refresh`, then `tapestry update --if-needed`) installs a new release or the plugin
  for a changed Hyprland and brings the copies up to date; a running shell still needs
  `omarchy restart shell` to pick up changed QML.
- Only one plugin may replace `omarchy.menu`: an enabled `alex.omnibar` (the old standalone
  repo) must be disabled and removed first.
- `tapestry disable` restores the stock menu everywhere.
