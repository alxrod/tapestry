# Agents: tapestry (formerly omarchy-canvas)

This repo is the new home of **omarchy-canvas**. It was created from omarchy-canvas's history,
rewritten to drop one copyrighted wallpaper image, and rewritten again on 2026-12-02 to drop the
plan documents and machine names before going public (commit ids differ from both earlier copies). The product is now **Tapestry**, packaged for the AUR as `omarchy-tapestry`; the
code says "canvas" only in internal names (see "The rename" below).

## Where to work

- **Here, not in `alxrod/omarchy-canvas`.** That repo is frozen and stays private. Don't commit
  there; port anything in flight with `git format-patch` / `git am` (the trees match).
- **One worktree and a short PR per change**, branched from `main`:
  `git -C ~/git/tapestry worktree add ~/git/tapestry-<topic> -b <topic> origin/main`.
- **Plans never go in this repo.** Plan documents (rstack registers, diagrams, question-round
  dossiers, spike evidence, rendered views) name the owner's machines and accounts, and this repo
  is public. They live in the private repo `alxrod/tapestry-plan` (`package-and-tapestry/package/`
  for the AUR plan, `omnibar/` for the omnibar's). Write and commit plans there; reference a
  requirement in a commit message as "plan R12", never a path in this repo. `plan/` and
  `shell/omnibar/plan/` are gitignored here, and `ci/check.sh` fails if either is tracked.

## passkey-push lives here now

`passkey-push/` came from omarchy-setup's `components/passkey-push` at 9eee402 and is packaged
as `passkey-push` (split from the same PKGBUILD). Installing configures nothing: every per-user
step is in `passkey-push pair`, and `passkey-push unpair` undoes it. Its tests
(`tests/passkey_push/run.sh`) must stay sealed: they source `lib.sh`, which puts fakes for
systemctl, omarchy, omarchy-shell, notify-send and the rest first on PATH, uses a scratch HOME,
and keeps curl on loopback. Never run `passkey-push pair` or `unpair` against a real HOME to test.

## Releases

`packaging/PKGBUILD` is the one recipe (omarchy-tapestry + passkey-push); `packaging/aur/release.sh`
writes the AUR copy for tag `v<pkgver>`, and `packaging/aur/cable-uhid-bridge/` is the bridge's.
Pushing tag `v<pkgver>` runs `.github/workflows/release.yml`, which builds prebuilt packages per CPU
and channel with `ci/build-release.sh` and publishes the GitHub release `install.sh` installs from;
`hyprland-watch.yml` adds plugin builds for new Hyprland builds. The manifest format is in
`ci/release-manifest.py`; `install.sh` reads format 1, so a change to it needs a new format number.
Coordinate before changing packaging or CI.

## The rename

Everything users see says tapestry: the layout name, the CLI `tapestry` (and
`tapestry-layout-toggle`), the package `omarchy-tapestry`, the shell plugin ids `tapestry.*`, the
config namespace `plugin:tapestry:*` (`hl.plugin.tapestry`), the hyprctl commands `tapestry-*`,
`/usr/{lib,share}/omarchy-tapestry`, `~/.local/state/tapestry`, `tapestry-glasses.lua`, the menu
rows and the docs. These keep "canvas" on purpose: internal C++/Lua identifiers, `canvas-core`,
the CMake targets, the `OMARCHY_CANVAS_*` dev/test variables, the `canvasGlasses` marker in
shell.json (`bar laptop` restores by it), the `canvas_*` theme keys, `~/.config/alex.omnibar`,
the CI image name and the runtime lock dir `$XDG_RUNTIME_DIR/omarchy-canvas`.
`tapestry enable` moves an omarchy-canvas user over (`migrate_from_canvas` in `bin/tapestry`).
A hyprctl command renamed again needs its `remove_prefix(N)` length changed with it.

## Builds and installs

- Big builds (makepkg, `ci/check.sh`'s container run, Rust builds) run on the owner's separate
  build machine, not on the Omarchy laptop used for development.
- Install on the development laptop only to test live, one branch at a time: each install
  replaces the plugin the desktop is running.
- To test anything except the compiled plugin live (tapestry.lua, `bin/`, passkey-push), use
  `tapestry dev <checkout>` and `tapestry dev off` (the first time:
  `<checkout>/bin/tapestry dev <checkout>`), not `sudo install` into `/usr`. It doesn't cover the
  plugin `.so`, cable-uhid-bridge, or the shell plugins and XREAL helpers under `/usr/share` and
  `/usr/lib`; those need a package build. Turning dev mode on is the owner's step, not an agent's.
  See "Testing a branch: dev mode" in docs/reference.md.
