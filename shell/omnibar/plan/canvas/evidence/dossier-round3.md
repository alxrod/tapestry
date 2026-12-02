# question-requirements dossier, round 3 (convergence): Omnibar into omarchy-canvas, canvas workspaces only

**Target:** `/home/alex/git/omarchy-omnibar/plan/canvas/{register,arch,flow-open}.json` at 05d7c1c.
- R9, R19, R23 and R25 were already deleted and are skipped.
- No `benchmark-checklist` skill is installed.
- Round 1 and round 2 numbers were re-run only where this dossier says so.

**Isolation:**
- Everything ran under `/tmp/claude-1000/canvas-q3/`. No git clones or worktrees were made, so there was nothing to remove.
- The QML spike re-used round 2's windowless harness, copied to `harness/` with its paths rewritten:
  - temporary HOME and XDG_RUNTIME_DIR
  - private D-Bus session
  - a read-only `hyprctl` guard
  - a stub Jev server
- Afterwards, nothing was left running except the live `quickshell -n -p /usr/share/omarchy/shell`. `/tmp/claude-1000/q3rt` was removed.
- `git -C ~/git/omarchy-canvas status`: still only ` M README.md` and ` M src/xreal.cpp`, one worktree. `~/git/omarchy-omnibar` is unchanged at 05d7c1c.
- `~/.config/omarchy/shell.json` changed at 10:41:42, from the glasses layout to the laptop layout. Canvas's own `bar laptop` did that when the glasses came off, not this round. Every command here only read it or wrote copies.

## Material change?

**No.**
- No requirement is added or deleted.
- No architecture or OSS change. Upstream `basecamp/omarchy` `PluginRegistry.qml` is still identical to the installed 4.6.0rc2 in `resolveEnabledId` and in all of the clone and enable logic, so there is still no context-aware clone routing to adopt.
- No risk verdict flips.
- No user decision is overridden.
- No `scope.first_pass_min` or `depends_on` changes.

Everything below is text or guard polish on R5, R10/R16, R18, R21, R24 and R28. Together with round 2, which had only small changes, this round meets the convergence condition.

## 1. Summary

**Verdict: converged.** Every new angle from the brief was checked against source or with a spike, and none changes the plan:

