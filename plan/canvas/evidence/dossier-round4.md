# question-requirements dossier, round 4 (convergence): Omnibar into omarchy-canvas, canvas workspaces only

**Target:** `~/git/omarchy-omnibar/plan/canvas/{register,arch,flow-open}.json` at a79e957 (round 3).
- R9, R19, R23 and R25 were deleted in earlier rounds and are skipped.
- No `benchmark-checklist` skill is installed.

**Isolation:**
- I made three throwaway clones under `/tmp/claude-1000/canvas-q4/`:
  - local omarchy-canvas
  - GitHub omarchy-canvas
  - GitHub omarchy-setup

  I removed all three after use. No worktrees were made.
- Evidence I kept is in `evidence/`, and `register.q4.json` is the proposed register.
- Quickshell: only the live `quickshell -n -p /usr/share/omarchy/shell` is running. I made one read-only IPC call (`listPlugins`).
- `~/git/omarchy-omnibar` is unchanged at a79e957.
- `~/git/omarchy-canvas` gained more uncommitted edits during this round, timestamped 10:54:
  - `canvas-core/*`
  - `src/render_chrome.cpp`
  - `src/working_set.hpp`

  They are not mine; I only ran read-only git commands there. Someone is actively editing that checkout, which supports R27.

## Material change?

**Yes.** All three rounds missed one delivery path, **omarchy-setup**, and that path breaks the migration.

1. **New requirement R30:** omarchy-setup must move with the merge. This is also an architecture change: omarchy-setup gets added to `arch.json` as the installer.
2. **`depends_on` changes:**
   - R12 `[] → [R20]`
   - R18 `[R12] → [R20]`
   - R24 `[R21] → [R30]`
   - R28 `[R20, R21] → [R20, R21, R30]`
3. **`first_pass_min` change:** R29 goes from 6 to 5. Part of its work is already done upstream.

**Effect on totals** (renderer run on `register.q4.json`):

| | Before | After |
|---|---|---|
| First pass, agent time | 60 min | 72 min |
| Adjusted (×1.3) | 1.3 h | 1.6 h |
| Critical path | 35 min, R12→R21→R24 | 52 min, R20→R12→R21→R30→R24 |

**No change to:** the risk verdicts, user decisions, or the OSS position. Upstream `PluginRegistry.qml` last changed on 2026-11-25 and still has no per-context clone routing.

## 1. Summary

The core design holds (switch, two menus, copy-install). It has been re-run where I doubted it. The plan is **not converged**, because it treats the move as "package + manual laptop commands", and on this laptop that is not how things get installed:

- `~/.config/omarchy/plugins/alex.omnibar` is an **omarchy-setup managed checkout** (`git config omarchy-setup.managed` = 1).
- The `omnibar` component is in `~/.local/state/omarchy-setup/installed`.
- The profile has `apply=auto`, and `post-update.d/50-omarchy-setup` runs `omarchy-setup apply` during every `omarchy update`.
- The `canvas` component builds omarchy-canvas from a **pinned commit** (`79ff9a6`). It rebuilds whenever Hyprland changes (`watch_packages`), and it runs `omarchy-canvas enable` **only when canvas is not already enabled**.

Consequences the register does not cover (evidence in R30):
1. On a machine where canvas is already enabled, a canvas pin bump never copies `omarchy-canvas.omnibar` in.
2. The next Hyprland update rebuilds the pre-merge pin over the merged package installed by R24.
3. Any later `omnibar` component run re-enables alex.omnibar, which violates R11.
4. Retiring or channel-gating that component runs its `uninstall.sh`, which calls `omarchy plugin enable omarchy.menu`. Replayed, that **disables omarchy-canvas.omnibar**: the route goes back to stock.
5. On a fresh rc machine, setup runs `canvas` before `omnibar` (alphabetical glob in `component_names`). That is the wrong order for R11: you get two bar buttons and `omarchy.menu` re-enabled.

