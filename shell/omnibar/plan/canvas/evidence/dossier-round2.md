# question-requirements dossier: Omnibar into omarchy-canvas, canvas workspaces only (round 2)

Target: `/home/alex/git/omarchy-omnibar/plan/canvas/{register,arch,flow-open}.json` at 9accc8e. Rows R9, R19 and R25 are already deleted and were skipped. There is no `benchmark-checklist` skill installed. Timing numbers are medians or percentiles over repeated runs, and each one states its n and spike conditions.

**Isolation:**
- All spikes ran under `/tmp/claude-1000/canvas-q2/`.
- Real-repo work used a plain `git clone` of omarchy-canvas, which was deleted afterwards. Its diff is kept in `merge-spike.diff`.
- The QML harness ran with a temporary HOME, a temporary XDG_RUNTIME_DIR (Hyprland socket linked in, Wayland reached by its absolute socket path) and a private `dbus-run-session`.
  - `hyprctl` went through a read-only guard that drops eval, dispatch, keyword and reload. Its log shows nothing was blocked.
  - The launcher commands were replaced by stubs.
  - The Jev server was a local stub on 127.0.0.1.
  - The OverlayWindow was stubbed with `visible: false`.
- **Afterwards:**
  - `git -C ~/git/omarchy-canvas status` still shows only ` M README.md` and ` M src/xreal.cpp`, with no worktrees.
  - ~/git/omarchy-omnibar is unchanged at 9accc8e, and `~/.config/omarchy/plugins` is untouched.
  - The only Quickshell process left running is the live shell (`quickshell -n -p /usr/share/omarchy/shell`).

## 1. Summary

**Verdict: the design holds, and no spike blocked it.**
- The prototype's own risks were checked one by one, and none turned into a bug.
- Material changes are small, all in scope and dependencies:
  - delete R23 by folding it into R21
  - R29 grows by 2 min, because the CI package-list check is already broken
  - R28 changes one `depends_on` edge
- No architecture change. No risk verdict flips.

**Footprint removed:** R23 (6 min) is deleted and R29 gains 2 min, so the first pass is about **4 min shorter**. The whole merge, code side, is **38 insertions and 8 deletions across 4 files**, plus the 46-line `MenuSwitch.qml`. All of it was written and built in a clone during this round.

**Top invalidated or corrected assumptions:**
1. **"Open-to-pick 1–10 ms" (R8, R12, arch and flow metrics) mostly measured the menu's own `open()`, not the switch.**
   - Splitting the timestamp shows the switch adds **p50 0 ms, p95 1 ms, max 1 ms** (n=40, live canvas workspace, 700 ms between actions).
   - **40 of 40** picks were delivered by `lastIpcObjectChanged`; the 50 ms timer never fired.
   - The other **12–26 ms** is Stock.Menu plus the omnibar's synchronous open work (guards, `rebuildDisplay`, building the prewarm catalog). That work happens today too.
   - `lastIpcObjectChanged` fires even when nothing changed: Quickshell's `workspace.cpp:83-84` emits it unconditionally on every `updateFromObject`.
2. **The CI package check is already red, before any merge.**
   - `ci/linux-check-container.sh` expects exactly 4 files in the package.
   - The package you built and installed has **24**; after the merge it has **30**.
   - So the only CI check that would notice a missing omnibar file cannot pass today.
3. **R23's env override is not a separate feature.**
   - `tests/cli_test.sh` points every shell plugin at a fixture through its `OMARCHY_CANVAS_*` variable. The omnibar's `OMARCHY_CANVAS_OMNIBAR` line is therefore required by R29 and written as part of R21.
4. **R21 says "clone_add copies the whole folder". It should copy an explicit file list.**
   - It still works as written: validate exits 0 even with `plan/`, `plan/out`, `server/` and `CLAUDE.md` present.
   - The dev override would copy 1.3 MB of `plan/` and the Worker source into `~/.config` for no reason.

## 2. Requirements you can delete or change

### R23 (package) "dev override". Premise. **Delete: fold into R21 (saves 6 min)**

