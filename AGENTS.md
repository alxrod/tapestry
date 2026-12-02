# Agents: tapestry (formerly omarchy-canvas)

This repo is the new home of **omarchy-canvas**. It was created from omarchy-canvas's history,
rewritten to drop one copyrighted wallpaper image (file contents are otherwise identical; commit
ids differ). The product is now **Tapestry**, packaged for the AUR as `omarchy-tapestry`; the
code says "canvas" only in internal names (see "The rename" below).

## Where to work

- **Here, not in `alxrod/omarchy-canvas`.** That repo is frozen and stays private. Don't commit
  there; port anything in flight with `git format-patch` / `git am` (the trees match).
- **One worktree and a short PR per change**, branched from `main`:
  `git -C ~/git/tapestry worktree add ~/git/tapestry-<topic> -b <topic> origin/main`.
- **The plan** is `plan/package/register.json` (rstack register; render with
  `bash plan/package/render.sh`). It lands on `main` with PR #1 (`omnibar`).

## passkey-push lives here now

`passkey-push/` came from omarchy-setup's `components/passkey-push` at 9eee402 and is packaged
as `passkey-push` (split from the same PKGBUILD). Installing configures nothing: every per-user
step is in `passkey-push pair`, and `passkey-push unpair` undoes it. Its tests
(`tests/passkey_push/run.sh`) must stay sealed: they source `lib.sh`, which puts fakes for
systemctl, omarchy, omarchy-shell, notify-send and the rest first on PATH, uses a scratch HOME,
and keeps curl on loopback. Never run `passkey-push pair` or `unpair` against a real HOME to test.

## Files the packaging work is changing: coordinate before editing

- `packaging/`, `ci/`, `shell/omnibar/`, `passkey-push/`
- theme handling in `bin/tapestry` (the theme moves from `enable` to `bar glasses|laptop`)
- the Map colours in `lua/tapestry.lua`
- `updateBar()` in `src/xreal.cpp` (glasses / parked / laptop state for the glasses theme)
- `themes/canvas-lupine` is being deleted (glasses will use Omarchy's own `lupine`)
- line 1 of most source files (SPDX headers move to MIT)

## The rename

Everything users see says tapestry: the layout name, the CLI `tapestry` (and
`tapestry-layout-toggle`), the package `omarchy-tapestry`, the shell plugin ids `tapestry.*`, the
config namespace `plugin:tapestry:*` (`hl.plugin.tapestry`), the hyprctl commands `tapestry-*`,
`/usr/{lib,share}/omarchy-tapestry`, `~/.local/state/tapestry`, `tapestry-glasses.lua`, the menu
rows and the docs. These keep "canvas" on purpose: internal C++/Lua identifiers, `canvas-core`,
the CMake targets, the `OMARCHY_CANVAS_*` dev/test variables, the `canvasGlasses` marker in
shell.json (`bar laptop` restores by it), the `canvas_*` theme keys, `~/.config/alex.omnibar`,
the CI image name, the runtime lock dir `$XDG_RUNTIME_DIR/omarchy-canvas` and `plan/`.
`tapestry enable` moves an omarchy-canvas user over (`migrate_from_canvas` in `bin/tapestry`).
A hyprctl command renamed again needs its `remove_prefix(N)` length changed with it.

## Builds and installs

- Big builds (makepkg, `ci/check.sh`'s container run, Rust builds) run on a separate build machine, the
  owner's build Mac, not on the Omarchy laptop the dev laptop.
- Install on the dev laptop only to test live, one branch at a time: each install replaces the
  plugin the desktop is running.
- The owner's machines still get canvas from omarchy-setup, which builds pinned commits of the
  old repo; changes here reach them only after setup is pointed at tapestry.
