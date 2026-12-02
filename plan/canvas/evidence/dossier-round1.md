# question-requirements dossier: Omnibar into omarchy-canvas, canvas workspaces only (round 0)

Target: `/home/alex/git/omarchy-omnibar/plan/canvas/{register,arch,flow-open}.json`. There is no `benchmark-checklist` skill under `~/git/rstack/plugins/rstack/skills/`, so the numbers below were checked by hand: repeated runs, medians, and the spike conditions stated next to each number.

Every spike ran in `/tmp/claude-1000/canvas-q1/`. Real-project experiments used plain `git clone` copies, not worktrees, so `~/git/omarchy-canvas/.git` gained no objects or worktree records. Afterwards, `git -C ~/git/omarchy-canvas status` still showed only ` M README.md`, ` M src/xreal.cpp`, and no worktrees were registered. No live shell, Hyprland, or config state was changed. The spike Quickshell processes either had no window at all or used a `PanelWindow` stub with `visible: false`, and all of them were killed.

## 1. Summary

**Verdict: the switch design (R12) stands, and no spike blocked it.**
- None of the alternatives covers more triggers with less code. The register can lose about 30% of its implementation minutes.
- One assumption is now confirmed (R8: the cached layout goes stale) and has a cheap fix that was measured.
- One planned test (R29's offscreen QML load) cannot run as written.

**Footprint change:**
- Implementation scope drops from about 141 min to about 100 min of first pass:
  - R25 deleted
  - R19 deleted
  - R9 deleted
  - R28 shrunk
  - R24 simplified to no `shell.json` edits
  - R21 and R29 rescoped to measured rates
- The code that ships also gets smaller: R18 deletes about 25 LOC, and R19's migration (about 10 LOC that would stay in `enable` forever) is never written.

**Top invalidated assumptions:**
1. *"Kept up to date by Quickshell"* (R7/R8) is false after SUPER+L.
   - Hyprland 0.57.2 sends no socket2 event when a layout changes.
   - Quickshell updates `lastIpcObject` only on `configreloaded`, `createworkspacev2`, `fullscreen`, or an explicit `refreshWorkspaces()`.
   - Fix: refresh at open. It cost 1–10 ms in the prototype.
2. *"Offscreen quickshell load checks both menus construct"* (R12/R29) cannot be done. Quickshell 0.3.2 offscreen fails with `No PanelWindow backend loaded`.
3. *"makepkg cycle unmeasured, assumed 5–10 min"*. Measured: 98 s for a full build, 8.8 s for a rebuild when only QML changed.
4. *"Second menu may be expensive"* (R14). Measured: +4.3 MB RSS and +3 ms to construct.
5. *"R24 needs jq edits of shell.json"*. Omarchy's plugin registry already moves the bar entry on disable and enable.

**Alternatives evaluated and rejected (evidence in R12):**
- canvas.lua rebinding the triggers
- one Omnibar that applies its skin only on canvas
- a lazily loaded omnibar (Loader)
- Omarchy's plugin system: it has no per-context menu support at all

## 2. Requirements you can delete or change

### R8 (hyprland): "fresh after SUPER+L". Premise CONFIRMED (the cache does go stale); keep R8 and fix the approach

**Evidence that Hyprland sends no layout event:**
- Hyprland v0.57.2 source (`src-ref` tarball, since deleted) posts these socket2 events and no others:
  `activewindow(v2) bell changeworkspaceid closelayer createworkspace(v2) custom destroyworkspace(v2) focusedmon(v2) fullscreen kill lockgroups minimized moveintogroup moveoutofgroup movewindow moveworkspace(v2) openlayer pin renameworkspace screencast(v2) submap togglegroup urgent windowtitle(v2) workspace(v2)`
  plus `configreloaded` (ConfigManager.cpp:826) and `changefloatingmode` (LayoutManager.cpp:48).
- None of them is a layout event. The web search ([wiki.hypr.land/0.57.0/ipc](https://wiki.hypr.land/0.57.0/ipc/), [wiki.hypr.land/ipc](https://wiki.hypr.land/ipc/)) found none either.

**Evidence from Quickshell** (`src-ref/connection.cpp` at commit 2b4501a = installed 0.3.2.r7):
- `lastIpcObject` is replaced only in `refreshWorkspaces()` (l.660–702).
- That function is called only on `configreloaded` (l.288), a new workspace (l.362), `fullscreen` (l.488), or from QML.
- l.661 drops a refresh while another is in flight.

**Who refreshes in the live shell:**
- `Workspaces.qml:206-211` refreshes on `workspacev2` (focused), `moveworkspacev2` and `changeworkspaceid`.
- `Bar.qml:1715-1720` refreshes on `fullscreen`, `activewindowv2` and `moveworkspacev2`.
- The layout scripts call `omarchy.workspaces refresh` and `omarchy.dock refresh`, and those re-run `omarchy-hyprland-workspace-layout-current`. They do not refresh Quickshell.

So after SUPER+L with no focus change, the cache keeps reporting the old layout.

**Measured costs of getting the true layout at open time:**

| Method | p50 | p95 | n | Source |
|---|---|---|---|---|
| Raw Hyprland socket `j/activeworkspace` | 0.029 ms | 0.038 ms | 200 | `spikes/sock_latency.out` |
| `Hyprland.refreshWorkspaces()` → `lastIpcObjectChanged`, inside Quickshell | <1 ms | 1 ms | 100 | `spikes/ipc_probe.out` |
| Prototype open-to-pick | 1–10 ms | — | 6 | `spikes/switch_proto.out` |
| Spawned `hyprctl -j activeworkspace` | 3.77 ms | 4.8 ms | 50 | `spikes/sock_latency.out` |
| `omarchy-hyprland-workspace-layout-current` | 7.1 ms | — | — | `spikes/sock_latency.out` |

In the prototype, the 10 ms open-to-pick figure came while startup work was still running.

**Proposed new text:**
> On every open the switch calls `Hyprland.refreshWorkspaces()` and picks when the focused workspace's `lastIpcObjectChanged` arrives (fallback: 50 ms timer, cached value). It does not depend on any event, so it also covers the bar's layout button (stock `omarchy-hyprland-workspace-layout-toggle`, `Workspaces.qml:182`) and `omarchy-canvas default`.

- Status → `validated` (implementation folded into R12).
- The live test is optional, because the design is correct whether or not the cache is stale. If you want it anyway: `spikes/live_r8_test.sh`.
  - It runs read-only observers: a socket2 logger plus `qsipc` in passive mode, mirroring the shell's own refresh triggers.
  - It then runs `omarchy-canvas-layout-toggle` (canvas → dwindle) and restores with `omarchy-canvas-layout-toggle back`.
  - **Pass** means the probe logs `cached focused now 1:dwindle` within about 100 ms.
  - Restore check: `hyprctl -j activeworkspace | jq .tiledLayout` returns `"canvas"`. The `back` step may delete `~/.local/state/omarchy/workspace-layouts/1.lua`, because canvas is already the default. The behaviour stays the same.

### R9 (hyprland): "special/multi-monitor". Premise. **Delete** (fold one clause into R12)

- **Special workspace clause contradicts the canvas plugin.**
  - The plugin calls a workspace canvas by its *numbered* workspace even while a special workspace is showing: `session.cpp:1194-1198` (`activeNumberedWorkspaceId`), which drives `canvas_state()` and the gestures.
  - Quickshell's `focusedWorkspace` is also the monitor's normal active workspace.
  - Treating special as "not canvas" would add code (reading `monitor.lastIpcObject.specialWorkspace`) just to disagree with the plugin.
- **Multi-monitor needs no code.**
  - `Hyprland.focusedWorkspace` is the focused monitor's workspace.
  - `OverlayWindow` maps on the focused output (`Ui/OverlayWindow.qml:8-9`).
- Proposed: delete R9. R12 says "the focused monitor's active workspace, as Hyprland.focusedWorkspace reports it".

### R12 (switch): "switch QML". Premise kept after alternatives; scope revised

**Prototype.** Written and run: `spikes/MenuSwitch.prototype.qml`, 52 lines with comments. It was loaded through a `Loader`, as `shell.qml:1491` loads plugins, with the overlay window stubbed and `visible: false`. Results (`spikes/switch_proto.out`):
- toggle on the live canvas workspace → omnibar `opened=true`, and a second toggle closes it
- forced dwindle → stock
- a `select` dmenu on canvas → omnibar in `select` mode, and cancel wrote the `doneFile`
- two `open()` calls in one turn → both delivered, and the last route (`system`) wins
- double `close()` is safe
- an `input` dmenu arriving while stock is open goes to stock
- the switch itself loaded in 99 ms, including both menus (first load of all types)

**Alternatives, each with the requirement it fails:**
- **(a) canvas.lua rebinds the menu triggers per workspace.**
  - What works: a function bind can decide at press time with `hl.plugin.omarchy_canvas.state()` (`dispatch.cpp:67,127`), the same pattern as canvas.lua's SUPER+F.
  - Fails R6: only key binds are covered.
    - The bar button calls `shell.toggle("omarchy.menu")` (`plugins/menu/BarWidget.qml:20`).
    - `omarchy-menu` and every dmenu script call `omarchy-shell shell summon|toggle omarchy.menu` (4 toggles, 3 summons, 1 hide, 1 call in `/usr/share/omarchy/bin`).
    - So on canvas, pickers would open in the stock menu.
  - Fails R4: the omnibar's follow-up pick (`Omnibar.qml:258-270`) needs the picker in the omnibar.
  - Also costs more: about 12 menu binds to rebind (`bindings/utilities.lua:3-110`), plus a second, non-clone menu plugin with its own global shortcut.
- **(b) One Omnibar that applies its skin only on canvas.**
  - `onCompleted` replaces about 12 stock bindings, re-anchors the card, reparents the header, swaps the delegate and list direction, and forwards keys (`Omnibar.qml:431-467`).
  - Undoing that needs copies of stock's binding expressions (`Menu.qml:132-138,1498-1499`). Those copies drift from stock, which fails R16.
- **(c) Load the omnibar lazily with a Loader.**
  - It would save only 4.3 MB (see R14).
  - The first canvas open would pay about 25–35 ms to construct, and the `when:` guards land about 110 ms later.
  - On this laptop canvas is the default (`default.lua`), so the omnibar is the menu that is always used.
  - Rejected.
- **(d) Omarchy's plugin system.**
  - `resolveEnabledId` returns the first enabled clone, with no context (`PluginRegistry.qml:175-185`).
  - `shell.qml` has no per-workspace selection anywhere.
  - Web search found nothing comparable: [quickshell-overview](https://codeberg.org/fsilly/quickshell-overview), [hyprshell](https://docs.rs/crate/hyprshell/4.10.6/source/README.md) and [caelestia](https://github.com/dim-ghub/caelestia-shell) have no per-workspace menu. Keeping custom code is justified.

**Scope changes:**
- `edit` stays at 4 min: the prototype can be ported as-is, minus `forceLayout`.
- `build_test`: "offscreen quickshell load" is CONFIRMED_INFEASIBLE.
  - `QT_QPA_PLATFORM=offscreen quickshell -p qsroot` → `Type OverlayWindow unavailable … No PanelWindow backend loaded`.
  - Use instead either live cycles, or the windowless Wayland harness (`qsroot2`, `PanelWindow` stub with `visible: false`, about 5 s per run).
  - Keep 6 min.
- `risk` goes from Medium to Low: the host contract is fully mapped (see R10).

**New text:**
> MenuSwitch.qml (`entryPoints.menu`) declares a Stock.Menu and the Omnibar with `shell`/`manifest`/`omarchyPath` bound through. `opened = stock.opened || omni.opened`. `open(payload)` queues the payload, refreshes Hyprland's workspaces (R8), then delivers it to whichever menu is open, otherwise to the omnibar if the focused workspace's `tiledLayout` is `"canvas"`, otherwise to stock. `close()` clears the queue and closes both. `refresh()` forwards to both. `ping()` returns `"ok"`.

### R15 (switch): "pickers". Premise. **Simplify**

- Keep: dmenu payloads follow the same rule. In the prototype a `select` on canvas went to the omnibar.
- Delete the "stays in the menu that ran the row" clause.
  - A row closes its menu (`resultProc`/`activateIndex`) *before* its script summons the picker, so stickiness would need memory and timeouts.
  - Both events happen on the same workspace, so the rule already gives the same answer.
  - The prototype's only stickiness is free: a payload goes to whichever menu is *open* (0 extra LOC).

### R18 (omnibar): "delete rounding swap". Premise holds; **fix depends_on**

- `roundOn` exits when `tiledLayout == canvas` (`Omnibar.qml:395`), so once the omnibar is canvas-only, lines 387–411 and 425 are dead.
- Canvas looks the same as today: the glow there already keeps square corners (comment at l.391–393).
- `depends_on: ["R21"]` is accidental ordering. The real dependency is **R12**: deleting the swap before the switch exists would break rounding off canvas.
- Proposed: `depends_on: ["R12"]`, scope unchanged (11 min).

### R19 (omnibar/server): "config rename". Premise. **Delete**

- It is inferred, not user-specified, and only cosmetic.
- `~/.config/alex.omnibar` holds `server-url`, `server-token`, `typesafe-key` and `jev-model`, which `deploy.sh` reads (l.8-31).
- Renaming touches 2 FileViews plus `deploy.sh`, and the planned "moved once by enable" would keep migration code in a system package's `enable` forever, all for one laptop.
- The path works unchanged on other machines (`deploy.sh` writes it).
- If you still want the new name: one manual `mv` inside R24, with no code. Proposed: delete R19 and save 9 min.

### R20 (package): "subtree move". Premise validated; **scope down**

- Spike, in a `git clone` copy of omarchy-canvas:
  - `git subtree add --prefix=shell/omnibar ~/git/omarchy-omnibar main` took **0.128 s**.
  - It created 1 merge commit (83 commits total = 22 + 60 + 1) and moved 30 files.
  - `git log --follow -- shell/omnibar/Omnibar.qml` shows all **20** of its commits.
  - `git blame` attributes **17** distinct original commits.
- Caveat: without `--follow`, `git log -- shell/omnibar/Omnibar.qml` shows only the add commit. Note this in CLAUDE.md.
- `plan/`, `server/` and `CLAUDE.md` land under `shell/omnibar/`. This is harmless:
  - CMake installs an explicit file list.
  - `omarchy plugin validate` passes on the whole repo used as a plugin folder (`validate/repo-as-plugin`, exit 0).
- Proposed `scope.breakdown`: `edit` 1 ("one subtree add; nothing to drop"), `build_test` 1, `verify` 2, so `first_pass_min` 4.

### R21 (package): "install/enable". Premise holds; **scope recalibrated**

**Measured** in a clone, `makepkg -f --noconfirm` with `BUILDDIR` and `PKGDEST` under `/tmp`, with no `-s` or `-i`:
- full build + check + package: **98.1 s wall** (661 s user, 12 cores, 71 ninja steps)
- rebuild with only QML touched: **8.8 s** (`ninja: no work`, ctest 6.35 s for 16 tests, the rest is zstd of a 20 MB package)
- `tests/cli_test.sh` (hermetic, all stubs): **2.7 s**, 58 checks OK

**Edit work:**
- 2 `install(FILES …)` lines: QML + `glow-bridge.py` + manifest, and i18n. Follow the `glasses-time` precedent, `CMakeLists.txt:121-124`.
- An `omnibar_add`: `glasses_time_add`-style multi-file copy plus the `clone_add` enable retry loop, about 10 LOC.
- `clone_remove omarchy-canvas.omnibar` in disable.

**Manifest** (`validate/omarchy-canvas.omnibar`):
- id `omarchy-canvas.omnibar`
- `entryPoints.menu: MenuSwitch.qml`
- keep `bar-widget`, `keepLoaded` and `clonedFrom: omarchy.menu`

**Proposed scope:** `edit` 5, `build_test` 3 ("1 full makepkg 98 s + cli_test 3 s + 1 retry"), `verify` 5, so `first_pass_min` 13 (was 20). `depends_on` [R20, R12] are true dependencies: the files, and the entry-point file.

**Scope-model rate change:** "makepkg -si of omarchy-canvas: ASSUMED 5 min" becomes "makepkg build MEASURED 98 s full / 8.8 s QML-only (no install); `pacman -U` is the sudo human gate".

### R24 (package/host): "migrate laptop". Scope. **Simplify** (no `shell.json` edits)

- Omarchy's plugin registry already moves the bar entry:
  - Disabling a clone puts its source back in the clone's bar slot, settings included (`restoreCloneSource`, `PluginRegistry.qml:462-496`).
  - Enabling a clone that has `bar-widget` replaces the source's bar entry with the clone's id (`PluginRegistry.qml:563-571`).
  - It also maintains `disabledPlugins` and `cloneSourceRestores`.
- Live `shell.json` (read-only check):
  - bar holds `alex.omnibar`
  - `disabledPlugins` contains `omarchy.menu`
  - `cloneSourceRestores` contains `alex.omnibar`
  - This is exactly the state the registry manages.
- The order matters because of R11.

New text (human gates):
```
sudo pacman -U <pkg>
omarchy plugin disable alex.omnibar
omarchy-canvas enable
omarchy plugin remove alex.omnibar
omarchy restart shell
```

Proposed scope: `edit` 0, `build_test` 3, `verify` 4, so 7 min (was 10).

### R25 (server): "move server". Premise. **Delete**

- `server/` already arrives at `shell/omnibar/server/` with R20, it is not installed (explicit CMake list), and validate passes with it present.
- A second move would add a commit and break the `--follow` chain for no gain. Saves 5 min.

### R28 (cross): "docs/plan move". Scope. **Shrink**

- `plan/` and `CLAUDE.md` already land in `shell/omnibar/` with R20, and `render.sh` works there (it cds into its own directory). Claude Code loads the nested CLAUDE.md when working in that folder.
- The only real work: rewrite the "Plugin dev loop" section for the canvas install path, `OMARCHY_CANVAS_OMNIBAR`, and `log --follow`.
- Proposed: `edit` 3, `build_test` 0, `verify` 1, so 4 min. `depends_on` [R20, R23].

### R29 (cross): "tests". Premise of the QML part: CONFIRMED_INFEASIBLE in CI; **rescope**

- The offscreen load fails, as shown under R12. A Wayland-connected harness cannot run in `ci/` containers.
- Keep only `cli_test.sh` checks, mirroring the dock checks (`cli_test.sh:26-30,144-146`):
  1. enable copies the omnibar folder (QML + i18n + py), not as a link
  2. enable calls `omarchy plugin enable omarchy-canvas.omnibar`
  3. disable removes the folder
- That is about 8 LOC.
- Proposed: `edit` 2, `build_test` 1 (2.7 s run), `verify` 1, so 4 min. `depends_on: ["R21"]` only. R12 is not needed, since cli_test never loads QML.

### R5 (intent): "canvas-only install". Premise. **Status → `needs-you`**

- It is a real product loss: stock-Omarchy machines lose the omnibar, and so does any machine whose Hyprland build no longer matches the plugin, because `tiledLayout` then falls back to dwindle and the switch picks stock.
- Spikes cannot decide it. Confirm it, or keep the old `alex.omnibar` repo frozen as the stock-Omarchy fallback, which costs no code.

## 3. Requirements you validated

| R# (section) | Premise / scope | Evidence |
|---|---|---|
| R1, R2, R3 (intent) | premise kept (user-specified outcomes; the means were challenged under R12) | R3 is satisfied by this round: every risk was spiked, and none needs a live change. |
| R4 (intent) | premise kept; becomes `validated` once R12 ships | Omnibar code runs in the same instance, unchanged. Follow-up picks still work because dmenu payloads route by the same rule (prototype: `select` on canvas → omnibar). The only new latency is 1–10 ms at open. |
| R6 (entry) | validated, no work | Every trigger ends in `resolveEnabledId("omarchy.menu")`. Paths: global shortcuts (`shell.qml:1787-1788`, `helpers.lua:113-114`, `shortcuts` `menu root`…`learn.keybindings`), `omarchy-menu` (`shell toggle/summon/hide/call omarchy.menu`), `omarchy-menu-select:141` and `-input:53` (`shell summon omarchy.menu`), bar widget (`BarWidget.qml:20`). Correction: on canvas the 3-finger-down gesture does nothing (`canvas.lua`: `if canvas_state() == nil`), so it only opens stock off canvas. |
| R7 (hyprland) | validated, with a caveat | `focusedWorkspace.lastIpcObject` keys: `address,hasfullscreen,id,ispersistent,lastwindow,lastwindowtitle,monitor,monitorID,name,tiledLayout,type,windows`; live value `canvas` (`spikes/ipc_probe.out`). It is `undefined` for the first ~1 ms after start, and freshness is handled by R8. If the plugin is not loaded, Hyprland falls back to dwindle and the switch picks stock, which is the safe choice. |
| R10 (host) | validated, list complete | **Set when declared:** `omarchyPath`, `shell`, `manifest`, `barWidgetRegistry`, `pluginRegistry`, `service` (`shell.qml:1497-1507`), re-set on manifest rescan (1443-1446), so the children must *bind* to the switch's properties (prototype does). **Called:** `open(payload)` (`deliverIfLoaded` 1373-1389), `close()` on hide (1322), any method via `shell call` (`callIfLoaded` 1400-1413; `omarchy-menu refresh/ping` use it). **Read:** `opened` (`isPluginOpen` 1338). Nothing else in `shell/` touches menu internals. |
| R11 (host) | validated | `PluginRegistry.qml:175-185`, plus the migration order in R24. |
| R13 (switch) | validated | `Menu.qml` has no `IpcHandler`/`ShellIpc`/`GlobalShortcut` (grep); IPC and shortcuts belong to the host and are keyed by plugin id. The shared namespace `omarchy-menu` is harmless because only one menu is ever open (switch routes to the open one). The closed menu has no surface and so cannot take keyboard focus: `visible: shown && …`, `OverlayWindow.qml:157`. Watchers are 4 FileViews per instance plus the omnibar's 2. Nesting test: no warnings besides the spike's deliberate `/nonexistent` paths. |
| R14 (switch) | validated, plenty of headroom; lazy-load rejected | Hidden Wayland instance, RSS and PSS at 7.5 s, 3 runs each (`spikes/rss_runs.out`): empty 90.4 MB · stock ×1 114.7 · omnibar ×1 114.9 · stock ×2 119.2 · **stock + omnibar 119.2 MB → second menu +4.3 MB RSS / +4.1 MB PSS** (budget 30). Constructing the second instance takes **2–3 ms** vs 23–34 ms for the first (budget 100). Its guard batch lands ~30–40 ms after the first (async bash, ~110 ms wall). `omarchy-menu-keybindings --records` runs once more per `configreloaded` (25–32 ms, 0.01 s CPU). The live shell itself is 366 MB RSS. |
| R16 (stock) | validated | The prototype imports `file:///usr/share/omarchy/shell/plugins/menu` with no changes, so stock updates flow through. QML cache needs a shell restart, as today. |
| R17 (omnibar) | validated (was a non-risk) | An Omnibar nested in an `Item` found `panel/card/list/input/header = true` and printed no "stock menu changed" warning (`raw/nested.1.log`). `bar.data` is the Omnibar's own declared children, whatever its parent. |
| R22 (package) | validated | Copy of the omnibar with id `omarchy-canvas.omnibar` and kinds `menu,bar-widget`: `omarchy-plugin-validate` exit 0, and with `entryPoints.menu: MenuSwitch.qml` also 0. Negative controls: missing entry file exit 1, a symlink exit 1, `omarchy.*` id exit 1 (reserved). Validate does not check `keepLoaded` or `clonedFrom`. |
| R23 (package) | validated, scope kept (6 min) | A one-line env override follows the existing pattern (`bin/omarchy-canvas:28-46`). Without it, every omnibar edit needs a package build: 8.8 s, and `sudo pacman -U` too. `depends_on` R21 is a true dependency (`omnibar_add`). |
| R26 (server) | validated (unchanged) | Guards per commit 8b062d0. Spike runs with a missing `server-url` raised no errors. |
| R27 (cross) | validated | All repo spikes ran in `git clone` copies; the WIP edits and the worktree list are unchanged (checked at the end). |

**Scope-model notes:**
- `failure_multiplier` 1.3 is reasonable. The only multi-cycle items are R12 and R24, both live.
- The "Live cycle 2 min" rate stands. A shell restart was not measured, by the hard limits.
- New measured rates:
  - makepkg 98 s full / 8.8 s for QML only
  - cli_test 2.7 s
  - ctest 6.4 s
  - subtree add 0.13 s
  - hidden-Wayland QML harness about 5–9 s per run

**Revised dependency edges:** R18 depends on R12 (not R21). R29 depends on R21 only. R28 depends on R20 and R23. R25, R19 and R9 are removed. Everything else is unchanged.

**Spike artifacts** in `/tmp/claude-1000/canvas-q1/`:

| Path | What it is |
|---|---|
| `spikes/sock_latency.{py,out}` | Hyprland socket and process latency |
| `qsipc/shell.qml`, `spikes/ipc_probe.out` | Quickshell IPC probe |
| `spikes/run_variant.sh`, `rss_runs.out`, `raw/*.log` | RAM and startup runs |
| `qsroot2/` (stub `Ui/OverlayWindow.qml`), `spikes/switch_proto.out`, `spikes/MenuSwitch.prototype.qml` | Switch prototype |
| `validate/` | Plugin validation |
| `makepkg/{full,incr,incr2}.log` | Build timings |
| `spikes/cli_test.out` | cli_test run |
| `spikes/live_r8_test.sh` | Optional live test; it changes live state, so only the main agent should run it |
| `src-ref/{connection,workspace,monitor}.cpp` | Quickshell source |

The clone, the build tree and the Hyprland tarball were deleted after the spikes.