- **Why it is not separate work:** `tests/cli_test.sh:23-45` makes every shell plugin hermetic through its `OMARCHY_CANVAS_*` env var. R29's omnibar checks need `OMARCHY_CANVAS_OMNIBAR` in the same way, so the line belongs to R21: `OMNIBAR_SRC=${OMARCHY_CANVAS_OMNIBAR:-/usr/share/omarchy-canvas/omnibar}`. It is in `merge-spike.diff`, and cli_test passes with it.
- **Spike:** clone + subtree + the diff, then `bash tests/cli_test.sh` gives **62 ok, 0 FAIL, 2.97 s**. The 4 new checks are:
  - enable copies the omnibar plugin
  - enable switches the menu over
  - disable gives the menu back
  - a failed plugin disable keeps the omnibar plugin
- **What is left of R23** is only how the dev loop works, and that belongs in R28's CLAUDE.md text:
  `OMARCHY_CANVAS_OMNIBAR=$PWD/shell/omnibar omarchy-canvas enable && omarchy restart shell`
  - Caveat to write down: `enable` also reloads Hyprland (`reload`), runs `menu_add`, `theme_add` and `refresh_shell`.
  - The lighter alternative is to copy just the changed QML into `~/.config/omarchy/plugins/omarchy-canvas.omnibar/` and run `omarchy restart shell`.
  - Do **not** symlink the plugin folder to the repo. The host does accept a symlinked plugin folder (`superwhisper-panel` is one), but `clone_add`'s `cp -f` would then write the packaged files over the repo checkout.
- **Proposed:** delete R23. R21's text gains "(env override `OMARCHY_CANVAS_OMNIBAR`, like `OMARCHY_CANVAS_DOCK`)".

### R21 (package) "install/enable". Scope. **Text fix; scope confirmed by building it**

**Change the text** from "clone_add copies the whole folder" to an explicit list:
- Copied by `enable`: `MenuSwitch.qml Omnibar.qml BarWidget.qml glow-bridge.py i18n/en.json manifest.json`.
- Installed by CMake: the same list, plus `i18n/` as a second `install(FILES)`.

**Spike:** written in a clone (`merge-spike.diff`):
- CMake: +4 lines, 2 `install(FILES)` calls.
- `bin/omarchy-canvas`: +18/−4.
  - `clone_add` now takes N files and creates subdirectories, which `i18n/` needs.
  - The dock and notifications calls are unchanged.
  - New calls: `clone_add "$OMNIBAR_SRC" omarchy-canvas.omnibar "${OMNIBAR_FILES[@]}"` and `clone_remove omarchy-canvas.omnibar`.
- `shellcheck -s bash bin/* tests/cli_test.sh ci/*.sh` passes. Your installed 0.11.0 was called directly, not through the mise shim.

**Build:** `makepkg -f --noconfirm` with `BUILDDIR` and `PKGDEST` under `/tmp`: **112 s wall**, ctest **16 of 16 passed**. The package contains `usr/share/omarchy-canvas/omnibar/{BarWidget,MenuSwitch,Omnibar}.qml, glow-bridge.py, i18n/en.json, manifest.json`. No `plan/`, `server/`, `CLAUDE.md` or `.gitignore`.

**Scope:** `first_pass_min` stays at 13 (edit 5, build_test 4, verify 4), with the dev-override line folded in.

**Rate note:** makepkg measured 112 s this round against 98 s in round 1. Use "~100–112 s full".

**Nits to carry along:**
- `usage()` prints `sed -n '3,14p'` of the script. If the header comment gains an omnibar line, bump that range.
- `post_upgrade` does not say that re-running `omarchy-canvas enable` is needed to refresh the copied shell plugins. That is true today for the dock too, but the omnibar changes more often. Adding one echo line is enough.

### R29 (cross) "tests". Scope. **4 → 6 min: also repair the CI package list**

**Evidence:** `ci/linux-check-container.sh:63-71` compares the package contents to a hard-coded list of 4 files:
- `omarchy-canvas` and `omarchy-canvas-layout-toggle` in `usr/bin`
- `omarchy-canvas.so` in `usr/lib/omarchy-canvas`
- `canvas.lua` in `usr/share/omarchy-canvas`

