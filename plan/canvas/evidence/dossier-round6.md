# question-requirements dossier, round 6 (final convergence): Omnibar into omarchy-canvas, canvas workspaces only

**Target:** `~/git/omarchy-omnibar/plan/canvas/{register,arch,flow-open}.json` at c25837b (round 5). It validates cleanly: 27 active requirements, 76 min agent time, critical path 52 min (R20 → R12 → R21 → R30 → R24).

**Compared against origin/main:** I made fresh `git clone`s from GitHub under `/tmp/claude-1000/canvas-q6/`. I did not run `fetch` in the real repos.

| Repo | origin/main | Local checkout | Since round 5 |
|---|---|---|---|
| omarchy-setup | dcf0fbe | a9901e2 | origin/main unchanged |
| omarchy-canvas | 79ff9a6 | 31895a4 | origin/main unchanged |
| omarchy-omnibar | 9f23b3d | — | origin/main unchanged; code byte-identical to 8b062d0 outside `plan/` |

**Installed versions:** Omarchy 4.6.0rc2-1, Quickshell 0.3.2-15 and Hyprland 0.57.2-11. None has changed since round 1.

**Safety:**
- Every omarchy-setup run went through a sealed harness, described in `evidence/sealed-run.md`:
  - `env -i`, with no Wayland, Hyprland, D-Bus or runtime-dir variables
  - a scratch HOME
  - a PATH made of symlinks to `/usr/bin`, with every `omarchy*` command removed, plus sudo, hypr*, systemctl, makepkg, pacman, notify-send and quickshell
  - `OMARCHY_PATH` set to a "poison" directory of logging stubs
- Before running, I grepped `lib/`, `bin/` and `tests/`: no absolute `/usr/share/omarchy` or `~/.local/share/omarchy/bin` paths.
- Live `~/.config/omarchy/shell.json` was rewritten at 11:20:26, about 1 minute after my last sealed run ended. Its content is identical to the round-3 snapshot.
  - It cannot have come from my runs: they had HOME set to scratch and no runtime dir.
  - So the live shell rewrites the file on its own. Round 5's claim "check.sh rewrote shell.json" is therefore not attributable to check.sh.
- Disposable clones are removed. Evidence is kept in `/tmp/claude-1000/canvas-q6/evidence/`.

## Material change?

**YES, one: delete R29 and fold its one unique piece into R21.**
- Its 3 cli_test checks are already in R21's spike diff (`canvas-q2/merge-spike.diff`: `tests/cli_test.sh` +8, "copies the omnibar plugin / switches the menu over / gives the menu back"). R21's verify step already runs them; round 4 measured cli_test at 69 ok.
- The only work left in R29 is 6 lines in the `ci/linux-check-container.sh` expected file list. That list is an exact match (lines 59-85), so it must ship in the same commit as R21's CMake change anyway.
- R29's story ("a test catches a broken switch") is not delivered by its content: no test loads MenuSwitch.qml, and offscreen loading is CONFIRMED_INFEASIBLE (R12).
- **Scope:**
  - R21 `first_pass_min` goes from 13 to 14 (edit 5 → 6).
  - R29 is deleted (−5).
  - Total goes from 76 to 72 min. The critical path goes from 52 to 53 min.

**Everything else is non-material polish:**
- No architecture or OSS change.
- No risk verdict flips.
- No user decision is overridden.
- No other `depends_on` edge changes. Every edge on the chain was re-challenged and holds; details below.
- The R30 rewrite and R31 both survive. R31 is now empirically validated, but its fix should go in a different place.

## 1. Summary

The plan is at its minimum apart from R29. Round 5's R30 rewrite holds under re-verification:
- The spike diff (`canvas-q5/evidence/r30-setup-spike.diff`) still applies to origin/main.
- With R31's fix, the full omarchy-setup `./check.sh` passes in the sealed harness:
  - 134 scripts pass shellcheck, and all 26 components validate
  - all engine tests pass, and every component `test.sh` passes (canvas 43/43, omnibar 27/27, desktop 30/30)
  - it takes 42 s and makes **0 omarchy calls**

