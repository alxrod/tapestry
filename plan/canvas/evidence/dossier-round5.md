# question-requirements dossier, round 5 (convergence): Omnibar into omarchy-canvas, canvas workspaces only

**Target:** `~/git/omarchy-omnibar/plan/canvas/{register,arch,flow-open}.json` at cd37b0d (round 4).

**Compared against origin/main:**
- omarchy-setup at dcf0fbe. Local is a9901e2, 2 commits behind; both components it touches are the same.
- omarchy-canvas at 79ff9a6. Unchanged since round 4.
- omarchy-omnibar at 9f23b3d. Code is identical to 8b062d0; only plan files differ.

**Omarchy installed:** 4.6.0rc2-1, unchanged since round 1. Upstream `PluginRegistry.qml` was last changed 2026-11-25, so the OSS position is unchanged.

**Isolation:**
- I cloned all three repos under `/tmp/claude-1000/canvas-q5/` and removed the clones afterwards.
- I kept:
  - `evidence/r30-setup-spike.diff`: the R30 spike
  - `evidence/replays.txt`: the replays, run through `evidence/replay.js`, which is round 3's verbatim `PluginRegistry` replay with two additions: a bar-overwrite step and a check that the routed menu is enabled
  - `evidence/check.baseline.log`
- I ran `git fetch` in the three real repos. That only updates their remote-tracking refs.
- `~/git/omarchy-canvas` now has 11 dirty files (10 at the start). That WIP is not mine, which supports R27.

**Incident, please read:** I ran `./check.sh` in my omarchy-setup clone, and it was not hermetic on this host. Details are under R30. Effects on the live session:
- One sudo/fingerprint prompt. It timed out and failed.
- Live-shell IPC: `rescanPlugins`, and `setEnabled acme.weather`, which the shell refused as an unknown plugin.
- Probably some test desktop notifications.
- `~/.config/omarchy/shell.json` was rewritten at 11:06, but its content is byte-identical to the round 3 snapshot.
- Nothing was installed and no setting changed.

## Material change?

**YES.** R30's prescribed means would break machines. Fixing them changes the installer architecture and three of R30's five clauses:

1. **Architecture.** omarchy-setup's `desktop` component must run before `canvas`. Without that, a fresh rc machine ends with **no working menu at all** (replayed). The fix is a new ordering constraint (canvas `needs` desktop). `arch.json` changes: the `installer` component gains desktop (first-install bar), and the installer label and edge change.
2. **R30 text.** "Run `omarchy-canvas enable` after every build" would reload a replaced Hyprland in the middle of `omarchy update`. Change it to: enable only on a pin change, with `OMARCHY_RELOAD_SKIP_REPLACED=1`.
3. **R30 text.** "Drop the alex.omnibar plugin entry" does not remove the plugin, because the engine only removes plugins when a component is uninstalled. The omnibar component must remove it explicitly, disabling it first.

**Not changed:**
- No requirement is added or deleted.
- No `depends_on` or `first_pass_min` changes. R30 stays 13 min, with new whys.
- No risk verdict flips.
- No user decision is overridden.
- The OSS position is unchanged.

## 1. Summary

The core plan holds: R1–R22 and R26–R29 survive re-challenge. R30 is the right requirement, and the omnibar component should be **reduced, not retired**. But the register's R30 means were derived without reading how the engine orders components and removes plugins.

The spike is in `evidence/r30-setup-spike.diff`: 9 files, +60/-38 including tests. It covers `canvas`, `omnibar` and `desktop`.
- Component tests: canvas 43/43, omnibar 27/27, desktop 30/30.
- shellcheck is clean, and `omarchy-setup validate` reports 26 components ok.
- New apply order: `branding gh-git desktop canvas … omnibar …`.

**Top invalidated assumptions:**
- **(a)** Component order is the alphabetical glob plus `needs`, so today canvas runs before desktop. desktop's first install overwrites the whole `bar` key, and its own comment wrongly assumes "the canvas plugin rewrites it afterwards".
- **(b)** `plugins_uninstall` runs only on uninstall (`lib/run.sh:39-45`). A plugin dropped from a manifest is left installed and enabled.
- **(c)** `omarchy-canvas enable` always calls `omarchy-restart-hyprctl`. Omarchy explicitly skips reloading a compositor whose binary was replaced, and only does so when `OMARCHY_RELOAD_SKIP_REPLACED=1` is set.
- **(d)** omarchy-setup's `./check.sh` is unsafe to run on an Omarchy host, so R30's build_test must not use it.

