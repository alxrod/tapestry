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

## Plugin dev loop

- The plugin is the repo root: `Omnibar.qml` (placement, skin, `shape()` blocks at the
  top), `manifest.json` (`omarchy.clonedFrom: omarchy.menu` makes it the Omarchy menu),
  `BarWidget.qml`. `omarchy plugin validate .` before committing; no symlinks allowed.
- Installed as a clone at `~/.config/omarchy/plugins/alex.omnibar`. To apply a change:
  commit here, `git -C ~/.config/omarchy/plugins/alex.omnibar pull`, then
  `omarchy restart shell` (Quickshell 0.3.2 never clears its QML cache, so hot reload
  serves stale code).
- `omarchy plugin disable alex.omnibar` restores the stock menu; `enable` swaps back.