Measured: `bsdtar -tf packaging/omarchy-canvas-0.1.0-1-x86_64.pkg.tar.zst | grep -v '/$' | grep -v '^\.' | wc -l` gives **24**. The merged package has **30**. The `CI list check` replay prints `FAIL (30 files vs 4 expected)`. This file was last changed 2026-11-29, before the dock, island, glasses-time, wear and theme files were added.

**Proposed scope:**
- `edit` 4: 8 LOC in `cli_test.sh` (already written and passing) plus regenerating the expected list, which picks up the 6 omnibar files.
- `build_test` 1: cli_test 3 s.
- `verify` 1.
- `first_pass_min` 6. `depends_on` stays [R21].

### R28 (cross) "docs/plan move". Dependency edge

- With R23 gone, `depends_on` changes from [R20, R23] to **[R20, R21]**. The dev-loop text describes R21's env override.
- Scope unchanged at 4 min.
- Add to the CLAUDE.md text:
  - updates now arrive by `pacman -U`, then `omarchy-canvas enable`, then `omarchy restart shell`. `omarchy plugin update` no longer applies.
  - `git log --follow` is needed to see the omnibar's history.

### Diagram metrics (arch `switch`, flow `Pick`). Correction only

| Where | Was | Becomes |
|---|---|---|
| arch `switch` | "open-to-pick 1-10 ms MEASURED" | "switch adds ≤1 ms (p50 0, p95 1, n=40) MEASURED" |
| arch `switch` | "~40 LOC" | "46 LOC" (ported file, with comments) |
| flow `Pick` | "1-10 ms" | "≤1 ms, 40/40 via lastIpcObjectChanged" |

Optional note on the `Omni` state: its own `open()` takes 12–26 ms, as it does today.

## 3. Requirements you validated

**Harness:** `run.sh` loads `plugins/omarchy-canvas.omnibar/MenuSwitch.qml` the way the host does: an async Loader on the plugin's own file URL, then `omarchyPath`, `shell` and `manifest` are set. It uses the host's toggle, summon and hide semantics (`shell.qml:1272-1345`). The plugin folder is laid out the way `enable` installs it, with `Omnibar.qml` byte-identical to the repo.