R31's premise is now measured:
- **origin/main:** engine tests made **82 calls** to the OMARCHY_PATH stubs and failed 19 checks. The calls were notifications, `omarchy-shell rescanPlugins`, `omarchy plugin enable acme.weather` and `pkg-add`.
- **With the fix:** 0 calls, 0 failures.

But R31's prescribed means, "append instead of prepend", changes production behaviour. A test-side fix gives the same result with no production change. That is polish; details under R31.

Three small R30 and R24 correctness gaps are added as polish. Each is about 2–5 LOC and a fake test could catch it.

## 2. Requirements you can delete or change

### R29 (package) "tests": `premise` + `scope`. DELETE (MATERIAL); fold the CI file list into R21

**Evidence:**
- The `merge-spike.diff` `tests/cli_test.sh` hunk contains exactly R29's three checks.
- `canvas-q4/evidence/cli_test_on_79ff9a6.log` shows 69 ok on origin/main, including "a failed plugin disable keeps the omnibar plugin".
- At origin/main, `ci/linux-check-container.sh:59-85` compares `pacman -Ql` against an exact list. Adding 6 files without editing that list fails `ci/check.sh`, so the edit belongs in R21's commit.
- There is no hosted CI in omarchy-canvas (no `.github/`). "CI" means `ci/check.sh`, run locally.

**Proposed new values for R21:**
- edit: 6 min ("CMake list + clone_add file list + env override + enable/disable + 6-line CI expected list; spike diff 38+/8- incl. 3 cli_test checks")
- `first_pass_min`: 14
- `depends_on`: [R20, R12], unchanged
- Carry R29's backing note into R21's backing: "no QML load in CI: offscreen Quickshell has no PanelWindow backend".

### R31 (installer) "check.sh sealed off": `premise` validated; `scope` means changed (polish)

**The premise is now measured.** On origin/main, `lib/common.sh:12` (`PATH=$OMARCHY_PATH/bin:$PATH`) puts the real commands ahead of `tests/fakes`. The sealed run caught 82 such calls (`evidence/poison-calls.origin-main.log`).

**Edge R31 → R30 is real.** omarchy-setup `AGENTS.md:7` tells agents to "Run `./check.sh` before committing". Whoever implements R30 will follow that on this host. That is how round 5's incident happened.

**The fix should not be "append".**
- `omarchy-dev-link` writes `/etc/omarchy.conf` so that `OMARCHY_PATH` points at a checkout, while the package copies stay in `/usr/bin`. All 671 Omarchy commands exist in both places.
- Prepending is what makes a dev-linked checkout win. Appending would quietly run the package copies on dev-linked machines.
- **Replace with** one line in `tests/lib.sh` `new_sandbox`: `export OMARCHY_PATH=$FAKE/no-omarchy`.
  - Measured: engine tests 0 calls, 0 FAIL, exit 0 (`evidence/r31-testside.diff`, `engine-tests.testside.log`).
  - The append variant also measures 0/0 (`r31-append.diff`).
- Component tests never source `common.sh`. All 26 pass sealed, with no "command not found" for any omarchy, hypr or sudo command. So after the one-line fix, `./check.sh` is safe on an Omarchy host.

**Backing:** drop "shell.json rewritten byte-identical". The live shell does that on its own (see Safety above).

**Scope:** 4 min stays.

| Phase | Minutes | Why |
|---|---|---|
| edit | 1 | one line |
| build_test | 2 | `./check.sh` 42 s, MEASURED sealed |
| verify | 1 | Poison-stub run shows 0 calls. Optional: rootless podman works on this host (another session is running `check.sh` in it now), so `ci/check.sh` could take a `podman` fallback, but that is not needed. |

### R30 (installer) "omarchy-setup delivers the merge": `premise` and means validated; 3 polish items; 13 min, `depends_on` [R21, R31] kept

**Re-verified this round:**
1. **Order.** `lib/components.sh` `component_order` visits `needs` first, and the alphabetical glob would otherwise put canvas before desktop. `desktop/install.sh` overwrites the whole `bar` key on its first install.
   - With `needs: [gh-git, desktop]`, a fresh machine runs desktop → canvas → omnibar (round 5 replay).
   - The cost is confirmed: `component_active` turns canvas off when desktop is in the profile's `disable=`, and apply then uninstalls canvas. This laptop's `disable=` is empty. Accept it, and add the cost to R30's text.