**Other findings:**
- **Local `main` (31895a4) is 2 merged PRs behind `origin/main` (79ff9a6).**
  - The merge must be based on `origin/main`.
  - `merge-spike.diff` applies cleanly there, and `cli_test` gives 68 ok, exit 0 (`evidence/cli_test_on_79ff9a6.log`).
  - Upstream f5d4d5f already fixed the CI file list (R29) and deliberately removed the `hyprland=` pin (R5).
- **Out of plan, heads-up:** upstream `Menu.qml` changed `rowHeightForDetail(detail)` to `rowHeightForDetail(itemId, detail)`, and Omnibar.qml:513 still makes the one-argument call (details under R4).

## 2. Requirements you can delete or change

### NEW R30 (package) "omarchy-setup delivers the merge", implementation, unconfirmed. MATERIAL

**Story:** "Other machines and this laptop get the merged omnibar through omarchy-setup, never both omnibars."

**Premise evidence:**
- **Files read:**
  - `components/canvas/install.sh`: `PIN=79ff9a6`; `omarchy-canvas enable` runs only `if ! grep enabled.*yes`.
  - `components/omnibar/component.json`: `plugins:[alex.omnibar @ 8b062d0]`.
  - `omnibar/install.sh`: disables `omarchy.menu` only if alex.omnibar is enabled.
  - `omnibar/uninstall.sh`: `omarchy plugin enable omarchy.menu`.
  - `desktop/bar.json:48` and `desktop/install.sh:28`: hard-code `alex.omnibar`.
  - `lib/apply.sh:94-104`: a component whose requirement is not met gets `run_uninstall`.
  - `lib/plugins.sh`: `plugins_install` re-enables the listed plugins.