| R# (section) | Premise / scope | Evidence (this round) |
|---|---|---|
| R8 (hyprland) | **validated, now end to end** | **Live, unchanged canvas workspace** (`raw/r3.log`, `raw/r5.log`): every open is picked by the signal (n=100 at 60 ms spacing: 100 signal / 0 timer; n=40 at 700 ms: 40 / 0). The switch adds p50 0 / p95 1 / max 1 ms; refresh with menus idle is p50 0 / p95 1 ms (n=50). Raw socket `j/workspaces` is p50 0.16 ms (n=100). **Stale-cache proof** against a fake Hyprland IPC (`run_stale.sh`, `fakehypr/`, `raw/stale.log`), where the layout file is changed with no event: cache `canvas` and Hyprland `dwindle` → next open **STOCK** (via signal, 1 ms); back to canvas → **OMNIBAR**. **Fallback:** with the reply delayed 200 ms, the 50 ms timer opened on the *stale* cache (OMNIBAR while Hyprland said dwindle), and the next open corrected it. Only a Hyprland that takes >50 ms to answer can mis-pick. |
| R12 (switch) | validated design; scope kept (15 min) | The port is the 52-line prototype minus 6 spike lines = **46 lines** (`MenuSwitch.ported.qml`). Edge paths measured in `raw/r3.log`, next table. One nit: two toggles **in the same JS turn** (only possible inside the ≤1 ms pending window, or 50 ms on fallback) leave the menu open, where today the second toggle closes it. A key press cannot repeat that fast; no change needed. |
| R4 (intent) | stays `unconfirmed` until R24 is live; everything switch-related now verified | Through the switch, from the copied plugin folder: **prewarm** runs once per omnibar open (104 `POST /v1/questions` for 104 menu-mode opens in r3; 44 for 44 in r5). **Jev ranking:** typing "weather in paris" → one `GET /v1/s`, `jevAnswer.dest=search`, top rows `omnibar.search` then `omnibar.ask`. **Countdown:** started, then host hide (SUPER+SPACE) → countdown `null`, closed, `filterText` cleared, nothing ran. **Shift reveal:** opens collapsed; `defaultsShown` gives 9 rows; it resets on close. **Esc** (`omni.cancel()`) → `switch.opened` false at once, and the next toggle opens rather than closes. **Glow:** next row. Not verifiable without a real window and keyboard: key forwarding, the visible card and glow, wrapping, the follow-up pick in a live picker. None of these depends on the switch. |
| R4 glow bridge (omnibar) | validated (new) | `Qt.resolvedUrl("glow-bridge.py")` resolves inside the copied plugin folder. While the omnibar is open the process is `/usr/bin/python3 …/plugins/omarchy-canvas.omnibar/glow-bridge.py`, and on the private bus `com.superwhisper.ShellOverlay` `Frame` is `('DP-2', 580, 691, 760, 335)`. After close the process is gone and the name is released (`ServiceUnknown`). |
| R4 i18n (omnibar) | validated (new) | `Translations.directoryPath` is `…/omarchy-canvas.omnibar/i18n`; `t("shiftHint")` returns "shift for options" and `t("countdownHint")` returns "Enter runs now · Esc cancels". |
| R2 / R12 workspace switch while open | validated (new) | Omnibar open on canvas, then the layout becomes dwindle (the user switches workspace): SUPER+SPACE closes it (`switch.opened` was true → host hide → both close), and the next SUPER+SPACE opens **stock**. A script **summon** while the omnibar is still open goes to the omnibar, which then shows the `system` menu: an open menu always wins. Summon then hide in one turn opens nothing. |
| R10 (host) | validated (re-read) | Host contract in `shell.qml`: summon at 1272, hide at 1313, `isPluginOpen` reads `item.opened` at 1335, the Loader sets fields at 1497-1507, rescan re-sets them at 1443-1446. `Menu.qml` declares only `omarchyPath`, `shell` and `manifest` (lines 15-17), so the switch needs to pass through nothing else. Stock never reads `manifest`. |
| R11 (host) | validated (more detail) | `PluginRegistry.setEnabled:501-600`: enabling a second third-party clone while `alex.omnibar` is active does not displace it. Because `omarchy.menu` is not on the bar it inserts a **second** bar button, and it never sets `cloneSourceRestores`. R24's order (disable `alex.omnibar` first) stays required. |
| R13 (switch) | validated | 150+ opens and closes with both menus loaded; no warnings in `raw/r5.log`. |
| R14 (switch) | validated, re-measured | Hidden instance at 7.5 s, 3 runs each (`run_rss.sh`, `raw/rss_runs.out`): empty 80.2 MB · Omnibar.qml alone (today) 111.6 MB · MenuSwitch (stock + omnibar) **115.3 MB → +3.6 MB RSS / +3.6 MB PSS**, against a 30 MB budget. Runs agree within 0.3 MB. |
| R17 (omnibar) | validated | `ui.found=true` (panel/card/list/input) when loaded from the copied folder inside the switch. |
| R18 (omnibar) | validated; scope kept (11 min), `depends_on` [R12] | The harness's `hyprctl` guard logged **no** eval: on canvas, `roundOn` exits before touching Hyprland. The only remaining effect is cosmetic: an omnibar left open across a switch to a dwindle workspace, or a stale 50 ms fallback pick, shows square glow corners. |
| R20 (package) | validated | `git subtree add --prefix=shell/omnibar ~/git/omarchy-omnibar main` in a clone gives merge commit c209dbf. `git log --follow` shows all **20** Omnibar.qml commits. `git check-ignore` confirms `shell/omnibar/.gitignore` still ignores `plan/out/`. |
| R22 (package) | validated | `omarchy-plugin-validate` exits 0 on the **packaged** `usr/share/omarchy-canvas/omnibar`. It also exits 0 on the **repo folder** including `plan/`, `plan/out/*.html`, `server/`, `CLAUDE.md` and `.gitignore`: it checks only the manifest, entry points and symlinks (`omarchy-plugin-validate:34-116`), and the omnibar repo has no symlinks. The host watcher (`inotifywait -r` on `plugins/`) only reloads on writes, and nothing writes into the folder at runtime. The installed `alex.omnibar` clone already carries `plan/` and `server/` today. |
| R6 (entry) | validated | `canvas.lua:200-208`: 3 fingers down dispatches `omarchy:menu.root` only when `canvas_state() == nil`. The bar widget (`Stock.BarWidget`, `moduleName omarchy.menu`) compiles from the plugin folder (`H10 status=1`) and toggles `omarchy.menu`. |
| R7, R15, R16, R24, R26, R27 | validated / unchanged | R26: the stale run used an empty `server-url` and produced no warnings. R27: clone-only, WIP untouched. R24: order and commands unchanged. R5 stays `needs-you`. Side note on R5: `glow-bridge.py` needs `python-gobject`, which is not an Omarchy dependency. Here it comes in through `superwhisper-bin`, and without Superwhisper the glow is moot. No dependency is needed. |