2. **Skip-replaced reload.** `/usr/bin/omarchy-restart-hyprctl` honours `OMARCHY_RELOAD_SKIP_REPLACED=1`. `omarchy-canvas enable` reaches it at `bin/omarchy-canvas:81`.
3. **Plugin removal.** `plugins_uninstall` runs only from `run_uninstall` (`lib/run.sh`). Plugins dropped from a manifest stay installed. The `managed` marker is present on this laptop's alex.omnibar (`omarchy-setup.managed=1`, clean, at 8b062d0).
4. **Retiring the component is still worse.** Removed components run their **old** `uninstall.sh` after the main loop (`lib/apply.sh` "Components deleted from the repo").

**Polish to write into R30's text.** Each is about 2–5 LOC plus a fake test.
- **(a) The pin-change signal can be lost.** The spike writes the stamp (new pin) at `install.sh:64`, *before* `omarchy-canvas enable`. If enable or the later loaded check fails, apply does not mark the component installed and reruns it, but then `old_pin == PIN` and enable is skipped forever.
  - The same happens because `clone_add` swallows a failed `omarchy plugin enable` (`bin/omarchy-canvas:128-138`, returns 0). That command needs the live shell's IPC (`/usr/bin/omarchy-plugin-enable:85`).
  - Result: a stock menu that never heals.
  - **Fix:** record the enabled pin only after enable succeeds *and* `omarchy plugin list --json` shows `omarchy-canvas.omnibar` enabled. Otherwise exit 1 so the next apply retries.
- **(b) The legacy removal deletes without a clean check.** The spike runs `rm -rf` on `plugins/alex.omnibar` even with local edits. The engine's own `plugins_uninstall` keeps a dirty folder ("has local changes; disabled it but kept the folder"). Mirror it with `git status --porcelain` empty.
- **(c) build_test why** becomes "`./check.sh` 42 s MEASURED sealed (safe after R31)". The current why says not to use `check.sh`, which contradicts the R31 edge; the minutes stay 4.
- **Note on R5:** clause (3) implements R5's "canvas-only" answer. If R5 is answered "frozen", clause (3) becomes `requires.channel:["stable"]`, and the secrets move to the canvas component. Same size.