**Footprint:**
- Retiring the omnibar component costs more process than it saves; the reasons are under R30.
- The rest of the plan is at its minimum.
- Possible small removal: "`omarchy restart shell`" in R21, R24 and R28 is probably unnecessary. Verify it in R24.

## 2. Requirements you can delete or change

### R30 (installer) "omarchy-setup delivers the merge". Premise kept; means corrected. MATERIAL

**Premise re-challenged.** Could the omnibar component be retired, or reduced to the server secrets?

- **Retiring it is worse.** Deleting a component makes apply run its **old** `uninstall.sh`, extracted from the installed commit (`lib/apply.sh:139-153`). That happens *after* the main loop, so after canvas has enabled the clone. The old script runs `omarchy plugin enable omarchy.menu`, which disables omarchy-canvas.omnibar (round 4 replay). Retiring would therefore need a two-release rollout, which is more process.
- Moving the secrets into the `canvas` component only moves `store_secret` (about 15 LOC). It doesn't delete it.
- **Keep the component, reduced** to: the two secrets, plus a one-time removal of the old plugin. Its `description` and the README row change to match.

**Each listed change, checked for necessity and sufficiency:**

1. **Bump the canvas pin.** Necessary. Without it, a Hyprland update rebuilds 79ff9a6, because `watch_packages` triggers on hyprland. Sufficient only together with change 2.
2. **"Enable after every build."** Necessary in part, and harmful as written.
   - A pin bump must re-run enable. Today `install.sh:66-72` skips enable when canvas is already enabled, so new copied plugins never arrive. This also affects the existing dock and notifications clones, which are never refreshed today.
   - But most builds are Hyprland-only rebuilds inside `omarchy update`. There, the post-update hook runs after the packages are upgraded, while the old compositor is still running from a replaced binary.
   - In that state, `omarchy-restart-hyprctl` without `OMARCHY_RELOAD_SKIP_REPLACED=1` reloads the old compositor on new config. `omarchy-hyprland-reload-guard` documents why that is wrong: the old compositor "errors on keys added since". Omarchy's own `omarchy-theme-refresh` sets the variable for exactly this case.
   - **Replace with:** run enable when the plugin is not enabled, or when the stamp's pin differs from `PIN`. Call it as `OMARCHY_RELOAD_SKIP_REPLACED=1 omarchy-canvas enable`. That is 4 lines; tests "pin bump enables again, skip-replaced set" and "Hyprland-only rebuild does not enable" both pass.
3. **Drop the alex.omnibar `plugins` entry.** Necessary but **not sufficient.** The engine never removes a plugin dropped from a manifest on update. Add to the omnibar `install.sh`:
   - If `plugins/alex.omnibar` is an omarchy-setup managed checkout, run `omarchy plugin disable alex.omnibar`, and only `rm -rf` it if that succeeds.
   - Disabling first matters. `rm` without it leaves `omarchy.menu` in `disabledPlugins` with nothing routed, so there is no menu on a machine without canvas.
   - About 10 LOC.
   - Replays: on this laptop, after canvas enable, the second disable is a no-op and the end state is clean. On a stable machine it gives stock back at `left[0]`.
4. **`uninstall.sh` stops enabling `omarchy.menu`.** Necessary: `omarchy-setup disable omnibar` uses the current script. Sufficient.
5. **desktop `bar.json`: `alex.omnibar` → `omarchy.menu`.** Necessary: otherwise a fresh machine gets a dangling `left[0]` entry and the clone lands in its default section. But it is **harmful under the current order**.
   - Replay, fresh rc machine: canvas enables the clone, then desktop overwrites `bar`.
   - End state: `left[0]=omarchy.menu`, `omarchy.menu` disabled, and the clone is in neither the bar nor `plugins[]`, so it is not enabled. The route is `omarchy.menu`, which is not enabled.
   - So SUPER+SPACE does nothing ("summon: plugin not enabled", `shell.qml:1283`), and there is no bar button (`shell.qml:1541`).
   - **Add:** `components/canvas/component.json` `needs: ["gh-git","desktop"]`. The order becomes desktop then canvas; the replay is clean, with the clone replacing `omarchy.menu` in place.
     - Cost: disabling desktop now also turns canvas off.
     - Alternative with no coupling, about 3 LOC plus a fake: desktop writes `bar.json` with `omarchy.menu` swapped for the enabled clone of `omarchy.menu` from `omarchy plugin list --json`.
   - Also widen `desktop/install.sh:28`'s "already has the omnibar" check to include `omarchy-canvas.omnibar`. Without it, re-enabling desktop on a canvas machine repeats the bug.