**Scope model:** `failure_multiplier` 1.3 is still reasonable. The rates gain these measured values:
- makepkg 112 s full
- cli_test 3.0 s
- shellcheck <1 s
- windowless QML harness 20–65 s per full run
- subtree add <1 s

**Revised edges:**
- R28 → [R20, R21]
- R23 removed
- All others unchanged: R12 → []; R18 → [R12]; R21 → [R20, R12]; R24 → [R21]; R29 → [R21]

### Live test for the main agent (changes live state, so not run here)

R8's live confirmation is optional now that the fake-IPC spike proves it. If you want it anyway, run `/tmp/claude-1000/canvas-q1/spikes/live_r8_test.sh`. It flips workspace 1 with `omarchy-canvas-layout-toggle` and back. Pass: the probe logs `cached focused now 1:dwindle` only after a refresh. Restore check: `hyprctl -j activeworkspace | jq .tiledLayout` returns `"canvas"`.

The real live gate is R24 after `sudo pacman -U`. On a canvas workspace and on a dwindle one, check:
1. SUPER+SPACE opens the right menu
2. SUPER+SPACE again closes it
3. Esc, then SUPER+SPACE, opens it again
4. typing gives Search/Ask ranking
5. a risky row counts down, and SUPER+SPACE cancels it
6. the Superwhisper glow is on the card while dictating
7. the bar button works
8. "screenshare <name>" follow-up pick works

## Material change?

**Yes, small:**
- R23 is deleted (folded into R21).
- R29's `first_pass_min` goes from 4 to 6, because the CI package list is pre-existing broken.
- R28's `depends_on` changes from [R20, R23] to [R20, R21].
- R21's text changes to an explicit file list.

No architecture change and no flipped risk verdict: R8 and R12 stay validated, with corrected metrics.

**Artifacts** (all in `/tmp/claude-1000/canvas-q2/`):

| Path | What it is |
|---|---|
| `run.sh` + `qsroot/shell.qml` + `plugins/omarchy-canvas.omnibar/` + `jevstub.py` + `bin/` (guards) | Latency and hooks harness |
| `run_stale.sh` + `qsstale/` + `fakehypr/` | R8 against a fake Hyprland |
| `run_rss.sh` + `qsrss/` | Memory runs |
| `merge-spike.diff` / `.stat`, `MenuSwitch.ported.qml` | The merge as written in the clone |
| `raw/r3.log` | Dense run plus hooks |
| `raw/r5.log` | 700 ms run, latency split |
| `raw/stale.log` | Fake-IPC run |
| `raw/jev.*.log` | Jev stub requests |
| `raw/rss_runs.out` | Memory results |
| `raw/cli_test.out` | cli_test run |
| `raw/makepkg.log` | Package build |
| `raw/blocked.log` | Guard log: only stubbed `xdg-terminal-exec --print-id`, no hyprctl |
| `val/repo-folder` | Folder used for the validate run |

`raw/r1.log` and `raw/r2.log` are runs where the Hyprland socket was unreachable, because the socket path was over 108 characters. They show the safe failure mode: every open waits the 50 ms timer and picks stock.