**Concurrent work:** `~/git/omarchy-setup-bark` (branch passkey-push-bark, someone else's live session) only touches `components/passkey-push` and `ci/Dockerfile`. There is no conflict with R30 or R31 files.

### R24 (package) "migrate laptop": polish; 7 min, `depends_on` [R30] kept

- **The live checkout is the one apply uses.** The `omarchy-setup` binary resolves to `/home/alex/git/omarchy-setup/bin/omarchy-setup`, so "apply from the R30 branch" means checking that branch out in the checkout every `omarchy update` uses.
  - `preflight` refuses if it has uncommitted changes. It is clean now.
- **Add the final step:** `git -C ~/git/omarchy-setup switch main` once the R30 PR merges.
  - `sync_checkout` only fast-forwards `@{upstream}`, and `fetch.prune` is unset. The laptop would otherwise stay on the dead branch and silently stop following main.
- **A worktree apply is not an alternative.** `SETUP_REPO` comes from the binary path, so the next `omarchy update` from main re-applies the old omnibar component (`plugins` entry), giving two clones (R11).
- **Update the breakdown whys** to the apply route:
  - build_test: "`omarchy-setup apply`: canvas makepkg 98-112 s + sudo"
  - verify: bar `left[0]`, `canvasGlasses`, SUPER+SPACE on canvas and on dwindle, no `alex.omnibar` folder, and whether a shell restart was needed.

### `arch.json` and `scope_model` (polish)

- **arch.json:**
  - The installer metric "omnibar pin 8b062d0" becomes "omnibar: no plugin". The canvas pin becomes "R21 merge commit".
  - The installer label adds "omnibar removes alex.omnibar".
  - The switch label "~40 LOC" vs metric "46 LOC": pick one.
- **scope_model:**
  - Add rates "omarchy-setup ./check.sh 42 s (sealed, round 6)" and "component tests 0.1–1.8 s".
  - Add the human gate "R30 PR merges only after R24 passes from the branch". Today it lives only in R30's risk text.
- **Evidence durability:** every backing cites `/tmp/claude-1000/canvas-q*`, which a reboot clears. Copy these into `plan/canvas/evidence/` before implementation so the implementer can reuse them:
  - `canvas-q2/merge-spike.diff`, `MenuSwitch.ported.qml` and `r18.diff`
  - `canvas-q5/evidence/r30-setup-spike.diff`
  - `canvas-q6/evidence/r31-testside.diff`

### R27 (cross): text refresh

The WIP in `~/git/omarchy-canvas` is now 13 files: README plus canvas-core and src C++, +261/-32. None of them is one R21 touches (CMakeLists.txt, `bin/omarchy-canvas`, `shell/omnibar`, `tests/cli_test.sh`, ci). Status stays validated.

## 3. Requirements you validated

| R# (section) | Premise / scope evidence this round |
|---|---|
| R1, R2, R3 (intent) | Outcomes unchanged; the R3 spikes are complete. |
| R4 (intent) | Omnibar code at origin/main is identical to 8b062d0. Upstream `Menu.qml` changed on 12-01 and 12-02 (24d65aa +25/-17, f95ebf6 +12), and open PR #21333 (an "answers" provider entry point) touches Menu.qml. None of this is installed yet. It is a pre-existing drift risk that R17's warn-and-fall-back covers. Not a merge issue, and not an OSS replacement: it adds an answer card, not per-workspace menus. |
| R5 (intent) | Stays needs-you, with the R30 clause (3) coupling noted above. |
| R6, R7, R8, R10, R11, R13–R17 | Omarchy, Quickshell and Hyprland are unchanged. `PluginRegistry.qml` was last changed upstream on 11-25. `setEnabled(false)` returns ok for a known plugin, so a second `omarchy plugin disable alex.omnibar` succeeds (`PluginRegistry.qml:501-519`). Shell hot-reload of local plugin folders exists (`shell.qml:1664-1701`); round 5's "restart probably unnecessary" is still to be observed in R24. |
| R12 (switch) | 15 min and `[R20]` stand. Writing MenuSwitch.qml in the omnibar repo before the subtree would only invert R20 and R12. The chain length is unchanged. |
| R18 (omnibar) | `roundOn` still exits on canvas (`Omnibar.qml:395`). Leftover runtime rounding is reset by R24's Hyprland reload. 11 min and `[R20]` stand; it is off the critical path. |
| R20, R22, R26 | Unchanged; omarchy-canvas origin/main is still 79ff9a6. |
| R21 (package) | Survives with the R29 fold above. The `OMARCHY_CANVAS_OMNIBAR` override earns its keep: it follows the existing `OMARCHY_CANVAS_*` source-override pattern that cli_test uses (`bin/omarchy-canvas:31-45`, `tests/cli_test.sh:21-45`). |
| R28 (cross) | 4 min and `[R20, R21, R30]` stand. The R30 edge is a content dependency (the doc describes enable-on-pin-change and restart behaviour). It is off the critical path either way (finishes by 49 min, path 53 min). |
| R30, R31 | Premise and edges validated as above. |
| Edges | R20→R12 (prefix must not exist), R12→R21 (CMake and manifest name MenuSwitch.qml), R21→R30 (the pin is R21's merge commit), R31→R30 (AGENTS.md mandates `./check.sh`), R30→R24 (apply from the branch). All are true contract or process dependencies. Pinning makes it safe to merge R21 to canvas main before R24: no machine moves until the setup pin moves. |
| `failure_multiplier` 1.3, ±50% | Kept. The existing spike diffs for R12, R18, R21, R30 and R31 could shave about 8 min of edit time. That is within the confidence band and depends on the evidence surviving `/tmp`, so no scope change. |

**Net if applied:** 26 active requirements, 72 min agent time (×1.3 = 94), critical path 53 min (×1.3 = 69): R20 4 → R12 15 → R21 14 → R30 13 → R24 7.