- **Replays** (round 3's verbatim `PluginRegistry` replay on a copy of `shell.json`):
  - `evidence/replay-setup-uninstall.txt`: after the migration, `enable:omarchy.menu` gives `route omarchy.menu` and drops omarchy-canvas.omnibar from restores.
  - `replay-wrong-order.txt`: enabling canvas first and then removing alex gives `left[0]=omarchy.menu` plus `centerEnd[2]=omarchy-canvas.omnibar`, and `omarchy.menu` is no longer disabled.
  - `replay-guarded.txt`: the order "disable other clone, enable, remove" is clean on both the laptop layout and the glasses layout, and `canvasGlasses` survives.

**What it covers** (about 40 LOC across 4 components and their `test.sh`):
1. **Canvas component:**
   - Bump `PIN` to the merge commit.
   - Run `omarchy-canvas enable` after every build, not only when canvas is disabled, so the copied plugins (omnibar, and also dock and notifications) are refreshed.
2. **Omnibar component:**
   - Drop the `plugins` entry.
   - Keep the server-url and token secrets; the path `~/.config/alex.omnibar` is unchanged.
   - Remove the managed alex.omnibar checkout.
   - `uninstall.sh` must not enable `omarchy.menu`.
   - Alternatively, for R5's frozen-repo option: `requires.channel:["stable"]`. The engine then removes alex.omnibar on rc machines by itself, but only with fixes 2 and 3 in place.
3. **Desktop component:** in `bar.json`, `alex.omnibar` becomes `omarchy.menu`. Canvas enable then swaps it to the clone with its tags. Also update the `install.sh` check.
4. **Order guard, which belongs in R21's `clone_add`:** before `omarchy plugin enable <id>`, disable every other enabled plugin whose `clonedFrom` matches.
   - This is about 5 LOC plus 1 `cli_test` check.
   - `listPlugins` exposes `clonedFrom` and `enabled` (checked live, read-only).
   - It makes R11 hold whatever order setup runs things in, and on every machine.

**Scope:**

| Phase | Minutes | Why |
|---|---|---|
| edit | 6 | ~40 LOC at 10 LOC/min, plus reading |
| build_test | 4 | component `test.sh` files plus `check.sh`, offline fakes |
| verify | 3 | replay or fake-HOME apply of canvas, omnibar and desktop |
| **first_pass_min** | **13** | |

- `depends_on: [R21]`. The pin needs the merge commit.
- **Human gate:** the merge must be on GitHub (both repos are private and use PRs) before the pin can be bumped.
- **Risk: Medium.** `apply=auto` pushes this to every machine on the next `omarchy update`.

### R24 (package) "migrate laptop". `depends_on [R21] → [R30]`. MATERIAL. Minutes unchanged (7)

- **Premise kept; means changed.** On this laptop the migration should happen through `omarchy-setup apply` after R30, then `omarchy restart shell`, then the round-3 `jq` checks.
  - Manual `pacman -U` / `remove` / `enable` survives only until setup runs again: a Hyprland update rebuilds pin 79ff9a6, and any `omnibar` component change re-enables alex.omnibar.
  - The manual commands become the fallback.
- The verify `why` text ("disable; enable; remove") contradicts the text ("remove; enable"). Both orders replay fine; with R30's guard either works. Make them match.

### R12 (switch) "switch QML". `depends_on [] → [R20]`. MATERIAL (edge only); minutes 15 kept

**Spike:**
- Clone of omarchy-canvas.
- `mkdir -p shell/omnibar && echo x > shell/omnibar/MenuSwitch.qml`.
- `git subtree add --prefix=shell/omnibar ~/git/omarchy-omnibar main` fails with `fatal: prefix 'shell/omnibar' already exists.` (exit 1). It also fails once that file is committed.

So MenuSwitch.qml can only be written after R20.

**Polish:**
- `opened: stock.opened || omni.opened || pick.running` closes round 2's "two toggles within 1 ms" nit. The host's `isPluginOpen` reads `item.opened`, as seen at `shell.qml:1338`.
- verify happens in the windowless harness. A live check needs R24, because enabling the clone live while alex.omnibar is enabled breaks R11.
- Reuse `canvas-q2/plugins/omarchy-canvas.omnibar/MenuSwitch.qml` with the spike-only properties stripped.

### R18 (omnibar) "delete rounding swap". `depends_on [R12] → [R20]`. MATERIAL (edge only); minutes 11 kept

- The true dependency is the file: it exists in the canvas repo only after R20.
- The R12 edge only expressed "ships with the switch". That is already guaranteed: nothing installs `shell/omnibar` before R21, and R21 depends on R12.
- The critical path does not change.
- verify happens in the harness (glow frame published, `r18.diff` from round 3). The live look is checked in R24.

### R28 (cross) "docs". `depends_on += R30`. MATERIAL (edge only); minutes 4 kept

- Text: other machines are covered by omarchy-setup (R30), not by "the R24 commands".
- The dev loop stays `OMARCHY_CANVAS_OMNIBAR=… omarchy-canvas enable` followed by a restart.
- This is off the critical path (ends at 49 min vs 52).

### R29 (cross) "tests". `first_pass_min 6 → 5` (edit 3 → 2). MATERIAL (small)

- Upstream f5d4d5f already replaced the 4-file list with the real 24 files. Only the 6 omnibar lines and round 2's 3 `cli_test` checks remain, and both are in hand in `merge-spike.diff`.
- **verify:**
  - The container stage cannot run here without sudo: alex is not in the `docker` group, and `docker.service` is inactive.
  - Instead, run `ci/check.sh --host` and the same `bsdtar` list comparison against the host makepkg output.
  - The full container run is left to the engineer.

### R21 (package) "install/enable". Text and guard. Minutes 13 kept (the guard is about 1 min, within ±50%)

- **Base the branch on `origin/main` 79ff9a6**, not local `main` (R27's worktree).
- **Add the R30 order guard to `clone_add`.**
- **Change the verify `why`** from "enable/disable on this laptop" to "`cli_test` plus the package holds exactly the 6 omnibar files". A live enable before alex.omnibar is gone produces the wrong-order state.
- **Spike nit:** the `OMNIBAR_*` variables landed inside the island comment block. Move them.

### R5 (intent) "canvas-only install". Text; stays `needs-you`

Round 3's "the built package carries `hyprland=0.57.2-11`" is obsolete:
- Upstream deliberately dropped the pin (f5d4d5f).
- omarchy-setup rebuilds canvas inside the same `omarchy update` (`watch_packages: hyprland`, `apply=auto`). The window where the laptop shows stock is short, **but the rebuild comes from setup's pin (R30)**.

"Other machines" means omarchy-setup. The frozen-repo option maps onto the `omnibar` component with `requires.channel:["stable"]` (see R30). Still your call.

### R4 (intent) "no regression". Stays `unconfirmed`; out-of-plan heads-up

- Upstream `basecamp/omarchy` `Menu.qml` at f95ebf63 (2026-12-02) has `rowHeightForDetail(itemId, detail)`, and stock's `rowListHeight` now passes `itemId` (`evidence/Menu.upstream-f95ebf63.qml`).
- Omnibar.qml:513 calls `bar.rowHeightForDetail(detail)`.
- Once Omarchy ships this, omnibar rows that show a detail get the base height while the list height counts the taller row. That is a layout mismatch, not a crash; the API guard at :429 still passes.
- This hits alex.omnibar equally, so it is not caused by the merge. But after the merge a fix travels pin, makepkg, enable, which is slower than `git pull`.
- It is a one-line fix and does not belong in this register.

### `arch.json`. MATERIAL (architecture)

Add the `setup` component (omarchy-setup, in the `pkg` boundary) and the edge `setup → package`, labelled "pinned makepkg -sfi + omarchy-canvas enable, on omarchy update".

### `scope_model`. Polish

- Add `human_gates`: "R30 merge pushed to GitHub (canvas + setup PRs)".
- Add the rate "windowless QML harness 14.2 s at n=10, MEASURED round 3". It was proposed but is still missing.

## 3. Requirements you validated

| R# (section) | Evidence this round |
|---|---|
| R1, R2, R3 (intent) | Outcomes unchanged. Live, read-only: workspace 1 reports `tiledLayout:"canvas"`, and alex.omnibar is enabled at 8b062d0. |
| R6, R7, R8 (entry, hyprland) | Not re-spiked. `shell.qml` toggle/summon/hide/isPluginOpen re-read (1273-1345): it is still `item.opened`, and payloads are delivered through `open()`. |
| R10, R16 (host, stock) | Upstream `Menu.qml` (Dec 1-2) adds no host-injected property; lines 15-17 are still omarchyPath, shell and manifest. So the switch's forwarding still suffices. |
| R11 (host) | Re-confirmed by replay. With R30's guard it holds whatever order runs. |
| R13, R14, R15, R17 | Unchanged. No new evidence against them; rounds 1-3 measured these. |
| R20 (package) | `git subtree add` on the canvas clone: 0.13 s, and `--follow` shows 20 Omnibar.qml commits. It also applies on 79ff9a6. |
| R22, R26 | Unchanged. |
| R27 (cross) | Holds, and matters more now: the checkout gained new WIP during this round. |
| Scope arithmetic | Every phase sum equals `first_pass_min` (15, 11, 4, 13, 7, 4, 6). `failure_multiplier` 1.3 is kept: the rates are ASSUMED, and the human gates dominate wall time. The edit phases may run under estimate because the round 2-3 artifacts (`merge-spike.diff`, `MenuSwitch.qml`, `r18.diff`) apply cleanly at 79ff9a6. That stays inside ±50%, so no minutes change for that reason. |

**Artifacts:** `/tmp/claude-1000/canvas-q4/`:
- `evidence/` (replays, setup components, `cli_test` log, upstream `Menu.qml`)
- `register.q4.json` (the proposed edges, R29, and R30's numbers, validated by `render_register.py`; R30's text fields are placeholders)
