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
- **Git history is the record, not plan documents.** Read the code to learn how something works.
  Every decision a change makes goes in its commit messages and PR description, in words: what
  the owner chose and what was turned down, why, the live-test evidence and the known limits.
  Write them so `git log` and `git blame` explain the code with nothing else. Merge with the PR
  description as the merge commit's body (`gh pr merge N --merge --body-file <description>`), so
  it lands in git too. Don't cite requirement numbers such as "R12"; they point at nothing here.
- **This repo is public.** Code, commit messages and PR descriptions never name the owner's
  machines, accounts or personal paths: say "a Hyprland laptop" or "the build machine".
- **Design scratch stays local.** Registers, question rounds and diagrams for a design under way
  may sit in the gitignored `plan/` or `shell/omnibar/plan/`. They are never committed
  (`ci/check.sh` fails if either is tracked), and whatever should outlast the work goes into the
  commits that build it.

## rstack skills are links, not copies

The [alxrod/rstack](https://github.com/alxrod/rstack) skills (auto-plan, delete-requirements,
measure-dev-cycle, question-requirements, scope-work, state-requirements, status-report,
system-diagram) in `.agents/skills/`, `.claude/skills/` and `.cursor/skills/`, and its rules in
`.cursor/rules/`, are symlinks into one local clone of rstack, not copies. The links are
gitignored by name, and `git pull` in that clone updates this repository and every other one
that links it.

If a skill or rule is missing or a link is broken (a new device, a fresh clone or a new
worktree), do not copy skills into this repository. Clone rstack on its own, outside this
repository, then recreate the links from the checkout's root:

```sh
[ -d ~/git/rstack ] || git clone https://github.com/alxrod/rstack ~/git/rstack
~/git/rstack/scripts/link.sh .
```

To update the skills, run `git -C ~/git/rstack pull`, then rerun `link.sh` so it links added
skills and prunes removed ones. A new rstack skill also needs its name added to the rstack block
in `.gitignore`, or `git status` shows its links.

`omarchy-vm` is different: it is this repository's own skill, committed in
`.agents/skills/omarchy-vm/` with a committed relative link at `.claude/skills/omarchy-vm`.
Keep it committed; never replace it with an rstack link or ignore it. `link.sh` never
overwrites a real directory, and it only links rstack's own skill names.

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

**Publishing to the AUR is a required step of every release.** A release isn't finished until
the AUR serves it. Once the tag's `release.yml` run is green, on an Arch machine (makepkg) with an
SSH key on the AUR account:

1. `packaging/aur/release.sh` writes `packaging/aur/omarchy-tapestry/` from the published tag's
   tarball.
2. Commit `packaging/aur/` in a PR and merge it.
3. `packaging/aur/release.sh --publish` on the merged commit pushes `omarchy-tapestry` (every
   release) and `cable-uhid-bridge` (only when its recipe changed; an unchanged one is skipped)
   to `ssh://aur@aur.archlinux.org/<pkgbase>.git`.
4. Check that the AUR lists the new versions. `--publish` checks the AUR RPC itself; also open
   https://aur.archlinux.org/packages/omarchy-tapestry. Note the versions you saw in a comment on
   the step 2 PR.

If the AUR refuses SSH, the release isn't finished: report that and publish once a key is in
place. Never publish from a `RELEASE_TARBALL` test run (`--publish` refuses one).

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

## Proving a change: omarchy-vm recordings

A change a user can see or touch (layout, Map, keys, shell plugins, notifications, menus,
passkey-push UI) needs a screen recording of it working in real Omarchy before it merges. Make it
with `tools/omarchy-vm/omarchy-vm`, following `.agents/skills/omarchy-vm/SKILL.md`: embed the video
in your reply and put the receipt's facts in the PR description. Don't commit videos or receipts.
Always `omarchy-vm down` your workspace, even after a failure. The server is the owner's: never
run `omarchy-vm server up`, `stop`, `down` or `rotate-key` unless asked, and never pass it an AWS
`--profile`: tests run on the stack's narrow operator key. Setup and costs: docs/omarchy-vm.md.

## The merge gate: `omarchy-vm gate`

There is no GitHub PR CI; the gate is the merge check. Run it on the warm gate machine, natively
on x86, not under amd64 emulation in Docker on an Apple Silicon Mac (20 to 40 minutes, and the
compile gets OOM-killed):

```sh
tools/omarchy-vm/omarchy-vm gate               # this checkout as it is on disk, on tap-gate
tools/omarchy-vm/omarchy-vm gate --ref <ref>   # a commit instead of the working tree
```

It ships the commit with `git push` over `coder ssh` (no tarball, no credentials or git remotes on
the machine), runs the checks detached with its image and compile cache kept between runs, then
copies the transcript, `/out` and a PASS/FAIL summary with per-step times to
`build-gate/<machine>/<commit>/` (gitignored) and exits nonzero on a failure. A gate machine that
isn't up is an error that names the command to fix it (`omarchy-vm gate --up`); the gate never
creates, stops or deletes a machine on its own, so don't pass `--up` unless asked. What it covers
and what it doesn't: docs/omarchy-vm.md. `ci/check.sh` on Docker is the fallback when no gate
machine is available (and the only way to check the host CLI test on macOS).

## Builds and installs

- Big builds (makepkg, `ci/check.sh`'s container run, Rust builds) run on the owner's separate
  build machine, not on the Omarchy laptop used for development. The merge gate runs on the gate
  machine (`omarchy-vm gate`, above), not under emulation on a Mac.
- Install on the development laptop only to test live, one branch at a time: each install
  replaces the plugin the desktop is running.
- To test anything except the compiled plugin live (tapestry.lua, `bin/`, passkey-push), use
  `tapestry dev <checkout>` and `tapestry dev off` (the first time:
  `<checkout>/bin/tapestry dev <checkout>`), not `sudo install` into `/usr`. It doesn't cover the
  plugin `.so`, cable-uhid-bridge, or the shell plugins and XREAL helpers under `/usr/share` and
  `/usr/lib`; those need a package build. Turning dev mode on is the owner's step, not an agent's.
  See "Testing a branch: dev mode" in docs/reference.md.