6. **Remove from R30's text** "a fresh rc machine runs canvas before omnibar (two bar buttons)". With R21's guard, and with the omnibar component installing no plugin, that case is gone. The real ordering hazard is canvas vs desktop.

**New risks to write into R30.** Both are Medium, so the verdict doesn't flip.

- **Rollback across the R30 commit.** `omarchy-setup rollback` re-clones and re-enables alex.omnibar next to omarchy-canvas.omnibar.
  - Replay: two bar buttons, routed to alex.omnibar. That is the pre-merge behaviour; the menu still works.
  - `omarchy-setup resume` heals it: the canvas guard plus the omnibar removal run again.
  - Accept it, and document it.
- **The fleet gets this automatically.** With `apply=auto`, every canvas machine switches at its next `omarchy update` once the setup PR merges.
  - Apply the setup **branch** on this laptop first; R24 is that step. apply runs a checked-out branch as long as it has no uncommitted changes (`lib/apply.sh:6-31`).
  - Merge the setup PR only after R24 passes.
  - This is rollout process. It is not a new requirement, and the R30→R24 edge stays.

**build_test constraint (new evidence).**
- On this host, `./check.sh` → `tests/run.sh` sources `lib/common.sh:12`, `PATH=$OMARCHY_PATH/bin:$PATH`. That puts `/usr/share/omarchy/bin` ahead of the test fakes.
- So the engine tests call real `omarchy-pkg-add` (sudo), real `omarchy plugin` and `omarchy-shell` (the live shell), and real notifications.
- Result in my run: 30 engine-test failures, the incident above, and `set -e` stopped `check.sh` before the component tests ran.
- R30 must verify with:
  - `components/{canvas,omnibar,desktop}/test.sh` (1.8 s, 0.1 s and 0.1 s; they put their fakes first and never source `common.sh`)
  - shellcheck (0.8 s)
  - `bin/omarchy-setup validate`
  - or `ci/check.sh` in a container (no docker here).
- A pre-existing omarchy-setup bug outside this plan: appending instead of prepending in `common.sh:12` would fix it in one line. Worth telling the engineer.

**Scope:** `first_pass_min` stays at 13 and `depends_on` stays `[R21]`. The whys change:

| Phase | Minutes | Why |
|---|---|---|
| edit | 6 | The spike measured about 100 changed lines including tests, across 9 files. |
| build_test | 3 | Three component tests, shellcheck and validate. Never the host `check.sh`. |
| verify | 4 | Registry replay of the fresh-rc, update, stable and rollback orders (`evidence/replays.txt`). |

The current verify why, "apply on this laptop (also does R24)", double-counts R24. Move it to R24.

**Risk text:** "Medium: three repos; fleet auto-applies on merge (apply the branch on this laptop first); never run omarchy-setup's `check.sh` on an Omarchy host."

### `arch.json` (installer). MATERIAL (architecture)

- **Installer label:** "omarchy-setup: desktop (first-install bar, runs before canvas), canvas (pinned build; enable on pin change, no reload of a replaced Hyprland), omnibar (server secrets; removes alex.omnibar)".
- **Metric:** "omnibar pin 8b062d0" becomes "omnibar: no plugin".
- **Edge `installer→package`:** "pinned makepkg + `OMARCHY_RELOAD_SKIP_REPLACED=1 omarchy-canvas enable` on pin change".

### R5 (intent) "canvas-only install". Stays `needs-you`; text correction only

Round 4 mapped the frozen-repo option to `omnibar requires.channel:["stable"]`. That is true, and it is neat: on rc machines the engine's own uninstall then disables and removes alex.omnibar, with no install.sh code. But it misses the secrets. On rc machines the component would be inactive, so new canvas machines would never be asked for the server URL or token.