| Angle | Finding |
|---|---|
| Hyprland mismatch | Source-confirmed safe: a workspace whose layout is not loaded reports `"dwindle"`, so the switch picks the stock menu. New point: on this laptop nothing pins Hyprland, so an `omarchy update` can silently turn the omnibar off until canvas is rebuilt (R5 text). |
| Package upgrades / Omarchy update path | The copied plugin is never refreshed by `pacman -U`, and `omarchy plugin update` skips it. New code arrives only through `omarchy-canvas enable` followed by `omarchy restart shell` (R21 one-line `post_upgrade` echo, R28 text). |
| Shell rescan | Writing into a loaded plugin folder keeps the running instance (same kind, keepLoaded and sourceUrl). No mixed-version load is possible. |
| Uninstall without disable | The copy keeps working (its own files plus Omarchy's menu). Every workspace becomes dwindle, so the menu is always stock. |
| Disable / uninstall: alex.omnibar or stock? | Replayed on your real shell.json: you get stock, with the button at `left[0]`, which is Omarchy's default spot. |
| Your shell.json entries | `canvasGlasses: "left"` survives every step. Removing alex.omnibar first is equivalent to R24's four commands, but needs `--yes` (R24 text). |
| Plugin-id / i18n references in Omnibar.qml | Only `~/.config/alex.omnibar/server-{url,token}`, which is a path and not the plugin id, and `alex.omnibar-rounding`, which R18 deletes. Zero edits needed. i18n, the Jev server and the countdown were re-verified under the new id. |
| R18 deletion | Done in the harness: −24/+2 LOC; it loads, the glow still publishes its frame, and `hyprctl eval` is never called. |
| Working mode (XREAL row) | The live workspace in Working mode still reports `tiledLayout: "canvas"`, so the omnibar shows there too. |

**Footprint removable:** none beyond round 2. R24 loses one command, and the R18 code is now written (`/tmp/claude-1000/canvas-q3/r18.diff`).

**Top weak claims re-checked:**
1. **"tiledLayout falls back to dwindle" (R5, R7) was asserted, never shown. CONFIRMED from source.**
   - Hyprland 0.57.2 `src/ipc/s1/Commands.cpp:605-609` reports `algoMatcher()->getNameForTiledAlgo(&typeid(*TILED_ALGO))`. That is the algorithm actually running, not the configured name.
   - `src/layout/supplementary/WorkspaceAlgoMatcher.cpp:92-95`: an unknown name builds `DEFAULT_TILED_ALGO = "dwindle"`.
   - The canvas plugin throws in `PLUGIN_INIT` on a build-id, ABI or commit mismatch (`src/runtime.cpp:258-269`), so "canvas" is never registered.
   - Result: the switch sees `"dwindle"` and opens stock. No half-broken omnibar is possible.
2. **"The registry carries the bar entry to the new clone" (R24) was code-read only. CONFIRMED by replaying `setEnabled` itself.**
   - The `setEnabled` / `restoreCloneSource` functions were extracted verbatim from `/usr/share/omarchy/shell/services/PluginRegistry.qml` into node (`registry/replay.js`).
   - Replayed on copies of your shell.json in both the glasses layout and the laptop layout. Results in R24 below.
3. **"Stock off canvas is exactly Omarchy's" (R16). True only as far as it is true today.**
   - The inner Stock.Menu runs under the clone's scoped shell: `pluginShellFor` → `createScopedPluginShell`, with capabilities copied from `omarchy.menu` by `stampHostCapabilities`.
   - That is the same context alex.omnibar's inherited stock code runs in today, so nothing changes.

## 2. Requirements you can delete or change (all non-material)

### R24 (package) "migrate laptop". Scope text: 3 commands instead of 4, add `--yes`; minutes unchanged (7)

**Spike:** `cd /tmp/claude-1000/canvas-q3/registry && node replay.js shell.orig.json <steps>` (glasses layout). The R24 order and a remove-first order end in the same state:

```
start                           centerBegin[1]={"id":"alex.omnibar","canvasGlasses":"left"}           route alex.omnibar
remove:alex.omnibar             centerBegin[1]={"id":"omarchy.menu","canvasGlasses":"left"}           route omarchy.menu
enable:omarchy-canvas.omnibar   centerBegin[1]={"id":"omarchy-canvas.omnibar","canvasGlasses":"left"} route omarchy-canvas.omnibar
                                disabled [...,"omarchy.menu"]  restores [...,"omarchy-canvas.omnibar"]
```

- **Same result on today's laptop layout** (`shell.now.json`): `left[0]` goes alex.omnibar → omarchy.menu → omarchy-canvas.omnibar.
- **Wrong order (enabling canvas before alex.omnibar is gone):**
  - a second button appears at `centerEnd[3]`
  - routing stays on **alex.omnibar**
  - after the later disable, the button is left in `centerEnd` without its tag

  This confirms R11's order rule.
- **`omarchy plugin remove` already disables the plugin first** (`omarchy-plugin-remove`: `setPluginEnabled "$id" false`, then `rm -rf` for a git checkout, then `rescanPlugins`).
- **It fails when not run from a terminal unless given `--yes`:** "refusing to continue without confirmation; pass --yes".
- **Nothing is lost by removing it:**
  - `git --no-optional-locks -C ~/.config/omarchy/plugins/alex.omnibar status` is clean, at 8b062d0, an ancestor of the repo.
  - All 5 shipped files are byte-identical to `~/git/omarchy-omnibar`.
  - `$XDG_RUNTIME_DIR/alex.omnibar-rounding` does not exist, so the old code has no raised rounding left to undo.

**Proposed text:** `sudo pacman -U <pkg>; omarchy plugin remove alex.omnibar --yes; omarchy-canvas enable; omarchy restart shell` (remove before enable, R11).

### R5 (intent) "canvas-only install". Text added to a `needs-you` item; status unchanged

The installed package does not pin Hyprland, so **this laptop** is also exposed, not only "other machines":
- `pacman -Qi omarchy-canvas` shows `Depends On … hyprland`, with no version.
- The `.pkg.tar.zst` in `packaging/` (built 20:31, not the one installed at 21:21) does carry `hyprland=0.57.2-11` from `PKGBUILD package()`.
- So an `omarchy update` that moves Hyprland turns the omnibar off on this laptop. Canvas workspaces become dwindle and you get the stock menu, until `makepkg` and `pacman -U`.

This is safe (claim 1) and consistent with R2, but today's alex.omnibar survives Hyprland updates.

**Add to R5's text:** "including this laptop after a Hyprland update until the canvas package is rebuilt".

### R21 (package) "install/enable". Guard polish; scope unchanged (13)

**`packaging/omarchy-canvas.install`:**
- **`post_upgrade`** only says "reload Hyprland". Add: `run 'omarchy-canvas enable' and 'omarchy restart shell' to update the omnibar, dock and notifications`. Why it is needed:
  - `omarchy-plugin-update` skips folders without `.git` (`[[ -d $dir/.git ]] || continue`).
  - The shell keeps a loaded plugin whose kind, keepLoaded and sourceUrl are unchanged (`shell.qml:1436-1446`).
  - Quickshell 0.3.2 never clears its QML cache.
- **`pre_remove`**: add "the menu" to the list of things `disable` gives back.
  - If the package is removed without `disable`, the copied MenuSwitch keeps working: it imports only `/usr/share/omarchy/shell/plugins/menu` and its own files.
  - Every workspace is then dwindle, so the menu is always stock.
  - This is the reason to keep copying rather than symlinking. With a symlink, an uninstall leaves `omarchy.menu` in `disabledPlugins` and the clone with no manifest, so there is no menu at all.

### R18 (omnibar) "delete rounding swap". Fix the `why` text; minutes kept (11)

**Spike:**
- Deletion applied to the harness copy: `r18.diff`, −24/+2 LOC. It removes the comment block, `roundingFile`, `roundOn`, `roundOff`, `roundingApplied`, `syncRounding`, `roundProc`, and two call sites.
- `cd /tmp/claude-1000/canvas-q3/harness && bash run.sh r18 10` → exit 0 in **14.2 s wall** (`raw/r18.log`):
  - n=10 canvas opens all reach the omnibar, via the signal 10 of 10
  - the switch adds p50 0 ms / p95 1 ms
  - `ui.found=true`, and the i18n strings resolve
  - `glowFrame='eDP-1 580 691 760 335'`
  - `glow-bridge.py` running, and D-Bus `Frame -> ('eDP-1', 580, 691, 760, 335)`
  - after close, the bridge is gone and the name is `ServiceUnknown`
  - countdown cancelled by host hide; Shift reveal 9 rows; Esc
  - no QML warnings
  - the guard log has only `STUB xdg-terminal-exec --print-id` (19), so no `hyprctl eval`

**The `build_test` "offscreen load" is wrong:** offscreen loading is CONFIRMED_INFEASIBLE (R29). Change the `why` to "windowless harness run, 14 s measured".

The minutes stay at 11: the code is done, but 11 min is inside the register's ±50% band, so this is not a scope change.

### R28 (cross) "docs". Text polish; scope unchanged (4, depends on [R20, R21])

Add these to the CLAUDE.md dev-loop section:
- **Updates:** `pacman -U`, then `omarchy-canvas enable`, then `omarchy restart shell`. `omarchy plugin update` no longer applies.
- **Other machines that have alex.omnibar** use R24's three commands, in that order (R11).

### R10 / R16 (host / stock). Text polish

- **R16:** add "Runs under the clone's scoped shell with omarchy.menu's capabilities, as alex.omnibar's stock code does today."
- **R10:** add the known coupling. The switch forwards only `omarchyPath`, `shell` and `manifest`, which is all `Menu.qml:15-17` declares. If Omarchy's Menu.qml ever declares another property the host injects (`barWidgetRegistry`, `pluginRegistry`, `service`; `shell.qml:1500-1507`), the switch must forward it too. Do not add that code speculatively.

## 3. Requirements you validated

| R# (section) | Evidence this round |
|---|---|
| R1, R3 (intent) | User outcomes. Every risk is now spiked, and nothing blocks the merge. |
| R2 (intent) | Live, read-only check: `hyprctl canvas-status` shows workspace 1 in the Working-mode row (`rows:[{workspace:1,…scrollable:true}]`), and `hyprctl -j activeworkspace` gives `tiledLayout:"canvas"`. The row mode is inside `CCanvasAlgorithm` (`runtime.cpp:178-179` registers the typeid). So the omnibar shows in Map and Working modes alike. |
| R4 (intent) | Re-run through the switch under the new id (`raw/r18.log`): prewarm 14 POSTs for 14 omnibar opens, "weather in paris" → `dest=search`, top rows `omnibar.search` then `omnibar.ask`, countdown cancelled on host hide, Shift reveal, Esc, glow bridge, i18n. The Jev server path `~/.config/alex.omnibar/server-url` is a fixed path independent of the plugin id (`Omnibar.qml:96-97`, `server/deploy.sh:8` `CONF=$HOME/.config/alex.omnibar`): `server()` returned the stub URL. `risky()` matches row ids, not the plugin id. Stays `unconfirmed` until R24 is live. |
| R5 (intent) | Stays `needs-you`, with the text addition above. |
| R6, R7 (entry, hyprland) | Unchanged. R7's fallback is now source-confirmed (claim 1). Quickshell ignores `activespecial`, so `focusedWorkspace` stays numbered, which agrees with the plugin (R9 deletion still right). |
| R8, R12, R13, R14, R15, R17 | Re-run in passing (n=10, live canvas): switch p50 0 / p95 1 ms, 10 of 10 via the signal, open-to-pick 12–18 ms (the menu's own `open()`). Edge paths H5–H9 are the same as round 2. Not re-measured further. |
| R11 (host) | Replay above: two enabled clones give a duplicate button, and routing goes to whichever was scanned first. The order rule stands. |
| R20, R22, R26, R27, R29 | Unchanged from round 2. R29: `ci/linux-check-container.sh:63-71` still expects exactly 4 files. CI is manual (`ci/check.sh`; no `.github/`), and your `build-and-check-hygiene` rule requires checks that run to the end, so repairing the list stays in scope (6 min). |
| R21 (package) | Copying, not linking, is justified above. `clone_add` is idempotent on re-runs: an already-enabled clone that is on the bar gets no new entry, and its restore flag is unchanged (replay). |

**Scope model:** no change.
- Add the rate "windowless QML harness, 14.2 s at n=10" (round 2 measured 20–65 s for its longer runs).
- `failure_multiplier` stays 1.3. All edges unchanged: R12 → []; R18 → [R12]; R20 → []; R21 → [R20, R12]; R24 → [R21]; R28 → [R20, R21]; R29 → [R21].

**Live test for the main agent (not run here):** R24's 8-point checklist from round 2, plus three checks:
1. After `omarchy plugin remove alex.omnibar --yes`, `jq '.bar.layout.left[0]' ~/.config/omarchy/shell.json` returns `{"id":"omarchy.menu"}` (or the centerBegin entry with `canvasGlasses`).
2. After `omarchy-canvas enable`, the same check shows `omarchy-canvas.omnibar`.
3. After a later `omarchy-canvas disable` (optional), stock is at `left[0]`.

**Artifacts** in `/tmp/claude-1000/canvas-q3/`:

| Path | What it is |
|---|---|
| `registry/replay.js` | Verbatim registry replay |
| `registry/shell.orig.json` / `shell.now.json` | Copies of your shell.json |
| `registry/after-*.json` | Replay outputs |
| `harness/` | Round 2 harness with the R18 edit applied |
| `harness/raw/r18.log` | Harness run log |
| `r18.diff` | The R18 deletion |
| `Omnibar.orig.qml` | Omnibar.qml before the R18 edit |
| `src-ref/Hyprland-0.57.2/` | Hyprland source used for claim 1 |
| `src-ref/PluginRegistry.upstream.qml` | Upstream registry used for the OSS comparison |
