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

- The plugin is the repo root: `Omnibar.qml` (placement, skin, `shape()` blocks at the
  top), `manifest.json` (`omarchy.clonedFrom: omarchy.menu` makes it the Omarchy menu),
  `BarWidget.qml`. `omarchy plugin validate .` before committing; no symlinks allowed.
- Installed as a clone of https://github.com/alxrod/omarchy-omnibar at
  `~/.config/omarchy/plugins/alex.omnibar`; never edit that copy (updates are
  fast-forward only). To apply a change: commit and `git push` here, then
  `omarchy plugin update alex.omnibar` (shows the diff, validates, rolls back on
  failure), then `omarchy restart shell` (Quickshell 0.3.2 never clears its QML cache,
  so the update's plugin reload serves stale code).
- New machine: `omarchy plugin add https://github.com/alxrod/omarchy-omnibar`, then
  `omarchy plugin enable alex.omnibar`.
- `omarchy plugin disable alex.omnibar` restores the stock menu; `enable` swaps back.