| Option | What it means |
|---|---|
| Canvas-only (the spike) | Stable machines, and rc machines that never accepted the canvas offer (`rollout: ask`), drop to the stock menu at their next update. |
| Frozen | `omnibar` gets `requires.channel:["stable"]` and keeps its plugin entry. The secrets move into `canvas` (`secrets` plus `store_secret`). |

Both are about the same size, and this is still your call.

### R24 (package) "migrate laptop". Text and polish; minutes 7, `depends_on [R30]` kept

- **Means:** `omarchy-setup apply` from the R30 branch, before that PR merges. This absorbs R30's old verify step.
- The text and the verify why still disagree on the manual order: "remove; enable" vs "disable; enable; remove". With R21's guard both orders replay clean, so pick one.
- **Add a check:** after apply, `ls ~/.config/omarchy/plugins` has no `alex.omnibar`.
- **"`omarchy restart shell`" is probably unnecessary.** The shell watches local plugin folders and reloads a changed plugin with fresh code (`shell.qml` `onLocalPluginChanged` → `reloadPlugins`, which calls `clearComponentCache`).
  - Observe it once in R24.
  - If confirmed, drop the restart from R21's `post_upgrade` message, R24, and R28's dev loop.
  - That is polish, not material.

### R21 (package). Polish only; 13 min and `[R20, R12]` kept

- The guard ("disable any other enabled clone first") is still required. Without it, enabling the clone while alex.omnibar is enabled gives two buttons, and `omarchy.menu` is re-enabled after removal (round 4 `replay-wrong-order`). With R30's order (canvas before omnibar), canvas enable always meets an enabled alex.omnibar on existing machines.
- `post_upgrade`'s "`omarchy restart shell`" depends on the R24 observation above.

### Edges R20→R12→R21→R30→R24, re-challenged

| Edge | Verdict |
|---|---|
| R20→R12 | True. The subtree prefix must not exist yet (round 4 spike). The 4-min port could be written earlier, but only the commit is serialized, which is below the scope resolution. |
| R12→R21 | True contract. R21's CMake list and manifest `entryPoints.menu` name `MenuSwitch.qml`, and makepkg and `cli_test` need the file. |
| R21→R30 | True. The pin must be a pushed omarchy-canvas commit fetchable from GitHub (`install.sh:51`). R30's edit and its fake-based tests could start in parallel, but the PR needs the SHA. Keep the edge. |
| R30→R24 | True, now as "apply R30's branch on this laptop", which then gates merging R30. |

The critical path is unchanged at 52 min.

## 3. Requirements you validated

| R# (section) | Evidence this round |
|---|---|
| R1, R2, R3 (intent) | Outcomes unchanged. Live, read-only: channel `rc`; alex.omnibar enabled, `clonedFrom` omarchy.menu; canvas is in the profile `enable=`. |
| R4 (intent) | Omnibar code at origin/main is identical to 8b062d0. The installed `Menu.qml` still has one-argument `rowHeightForDetail` (`:197`), so round 4's upstream heads-up has not shipped yet. Secrets are read from `~/.config/alex.omnibar/server-{url,token}` (`Omnibar.qml:96-97`) whatever the plugin id is, so R30 keeping that folder is correct. |
| R6, R7, R8, R13–R17 | Omarchy and Quickshell are unchanged since round 1 (`pacman.log`: last upgrade 11-30 20:16; shell files dated 11-30). No new evidence against them. |
| R10, R11 (host) | `resolveEnabledId`, `isEnabled` and `setEnabled` were re-read (`PluginRegistry.qml:152-185, 510-600`). Every replay above follows them verbatim. |
| R12, R18, R20, R22 | omarchy-canvas origin/main is still 79ff9a6, so round 4's apply and test evidence stands. |
| R26, R27 | Unchanged. R27 is reinforced by new WIP appearing during this round. |
| R28, R29 | Unchanged, apart from the possible restart deletion above. |
| `scope_model` | Add the rate "omarchy-setup component tests 0.1–1.8 s, MEASURED round 5". Add the human gate "R30 PR merges only after R24 passes from the branch". `failure_multiplier` 1.3 is kept. |
