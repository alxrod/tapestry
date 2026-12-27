# Tapestry reference

The details behind the [README](../README.md): every feature, the glasses, XREAL, the Map's
colors, install and release internals, passkey-push, crash debugging, the source layout and the
checks. Contributors and agents working on the code: see [AGENTS.md](../AGENTS.md).

## Features

- **Map** (`SUPER+E`): every window on the workspace as a card on a scrolling, world-locked dotted
  ground. Pan (three-finger swipe, a mouse wheel, or a mouse's left- or middle-drag on the
  ground), drag, resize, and marquee-select windows (a trackpad's click-drag on the ground, or a
  right-drag on any device).
  Every window keeps a card of its own. A dragged card floats over the others; when you let go,
  each card it lands on moves the least it can from where it was to clear it (out whichever side
  is nearest, so a card it passed more than halfway goes to the far side). Once settled, cards
  never overlap and stay at least 24 px apart on screen at any zoom. Each time the Map opens, bare
  ground between cards wider than a new window closes up to that width around the working set, so
  scrolling from the first card to the last never shows only bare ground. The selected cards have
  Omarchy's window border; the rest a 1 px hairline. `SUPER+E` opens the Map from focus mode and
  never closes it: inside a window group it climbs one level ([Window groups](#window-groups)),
  and at the top it does nothing. Leave the Map with a three-finger swipe straight down, Esc, or
  by picking a card. A window whose card is off screen shows as its app's icon on that edge, at
  the card's height, with an arrow pointing out (past five on one side, the farthest share a
  "+N"); clicking one scrolls the Map to that window. On XREAL glasses these icons keep inside
  the safe area (below), clear of the black fade down the glasses' sides.
  `SUPER+Q` or `SUPER+W` closes the window whose card is under the pointer (its title bar
  counts); with the pointer over the bare ground, the bar or a dialog, they close nothing.
  To take windows that aren't next to each other, hold SUPER and click each card, as you'd
  Command-click on a Mac (click again to take one back out; a SUPER marquee, SUPER+right-drag
  with a mouse, adds what it touches): the picked cards get the border, the rest dim, and
  letting go of SUPER leaves the Map with just those, laid out the way their cards sit.
  `SUPER+A` picks every window at the level you're viewing (not a window group's card), so
  letting go of SUPER takes them all to focus mode; SUPER-click some before letting go to leave
  them out. Esc with SUPER still held drops the pick. In the Map, SUPER+click and SUPER+drag
  pick instead of moving or resizing the way Omarchy's SUPER mouse binds do elsewhere.
  An app launched from the omnibar while the Map is open comes up on its own in focus mode. If
  the app already has a window on this workspace, the omnibar doesn't launch it again: the Map
  glides to the card of the app's window you used last, then leaves the Map with just that
  window. This applies to apps that open a new window for each launch, such as a terminal or a
  browser, as well (`hyprctl tapestry-map app ID...`, with the window classes the app can have).
  Clicking a notification while the Map is open does the same with the window that sent it: the
  Map glides to its card, then leaves with just that window (`hyprctl tapestry-map window ADDR`).
  A sender on another workspace, or a click with the Map closed, is focused as Omarchy does.
- **Window groups**: Shift+click or Shift+marquee cards in the Map and let go of Shift to gather
  them into a named group, one card with its own Map inside. Groups nest. See
  [Window groups](#window-groups).
- **Focus mode**: the windows you select in Map are laid out as a row of columns that scrolls
  sideways with three fingers (below); the rest stay on the workspace, hidden, until you pick them
  in Map again. Three fingers up opens the Map; three fingers down do nothing on a
  tapestry (elsewhere they keep Omarchy's meaning: the Omarchy menu, switching workspace). With
  `laptop = false` in `tapestry-glasses.lua`, the laptop tiles focus mode with dwindle instead.
- **Corners**: windows on a tapestry, in focus mode and as cards in the Map, have the same
  corners as every other window: Hyprland's `decoration:rounding` (square in Omarchy). Set
  `hl.config({ plugin = { tapestry = { rounding = 12 } } })` to round them on tapestries only;
  a window rule's own rounding wins.
- **No floating windows**: on a tapestry every app window is a card in the canvas. One that a
  window rule floats as it opens (Omarchy floats its own TUIs and pickers by class) opens tiled
  instead, and the float toggle (keybind, `hl.dsp.window.float`, the float gesture) leaves a
  window there tiled. Real dialogs still float: a window with a parent (a file chooser), a fixed
  size or an X11 dialog type, and modal ones. A file chooser whose app names its parent only
  after it opens (folio's, Omarchy's default) shows as a tile for a moment, then floats, centred.
  Pinned windows (picture-in-picture) float too. Other workspaces float as Omarchy sets them.
  It needs two of the plugin's hooks, so off x86_64 windows float on a tapestry as anywhere.
- **Fourth layout**: `SUPER+L` cycles dwindle → scrolling → floating → tapestry per workspace,
  saved in Omarchy's own layout files. Each workspace is its own tapestry.
- **No dock**: Omarchy's dock never shows on a tapestry, not even at the screen edge;
  other workspaces keep it as set. `enable` installs `tapestry.dock`, a shell plugin that
  subclasses the built-in dock and only unmaps it on tapestries; `disable` gives Omarchy's
  back. A window minimized on a tapestry comes back from the dock on any other workspace.
- **Omnibar**: on a tapestry, `SUPER+SPACE` (and the bar's menu button, and every
  `omarchy-menu` picker) opens the omnibar, a single search line near the bottom of the screen
  whose results can be ranked by a Jev server; anywhere else it opens Omarchy's own menu,
  unchanged. `enable` installs `tapestry.omnibar`, which replaces the built-in menu and
  holds both; `disable` gives Omarchy's back. See `shell/omnibar/CLAUDE.md`.
- **Welcome window**: a setup checklist (each missing step with its own fix button, and the
  optional features: the wear detection switch, connecting a phone for passkeys) and a guided tour of the Map and focus mode
  on three practice windows. It opens the first time you're on a tapestry, at each login onto a
  tapestry, and on an empty one, until you tick "Don't show again", and always from Omarchy menu >
  Tapestry > Help or `tapestry welcome`. See [Welcome window](#welcome-window).

- **XREAL glasses**: plugging in XREAL glasses makes them the only display. The laptop panel turns
  off, and One, One Pro and 1S glasses switch to their 32:9 ultrawide mode (3840x1080 at 125%).
  Unplug them and the panel comes back.
- **Focus mode on the glasses**: the same row, at the same window widths, so plugging the
  glasses in or out leaves every window as wide as it was.

## Requirements

Omarchy on any channel, with Hyprland 0.56.0 or newer (`pacman -Q hyprland`): Omarchy 4.5 ships
0.56.2, Omarchy 4.6 (stable since 2026-12-05) and the rc and edge channels 0.57.2. The plugin is
built from one source tree for both; each release has a package for each channel's Hyprland build.
On an older Hyprland, update Omarchy (`omarchy update`).

[Agent computer use](#agents) needs Omarchy 4.6 or newer (Hyprland 0.57). On Hyprland 0.56
everything else works, and agent computer use is off: see [Agents](#agents) for why.

## ARM (aarch64)

The plugin builds and loads on aarch64 (Asahi on Apple Silicon), but Hyprland can install function
hooks only on x86_64: on any other CPU its `CFunctionHook::hook()` returns false without trying
([upstream issue draft](upstream-hyprland-aarch64-hooks.md)). The plugin then loads without
its ten hooks, and only what needs them is off:

| Off | Hook it needs | Without it |
| --- | --- | --- |
| Map | `renderWindow`, `damageSurface`, `damageWindow`, `recheckSolitary` | `SUPER+E` and three fingers up show a notification instead of opening it. Nothing is hidden without the Map, so every window on a tapestry stays tiled. |
| Glasses island | `renderLayer` | The bar on XREAL glasses stays whole. |
| Aspect lock in fullscreen | `setPositionGlobal` | A window tagged `aspect:WxH` fills the screen when fullscreen or maximized; tiled, it still keeps its shape. |
| Rounded corners | `renderWindow` | Windows on tapestries keep Omarchy's own corners. |
| Monitor hotplug crash guard | `invalidateMonitorGeometries` | Hyprland's own code runs, including the crash it guards against (unplugging XREAL glasses with the laptop panel off). |
| Agent dialogs parented late | `setNewParent` | A dialog whose app names its parent only just after it opens (folio's file chooser, Omarchy's default) doesn't become the agent's by that parent: it stays where it opened, over the user's windows, with their keyboard. A chooser parented before it opens (gtk's) is still the agent's. |
| No floating windows on a tapestry | `changeFloatingMode`, `setNewParent`, `commitWindow` | Windows float on a tapestry as on any other workspace: a window rule's float and the float toggle work as Omarchy sets them. |

Everything else works: the `tapestry` layout, `SUPER+L`, focus mode as a row, XREAL glasses,
the dock and the notifications. At load the plugin shows one notification naming what's off, and
`tapestry status` prints it too:

```
disabled (no hooks on this CPU): Map, glasses island, aspect lock in fullscreen, rounded corners, monitor hotplug crash guard, agent dialogs parented late, no floating windows on a tapestry
```

The plugin writes that list to `~/.local/state/tapestry/disabled-features` at each load, and
removes it when every hook installs. To try this path on x86_64, start Hyprland with
`OMARCHY_CANVAS_SIMULATE_NO_HOOKS=1` in its environment: the plugin still looks every hooked
function up (a Hyprland it wasn't built for still fails to load), but installs none.

## Install

On Omarchy (any channel), as your own user:

```sh
curl -fsSL https://github.com/alxrod/tapestry/releases/latest/download/install.sh | bash
```

Or download it, read it, then run it:

```sh
curl -fsSLO https://github.com/alxrod/tapestry/releases/latest/download/install.sh
less install.sh
bash install.sh
```

It takes about 30 seconds. `install.sh` reads your CPU and Hyprland's build ID
(`readelf -n /usr/bin/Hyprland`), downloads the latest release's `manifest.json`, and picks the
`omarchy-tapestry` package built for exactly that Hyprland, plus `passkey-push` and
`cable-uhid-bridge`. It checks each against the manifest's sha256, installs all three with one
`sudo pacman -U` (replacing `omarchy-canvas` if it is there), and runs `tapestry enable`, which
reloads Hyprland with the plugin loaded: no logging out.

On Hyprland 0.57 or newer it also readies coding agents (see [Agents](#agents)), so one install
is the whole setup:

- with the same `sudo`, `pacman -S --needed` installs what agent computer use needs from Arch's
  own repositories and isn't there: `uv`, `git`, `gcc`, `make` and `pkgconf` (installed
  explicitly, so `pacman -Qdtq` doesn't offer to remove them). Nothing comes from the AUR or an
  AUR helper. A failure here is a warning: Tapestry works without it;
- `tapestry enable` installs hypruse (from PyPI, pinned) and deskpilot (pinned) per user with
  `uv tool install`, and builds deskpilot's Hyprland plugin for the running Hyprland, which takes
  a minute or two once per Hyprland, so an agent's first click doesn't wait for it. A hypruse
  already on `PATH` (a package, your own `uv tool install`) is used as it is;
- it links the agent skills wherever Omarchy links its own, into every agent's skills folder (see
  "The skills" under Agents), so whichever agent Omarchy runs has them;
- it never picks or asks about a coding agent: that is Omarchy's, chosen in its Agents panel.

`tapestry status` shows each of these: the default agent, where each skill is linked (and
`tapestry refresh` when a link is missing), hypruse with a summary of `hypruse doctor`, and whether
deskpilot is installed and its plugin built or loaded. `tapestry enable` run by hand, without
`install.sh`, prints the exact `sudo pacman -S --needed ...` for whatever is missing, since
`tapestry` itself never runs sudo.

When the release has no package for your Hyprland (an unusual channel, or the hours right after a
Hyprland update, before the release catches up), it builds the release from source instead: it
clones the tag into `~/.cache/tapestry/src`, installs what the build needs with one `pacman -S`,
builds with `makepkg` and installs with one `pacman -U`. That takes a few minutes. It builds
`cable-uhid-bridge` too when the prebuilt one needs a library this system lacks: on Omarchy 4.5,
the OpenSSL 4 the release's bridge links.
`bash install.sh --source` always builds. It refuses, saying why, anything that isn't Omarchy, or a
Hyprland older than 0.56.0.

Its other options: `--no-enable` doesn't run `tapestry enable` afterwards, and `--update` updates an
installed Tapestry. The piped form takes options after `bash -s --`:

```sh
curl -fsSL https://github.com/alxrod/tapestry/releases/latest/download/install.sh | bash -s -- --no-enable
```

The packages aren't signed. What you get is checked against the sha256 sums in the release's
`manifest.json` (also in `SHA256SUMS`), downloaded over HTTPS from the same GitHub release.

```sh
tapestry enable     # once per user (install.sh runs it): loads the plugin, binds keys, adds Appearance > Workspace Layout > Tapestry
tapestry status
tapestry disable    # undo; tapestries tile like dwindle, and the plugin is unloaded
```

`disable` unloads the plugin. The config reload it runs unloads a plugin the config loaded, but
Hyprland leaves a plugin loaded with `hyprctl plugin load` (which `enable` does when the reload
didn't load it) in place, so `disable` then unloads it with `hyprctl plugin unload`, which runs
the same teardown.

From a checkout instead: `cd packaging/aur/cable-uhid-bridge && makepkg -si`, then
`cd packaging && makepkg -si`.

### Updates

`tapestry enable` adds a hook that `omarchy update` runs after updating the system:
`tapestry update --if-needed` (`tapestry rebuild` is its old name). When the latest release is
newer than what is installed, or Hyprland changed and the installed plugin won't load into it, it
downloads the matching packages and installs them (sudo is still fresh from the update), or builds
from source when the release has none for the new Hyprland, and shows a notification. Otherwise
it does nothing.

An update is finished only when Hyprland runs the installed plugin, and a running Hyprland keeps
the one it loaded. It keeps a plugin by its path: a config reload sees the same path in the config
and leaves the old code in place, and `hyprctl plugin load` of a path already loaded is refused
("Cannot load a plugin twice!"). So once a package replaces the plugin, the session runs the old
one until the next login. After every update (one that installed nothing too), `tapestry update`
compares the version the loaded plugin reports (`hyprctl plugin list`; the plugin builds it from
the PKGBUILD's `pkgver`, so the two can't drift) with the installed package's (`pacman -Q`, without
epoch and pkgrel). When they differ it prints, boxed, that the update is not finished and how to log
out, sends a critical notification, and exits 3; `tapestry enable` does the same instead of its
success line, and `install.sh` passes the 3 on. The post-update hook passes it to Omarchy, which
prints "Hook failed" under the message and goes on with the rest of `omarchy update`. With no
Hyprland to ask (a tty, ssh), no tapestry plugin loaded, or a package pacman doesn't list, there is
nothing to compare and it says nothing. `tapestry status` shows both versions and flags the
mismatch:

```
installed: yes (0.1.4-1)
loaded:    0.1.3 (STALE: 0.1.4-1 is installed; log out and back in to finish the update: omarchy logout)
```

The logout command it gives is Omarchy's own `omarchy logout` (which closes the apps, then runs
`uwsm stop`); without Omarchy's, `uwsm stop` when uwsm runs the compositor; else
`hyprctl dispatch 'hl.dsp.exit()'`. Hyprland 0.56 and 0.57 under a Lua config, as Omarchy's,
refuse the older `hyprctl dispatch exit`.

The update doesn't swap the plugin in the running session. Unloading it re-tiles every tapestry
as dwindle, closes the Map and drops the plugin's state under the user's windows; that is
`tapestry disable`'s job, asked for, not something to do in the middle of `omarchy update`. The
package's upgrade message (pacman prints it, with yay too) says to log out, so the update that
installs a new `tapestry` also tells the user, before that new `tapestry` has run.

On the AUR, yay upgrades the package after the post-update hook has run, so that update's hook
can't see it; pacman's upgrade message says to log out, and the next `tapestry update` or
`tapestry status` flags a session still on the old plugin.

Which it does depends on how Tapestry was installed: `install.sh` records `prebuilt` or `source`
in `~/.local/state/tapestry/install-source`. Without that file, a package `yay` lists as foreign
(the AUR) is rebuilt with `yay -S --rebuild omarchy-tapestry` when Hyprland changes, and a package
built by hand gets a message saying to rebuild it.

### Releases

A tag `v<pkgver>` runs `.github/workflows/release.yml`: for x86_64 and aarch64 (GitHub's
`ubuntu-24.04-arm` runner), and for the stable, rc and edge channels, it builds the packages in a
container that mirrors an Omarchy install on that channel (`ci/build-release.sh`), then publishes
them as a GitHub release with `manifest.json`, `SHA256SUMS` and `install.sh`. `passkey-push` (any
CPU) is built once, `cable-uhid-bridge` once per CPU. The bridge is built on stable, against
OpenSSL 4, which every channel serves, and its package depends on the OpenSSL it links
(`libssl.so=4-64` and `libcrypto.so=4-64`; a build on Omarchy 4.5 says `=3-64`).
`ci/build-release.sh` fails the build unless the bridge links OpenSSL 4, its package says so, and
it asks for no OpenSSL symbol newer than stable's `openssl` (4.1). Omarchy 4.5 (OpenSSL 3.6) can't
use the prebuilt bridge: `install.sh` builds the bridge there instead. The plugin's file name
carries the Hyprland build it loads into: `omarchy-tapestry-<ver>-<rel>-<arch>-hypr<12 hex>.pkg.tar.zst`.

Once that run is green, the release is published to the AUR, which is a required step of every
release: `packaging/aur/release.sh` writes the AUR recipe from the tag's tarball, the recipe is
committed, and `packaging/aur/release.sh --publish` pushes `omarchy-tapestry` (and
`cable-uhid-bridge` when its recipe changed) and checks that the AUR lists the new versions.
`packaging/aur/README.md` has the steps.

Every 6 hours `.github/workflows/hyprland-watch.yml` reads which Hyprland each channel (stable, rc,
edge) serves (`ci/hyprland-watch.sh`, from the repository databases), skipping a channel whose
Hyprland is older than the release's `min_hyprland`. One the latest release has no plugin for
gets one, built from that release's tag and added to it; the older entries stay, so machines that
haven't updated yet still find theirs.

To build a release's packages yourself (Docker; an arm64 host builds aarch64 natively):

```sh
ci/build-release.sh --bridge stable x86_64 out/x86_64-stable
ci/build-release.sh --bridge stable aarch64 out/aarch64-stable
ci/build-release.sh --passkey rc x86_64 out/x86_64-rc
ci/build-release.sh rc aarch64 out/aarch64-rc
python3 ci/release-manifest.py --out out/release --tag v0.1.0 --version 0.1.0-1 out/*/fragment-*.json
```

### From omarchy-canvas

Tapestry used to be called omarchy-canvas, and its layout "canvas". The package replaces
`omarchy-canvas` (yay needs `--useask` to swap them unattended). Then `tapestry enable` moves each
user over, and does nothing more once that is done:

- removes the old toggles stub, the old post-update hook and the old menu row;
- saves workspaces and the default that were canvas as tapestry;
- moves `~/.local/state/omarchy-canvas` (your laptop theme and the logs; wear
  detection is off by default now, so an old "off" flag is deleted) to `~/.local/state/tapestry`,
  and `~/.config/hypr/canvas-glasses.lua` to `tapestry-glasses.lua` unless you already have one;
- disables and deletes the `omarchy-canvas.*` shell plugins, and renames their bar entries in
  `~/.config/omarchy/shell.json` to `tapestry.*`, keeping the bar as it was.

## passkey-push

Sign in with your phone's passkeys by tapping a notification instead of scanning a QR code. It
ships as its own package, `passkey-push`, which `omarchy-tapestry` depends on and the same
PKGBUILD builds. When a site asks for a passkey, [cable-uhid-bridge](https://github.com/baseman70/cable-uhid-bridge)
(a virtual USB security key) makes the phone's `FIDO:/` link, and `passkey-push` sends it to your
phone through [ntfy](https://ntfy.sh), [Bark](https://github.com/Finb/Bark) (iPhone), or both.
On Omarchy 4.5 it sends through ntfy only: Bark needs OpenSSL 4, which Omarchy 4.6 (stable since
2026-12-05) serves.

Installing it sets nothing up. Each user who wants it runs:

```sh
passkey-push pair                  # or "Connect phone for passkeys" in the app launcher
passkey-push unpair                # undo; --keep-settings keeps the topic and Bark keys
```

`pair` can run any number of times. It creates `~/.config/passkey-push/env` (mode 600) with an
ntfy topic, enables the `cable-uhid-bridge` and `passkey-push` user services, and adds
`--load-extension=/usr/share/passkey-push/chromium-extension` to `~/.config/chromium-flags.conf`.
Restart Chromium afterwards. With Omarchy, it also copies the "Connect your phone" panel into
`~/.config/omarchy/plugins/alex.passkey-push` and enables it, and adds a Passkeys row to the
Omarchy menu. It then connects a phone, in that panel or in the terminal
(`pair --terminal`). Once the phone taps the test notification, `~/.config/passkey-push/connected`
lists the app it came through (`ntfy` or `bark`); a new ntfy topic takes `ntfy` off the list, and
`unpair` removes the file, with `--keep-settings` too, since the watcher is off. The welcome
window's passkey row reads it. To share one phone subscription between laptops, pair the others with
`NTFY_TOPIC=<the first laptop's topic> passkey-push pair`. Remove the package only after
`passkey-push unpair` for each user.

**On the glasses.** A QR code is no use on XREAL glasses, so while they show (tapestry writes
`glasses` to `~/.local/state/tapestry/screen`) the bridge's QR window stays hidden and a
notification takes its place: "Pushing a notification to your phone", naming the site, then
"Check your phone" once the push is out, or why it failed. Its **Cancel sign-in** button cancels
exactly as the window's own Cancel does; dismissing the notification cancels nothing. It closes
when the sign-in ends. If the laptop screen takes over meanwhile (the glasses unplugged, or off
the head), the QR window comes back in front. On the laptop, nothing changes: the QR window
shows, with no notification, and the push goes out either way.

The notification gets through Do Not Disturb and fullscreen windows: tapestry's notifications
plugin lets app `passkey-push` through quiet, since the user started that sign-in a moment ago,
and keeps Omarchy's rule for everything else. A notification server that silences it anyway
(Omarchy's built-in one, say) closes it at once; a notification gone within a second of showing,
not by its button, or one that can't show at all, brings the QR window back in front instead, so
its own Cancel and status are on screen. Dismissed later, it still cancels nothing and shows nothing.

How: `tapestry.lua` has a window rule, on only while the glasses show and passkey-push is set up,
that opens the window (app id `cable-uhid-bridge`) on the hidden special workspace
`special:passkey-push`, without focus, so it never flashes up. It is only hidden: the bridge
counts the window closing as a cancel, so Cancel sign-in closes it, and the rule's
`render_unfocused` keeps it drawing so it acts on that close. `tapestry bar` switches the rule as
the screen changes. Without the rule (tapestry's config not loaded yet), passkey-push moves the
window there itself, after it has shown for a moment.

Other commands: `passkey-push test` sends a test notification; `passkey-push check-extension`
tells you whether Chromium loaded the extension. Logs:
`journalctl --user -fu passkey-push -u cable-uhid-bridge`.

## The glasses' look

While XREAL glasses show, the desktop is in the glasses theme, the bar is gathered into an island
at the clock, and the ground is black with dots: black is unlit and see-through on the glasses.
While the laptop shows (the glasses unplugged, or off the head), it is in your own theme. The
theme follows the screen each time it changes: putting the glasses on or plugging them in switches
to the glasses theme and remembers the theme it replaced as your laptop theme; taking them off or
unplugging them switches back to it. A theme you pick while the laptop shows becomes your laptop
theme. One you pick while wearing the glasses does too, and the glasses go back to the glasses
theme (`enable` adds an Omarchy `theme-set` hook for this).

The glasses always use one theme, so they look the same whatever your own theme is. It is
Omarchy's light Lupine unless you choose dark: Tapestry > Dark Glasses Theme in the Omarchy menu,
or `tapestry glasses-theme dark`, makes it Omarchy's Vantablack, white text and grey accents on a
pure black background. Black is unlit on the glasses, so in Vantablack windows let the room show
through and only their text and edges light up. Tapestry > Light Glasses Theme (`tapestry
glasses-theme light`) goes back to Lupine. Tapestry > Laptop Theme on Glasses (`tapestry
glasses-theme laptop`) turns the theme switch off: the glasses keep whatever theme the laptop has,
a theme picked while wearing them stays, and the glasses look like the laptop: the ground is your
wallpaper under its dots, as on the laptop (below), and the bar stays a full-width strip, its
widgets still gathered by the clock. `dark_ground` and `island` don't apply then. The island isn't
kept over the wallpaper: the wallpaper under the bar can only be shown fully blurred, and it would
meet the barely softened wallpaper below at a visible seam. `tapestry glasses-theme` prints the choice and
`tapestry status` shows it. Chosen while the glasses show, it applies at once and unplugging still
gives back your laptop theme; chosen while the laptop shows, it applies the next time the glasses
take over. The choice is the flag `~/.local/state/tapestry/glasses-theme-dark` (or `glasses-theme-laptop`), kept across
reloads, logins and `disable`; `tapestry.lua` hands it to the plugin as `glasses_laptop_theme` on
every reload, and each choice reloads. The ground is black with either glasses theme. A theme change takes Omarchy several seconds, so the
screen shows first and restyles a moment later; the glasses keep their scale through the reload
that ends it. Without glasses Tapestry leaves your theme alone: the ground under the Map and
behind focus mode's tiles is your theme's wallpaper with the dots on top, scrolling with the Map
while the wallpaper stays put. At rest the wallpaper is slightly dimmed and softened; while the Map
moves it blurs fully (Hyprland's `decoration:blur` size and passes), easing back a moment after it
stops. The dots there are white or black, whichever stands out more against the part of the
wallpaper under them (read from `~/.local/state/omarchy/current/background`, again whenever it
changes). Their colors are chosen when the Map settles and repeat every screen's width and height;
while it moves each dot keeps its color, so the pattern travels with the dots, and they are
colored afresh once it stops. On the glasses the ground stays black, unless they keep the
laptop's theme.

A theme can set the Map's colors itself, with these keys in its `colors.toml` (they keep their
`canvas_` names, so themes that set them still work):

```toml
canvas_map_bg = "#ececec"       # the plain ground (glasses with glasses_dark_ground off) and behind cards (default: the theme's background)
canvas_map_dot = "#c6c6c6"      # its dots (default: the background, 12% toward the foreground)
canvas_titlebar_bg = "#ffffff"  # card titlebars (default: the theme's lighter_background)
canvas_titlebar_fg = "#212121"  # their text (default: the theme's foreground)
```

The plugin only loads into the exact Hyprland build it was compiled against, so it has to be
rebuilt after every Hyprland update. `enable` adds an Omarchy post-update hook
(`~/.config/omarchy/hooks/post-update.d/60-tapestry`) that does it during `omarchy update`:
`tapestry rebuild` compares Hyprland's build ID with the one compiled into the plugin and runs
`yay -S --rebuild omarchy-tapestry` when they differ (`omarchy update` keeps sudo alive and runs the
hook after the system packages). The hook also runs `tapestry refresh`, which brings the
shell plugins copied into `~/.config/omarchy/plugins` up to date with the package; the plugin does
the same each time it loads. `packaging/.omarchy/package.json` declares `rebuild_on: ["hyprland"]`
for a package repository that rebuilds on Hyprland changes, as Omarchy's own does for its
titlebars plugin.
The package depends on `hyprland` without a version: an exact version would make pacman refuse
Hyprland upgrades, stopping `omarchy update` before anything could rebuild the plugin. Between a
Hyprland upgrade and the rebuild, the plugin's own build ID check keeps it from loading.

## XREAL glasses

The detection and the ultrawide switch come from HoloDesk (`holodesk-os`, `docs/xreal-glasses.md`),
where they were measured on a One Pro.

- **Detection**: a monitor whose EDID says manufacturer `MRG` (Nreal, XREAL's former name). One,
  One Pro and 1S are told apart by product code (`0x4100`-`0x4102`) or a name starting
  `XREAL One` or `XREAL 1S`. Other XREAL glasses, such as the Air line, only turn the panel off.
- **Panel off**: what Omarchy's `omarchy-hyprland-monitor-internal off` does (its toggle file and a
  reload), once per plug, without its "Laptop display disabled" notice, which would sit on the
  glasses as they come up. Turning the panel back on from Omarchy's menu sticks until you plug the
  glasses in again. Unplugging gives the panel back through Omarchy's monitor watcher. With the
  panel mirrored, Omarchy's own command decides.
- **Ultrawide**: the glasses start in 1920x1080 on every plug. `/usr/lib/omarchy-tapestry/xreal-ultrawide`
  asks them for ultrawide over their USB network link (TCP 52999), once per plug. It waits until
  the glasses announce they have started (a mode change before that left a One Pro on software
  2.1.0 without working buttons, or off USB), then on software 2.x turns on the ultrawide flag,
  which takes them to curved 32:9 in one step. On software 1.x it sends the display configuration
  first, then the flag. It only sends settings their own menu uses, and only from a known regular
  mode. It never opens their HID interface, which carries firmware updates. Plug to 32:9 takes
  about 5 seconds on software 2.1.0.
- **Black until ready**: from the plug, the glasses stay black, cursor included, until they are
  back in ultrawide with the 125% scale applied and the bar's island in place, so the 1920x1080
  desktop, the bar finding its shape and the scale change happen out of sight. The glasses need a
  picture to start, so black is what can be hidden; without one they show their own "no signal"
  screen. It lifts after 12 s whatever happens, or at once when the switch has nothing to do.
  What happened at the last plug is in `~/.local/state/tapestry/xreal-plug.log`.
- **The edge fade**: the glasses' picture fades to black down its left and right sides, so it
  dissolves into the dark (black is see-through on them) instead of stopping at a hard line. The
  fade is the last thing drawn in each frame, over everything, the shell included, easing in
  (smoothstep: half black halfway across it), and around rounded corners that carry it a way
  along the top and bottom. How wide it is follows the screen's shape: an ultrawide picture
  spreads its sides out to where the glasses show them worst, while a standard one sits in the
  middle of the view and keeps nearly all of its width. On a 32:9 screen (or wider), such as One
  Pro glasses in ultrawide, the fade is 15% of the screen's height at each side and the corners
  another 15%; on a 16:9 or 16:10 screen, a fifth of that (3% of the height, so 32 px at 1080 and
  36 px at 1200); in between it grows with the aspect ratio (21:9 gets about half). The aspect
  ratio, not the screen's size or scale, so a scale change doesn't change it.
  `xreal_edge_fade` and `xreal_edge_fade_corner` set the ultrawide figures, and narrower screens
  scale from them; 0 turns it off.
- **The safe area**: what Tapestry draws itself, and the shell plugins it installs, keep out of
  the dark part of the fade. The plugin works out, from the fade as it is drawn, insets from each
  edge that leave a rectangle where the fade is never more than half black: from the side, where
  the fade falls to half (halfway across it) and 16 px more, and at the top and bottom only what
  the rounded corners need there. The inner half of the fade, at most half black and quickly
  clearing (a quarter of the way further in, 16%), stays usable. On One Pro glasses in ultrawide
  at 125% that is 81 px at the sides and 53 px at the top and bottom, and the top and bottom
  insets matter only within 131 px (`reach`) of a side: UI centered on the top or bottom edge
  needs none. On a standard screen, such as 1920x1200 unscaled, it is 34 px at the sides and none
  at the top and bottom (`reach` 48); One Pro glasses at 1920x1080 and 125%, 29 px. Every other
  screen's insets are 0, so nothing moves on the laptop. The Map's off-screen window icons
  sit inside it; the notification deck in its top-right corner (when the bar isn't gathered)
  stands in from the side and, there, from the top; the omnibar's card keeps inside it wherever
  it is placed; a dock on the left or right edge stands in from it (on a workspace that isn't a
  tapestry; on a tapestry the dock is hidden). `hyprctl tapestry-safe-area` prints every
  screen's, and the plugin writes the same to `$XDG_RUNTIME_DIR/tapestry/safe-area.json`
  whenever one changes, which the shell plugins watch:
  `{"DP-3":{"left":81,"top":53,"right":81,"bottom":53,"reach":131},"eDP-1":{...all 0}}`, in
  logical px. Omarchy's own shell parts that Tapestry doesn't replace (such as its OSD and
  panels) don't read it; the fade still covers them near the sides.
- **The re-plug**: changing mode drops the glasses' display for about 1.6 s while their USB stays.
  The plugin holds Omarchy's monitor-watcher lock until they come back, their USB goes, or 4 s pass,
  so the panel doesn't flash on in between. The ultrawide switch asks for that hold first
  (`hyprctl tapestry-xreal-hold`), since the watcher is often still busy with the plug itself. If the
  panel lights anyway, it goes back off when the glasses return, as long as Omarchy's "laptop
  display off" toggle is still on.
- **Lid closed**: while the glasses are plugged in, closing the lid doesn't suspend the laptop (nor
  lock it, since Omarchy locks only on the way to sleep), so the glasses carry on showing. The
  plugin holds a logind lid-switch block (`systemd-inhibit --list` shows it, from `tapestry`) from
  the plug to the unplug, also while wear detection has the glasses switched off. It goes when the
  glasses are unplugged, and with Hyprland if Hyprland goes: unplugged with the lid closed, the
  laptop suspends as usual. Omarchy's idle screensaver, lock and screen-off still come at their
  times. With wear detection on, the laptop's screen can't take over under a closed lid, so taking
  the glasses off turns them black instead (their pixels unlit; their output stays on, so every
  workspace stays where it is), and putting them on shows them again. Opening the lid while they
  are black lets the laptop take over as usual; closing it while the laptop has taken over brings
  the glasses back, black until they are put on. Each step is in `xreal-plug.log`.
- **Off the head, the laptop takes over** (with wear detection on, below):
  `/usr/lib/omarchy-tapestry/xreal-wear`, started by the plugin while One-family glasses are in,
  reads the glasses' wear sensor (on their control port) and motion sensor (TCP 52998, which streams
  with their display off), and tells the plugin `hyprctl tapestry-xreal-worn on|off`. The sensor's
  "taken off" counts after a second, "put on" at once; motion is a slower safety net (still for a
  minute, or turned over, is off). Off, the plugin turns the glasses' output off and the panel on,
  and the bar goes back to the laptop's layout; on, the reverse, with your workspace carried across
  and the bar gathered again. Both screens are painted black before they go off, since each keeps
  showing its last frame and shows it again as it next lights, and the screen taking over is black
  until it has settled. Once the panel's black lifts, and again when the glasses are unplugged while
  off the head (and after the reload that follows), the plugin checks that a frame reaches the panel
  within a second. It only checks: it never turns the panel's DPMS off and on (doing so froze the
  cursor and the screen). If the panel stays black, a suspend and resume sets its mode again. Each
  check's outcome goes in `~/.local/state/tapestry/xreal-plug.log`. The plugin restarts the watcher
  if it stops, and the watcher checks every 10 s that the plugin shows what it decided. Each second
  it saw is in `~/.local/state/tapestry/xreal-wear.log`.
- **Wear detection on or off**: off by default. Trigger > Toggle > Wear Detection On in the Omarchy
  menu or `tapestry wear on` turns it on: the laptop takes over while the glasses are off the
  head. Wear Detection Off (`tapestry wear off`) turns it off again. The flag decides, not a hand-set
  option: it is `~/.local/state/tapestry/wear-switch-on`, kept across reloads and logins, and
  `tapestry.lua` turns it into `xreal_wear_switch` on every reload. Worn time is still counted
  either way.
- **Scale**: 125% in ultrawide, unless you saved a scale for the glasses in Omarchy's monitor panel.
- **Same workspaces as the laptop**: Omarchy gives each monitor its own block of ten workspace
  numbers. The plugin gives the glasses the panel's block in Omarchy's monitor state, so the
  laptop's workspace 2 is the glasses' workspace 2, with its saved layout, and SUPER+2 means the
  same on both. Workspaces Omarchy renumbered before (2 as 32) go back to their own numbers. While
  the glasses blink out to change mode, or have just been unplugged, only Hyprland's FALLBACK output
  is left; `tapestry.lua` keeps Omarchy from renumbering everything into a block of FALLBACK's own
  then. The workspace showing on the screen that goes is shown again on the one that takes over.
- **A tapestry keeps its layout if it is renumbered anyway**: the plugin carries the tapestry layout to
  the new number while the workspace holds it, unless that number has a layout of its own.

Options, in `~/.config/hypr/hyprland.lua` or any file it loads:

```lua
hl.config({ plugin = { tapestry = {
  xreal_panel_off = true,          -- turn the laptop panel off while glasses are plugged in
  xreal_ultrawide = true,          -- switch One-family glasses to ultrawide
  xreal_ultrawide_scale = 1.25,    -- 0 leaves the scale to Omarchy
  xreal_share_workspaces = true,   -- the glasses use the laptop panel's workspaces
  xreal_veil = true,               -- keep the glasses black from the plug until ultrawide is ready
  xreal_edge_fade = 0.15,          -- fade the glasses' left and right edges to black over this share of the height at 32:9, a fifth of it at 16:9 (0: off); the safe area follows
  xreal_edge_fade_corner = 0.15,   -- round the fade's corners at the top and bottom by this share of the height, scaled the same (0: square); so does this
} } })
```

`tapestry xreal` reads the glasses' current mode without changing anything. The switch logs
to `journalctl --user -t tapestry-xreal`.

### Focus mode as a row

A tapestry's focus mode lays out the windows you picked in the Map as a row of columns,
on the glasses and on the laptop alike (`laptop = false` gives the laptop dwindle back). Normal
workspaces (dwindle, scrolling, floating) and the Map are unchanged.

- **Widths**: each screen has a default width, a minimum and a full width, shares of its own
  usable width: 40%, 30% and 50% on the glasses, half, half and all of it on the laptop. A window
  alone is full width. From two on, each window is the default width while they all fit, and the
  minimum once they don't: on the glasses two make an 80% row, three 30% each (90%), four 120%,
  and so on with no limit; on the laptop two are a 50/50 split and a third goes past the edge. A
  window opened on the laptop gets a column of its own beside the focused one.
- **Full width**: `SUPER+F` makes the focused window's column full width even beside others:
  half the glasses' view, or the laptop's whole view. `SUPER+F` again gives it back the width it
  had. The Map shows its card at that earlier width, and the window is full width again when you
  leave the Map or pick it there; `SUPER+F` then gives it the default width of the screen it is on.
  Elsewhere, the Map included, `SUPER+F` stays Omarchy's full screen.
- **Resizing by hand**: a width you set by hand is kept as a multiple of the screen's default
  width, so a window at 60% of the glasses (one and a half defaults) is 75% of the laptop.
  `hl.dsp.layout("reset-width")` sizes it automatically again.
- **Glasses and laptop**: a window keeps how it is sized, not its width in pixels, when the
  glasses come or go: two windows at 40% each on the glasses become a 50/50 split of the laptop.
  A window keeps `SUPER+F` or a hand-set width when you pick it in the Map again; one sized
  automatically gets whatever the row it lands in gives it. The widths are settings in
  `tapestry-glasses.lua` (`width`, `min_width`, `full_width`, `laptop_width`, `laptop_min_width`,
  `laptop_full_width`).
- **Where it opens**: leaving the Map, the row opens on the scrolling stop (below) nearest where
  the windows you picked sat across it, their average center at the same share of the view's
  width. Pick cards on the right of the Map and the row opens on a stop toward the right; it never
  opens between two stops. A row narrower than the view opens wholly on it. An app launched from
  the Map opens centered. A window alone always opens centered, on the glasses and the laptop.
  With `snap_to_center = false` the row opens exactly where the windows sat instead.
- **Scrolling**: a three-finger sideways swipe scrolls the row, with any number of windows: a row
  narrower than the view from one edge of it to the other, a wider one far enough to center the
  leftmost or rightmost window. It settles on a stop, and a short swipe is enough to move on to the
  next one. On the glasses a stop is a window centered, or halfway between two (the line between
  them centered). On the laptop it is two windows side by side, one against each edge, so a swipe
  moves the row on by one window: the one on the right goes to the left, or the other way. Two-finger scrolling stays with the apps, and three fingers up still opens the
  Map. Focusing a window off screen, from the keyboard or with a click, scrolls to it; the pointer
  only passing over a window doesn't.
- **Stacking**: at most two windows share a column. New windows go like dwindle's: beside the
  focused one, or under it when that one is taller than wide. `hl.dsp.window.move({ direction = "l" })`
  takes a window out of a shared column or into the neighbor's. `SUPER+J` (Omarchy's "Toggle window
  split") works as in dwindle: a window alone stacks with the column to its right (or to its left
  when there is none, or it is full), the left one's windows on top; a stacked window goes back
  beside the other, the top one on the left.
- **From and back to the laptop**: the row moves with the workspace, its windows at the same
  widths. With `laptop = false`, the Map's arrangement carries over from dwindle (side by side
  becomes columns, one above the other shares a column), and unplugging hands the row back to
  dwindle in the same order. The row stays in place through the ultrawide re-plug.

- **The bar and notifications**: while the glasses are plugged in and showing, the bar's left widgets (menu,
  workspaces) move in just before the clock and its right ones (tray, network, battery and the rest)
  just after it, with a 24 px spacer either side of the clock, on every screen, and notifications
  show under the clock instead of top-right (inside the safe area, above, if the bar isn't gathered). Unplugging, or taking the glasses off, puts back exactly the widgets that moved and
  keeps any other change made to the bar meanwhile. `tapestry bar glasses` and `bar laptop`
  do the same by hand, to try it without the glasses. The notifications are Omarchy's own: `enable`
  installs `tapestry.notifications`, a shell plugin that subclasses the built-in one and only
  moves the deck while the bar is gathered, lets passkey-push's sign-in notification through
  Do Not Disturb, and takes a click to the Map while it is open (see the Map, above); `disable`
  gives Omarchy's back. `tests/notifications_quiet_test.sh` (run by
  hand: quickshell, a headless sway) checks the plugin against the installed Omarchy one, loaded
  as the desktop loads it (Omarchy's shell directory as the config root, with its
  `OmarchyLoadPatch` pragma, which loads Omarchy's files as `qs://`) and with plain `file://` URLs.
- **The bar as an island**: with the widgets gathered (and a glasses theme), the bar shows only around them, a pill with
  round ends, and the dotted ground carries on up either side of it. `bar glasses` puts
  a `tapestry.island` widget at each outer end of the group (a little padding), which
  reports where it is (`hyprctl tapestry-island DP-3 start 1310`), and the plugin fills the bar
  beyond them right after Hyprland draws it. The bar keeps its own colors, text and popups.
  `enable` installs the widget; `disable` puts the bar back and removes it.
- **A dark ground**: on the glasses (in a glasses theme) the ground is pure black (`#000000`, unlit and see-through on
  them) with bigger, brighter dots further apart (`#6e6964`, 36 px apart), whatever the theme; on the
  laptop the Map's ground follows the theme. The dots fade out toward the
  screen's edges, easing in so they stay visible most of the way out: over 40% of its height at
  the sides and bottom, around slightly rounded corners, and over 10% at the top, through the bar,
  so they show faintly beside its island and fade on into the ones below it.
- **Glasses time in the bar**: `enable` installs `tapestry.glasses-time`, a bar widget
  showing today's time in the glasses (in use; the tooltip adds connected) from the log below.
  Put it on the bar with `omarchy bar put tapestry.glasses-time`; `"show": false` on its
  entry in `~/.config/omarchy/shell.json` hides it and keeps its place, `true` brings it back.
- **Time with the glasses**: `~/.local/state/tapestry/glasses-time.tsv` keeps, per day in
  local time, how long the glasses were connected (plugged in, also while switched off because
  they're not worn) and in use (worn, by `xreal-wear`'s reading of their wear and motion sensors,
  with the session unlocked; glasses on the desk and the lock screen don't count). Glasses without
  the wear watcher count in use while their display is on. Sleep
  doesn't count either. It's a tab-separated file, one line a day (`date  connected  in_use`, as
  `h:mm:ss`), rewritten about once a minute while the glasses are in, so a crash loses at most a
  minute. Nothing leaves the computer.

Every setting is in `~/.config/hypr/tapestry-glasses.lua`, which `tapestry enable` copies from
`/usr/share/omarchy-tapestry/tapestry-glasses.lua` when you don't have one. Hyprland reloads it on
save. `hyprctl tapestry-status` shows each row's columns and scroll offset.

## Window groups

A window group gathers windows into one card in the Map. The card has a Map of its own inside, so
a group is a place as well as a label. Groups hold windows and other groups, to any depth. They
are Tapestry's own, kept per workspace, and differ from Hyprland's tabbed groups (`togglegroup`),
which Tapestry doesn't touch. Coding agents make, fill and arrange the same groups through
`tapestry agent group` and `--group` (see [Agents](#agents)).

**Making one.** In the Map, hold Shift and click cards, or hold Shift and draw a marquee over
them: a right-drag, or on a trackpad a click-drag from the ground too (a mouse's Shift+left-drag
pans, as without Shift). Window cards and group cards both count. The picked cards get the border and the rest dim. Let go
of Shift and the picks become a group at the level you're on. It needs at least two cards; with
fewer, letting go just drops the pick. Esc with Shift still held drops the pick and stays in the
Map. SUPER+click (and `SUPER+A`, every window) is the other pick, for windows that aren't next to
each other: it takes them to focus mode instead (see the Map above). Shift and SUPER don't mix:
starting one drops the other's pick.

The new group's title opens for typing at once. Enter keeps it, Esc puts it back (a new group stays
untitled), and a click anywhere else keeps what you typed. A group with no title shows "Untitled
group" at half strength.

**Renaming.** Hover a group's title bar and click the pencil beside the title. It edits in place:
type, Backspace, Delete, Left, Right, Home, End and Ctrl+A (select all) work, a title holds up to 64
characters, and a held key repeats at your keyboard's rate. Compose sequences and input methods
don't work here. A `SUPER` or Alt chord keeps the title and then does its usual job.

**What a group card shows.** The card is a fixed size, about one window's card, whatever the group
holds. It has an outline, a title bar with the title, the pencil on hover, a minus and a close X,
and below that a thumbnail of each member. The thumbnails are laid out to follow the group's own
Map: left to right as the windows sit there, in a few rows when the card is too narrow for one. A
thumbnail draws the window's current committed frame, so a hidden app that keeps drawing still
updates it. A member an agent has claimed wears the agent's ring. A group inside the group shows as
a small group card: its title on a strip along the top and its own members' thumbnails below, and a
group inside that the same way, smaller each level. One too small to read (under 24 px on its
shorter side), or four levels down, shows only its outline and its title (just the outline when it
is under 9 px tall or 18 px wide). The card gets the active border when it is picked, is the drop
target of a card you're dragging, or holds the windows focus mode shows. Its corners, its
outline's and its thumbnails' are a window card's (see Corners above: square in Omarchy), a nested
group's thumbnails rounded less as they get smaller when the corners are round. The breadcrumb
stays a pill.

**Going in.** Click the group's body once (a left click; a right-click there does nothing, and a
drag from the body doesn't go in). The Map then shows only that group's members and
behaves as the top Map does: pan, drag, resize, marquee, SUPER+click, `SUPER+A`, Shift+click for a group inside
it. A double-click doesn't also land on a card in the group.

**Moving and adding.** Drag a group by its title bar like any card. A drag that starts on the body
does what it does on a window's body: a mouse's left-drag pans the Map, a trackpad's click-drag
draws a marquee, and a right-drag draws one on either. Drop a window card or a group card, by its title bar, on a group card and it joins
that group: it shrinks into the card's thumbnails and lands in the group's Map beside the cards
focus mode shows, or beside the group's rightmost card if none. A group never goes into itself or
a group inside it.

**The minus button.** It sits left of a card's close X: on every window card while you're inside a
group, and on every group card. On a window card it lifts that window one level, to sit beside the
group's card; when that leaves the group you're in empty, the empty group goes and the Map shows the
level above. On a group card it unpacks the group one level: its windows and the groups inside it
move to the Map the group card was in, where the card was, and the group goes. A group inside it
moves up whole, with its windows. Nothing closes.

**Closing a group.** The X at the right of a group card's title bar, where a window card has its
close X, closes every window in the group, in the groups inside it too, at once and without asking.
Each window is asked to close as its own X would ask it, so an app with unsaved work may ask what
to do first, and one that refuses stays open. The group keeps whatever stays open. A group whose
last window closes or moves away goes.

**Leaving and coming back.** Climbing and descending are separate keys.

- A three-finger swipe straight up, or `SUPER+E`, climbs one level out of the group you're in. At
  the top, `SUPER+E` does nothing and the Map stays open, and a swipe up pans as it always did.
- A three-finger swipe straight down, or `SUPER+SHIFT+E`, goes back the way you climbed, one level a
  time. Up, up, down, down ends where it began. At the level focus mode shows, down leaves the Map,
  as Esc does.
- With no climb to retrace, down at a level above the focus-mode level steps one level toward it.
  After you group everything tiled, down shows the group's Map, and down again focus mode.
- `SUPER+SHIFT+E` is taken only while the Map is open. Anywhere else it stays Omarchy's Email.
- While the Map is open, `SUPER+E` and `SUPER+SHIFT+E` are the Map's even if you bound them to
  something else, as `SUPER+Z`, `SUPER+A`, `SUPER+W` and `SUPER+Q` already are.
- Esc leaves from any level and ends at the level focus mode shows. Picking a card leaves with it,
  as before.

**Moving between levels.** Going into a group and climbing out move instead of cutting. Going in,
the cards of the level you leave fade where they are, and the group's windows grow out of their
thumbnails on its card into their cards in the group's Map; a group inside it opens from its small
thumbnail into a full group card. Climbing out, and every other way between levels (a swipe,
`SUPER+SHIFT+E`, the breadcrumb, Esc back to the level focus mode shows), is the same in reverse:
the windows shrink back into their thumbnails as the level above fades in. A breadcrumb jump of
several levels is one move, the windows landing in their thumbnails inside the nested ones. The
dotted ground glides from one level to the other instead of jumping. The move runs on Hyprland's
`windowsMove` animation, so its speed and curve are yours (Omarchy's is easeOutQuint over about
half a second), and with animations off levels switch at once. Clicks and keys act on the level
being shown straight away, and a switch made partway through another starts from where everything
is, so nothing jumps. A level a group op changes (the last window lifted out of a group) still
switches at once.

`SUPER+E` used to toggle the Map. It now only opens it (`hyprctl tapestry-map open`; opening an
open Map does nothing), so the key is free to climb.

**Where you are.** On a workspace with any window group, the Map's top-left corner shows a
breadcrumb just under the bar (with no bar, just inside the top of the screen; on the glasses,
inside their safe area): a home icon for the top Map, then the
group you're in and each group around it, from the top down, as in home / Work / Docs. The group
you're in is bold. Click home or any group before it to go straight there. That counts as climbing,
so `SUPER+SHIFT+E` or a swipe down retraces each level back down. A path too long for the corner
keeps home, the first group and the last two, with `…` for the groups between. A workspace without
groups shows no breadcrumb.

**Focus mode and groups.** Focus mode shows the windows of one level, and the Map opens on that
level: after you group everything tiled, that is the group's Map. Leaving the Map with a pick
from a group makes that group the level focus mode shows. Each level remembers the windows focus
mode last showed from it. Going down from a group you clicked into leaves the Map with those
windows, or with the window nearest the middle of the view if there are none. Going down into a
group you climbed out of just shows that group's Map. A group op that moves every tiled window
into one level makes that level the focus-mode level (a group of everything tiled makes the group
the level; lifting the last tiled window out tiles the parent). One that moves only some leaves
them on screen until the Map closes, then hides them. A window you launch, or a Map-only window
that arrives, while the Map is in a group joins that group's level; any other new window joins the
level focus mode shows. Alt-tab, or a notification, to a window in a group shows that window alone
in focus mode, in its group's level. The omnibar's jump to an app's window finds the app inside its
group and enters the group; an app open in a group isn't launched a second time.

**Status.** `hyprctl tapestry-status` lists, per workspace, `tiled_level` (the level focus mode
shows) and `viewed_level` (the one the Map shows), each `"top"` or a group id (`"g3"`), `trail`
(the levels climbed out of, latest last) and `groups`. Each `groups` entry has `id`, `title`,
`parent` (the level holding the group's card), `members` (the addresses of the windows directly
in it) and `x`, `y`, `w`, `h`: the group's card in its parent level's Map, in Map world units (as
`tapestry-agent cards` gives a window's). A nested group is listed on its own with its parent.

**Limits.**

- Groups live in the plugin's memory only. A plugin reload or a Hyprland restart drops them, and
  every window goes back to the top.
- `SUPER+Z` doesn't undo a group op.
- A title can be typed only on the Map of the focused monitor.
- With a dialog or the omnibar above the Map, `SUPER+SHIFT+E` reaches Omarchy's Email, as the keys
  belong to what has focus. `SUPER+E` then changes nothing.
- Esc from a group's level goes to the tiled level without the rise animation the climb has.
- Windows a group op moved out of the level focus mode shows are hidden as the Map closes, except
  when it closes with an empty selection (hardly reachable): they then stay on screen.
- A group card has one size and can't be resized.
- No compose or input method in titles, no word-wise Ctrl+Left/Right and no clicking to place the
  caret.

## Windows that keep their shape

A window tagged `aspect:<width>x<height>` keeps that shape when tiled, so a remote screen or a
video is never stretched. The app can tag its own window when it learns the size, and again when
the size changes:

```sh
hyprctl dispatch 'hl.dsp.window.tag({ tag = "+aspect:1512x982", window = "pid:12345" })'
```

For an app that doesn't tag itself, a window rule that adds the tag works the same way.

- **Every tiled layout**: the window is pseudo-tiled at its shape: as large as fits its tile,
  centered, with the rest of the tile left empty. Resizing it, or toggling pseudo-tiling off, is
  undone.
- **Fullscreen and maximized**: the window is as large as its shape allows on the monitor (or in
  the work area, maximized), centered. It is never stretched wider or taller than its shape, and
  it is still a fullscreen window: keys, focus and the bar behave as usual. The rest of the
  monitor (or work area) shows the Map's dotted ground (over the wallpaper, off the glasses) on
  any workspace.
- **Focus mode on the glasses**: the window's column is as wide as its shape needs at the row's
  full height.
- **The Map**: cards are drawn at their window's size, so the card keeps the shape too.

Removing the tag (`-aspect:…`) tiles the window as usual again, and lets it fill the screen in
fullscreen. `tapestry disable` first runs `hyprctl tapestry-aspect release`, which does that
for every window while the plugin is still running, so unloading the plugin touches no window.

## Windows an agent is using

A coding agent that works in an app window claims it, and the window gets the agent's ring: a
border in the agent's colour, focused or not, with the agent's name on a tab above its top-left
corner. Each agent has its own colour while it works, shared by all its windows: yellow, purple,
red, blue, orange, pink or cyan, from its name, and never one another agent working at the same
time has (past seven at once, colours repeat; the tabs still tell them apart). Every claim names
its agent, so every claimed window has its tab: the plugin refuses a claim without a name. The
tab is deep enough in each colour
for its white text to read; it isn't drawn on a window too narrow for it, or in fullscreen.

**Going to the agent.** When the agent works from a window of its own on this machine (its
terminal, or the T3 Code window), and that window is open, the tab ends in a go-to button (↗).
A left click on it goes to that window: in an open Map that has it, the camera glides to its card
and leaves the Map with that window alone (as a notification's click does); anywhere else
Hyprland focuses it, switching to its workspace, after leaving a Map open on the screen. It works
on a card in the Map and on the tab above a claimed window in focus mode. An agent with no window
here (a T3 Code thread on another machine, ssh, cron) has no button, and a claim on the agent's own
window shows none. Tapestry's own pointer hook takes the click, only on the button and only when
nothing is over it (the bar, another window); the window's own input and its resize corners are
untouched, and a SUPER- or Shift-click there does what it always did.

While it is claimed the window doesn't take focus when its app
activates it, and keeps drawing while it is hidden, so the agent's work never pulls the user away.
These are the plugin's requests; an agent uses them through `tapestry agent` (see [Agents](#agents)).
Built for Hyprland 0.56 (Omarchy 4.5), the plugin refuses them all, as agent computer use is off there.

```sh
hyprctl tapestry-agent claim 0x55d0c3a1b2c0 nyc-flights  # address as `hyprctl clients` prints it, and the agent's name
hyprctl tapestry-agent mark 0x55d0c3a1b2c0 nyc-flights 640 360  # an action, at a window-local point (optional)
hyprctl tapestry-agent release 0x55d0c3a1b2c0
hyprctl tapestry-agent claim-pid 12345 nyc-flights 3        # a process the agent just started, and its workspace
hyprctl tapestry-agent claim-pid 12345 nyc-flights 3 force  # ...its window the agent's even while the user is in that process
hyprctl tapestry-agent claim 0x55d0c3a1b2c0 nyc-flights from 0x55d0c3a1a000  # and the window the agent works from
hyprctl tapestry-agent user-pid 12345                       # its next window is the user's (a link handler)
hyprctl tapestry-agent refocus 0x55d0c3a1b2c0               # the focused window loses focus and gets it back
hyprctl tapestry-agent cards 3                       # workspace 3's Map cards, as JSON
hyprctl tapestry-agent place 0x55d0c3a1b2c0 -4000 0  # a Map-only card's top-left, in Map world units
hyprctl tapestry-agent present 0x55d0c3a1b2c0 beside 0x55d0c3a1c000  # into the working set, right of it
hyprctl tapestry-agent stow 0x55d0c3a1b2c0           # back to the Map
hyprctl tapestry-agent group-create 3 0x55d0c3a1b2c0,g2 Flights  # a titled window group at the top
hyprctl tapestry-agent group-move 3 g4 0x55d0c3a1b2c0,g2         # into group g4 (or top)
hyprctl tapestry-agent group-rename 3 g4 Return flights
hyprctl tapestry-agent group-close 3 g4              # close every window in it
hyprctl tapestry-agent place 3 g4 -4000 0            # group g4's card, in its parent's Map
```

Each replies `ok`, `no such window`, or its usage (`cards` and `place` reply JSON, below). `claim`,
`mark` and `claim-pid` name the agent: one word of 1 to 64 letters, digits, dots, dashes and
underscores, starting with a letter or digit. Without one, or with any other, the reply is the
usage, so no window is ever an unnamed agent's. Each may end with `from ADDR`, the window the agent
works from (`tapestry agent` sends its own window, when it has one): the claim keeps it for the
tab's go-to button, a later one replaces it, a claim by another agent drops it, and it is forgotten
when that window closes. A window opened from a `claim-pid` mark, or following a claimed window,
takes the mark's or that claim's. A claim ends on `release`, when the window closes,
or after two minutes without a `claim` or `mark` on it: a window the agent opened as much as one
it claimed, so the ring never outlasts the agent's work. `plugin:tapestry:agent_claim_idle_s` sets
that limit, in seconds (120 by default; at least 1). A `mark` on an unclaimed window claims it again
under the marking agent's name, and a claim or mark under another name renames the claim. Ending a
claim puts back only what tapestry set: window rules and `set_prop` values are never touched; a
hidden window goes back to sleep, as Hyprland leaves any hidden window, so its card in the Map
shows the last frame it drew until it is shown or acted on again. Unloading the plugin ends every
claim. `hyprctl tapestry-status` lists the claims under `agent_claims`, with each one's agent, ring
colour (`"colour": "#FFD43B"`), its age, the time since its last action, the time left before
the idle limit releases it (`expires_in_s`) and the window its agent works from (`from`, or null).

- **In the Map** a claimed window's card wears the ring and the name tab at full width, selected or
  not. A `mark`
  with a point also shows the agent's cursor there: a small ring in the ring's colour that fades
  out over the 8 s after it. The point is in logical px from the top-left of the window's geometry
  (its content, without client-side shadows). A `mark` with no point, or a plain `claim`, shows the
  ring alone.
- **`claim-pid PID AGENT [WORKSPACE]`** marks a process the agent just started, for 30 s: the
  next window it opens is that agent's, and claimed under its name (below). With a workspace (the agent's home
  tapestry), that window opens there; without one it opens where it would anyway, and on a
  tapestry goes Map-only there. With `force` the window is the agent's even while the user's
  focused window belongs to that same process: a browser runs every window from one main process,
  so the agent opening a page while the user reads another page in that browser would otherwise
  lose it to the user (and the page would open in their working set, with their focus).
  `tapestry agent open` marks with `force`; without it, a window from the process the user is in
  stays the user's.
- **`user-pid PID`** marks the process's next window as the user's, for 30 s and once: it opens
  as any window of the user's would, whatever the agent did in that process. It is kept apart from
  `claim-pid` marks, so one doesn't undo the other: a new window takes a pending user mark first
  and the next one the agent's. A window whose parent the agent acted on in the last 8 s (an
  agent's dialog) stays the agent's and leaves the user mark for the next. A link handler uses it
  when every window of the user's browser is the agent's.
- **`refocus ADDR`** takes Hyprland's focus off the focused window and gives it back 50 ms later,
  so its app takes it as its active window again. An app keeps its own idea of which of its
  windows is active, and that decides where it puts a link it is asked to open. After an agent
  types into its hidden window of the user's browser through a [focus borrow](#focus-borrowing),
  the browser can still count that window as its active one while Hyprland's focus is back on the
  user's window, so the user's next link opens in the agent's window. Focusing the user's window
  again does nothing in that state, as Hyprland already has it focused, and so does losing focus
  and getting it back at once: the app hears of both as one change that ends where it began. The
  gap is what makes the app see it. It replies `ok` at once, and Hyprland's `activewindow` event
  says when the focus is back. The focus doesn't come back if, in those 50 ms, the window closed,
  the focus changed again, a Map opened on its monitor, or its workspace went out of view. A
  window that isn't the focused one gets `not focused`, and one Hyprland wouldn't focus again (a
  no-focus rule, or a modal dialog open on it while `general:modal_parent_blocking` is on) or
  wouldn't let go of (a lock screen, or a layer surface holding the keyboard) gets `can't
  refocus`; neither loses focus.
- **Window rules and `set_prop` win.** A claim sets the lowest-priority override, so a window rule
  or `set_prop` value for the border colour, focus on activate or render-unfocused on the same
  window takes precedence: on such a window the ring and the Map's cursor take that border colour
  instead of the agent's, and an activating app may still take focus.
- **`cards WORKSPACE`** replies a JSON array: every window with a card on that tapestry's Map,
  open or closed, in the Map's card order, each `{"address","class","title","pid","workspace",
  "state","claimed","agent","placed","window_group","x","y","w","h"}`. `state` is `working` (in the working
  set) or `map` (Map-only); `agent` is the claiming agent's name, or null (unclaimed);
  `placed` says an agent placed the card and the user hasn't dragged it since. `window_group` is
  the [window group](#window-groups) holding the window (`"g3"`), or null at the top (the group
  `tapestry agent --group` files a window into). A window in a group is listed after the
  top's, and its `x`, `y` are in that group's own Map, so compare positions only within one
  `window_group`. `x`, `y` (the
  window's top-left; the title bar drawn above it isn't counted), `w`, `h` are Map world units,
  canvas-core's own coordinates: x along the band without limit, y from 0 to 2905 down it. They
  don't depend on the screen, the zoom or whether the Map is open, so they stay the same across
  glasses on and off. `[]` for a workspace with no Map.
- **`place ADDR X Y`** moves a Map-only window's card so its top-left is at world `X`, `Y`, or,
  when another card is in the way, to the free spot nearest that: never overlapping a card or
  closer to one than the Map's gap (which shows as at least 24 px on screen), and inside the band.
  It replies the card as `cards` prints it, or `not a Map-only window on a tapestry` for a window
  in the working set or elsewhere. A Map open there shows the card move. A placed card keeps its
  place: opening the Map from focus mode closes up bare ground wider than a new window
  (below), but leaves placed cards and the ground either side of them where they are, so what
  an agent laid out stays apart; the cards between them still close up. Dragging the card in the Map
  makes it the user's again (`placed` false).
- **`present ADDR [beside ADDR] [focus]`** brings a Map-only window into the working set beside
  another, the way an agent shows the user what it made: on the glasses row as a new column just
  right of the `beside` window's column, on the laptop's tiling by splitting the `beside` window's
  tile with the new window on the right (a preselect, as the Map's own picks build the tiling).
  Without `beside` it goes where a window picked back from the Map goes. Nothing else in the working set moves or hides, and focus
  stays where it is: for 1.5 s only the user's own choice may focus the window, as when an agent's
  window opens, so a pointer resting where it lands doesn't take the keyboard. With `focus` it is
  focused (unless a Map is open). With the Map open there, the Map stays open and the card shows as
  part of the working set; the tile takes its place when the user leaves the Map. A window from a
  [window group](#window-groups) other than the level focus mode shows moves into that level first,
  out of its group (a group it leaves empty goes). A window already in the working set is left as
  it is. The claim and ring stay. It replies the card as `cards`
  prints it; `beside` a window that isn't in that workspace's working set is refused.
- **`stow ADDR`** sends a working-set window back to the Map: hidden, its card back where an agent
  placed it (`place`) if it was placed, else beside the working set as a window arriving Map-only.
  Focus moves only if it was on that window (to the working set's window most in view). A Map open
  there stays open. A Map-only window is left as it is. It replies the card.
- **Window groups** of workspace `WS` (the [window groups](#window-groups) the user makes, by id:
  `g3`, or `top` for the top level). An item list is one word, window addresses and group ids
  joined with commas, as hyprctl drops every bare `--` from a request; a title is the rest of the
  line, 1 to 64 printable code points. `group-create WS ITEMS TITLE` makes a group at the top
  level, moving each item there first, and replies the group: `{"id","title","parent","x","y",
  "w","h"}`, `x`..`h` being its card in its parent level's Map. `group-move WS G|top ITEMS` moves
  the items into `G` (a group item nests; `would nest a group in itself` refuses a cycle),
  `group-rename WS G TITLE` retitles it, both replying `ok`. `group-close WS G` sends each window
  in `G` and the groups inside it a polite close and replies `{"closing":[ADDR,...]}`; the group
  goes once it is empty. `place WS gN X Y` moves a group's card in its parent's Map, as `place`
  does a window's, keeps it there across Map opens and replies the group. A window in the working
  set is refused as an item of create and move, and `group-close` refuses a group holding one,
  each with `in the working set: ADDR[,ADDR]`; the other refusals are `no such window`, `no such
  group` and `bad title`. They work with the Map open or closed, and move neither the user's focus
  nor the Map's view except as the user's own group ops do.
- **After a release** the window can keep drawing at Hyprland's unfocused frame rate until some
  other window in that list closes (Hyprland prunes the list only then). It is harmless.

### Where the agent's windows go

The agent's windows stay in the Map and off the user's focus:

- **A claimed window brought onto a tapestry from a workspace no monitor shows** (where agent
  tools open apps, brought home with `tapestry agent claim --home`, say) arrives Map-only: its card
  joins the Map, the working set doesn't change, and a Map open there stays open. A window the
  user moves from a workspace on screen tiles as usual, claimed or not.
- **Map-only windows can still be screenshotted on their own.** Hidden, a window isn't drawn on
  any screen and takes no pointer or keys, but a capture of that one window (`grim -T`, hypruse's
  `screenshot --window`) still renders it: Hyprland draws it on its own for the capture. It copies
  that frame only when the window has a real size and its box overlaps its monitor, so tapestry
  parks every window it hides there. One already on screen stays where it is; one hidden from a
  row scrolled past the screen's edge moves onto the work area's top left at the size it has. A
  claimed window also keeps drawing frames while hidden (above), so its capture is current.
  `hyprctl clients` shows the parked `at`; picking the window in the Map tiles it as usual.
- **The agent's window size.** A window that arrives Map-only (either way here) gets a size made
  for the agent, at the work area's top left, decided by the screen its workspace is on as it
  arrives: on the laptop the whole work area; on the glasses 40% of the work area's area at 16:10
  (about 1262x789 on ultrawide glasses at 125%, 1120x700 on 1920x1080 ones), shrunk to fit. It
  keeps that size when the glasses come or go, so the agent never has to resize it. The user's
  own windows open as before (half the laptop, 40% columns on the glasses).
- **Where its card goes.** A window that arrives Map-only (either way here) gets its card beside
  the working set, in the part of the Map that opening it shows (the free spot nearest the right
  of the working set's cards, else just right of them), wherever the Map was scrolled before. Its
  card has its window's size, like every card: on the laptop the agent's full-screen window has a
  card wider than half-screen tiles' cards.
- **A window an agent's app opens** is the agent's when its process owns a claimed window the
  agent acted on (`claim` or `mark`) in the last 8 s, when its parent window is one (a portal's
  file chooser counts: Hyprland records the parent across processes; a chooser whose app sets
  that parent only just after it opens, as folio, Omarchy's default chooser, does, is handled the
  same way moments later), or when its process holds a `claim-pid` mark (the first window takes
  it) - unless the user's focused window belongs to that same process, or is the window it would
  follow or belongs to that window's process (a file chooser the user opens from a claimed window
  is theirs). Such a window opens on the workspace
  of the window the agent acted on (its parent first), or on the mark's workspace (made if
  Hyprland had deleted it while empty), or where it was opening when there is neither (a mark
  without a workspace, or the window it follows gone); on a tapestry it arrives Map-only, like a
  claimed window above. X11 menus and tooltips (override-redirect windows) are never the agent's.
  Hyprland's `movewindow` events report where such a window went. It never takes focus, dialogs included. It is claimed as it opens, like `claim`, for the
  agent holding the window it follows, or the `claim-pid` mark's agent: it gets the agent ring and tab,
  its app can't take focus by activating it, and the claim ends like any other. That claim
  carries the agent action the window came from rather than counting as a new one, so windows
  opening one after another don't keep each other matching past those 8 s.
- **In an app the user also works in** (its process has a mapped window, Map-only ones included,
  that no agent has claimed, now or before), the same-process rule above doesn't apply: only the parent or a
  `claim-pid` mark makes a new window the agent's, as a browser runs all its windows from one
  process. So the user's own new browser window opens as theirs while an agent clicks in another
  window of that browser. A window an agent claimed doesn't become the user's when the claim ends
  (`release`, or two minutes idle): it stays out of this count until it closes or the user focuses
  it themselves (a keybind, a focus dispatch, the pointer). A `user-pid` mark makes the next window
  the user's in any app, unless that window's parent is one the agent acted on.
- **A dialog the agent's app opens** (a file chooser, or any window that opens floating) stays
  with the window it belongs to (its parent, else the window it followed), on that window's
  workspace. Wherever it is hidden, no key reaches it: Hyprland's own refocusing moves the
  keyboard off it, and focusing it yourself brings it back on screen (below).
  - While the window is Map-only, the dialog is hidden too and drawn on the window's card in the
    Map (at the window's scale, centred, with the agent ring). Leaving the Map with other windows
    sends a window that was in your working set back to the Map, and its dialog with it.
    Focusing the dialog brings the window into your working set, and the dialog with it.
  - While the window is in your working set, the dialog shows centred on its tile, inside the
    screen's working area, and moves with the tile when the tile moves or resizes (a dialog you
    drag stays put until then). Once less than 40% of the tile is on screen (scrolled out of view
    in a row), the dialog is hidden; it comes back, centred again, once 60% is. Focusing it
    scrolls the row to the tile and shows it there, with the keyboard.
  - While a Map is open on that workspace, the dialog is on its window's card even when the window
    is in your working set, and keys and clicks go to the Map. Focusing the dialog closes the Map.
    If it had the keyboard as the Map opened, closing the Map with its window still in your
    working set and on screen gives the keyboard back to it.
  - On another workspace or off a tapestry, the dialog shows as usual.
- **Claimed windows stay off the user's focus.** When Hyprland picks a window for the user (the
  next window after one closes, a new window's focus), it never keeps a claimed one: focus goes
  back to the user's last window. For 1.5 s after a window opens as the agent's, a pointer or
  activation focus is given back too (a file chooser mapping under the resting cursor). The
  user's own choice (a keybind, a focus dispatch, a workspace switch) always focuses it, and so,
  after those 1.5 s, does the user moving the pointer onto it or clicking it.

Only `tapestry-agent` commands set any of this up, so an agent that never claims a window changes
nothing. Known limits:

- **A dialog parented just after it opens** (folio's file chooser) shows for that moment where
  it opened, with the keyboard, before it goes to the agent's window and the keyboard comes back
  to the user's window. Only within 1 s of opening, and only a floating one: a window that tiles
  as it opens and gets its parent late stays the user's. Without the hook this needs (see
  [ARM](#arm-aarch64)), such a dialog stays the user's.
- **A floating or modal dialog** with no window to follow (one from a `claim-pid` process, with
  no parent) appears where it opens, unfocused, over the working set, and not in the Map (the Map
  shows only tiled windows and the dialogs on their cards).
- **One process for many windows** (a browser): while every window of that process is the
  agent's, a window the user opens from it while focused elsewhere, within 8 s of an agent action
  there, goes Map-only and unfocused too (a link handler marks the user's with `user-pid`). Once
  the user has a window of their own in it, the reverse: a popup the agent's click opens without a
  parent (an OAuth sign-in window, say) opens as the user's. A window the user was working in
  while an agent had it claimed doesn't count as theirs for this after the claim ends, until they
  focus it again. A link the user opens and an agent's `claim-pid` mark on the same browser within
  moments of each other can swap their two windows.
- **A claimed fullscreen window** brought in Map-only may go fullscreen again: Hyprland restores
  fullscreen after the move.
- **A fullscreen window on the workspace an agent's window opens on is ended**, though the new
  window stays Map-only: that is `misc:on_focus_under_fullscreen = 2` (exit_fullscreen), Hyprland's
  default. With 0 or 1 the fullscreen stays.
- **Grouped claimed windows** (Hyprland's tabbed groups) aren't handled: one brought in, or one joining the
  group of the user's focused window as it opens, may tile with the group.
- **Swallowing** (`misc:enable_swallow`): an agent's window that swallows another (a terminal it
  was started from) goes Map-only, and Hyprland takes the swallowed window out of the layout as
  usual, so it leaves the working set too.
- **When the workspace a window would have opened on has a fullscreen window**, Hyprland makes
  it transparent before tapestry sends it elsewhere, and it stays so until it is focused. While it
  is Map-only this doesn't show.

## Links

A web link you open from another app (a terminal, a chat, a mail client) goes to your own browser
window, never to one an agent is working in. A browser puts a link it is handed in the window it
last took as active, and Omarchy's launcher then focuses the browser's most recently focused
window. Without tapestry, that is often the agent's:

- you looked at the agent's window from the Map, then went back to your terminal: the link opened
  as a tab in the agent's window, and the launcher pulled that window into your working set;
- the agent typed into its window through [focus borrowing](#focus-borrowing) while your browser
  window kept Hyprland's focus: Chrome still took the agent's window as active, and focusing yours
  again did nothing, because it already had Hyprland's focus;
- only the agent's browser windows were open: the link went into one of them.

Omarchy sends every web link (`xdg-open`, the OpenURI portal) through its browser entry,
`~/.local/share/applications/omarchy-browser.desktop`, which runs `omarchy-launch-browser %U`.
While tapestry is enabled that entry runs `tapestry link %U` instead. For `http` and `https`
links, `tapestry link URL...` finds your most recently focused window of the default browser (the
one `omarchy-cmd-default-browser` names; a window an agent holds never counts, a Chrome app
window isn't the browser's, and a visible window comes before one hidden in the Map) and makes it
active: focused, or when it has Hyprland's focus already, unfocused and focused again (the
plugin's `tapestry-agent refocus`), so the browser takes it as active too. It waits up to half a
second for that, then hands the links to the entry's own command, which opens them in that window
and focuses it as always. Several links choose the window once and go together. With only the
agent's windows open, it tells the plugin the browser's next window is yours
(`tapestry-agent user-pid`) and asks the browser itself for a new window (`--new-window`, not
through Omarchy's launcher, which would focus the agent's window). Outside Hyprland, or with no
window of the browser open, the links go straight on. With no URL, the browser opens, as from
Omarchy's entry.

The entry's own command is handed `TAPESTRY_LINK=1`. Should it ever hand the links back to
`tapestry link`, they go straight to the browser, so a link can't go round in a loop.

`enable` saves the entry's command in `~/.local/state/tapestry/link-exec` and rewrites only its
`Exec` line (a link to the entry stays a link). `refresh`, which Omarchy's post-update hook runs,
and `bar`, which the plugin runs after every load, do it again when something wrote over the
entry since, and save the command they found.
`disable` puts the saved command back, unless Omarchy already wrote over the entry. `tapestry link
--register` and `--unregister` do those steps alone. Omarchy's own lookup of the default browser,
which skips `omarchy-browser.desktop`, never sees tapestry, so `SUPER+B`, web apps and
`tapestry agent open` reach the browser as before.

Terminal tools go around that entry: `gh browse`, `gh auth login`, and Python's `webbrowser`
(which sign-in flows such as `gcloud auth login` and Jupyter use) run the command in `$BROWSER`.
Omarchy's bash setup sets `BROWSER=omarchy-launch-browser` in each interactive shell, and only
there: set for the whole session, it would stop `xdg-settings` changing the default browser. So
`enable` also adds one line to the end of `~/.bashrc`, after Omarchy's setup, which makes it
`tapestry-link`, a command that runs `tapestry link`:

```sh
if [[ ${BROWSER:-} == omarchy-launch-browser ]] && command -v tapestry-link >/dev/null; then BROWSER=tapestry-link; fi # tapestry: …
```

It changes only Omarchy's own value, so a `BROWSER` you set yourself stays, and it does nothing
once the package is gone. `refresh` adds it back if it is missing; `bar` doesn't, so a line you
delete stays deleted until you run `enable` or `refresh`. `disable` removes it, and the rest of
`~/.bashrc` stays as it was (a link stays a link). Terminals already open keep the old value until
you open a new one. `tapestry status` says which it is (`terminal tools' links:`).

Limits:

- No `omarchy-browser.desktop` in `~/.local/share/applications` (an Omarchy that doesn't route
  links through it): nothing is changed, and links open as the browser chooses.
- Omarchy copies its entry over again in its migrations and in `omarchy-refresh-applications`
  (which a region change and provisioning run). Tapestry takes it back after every plugin load
  (each login, and each time the glasses or the laptop take over the screen) and at every
  `refresh` (the post-update hook runs one after `omarchy update`); in between, links open as
  without tapestry. `tapestry status` says which it is (`web links:`).
- Only links that go through Omarchy's entry. A browser launched by hand, or an app that starts
  the browser itself, goes around it.
- For a new window the browser has to take `--new-window`, which Chromium- and Firefox-family
  browsers do.
- A link clicked inside an agent's browser window stays that browser's business: it opens where
  the browser puts it.
- The plugin doesn't say which windows an agent held once and let go. A hidden window that isn't
  claimed now may be one, and it is picked when no visible window of yours is open.
- Omarchy's own direct callers of `omarchy-launch-browser` (opening a copied URL with
  `omarchy-clipboard-open`, the Tailscale panel's sign-in, the Agents panel's add-account button)
  go around both, so their links can still land in an agent's window.
- `$BROWSER` is set only in bash started with `~/.bashrc`. Another shell (zsh, fish), or a
  `~/.bashrc` that doesn't run Omarchy's setup, keeps whatever it sets.
- Removing the package without `tapestry disable` leaves the entry running `tapestry link`, which
  is gone with it, so web links stop opening until the entry is Omarchy's again:
  `omarchy-refresh-applications` copies Omarchy's launchers back, this entry included (or copy it
  from `$OMARCHY_PATH/applications/`, `/usr/share/omarchy/applications/` on a packaged Omarchy).

## When Hyprland crashes

Every load and unload of the plugin adds a line to `~/.local/state/tapestry/loads.log`,
which a crash can't erase: Hyprland's process ID, the plugin's build ID, and the address range its
code was loaded at. The plugin is installed with its debug information, so a crash address names a
line of code:

1. `coredumpctl info Hyprland` shows the crashed Hyprland's PID and its stack. A plugin frame is
   either named `omarchy-tapestry.so + 0x…` (that offset is the answer), or, if the plugin had
   already been unloaded, shown as a bare `0x7f…` address with `n/a`.
2. For a bare address, find the last `load` line for that PID in `loads.log` and subtract its
   `base` from the address.
3. `addr2line -Cfipe /usr/lib/omarchy-tapestry/omarchy-tapestry.so <offset>` prints the function and
   line. Check that `readelf -n` on that file shows the logged `build_id`: an update since the
   crash replaced it.

## Testing a branch: dev mode

`tapestry dev` makes the laptop run tapestry and passkey-push from a git checkout: no package, no
sudo, nothing under `/usr` changed. `tapestry dev off` puts the packaged files back.

```sh
~/git/tapestry-topic/bin/tapestry dev ~/git/tapestry-topic   # the first time (see below)
tapestry dev ~/git/tapestry-other                            # switch to another checkout
tapestry dev                                                 # on or off, and from where
tapestry dev off                                             # back to the package
```

A checkout must have `bin/tapestry`, `lua/tapestry.lua` and `passkey-push/passkey-push`, and its
`bin/tapestry` must have the `dev` command (so a branch from before it needs a rebase onto `main`),
and Tapestry must be enabled. Five things are redirected, each a user-level override:

- **tapestry.lua.** The stub `enable` writes, `~/.local/state/omarchy/toggles/hypr/tapestry.lua`,
  loads the checkout's `lua/tapestry.lua` instead of `/usr/share/omarchy-tapestry/tapestry.lua`.
  If the checkout disappears, it falls back to the packaged one.
- **The tapestry commands.** `~/.local/state/tapestry/dev-bin/` holds links to the checkout's
  `bin/tapestry` and `bin/tapestry-layout-toggle`, and the stub puts that folder first on
  Hyprland's PATH (`hl.env`, applied on every config pass). The plugin runs `tapestry bar ...` by
  name, and SUPER+L runs `tapestry-layout-toggle`, so both come from the checkout. A link in
  `~/.local/bin` wouldn't do: Omarchy appends `~/.local/bin` to PATH, after `/usr/bin`. What
  Hyprland starts afterwards, new terminals included, inherits the new PATH. Terminals already
  open and the Omarchy shell (its menu rows run `tapestry`) keep running `/usr/bin/tapestry` until
  restarted; `command -v tapestry` tells you which one a terminal has.
- **passkey-push's watcher.** A drop-in,
  `~/.config/systemd/user/passkey-push.service.d/tapestry-dev.conf`, replaces only `ExecStart`
  with `<checkout>/passkey-push/passkey-push watch`; the rest of the packaged unit, its
  `EnvironmentFile` included, stays. The watcher restarts if it was running. Without the
  `passkey-push` package this part is skipped.
- **The shell plugins.** The copies in `~/.config/omarchy/plugins/` (`tapestry.notifications`,
  `tapestry.dock`, `tapestry.omnibar`, `tapestry.island`, `tapestry.glasses-time`, and
  passkey-push's panel `alex.passkey-push` once paired) are copied from the checkout's `shell/`
  (and `passkey-push/plugin/`) instead of `/usr/share`: by `dev` itself, and by everything that
  copies them while dev mode is on (`enable`, `refresh`, and `bar`, which the plugin runs after
  every load). Only plugins already installed are copied, and the shell reloads a plugin whose
  files change. A checkout without one of them, or one deleted, leaves the packaged copy.
  `tapestry dev off` copies the packaged ones back.
- **The agent skills.** Their links in each agent's skills folder (see "The skills" under Agents) point at the checkout's `agents/skills/<name>` instead
  of `/usr/share/omarchy-tapestry/skills/<name>`: by `dev` itself, `enable` and `refresh`.
  A checkout without it keeps the packaged one; `tapestry dev off` points them back.

The checkout is recorded in `~/.local/state/tapestry/dev`; `tapestry status` shows a
`dev mode:` line while it is on, and says so if the checkout has been deleted. Turning it on,
switching and turning it off each reload Hyprland. Running `tapestry dev` with another checkout
switches everything to it.

`enable` (which `install.sh` runs) keeps a dev stub while dev mode is on, and nothing else
rewrites the stub: `update`, `refresh`, the post-update and theme-set hooks, `bar` and package
upgrades leave it alone. `tapestry disable` turns dev mode off first: after it nothing runs from a
checkout, and a later `enable` writes the packaged stub.

**Not covered:** the compiled Hyprland plugin (`omarchy-tapestry.so`, which needs a package
build), cable-uhid-bridge, and the XREAL helpers and passkey-push's Chromium extension under
`/usr/share` and `/usr/lib`. Those stay packaged.

**The first time.** A `/usr/bin/tapestry` from a release without dev mode has no `dev` command, so
run the checkout's own: `<checkout>/bin/tapestry dev <checkout>`. In a terminal opened before that,
`tapestry` is still `/usr/bin/tapestry`, so turn it off the same way:
`<checkout>/bin/tapestry dev off` (any checkout with the command works, even after the dev
checkout is deleted).

## Glasses mode without glasses

To work on glasses mode with no XREAL glasses at hand, the plugin can take a monitor that is
already showing for plugged-in glasses:

```sh
tapestry glasses-simulate on                       # the focused monitor, until off or logout
tapestry glasses-simulate on --monitor eDP-1 --for 30m   # a named one, ending on its own
tapestry glasses-simulate on --monitor HEADLESS-2 --ultrawide  # switched to 32:9, as the glasses
tapestry glasses-simulate                          # on or off, where, and the time left
tapestry glasses-simulate unworn                   # off the head: black, the laptop's bar
tapestry glasses-simulate worn                     # back on the head, as before
tapestry glasses-simulate off                      # as an unplug
```

`--for` takes `90`, `90s`, `30m`, `2h` or `1h30m`, up to a week. `tapestry status` shows a
`glasses:` line while the plugin is loaded: `SIMULATED on eDP-1 (ends in 29m 59s; ...)`, `XREAL
plugged in` or `none`, with `, off the head` after the first two while the glasses are off the head
(`SIMULATED on eDP-1, off the head (until ...)`, `XREAL plugged in, off the head`).

The monitor goes through the same path as a plug (`hyprctl tapestry-xreal-simulate`, then the
plugin's connection as for real glasses), so everything that asks "are these the glasses?" says
yes for it:

- the bar gathers at the clock as an island (`tapestry bar glasses`, run by the plugin as on a
  plug);
- the glasses theme you chose (Lupine, or Vantablack), with your own theme kept as the laptop's;
- the black dotted ground, and the Map's dots on it;
- the edge fade (`xreal_edge_fade`);
- Focus mode as a row, at the glasses' window widths.

`off` ends it as an unplug does: the bar and your theme come back through `tapestry bar laptop`.

**One switch, no steps in between.** Going into glasses mode and back changes the theme, the bar,
the ground and the rows, each on its own clock (a theme set returns before every app has
redrawn). The plugin holds a still picture of every screen as it was over the whole change, until
`tapestry bar` has finished and the apps have had a moment to restyle, then fades it into the
result in a third of a second. The screen is still for those few seconds instead of stepping
through the change. It needs Hyprland 0.57; on 0.56 the change shows as it happens.

**The 32:9 switch.** `--ultrawide` also switches the monitor to 3840x1080 at the glasses'
ultrawide scale (`xreal_ultrawide_scale`), as One-family glasses switch after a plug, and back to
its own mode, place and scale at `off`. The screen changes shape both ways; under the still
picture it shows centered on black, then fades into the new shape. It needs a monitor that offers
3840x1080, or a headless output (`hyprctl output create headless NAME`), which can show any mode;
anything else refuses, rather than falling back to some other mode. On a second monitor the
simulation takes the workspace over as glasses do, and it stays there after `off`, since the
monitor stays (real glasses leave); `hyprctl output remove NAME` brings it back to the panel.

**Off the head and back on.** `unworn` and `worn` take the simulated glasses off and put them back
on through the plugin's own wear path, the one `xreal-wear` drives on real glasses (`hyprctl
tapestry-xreal-worn`), with wear detection on for them whatever `tapestry wear` says. Without a
simulation they refuse and say so; with real glasses in, their sensor decides. With the lid open
(or no lid) the glasses park as real ones do, on one screen:

- the monitor goes black and stays black, cursor included, but stays on: real glasses turn their
  output off here and the panel takes over, and there is no second screen to take over;
- it stands in for the laptop's panel: the laptop's bar and your own theme (`tapestry bar laptop
  parked`, as when real glasses park), and no island, edge fade or focus mode row;
- the workspace it showed is carried across and shown again, as on a park.

`worn` puts them back: glasses again, shown, on the same workspace, with the island bar and the
glasses theme back.
Windows stay alive throughout, Map-only ones included, at their sizes (an agent's window keeps
the size it arrived at). With the lid closed, `unworn` darkens them instead, as on real glasses:
black, the glasses' bar kept. `off` while they are off the head ends it as an unplug, black gone.

**It can't get stuck on.** Only the running plugin holds it, in memory; nothing is written to disk
for it. Besides `off` it ends after `--for`, when its monitor goes, when real glasses are plugged
in, when the plugin reloads (`tapestry update`), and when the session ends. After a session that
ended with it on, the plugin's first look at the next login puts the laptop's bar and theme
back, as it does after a session that ended with real glasses in.

**With real glasses.** It won't start while XREAL glasses are plugged in (`on` says so).
Plugging glasses in while it runs ends it and the glasses take over as from a fresh plug: panel
off, ultrawide switch, veil, wear watcher. The bar stays gathered across the change.

**What it can't simulate:**

- the glasses themselves: no USB or HID device, no EDID, so `tapestry xreal`, the ultrawide
  one-shot and the wear sensor have nothing to talk to. Nothing takes them off but `unworn`, and
  the lid-switch block is off (closing the lid suspends as usual);
- the 32:9 screen: the monitor keeps its own size, so the 3840x1080 mode and the 125% scale are
  not applied. A Hyprland headless output (`hyprctl output create headless`) works as a target
  too, at whatever mode you give it, but is only seen through screen sharing or capture;
- the panel turning off, the mode-change re-plug and its hold, the veil and the shared
  workspace block: there is no second screen to hand over to. Off the head, the panel lighting in
  the glasses' place, its veil, the panel watch and the glasses' black frames before their output
  goes are real-hardware only too. The lid is the laptop's real one: closed, `unworn` darkens
  instead of parking, and closing or opening it over a park does what it does with real glasses,
  but a VM has no lid and nothing fakes one;
- time in the glasses: none is counted in `glasses-time.tsv`;
- on aarch64, the island and the Map: they need Hyprland function hooks that only install on
  x86_64 ([ARM](#arm-aarch64)). The bar there gathers at the clock but stays whole, as it does on
  real glasses.

Each start and end is noted in `~/.local/state/tapestry/xreal-plug.log`.

## Agents

A coding agent started from a tapestry workspace (Omarchy's default agent in a terminal, a T3 Code
thread) can act on the app windows there through the `tapestry agent` verbs; one started anywhere
else (a T3 Code thread whose window is on another machine, an ssh session, a cron job) attaches a
tapestry first. Every agent names itself before it claims anything (`tapestry agent attach --name
NAME`, below): the name is the label on each window it works in. Input goes through
[deskpilot](https://github.com/agent-labs-dev/deskpilot)'s Hyprland plugin straight to the target
window's own pointer and keyboard, so your cursor and focus never move; the tapestry plugin rings
the windows the agent is working in (see [Windows an agent is using](#windows-an-agent-is-using)
for the ring, claims and where the agent's windows go).

**It needs Omarchy 4.6 or newer (Hyprland 0.57).** deskpilot's Hyprland plugin doesn't compile
against Hyprland 0.56 (Omarchy 4.5): headers it includes aren't there, and some thirty of the
calls it makes have another shape. Porting it isn't worth it now that Omarchy stable ships 0.57.
Without it an agent would get half the feature, claims and the ring but no click or type, so on
0.56 all of it is off:

- every `tapestry agent` verb, `hypruse` included, refuses at once with exit 1, before it looks for
  the home or reads its arguments, saying that agent computer use needs Omarchy 4.6 or newer
  (Hyprland 0.57), which Hyprland is running, and to run `omarchy update` (or, once the update has
  installed 0.57 but the session still runs 0.56, to log out and back in). The version is the
  running Hyprland's, from `hyprctl version -j`: its `version` field, else its `tag`, so a git
  build's `v0.57.0-12-g...` counts as 0.57. When it can't be read, the verbs go on: that is mostly
  an agent's sandbox, which has to get exit 5 (below) to rerun outside it, not a request to update;
- `tapestry enable` and `tapestry refresh` don't link the skill (below), and remove the links they
  made earlier. They go by the installed Hyprland (the `Version` in
  `/usr/share/pkgconfig/hyprland.pc`), so the post-update hook's `refresh` links it as soon as
  `omarchy update` installs 0.57, before Hyprland restarts into it;
- the plugin built for 0.56 takes no claims: `hyprctl tapestry-agent ...` answers the same
  refusal, and no window is claimed, ringed or placed as an agent's;
- `tapestry status` says so:
  `disabled (Hyprland 0.56.2; needs Omarchy 4.6 or newer, Hyprland 0.57): agent computer use`.

```sh
tapestry agent home                          # the tapestry workspace the agent was started from
tapestry agent attach --name NAME [--workspace N]  # every agent's first step: its name, and a home
tapestry agent detach                        # every agent's last: release its windows, forget its home
tapestry agent window [--json]               # the agent's own terminal window, the home's (or attach's)
tapestry agent open [--map | --working] [--group G] [--app] [--json] [--] URL | CMD [ARGS...]
                                             # a new browser window (or app) as the agent's: map mode
                                             # (the default; --group G: in window group G) or working
tapestry agent cards [--json]                # the home's Map cards: ADDR STATE X Y W H TITLE
tapestry agent place ADDR --map [--group G]  # to map mode (and into window group G)
tapestry agent place ADDR --working [--beside ADDR]
                                             # into the working set, right of the agent's terminal
tapestry agent place ADDR X Y [--json]       # a Map-only card's top-left in Map world units
tapestry agent place gN X Y [--json]         # ...or window group gN's card, in its parent's Map
tapestry agent group create TITLE ITEM... [--json]  # a titled window group at the top (or join it)
tapestry agent group move G|top ITEM...      # windows and groups into G (nesting), or to the top
tapestry agent group rename G TITLE
tapestry agent group close G [--json]        # close every window in G
tapestry agent group list [--json]           # the home's groups: ID PARENT X Y W H TITLE
tapestry agent present ADDR... [--beside ADDR] [--focus]
                                             # place --working, for each
tapestry agent stow ADDR...                  # place --map, for each: back to the Map
tapestry agent close ADDR...                 # close windows of the home
tapestry agent claim ADDR                    # ring a window as the agent's, under its name
tapestry agent claim --home ADDR             # ...and move it to the agent's home, silently
tapestry agent claim --pid PID               # ...or the next window that process opens, there
tapestry agent release ADDR                  # stop
tapestry agent click ADDR X Y [--button left|right|middle]
tapestry agent type ADDR TEXT                # by accessibility in GTK/Qt, else each character on your own keymap
tapestry agent type ADDR --key COMBO         # ctrl+shift+t, Return, alt+F4 (deskpilot's chords)
tapestry agent hypruse VERB [ARGS...]        # hypruse's verbs that leave your pointer and focus alone
```

`hypruse` runs `hypruse VERB ARGS...` (from `PATH`, else uv's) and passes its output and exit code
on. An agent has to run hypruse outside its sandbox too, and approves commands by prefix (Codex's
prefix rule, the skill's `allowed-tools: Bash(tapestry agent:*)` in Claude Code): through
`tapestry agent`, the one approval covers all of its computer use, where each hypruse verb would
ask again. It runs only hypruse's observing verbs (`desktop`, `ui`, `screenshot`, `zoom`, `marks`,
`wait_for` or `wait-for`), and `launch` or `click_ui` (`click-ui`) only with `--background` among
their arguments before any `--`; `launch` without `--workspace` (it opens on hypruse's own workspace,
and `claim --home` brings it home), `click_ui` only with `--window` or `--mark`. Everything else
(`pointer`, `keyboard`, `hypr`, `use_bind`, `sequence`, `clipboard`, no verb) is refused with exit 1:
it takes the user's pointer, keyboard or focus, and `click` and `type` do that work without taking
them. hypruse's own exit 4 ("no result": a `launch` or `wait_for` that timed out) becomes 6, since 4
here means not started from a tapestry; its other codes (2 usage, 3 refused) pass through.

`window` prints the window the home was found through (step 2 or 3 below): the agent's own
terminal (or host app) window, `0xADDR`, or with `--json`
`{"address","class","workspace","pid"}`. Of a terminal process's several windows (Ghostty) it is
the one on the home, the most recently focused there. Exit 4 when the home came from
`TAPESTRY_AGENT_WORKSPACE` or the session's attachment (`attach`), which name no window.

`open` opens a new window as the agent's without touching the user's focus, and prints its
address (`--json`: `{"address","class","title","pid","workspace"}`). A single argument that is a
URL (`scheme://`, `file://` too) opens in a new window of the default browser: the `Exec` of the
desktop file Omarchy's `omarchy-cmd-default-browser` names (else `xdg-settings get
default-web-browser`), the browser `omarchy-launch-browser` would hand the page to, never
`omarchy-launch-browser` itself (Omarchy's `omarchy-browser.desktop`), which focuses the browser
after; else the first of `chromium`, `google-chrome-stable` and `firefox` on `PATH`, run with
`--new-window URL`, or with `--app` as a Chromium app window (`--app=URL`; refused for a browser
that isn't Chromium). Anything else runs as a command. The process is started held (it waits for a gate file
the CLI creates once the marks below are in; a SIGSTOP wouldn't hold under the user's service
manager, which resumes it) and fully detached, so it outlives the agent's command even when the agent's runner kills that command's
process group or session as it ends (Codex does): as a transient user service (`systemd-run --user
--collect`, `ExitType=cgroup`, passed the caller's display and session variables; the pid marked
is its `MainPID`) when the user's service manager answers, else under `setsid -f`. Before it
runs each process that will own the window is marked with `claim-pid PID HOME force`: for a
browser its running main processes first, before anything starts, then the started one (those of
its name whose parent isn't one too), since a running browser hands the new window to its main
process. The plugin then opens the window Map-only on the home, claimed and ringed, whatever the
user is focused on. The first new window of a marked process, or of one the started process
started, is the one: moved home silently (as `claim --home`) if it landed elsewhere, and claimed
under the agent's name, so it is labelled from the moment it opens. Like any claim it is released
two minutes after the agent's last action on it. A window that
arrived in the working set all the same is moved back to the Map (as `stow`). With `--json`
it prints the window's card, as `cards --json` does. No window within 15 seconds: exit 4. A cold
start waits longer, up to
`TAPESTRY_AGENT_OPEN_COLD_WAIT_SECONDS` (45 by default): a browser with no main process running
before (a first launch can take 16 s to map a window), or a started process still alive with no
window at 15 s. Any new window of a marked process counts, even while its title is still
"Untitled" or about:blank; the started process's mark is renewed every 20 s while it waits. The
error says how long it waited and whether the start was cold. Opens run one at a time for the user (a
`flock` on `$XDG_RUNTIME_DIR/tapestry-agent-open-$UID.lock`, held from the snapshot of the windows
before the launch until the new window is held; a turn waits up to 120 s, then exit 4), so opens an
agent starts at once each get their own window rather than all taking the first one that maps. A
mark nothing used lapses after 30 s.

`cards` lists the home's Map cards (`hyprctl tapestry-agent cards HOME`, above): one row each,
`ADDR STATE X Y W H TITLE`, or with `--json` the plugin's array. `place ADDR X Y` places a
Map-only card of the home (`hyprctl tapestry-agent place`), and prints where it went, `X Y`, or the
card with `--json`; a window on another workspace is refused before the plugin is asked, and one
in the working set by the plugin, both with exit 1. X and Y are plain numbers (a sign and a
decimal point allowed).

`present ADDR...` brings Map-only windows of the home into the working set (`hyprctl
tapestry-agent present`, above), in the order given: the first right of the anchor, each next one
right of the one before. The anchor is `--beside`'s window, else the agent's own terminal (`agent
window`) while it is shown on the home, else none (where a window picked back from the Map goes).
`--focus` focuses the first; without it focus stays where it is. `stow ADDR...` sends working-set
windows back to the Map (`hyprctl tapestry-agent stow`). Both print each address, and refuse a
window that isn't on the home (exit 1) before asking the plugin.

**Where windows go.** `open` leaves a window Map-only (a card in the Map, outside the working set)
unless `open --working` asks for the working set, and `place X Y`, `place --map` and the group
verbs only move cards in the Map. Only `place --working` (and its `present`, and `open --working`)
brings a window into the working set.

**Map mode, working mode.** `open` opens in map mode by default (`--map` says so): the window
arrives Map-only, and one that came into the working set all the same is moved back to the Map.
`--working` brings it into the working set as `present` does. `place ADDR --map` takes a window of
the home out of the working set if it is there (as `stow`); `place ADDR --working [--beside ADDR]`
brings it into the working set (as `present`). Both print the address, `--json` its card.
`close ADDR...` closes windows of the home with Hyprland's close (an app may ask first, as with its
own close button) and prints each address.

**Window groups.** Agents work with the same [window groups](#window-groups) the user makes in the
Map, each verb one `hyprctl tapestry-agent` request (above) with the home workspace put in:

- `group create TITLE ITEM... [--json]` makes a group titled `TITLE` at the top level, holding the
  items (each moved there from wherever it was), and prints its id (`--json`: the group,
  `{"id","title","parent","x","y","w","h"}`). When a group already has that title, the items join
  that group instead (`group-move`), so a title stays one group however many times it is given.
- `group move G|top ITEM...` puts the items into `G`; a group item nests in it (`group move g1 g4`
  makes g4 a group inside g1), and `top` takes the items out to the top level. Prints `G`'s id.
- `group rename G TITLE` retitles `G` and prints its id.
- `group close G [--json]` closes every window in `G` and in the groups inside it, politely, as
  their own close buttons do, and prints each address (`--json`: `{"closing":[...]}`); the group
  goes once it is empty. It is refused (exit 1) while any of them is in the working set.
- `group list [--json]` prints `ID PARENT X Y W H TITLE` per group of the home, as
  `hyprctl tapestry-status` lists them (`--json`: its entries, members included). `X Y W H` is the
  group's card in its parent's Map: the top's, or the group it is nested in.
- `place gN X Y [--json]` moves group `gN`'s card in its parent's Map like a window's (`place ADDR
  X Y`) and prints where it went (`--json`: the group). The plugin keeps it there.
- `open --group G` (map mode only; with `--working` it is refused before anything opens) and
  `place ADDR --map --group G` put the window in group `G`, made at the top level when no group has
  that title. The window is filed once it is Map-only, so `place --map --group` first stows a
  working-set window. `open --group ... --json` prints the window's card, whose `window_group` is
  the group's id.

An `ITEM` is a window of the home (an address, refused before the plugin is asked when it isn't on
the home, as for every verb) or a group id. A `G` is resolved the same way by every verb: a group
id (`g3`, per workspace) is used as given; anything else is a title, and names the home's one group
whose title it is, compared whole and case-insensitively (ASCII letters; other letters exactly).
No group with that title is exit 1 for `move`, `rename` and `close`; `create`, `--group` and
`place --map --group` make it. Several groups with that title is exit 1 for every verb, listing
their ids so the agent names one. A title is 1 to 64 printable code points, the whitespace around
it dropped (as the Map drops it from a typed title); a title with `--` as a word is refused
(hyprctl drops a bare `--` from the request), and so is one that reads as a group id or `top`.
`open --group` checks `G` before it launches anything, and `place --map --group` before the window
moves, so a refused `G` leaves no stray window; then, with the window Map-only, the title is looked
up again and the window filed. Looking a title up and making or joining its group run under one
lock per home (`flock` on `$XDG_RUNTIME_DIR/tapestry-agent-groups-$UID-HOME.lock`), so opens and
creates of one new title at once converge on one group. A filing that fails after the window
opened exits 1 naming the window, which stays Map-only in no group.

Known limits:

- Titles are shared, not owned: an agent's `--group Flights` adds to a "Flights" group the user or
  another agent session made, and a group the agent made can be renamed, emptied or closed by
  them in turn. Two groups with one title make that title ambiguous until one is renamed; the ids
  still work.
- Presenting a window takes it out of its group: `place --working` (and `present`) moves it into
  the level focus mode shows, and `place --map` or `stow` doesn't put it back. An agent re-files
  it by title with `place ADDR --map --group TITLE`.
- Case-insensitive matching covers ASCII letters only: "Cafés" and "CAFÉS" are two titles.
- Groups live in the plugin's memory: a plugin reload or a Hyprland restart drops them, and with
  them every id an agent noted.

`claim --home` claims the window, then moves it to the home workspace with Hyprland's own silent
move (`hl.dsp.window.move` with `follow = false`, the request hypruse sends), so the user's view
stays put; a window already home is only claimed. It is how an agent brings home a window hypruse
launched in the background: hypruse's own `move_window` refuses a workspace on screen under
`HYPRUSE_BACKGROUND=1`.

**The skills.** On Omarchy 4.6 or newer, `tapestry enable` links two skills
(`/usr/share/omarchy-tapestry/skills/NAME`, from `agents/skills/NAME` in the repo) into the
skills folders Omarchy's own skill linker (`omarchy-agent-skills-link`) links its skills into,
each made when missing as Omarchy makes them: `~/.agents/skills`, `~/.claude/skills`,
`~/.codex/skills`, `~/.pi/agent/skills`, `~/.gemini/config/skills`, `~/.hermes/skills`, and each
Hermes profile's. So whichever coding agent Omarchy runs loads them, with nothing to choose and no
agent favoured:

- `tapestry-agent`, computer use;
- `tapestry-present`, presenting options: when the user asks for options to look at themselves
  (compare, find me, plan a trip), it researches with web search and fetch, opens the page of each
  option it decides to include in map mode in a titled window group per kind (`open --group
  Flights`, or `place --map --group` for a window it already has), writes the result as an HTML
  page and, at the end,
  places only that page in the working set; it books in the background only up to the final
  confirm step. It defers to `tapestry-agent` for the basics.

Every skill Tapestry ships is linked the same way, each on its own; a new one is one more name in
`SKILLS` (`bin/tapestry`), `TAPESTRY_SKILLS` (`CMakeLists.txt`) and the package contents in
`ci/linux-check-container.sh`. `tapestry-agent` teaches the steps: `tapestry agent attach --name
NAME` first, every time (hypruse as usual only when attach finds no tapestry), `release` each
window when done with it and `detach` when the task is done, look with `tapestry agent hypruse`, claim a window the app already has or
launch one in the background and `claim --home` it, then click and type only through
`tapestry agent`. It has Codex ask once for the `["tapestry", "agent"]` prefix outside the
sandbox, and, when Codex's approval policy rejects that request outright, ask the user to choose
**Ask for approval** in `/permissions` (or start Codex with `-a on-request`).
`tapestry refresh` (the post-update hook) links it for an agent installed since, puts back a
missing link and follows dev mode to the checkout's copy; so does the first `tapestry agent`
command that finds a link missing (an agent's folder removed and made again since enable),
quietly; an entry there that isn't tapestry's
link is left alone. A link that can't be made is a note on stderr, never a failure.
`tapestry disable` removes only tapestry's links.

`ADDR` is a window's address from `hyprctl clients`; `X Y` are logical pixels from the window's
top-left corner. `click` and `type` mark the window (its ring) before and after the action, send
it in deskpilot's hidden mode, and refuse an XWayland window, which only the X server's own input
reaches. While the window shows on a monitor and no Map is open, the agent's cursor glides to a
click first. A long text is sent in parts and queued as one action, so nothing lands in between.

**The home.** Every verb first finds the workspace the agent was started from, and refuses unless
it uses the tapestry layout (`hyprctl workspaces`, `tiledLayout`), before it reads its own
arguments. First hit wins:

1. `TAPESTRY_AGENT_WORKSPACE=<id>` in the agent's environment.
2. The workspace attached to the agent's session (`tapestry agent attach`, below).
3. The window of the nearest ancestor process that has one. A detached multiplexer server (a
   windowless ancestor whose parent is pid 1 or `systemd --user`: tmux, herdr, zellij) leads on, one
   hop and no further, to the processes connected to its Unix sockets (`ss -xp`), its attached
   clients, and their terminals. A tmux server is asked which of its clients show the session of the
   walk's pane (`TMUX` and `TMUX_PANE` from the start's environment, asked with the server's own
   binary, two seconds at most; a grouped session, `tmux new -t`, counts as its group): only those,
   the most recently focused of them if several. When no client shows it (switched away from, or
   started detached) or tmux can't tell, all its clients count, as before. Hyprland itself (its pid
   from the instance's `hyprland.lock`) is never walked through: it is connected to every app.

   Codex runs its sessions' commands in a shared background app server (`codex app-server --listen
   unix://...`), not under the terminal each session runs in. The server is a child of the session
   that started it while that session lives (later, of a daemon under `systemd --user`), so the walk
   up from a command never looks above it: it ends there, and each Codex client connected to the
   server (a session's terminal UI, any `codex` process that isn't `app-server`), and the session
   that started it (its parent, or that parent's Codex children when the parent is a launcher), is
   walked as above: its ancestors, and past tmux, herdr or zellij one hop to their clients. A
   session's workspace is the home kept for its terminal session, if any and no other session
   reached that terminal session; else unknown when another session reached one of its window owners
   and those windows are on several workspaces (one Ghostty process for both, or a tmux server
   attached from terminals on several workspaces that can't say which shows which session); else its
   most recently focused window's. An editor extension's private app server (over stdio, no Codex
   client connected) is walked past like any process, to the editor's window. When every session is
   on one known workspace, that is the home. Otherwise the sessions in the thread's folder decide:
   the command's `CODEX_THREAD_ID` looked up, read-only, in the `threads` table of the newest
   `${CODEX_HOME:-~/.codex}/state_*.sqlite` (with `sqlite3`), matched exactly (not a subfolder)
   against the folder each session's `-C`/`--cd` names, or else its working folder. If they are on
   one known workspace, that is the home; if none of them has a window, exit 4; else (several, or
   one with a window and one without) exit 1, saying why: the thread's folder couldn't be read, or
   no session or several run in it. Running the sessions in different folders, or closing the
   others, settles it; so does naming the workspace inline, `TAPESTRY_AGENT_WORKSPACE=N tapestry
   agent ...`. The app server keeps the environment of the session that started it, so
   `TAPESTRY_AGENT_WORKSPACE` set in a Codex session's terminal may not reach its commands. When
   `ss` fails or shows no socket's process, the sessions can't be found: exit 5 (or 1 without `ss`).
4. The host table, for agents a background service starts: rows `ENV_VAR window_class`, the first
   whose variable is set in the agent's environment names the window. Rows in
   `~/.config/tapestry/agent-hosts` (`#` comments) come first, then the built-in
   `T3CODE_HOME com.t3tools.T3Code`.

Several windows: the most recently focused. A home found through a window is kept for that
terminal session, in `$XDG_RUNTIME_DIR/tapestry/agent-home/<pid>-<start time>`, keyed on the shell
(or other process) just below the window's owner. A terminal that runs every window from one
process (Ghostty) would otherwise answer with whichever of its windows was focused last. The kept
home holds while that process lives, its workspace is still a tapestry and the window's owner
still has a window there. One found through several Codex sessions, or through a terminal session
another Codex session reached too, isn't kept: which session ran the command isn't known. Without
`HYPRLAND_INSTANCE_SIGNATURE` (a service's environment) the live Hyprland instance with the newest
`hyprland.lock` is used.

**Attaching: a name, and a home for agents started elsewhere.** Every claim carries the agent's
name, and the verbs that claim or act on a window (`claim`, `open`, `click`, `type`,
`hypruse click_ui`) refuse with exit 1 until the agent has one: they say to run `tapestry agent
attach --name NAME`. So attaching is every agent's first step. The name is a short label for the
task (`nyc-flights`), one word of 1 to 64 letters, digits, dots, dashes and underscores, starting
with a letter or digit, and it is never made up: a label from the process (`claude-4242`) would
name the process, not the work. `TAPESTRY_AGENT_NAME=NAME` names an agent inline instead, over its
session's; that is the way for an agent whose session attach can't tell (below). An agent no
tapestry window started also has no home to find (exit 4, whose message says to attach): a T3 Code
thread whose window is on another machine, an ssh session, a cron job, any service's agent.
`tapestry agent attach` gives its session one too:

- **Which tapestry.** `--workspace N`, else `TAPESTRY_AGENT_WORKSPACE`, else the session's
  attached workspace while it is still a tapestry (attach is idempotent), else the first that is a
  tapestry of: the home the agent's own windows give it (as above, so attaching never moves an
  agent a window started), the workspace on the focused monitor, on the other monitors, and that of
  the most recently focused window. None: exit 4, saying how to make one. The agent works in a
  tapestry the user has, not one of its own: Hyprland deletes an empty workspace no monitor shows,
  so one made for the agent would come and go and would need the tapestry layout forced on it, and
  in a tapestry its windows are Map-only cards, out of the working set, which the user can watch
  and take over.
- **What it prints.** On stdout only `export TAPESTRY_AGENT_WORKSPACE=N` and
  `export TAPESTRY_AGENT_NAME=NAME`, for `eval "$(tapestry agent attach --name NAME)"` in a shell
  that runs on; on stderr which workspace and why.
- **How later commands find it.** Most agents run each command in a fresh shell, where an exported
  variable is gone by the next one. So attach records the home in
  `$XDG_RUNTIME_DIR/tapestry/agent-attach/<pid>-<start time>`, keyed on the session's anchor: from
  the command, its nearest ancestor that isn't a shell (sh, bash, zsh, fish and the like, or env,
  nice, nohup, timeout, stdbuf, setsid), which is the agent itself for Claude Code, Codex or a T3
  Code thread. When that process hosts many sessions (pid 1 or `systemd --user`, Hyprland, a
  tmux, zellij, herdr, screen, abduco or dtach server, or a window's owner such as a terminal), the
  anchor is the process just below it: the pane's, tab's or login shell's. Every verb of the same
  session finds the same anchor. The start time keeps a later process given the anchor's pid from
  inheriting the record. Under Codex, whose app server may run several threads' commands, the
  record is per thread too (`@<CODEX_THREAD_ID>`). A command whose own parent hosts many sessions
  (one a service manager runs directly) has no anchor: attach refuses with exit 1 and says to set
  `TAPESTRY_AGENT_WORKSPACE` (and `TAPESTRY_AGENT_NAME`) in the agent's environment instead.
- **Its own window.** Attach also records the agent's own window when one on this machine started
  it (found as without an attachment, on any workspace): while that window is open it is `tapestry
  agent window`, `place --working` goes beside it, and the agent's claims carry it as `from` for
  the name tab's go-to button. A session with no window here records none.
- **Claims.** Every claim, mark and `claim-pid` carries the session's name, so every window the
  agent opens, claims or acts on wears it. Attached again under another name, the session's claimed
  windows take the new one.
- **When the home goes.** If the attached workspace stops being a tapestry, or Hyprland deletes it
  (empty, and no monitor shows it), every verb exits 4 saying to attach again, which picks afresh.
- **Releasing.** `tapestry agent release ADDR` lets go of one window the agent is done with;
  `tapestry agent detach`, every agent's last step, releases every window claimed under its name
  (`TAPESTRY_AGENT_NAME`, else the session's; they stay open), forgets the record and prints
  `unset TAPESTRY_AGENT_WORKSPACE TAPESTRY_AGENT_NAME`. An agent that stops without either leaves
  nothing behind for long: each claim is released two minutes after the agent's last action on it
  (`plugin:tapestry:agent_claim_idle_s`). Attach and detach drop the records of sessions that ended,
  and take a lock (`flock`), so two commands of one session attach once.
- **Input.** Nothing else changes: `click` and `type` go to the window through deskpilot's hidden
  input, and `tapestry agent hypruse` runs `launch` and `click_ui` only with `--background`,
  whatever `HYPRUSE_BACKGROUND` the agent's environment has (a call's own `--background` wins over
  `HYPRUSE_BACKGROUND=0`). It doesn't set `HYPRUSE_BACKGROUND=1`: that confines `click_ui` to
  hypruse's own workspaces, so it would refuse the agent's windows in its home.

| Exit | Meaning |
| --- | --- |
| 4 | No home: not started from a tapestry, and no workspace attached (`tapestry agent attach --name NAME`) |
| 5 | Run `tapestry agent` outside the agent's sandbox: Hyprland can't be reached, or the sandbox has a process list of its own |
| 6 | `hypruse` only: hypruse found no result (its own exit 4), e.g. a `launch` or `wait_for` timed out |
| 1 | Anything else refused: the reason is on stderr. A verb that claims or acts on a window with no name for the agent says to run `tapestry agent attach --name NAME`. On Hyprland 0.56 (Omarchy 4.5) every verb refuses so, before it looks for the home: computer use needs Omarchy 4.6 or newer |

**deskpilot** is installed per user with `uv tool install`, pinned to one commit (`DESKPILOT_PIN`
in `bin/tapestry`) of tapestry's fork, `alxrod/deskpilot` (its `focus-borrow` branch): upstream plus
tapestry's fixes, until upstream releases them.

- Typing works while a virtual keyboard such as `wtype`'s is the seat's keyboard.
- A menu the agent opens in a Map-only window takes no grab, so the user's typing never goes into it
  and their clicks elsewhere don't close it (deskpilot took a hidden window on the workspace in view
  as on screen).
- Hidden keys, pastes and clicks for a window of the app the user is in (one Chrome process holds
  the user's windows and every web app's) borrow that app's focus instead of being refused; see
  "Focus borrowing" below.
- Borrowed input goes as fast as the app takes it: keys wait for the app's ack every 32 events, a
  paste is one chord, an IME commit is one `commit_string`, a click runs in one event-loop turn.
- The user's surface is entered again with the keys the keyboards hold, not Hyprland's seat list,
  which keeps a key pressed before fcitx5 grabs the keyboard and released after.

`tapestry enable` and `tapestry refresh` install it and
build its plugin for the running Hyprland ahead of the first click (see [Install](#install)); a
verb that needs it installs it too when it isn't there, or is at another commit. uv, git, gcc,
make and pkgconf are the package's optional dependencies for this (`install.sh` installs them).
The plugin is loaded on first use, and stays loaded.

**hypruse** comes from PyPI, installed per user with `uv tool install hypruse==<HYPRUSE_VERSION>`
(`bin/tapestry`) by `enable` and `refresh` when no `hypruse` is on `PATH`: it is in no official
Arch repository. `tapestry agent hypruse` runs the one on `PATH`, else uv's
(`$(uv tool dir --bin)/hypruse`), since a service's `PATH` may lack `~/.local/bin`. `click`
and `type` refuse with uv's error if the install fails, and give up on an action still pending
after 60 seconds. A deskpilot plugin of another build already loaded may answer `usage:`:
`tapestry agent` says so, and `$(uv tool dir --bin)/deskpilot plugin load` replaces it.
## Welcome window

The `tapestry.welcome` shell plugin (`shell/welcome/`) shows a setup checklist, the wear detection
switch, passkey-push pairing, and a guided tour of the Map and focus mode on three practice
windows. `tapestry enable` installs it with the Omarchy menu entry Tapestry > Help; `tapestry
refresh`, which the post-update hook runs, adds both for a user who enabled tapestry before they
existed, once the Omarchy shell is running to enable the plugin. The plugin has a service (it
watches Hyprland's events) and a panel (the window, the practice windows and a full-monitor coach
overlay). The step logic is `tour.js`, tested under node by `tests/welcome_tour_test.mjs`.

**When it opens.** `tapestry welcome --auto` and `--login` decide, and they are quiet when it
doesn't open. At login, the plugin's watcher runs `tapestry welcome --login` as the shell starts
(and again every 2 s, up to 10 tries, while the shell can't open its panel yet): it opens on a
tapestry, with windows or none, once per Hyprland session, and leaves
`$XDG_RUNTIME_DIR/omarchy-canvas/welcome-login-<HYPRLAND_INSTANCE_SIGNATURE>` so a shell restart
or plugin reload in the same session opens nothing. The first time (no
`~/.local/state/tapestry/welcome-seen`) `--auto` opens it on any tapestry, after `SUPER+L` or
`tapestry default tapestry` makes one, and writes `welcome-seen`. After that it opens only when
the focused workspace is an empty tapestry. Except that first time, neither opens it while
`~/.local/state/tapestry/welcome-off` exists. The watcher runs `--auto` when the focused workspace
becomes empty, and `--auto` checks that it's a tapestry; closing the welcome window or a practice
window doesn't count, and the watcher's first look at each monitor (which a login is) counts for
nothing, which is why `--login` exists. `tapestry welcome` opens it whatever the flags say, and so
does Omarchy menu > Tapestry > Help. `tapestry welcome off` and `tapestry welcome on` write and
remove `welcome-off`, which is the window's "Don't show again" checkbox. An open window is left
alone.

**Its size.** About two thirds of the screen's width inside the glasses' safe area (832 of a
1280-wide laptop at 1.5x), which it asks for as its minimum width as well as its maximum; and about
two thirds of the screen's height inside the safe area, up to 600 (560 on that laptop), which
leaves room for the bar and the gaps. A tapestry's row keeps every column
at least as wide as the minimum width its windows ask for (up to the view), so the welcome window's
column is that wide even beside another window, whose column keeps its width while the row scrolls;
and it keeps a window to the maximum size it asks for (its own, or a `max_size` window rule),
centered in its place. The size depends on the screen only, not on the page; the page scrolls if
the checklist is longer. Its content is padded more at the top and sides
than at the bottom. It maps only once the checklist has been read (or after 4 s), and Take the
tour hides it until the tour ends.

**The tour.** Take the tour opens the Map (`hyprctl tapestry-map open`) and then three practice
windows straight into it as cards: before opening them it asks the plugin for each by title with
`hyprctl tapestry-map arrive 'Tapestry practice N'`, so they never tile in focus mode first. Then:
pan and scroll the Map; drag a window by its top; click any one window to work on it in focus
mode; open the Map again and click a different one; take several at once with a box from the
empty ground (a right-drag with a mouse) or SUPER-clicks; in focus mode, `SUPER+F` (full screen, the focused column filling
the view) and `SUPER+J` (stacking), the standard dwindle key bindings for Omarchy; and swipe three
fingers sideways to move between windows. Finish tour closes the practice windows and brings the
welcome window back in focus mode (`tapestry welcome --focus`, which focuses it: a Map-only window
focused by the user comes back into the working set). Without the Map the windows tile and it
starts at `SUPER+F`. The omnibar is left out of the tour. The welcome window is out of the way
for the whole tour, and maps again (into focus mode) when it ends, by Finish or Exit tour.

**The checklist.** `tapestry onboarding --json` prints `{"rows": [...]}`, in display order, and is
the only source of row state and fix commands; the window renders it and runs a fix's `argv`
(`detached` when the command may restart the shell or open a terminal), then asks again. It lists
only what the user can act on, under two headings. Setup: one row, Tapestry is up to date, which
is done when the plugin is on and loaded, built for this Hyprland, the shell plugin copies match
the package and the agent skill is linked, and otherwise carries the one button that gets there
(Turn on, Update, or Refresh); then Tapestry as the default layout, a switch (`tapestry default
tapestry`, and `tapestry default dwindle` to turn it off), and agent computer use (on an Omarchy
new enough for it). The coding agent has no row: it is Omarchy's to choose, and the skills are
linked wherever Omarchy links its own. Every row has a `subtitle`, shown done or not, that says
what Tapestry does for it (the default layout's label and subtitle follow its switch). Optional features (rows with
`"section": "optional"`): wear detection and a phone for passkeys (when passkey-push is installed).
A row has a `state` (`done`, `todo`, `optional`, or `off`: a switch is `done` when on and `off`
when off, drawn as a check or a cross), a `detail` (what's missing, shown only when it
isn't done), and a `fix` when one exists. The default layout and wear detection rows are settings:
each has a `toggle` with its on and off commands in place of a state. Take the tour sits centered
under the checklist. The top level also carries `show_when_empty`,
the checkbox's state, `plugin_on`, whether the plugin is loaded (the tour needs it),
`map_available`, whether the Map runs here (the tour's text uses it), and
`tapestry_here`, whether the focused workspace is a tapestry (decided as
`welcome --auto` decides it): Take the tour waits for one, and the window asks again when the
focused workspace changes. Existing users get the plugin through `tapestry refresh`;
`tapestry enable --reopen-welcome` is what the Turn on button runs, and it reopens the window
afterwards.

**The tour's events.** The plugin posts the Map's state changes to Hyprland's event socket, so the
tour never polls: `tapestry>>map-open,WS`; `tapestry>>map-close,WS,HOW,ADDR...`, where HOW is
`pick`, `super-pick` (SUPER-clicks or `SUPER+A`), `marquee`, `dismiss`, `launch` or `notification`
and the addresses are the resulting working set; `tapestry>>map-pan,WS` at the end of a pan
gesture, and at most twice a second while a mouse
wheel turns (a wheel has no end); `tapestry>>card-moved,WS,ADDR` at the release of a card drag
that changed its bounds; and `tapestry>>row-scroll,WS` when a row swipe settles, and when keyboard
focus (`SUPER+arrows`) scrolls the row to the focused window; `tapestry>>row-full-width,WS` and
`tapestry>>row-stack,WS` when `SUPER+F` or `SUPER+J` acts on a tapestry's row. WS is the workspace
id and addresses are hex without `0x`, as in Hyprland's own events. `hyprctl tapestry-cards` (no
`-j`; it always answers JSON) answers `{"monitor","map_open","cards":[...]}` for the focused
monitor, each card `{"address","x","y","w","h","selected"}` in monitor-local logical coordinates;
the list is empty when the Map is closed.

**The tour's highlights.** The plugin draws the outline and number on each practice window a step
points at, in its own render pass after the windows: on the window's Map card while the Map shows,
else on the window where it is drawn that frame (mid-animation, mid-swipe), so they never lag. The
coach only says which: `hyprctl tapestry-tour-highlight ADDR=LABEL;ADDR=LABEL` sets the whole set
(up to 8, labels up to 32 bytes), `hyprctl tapestry-tour-highlight clear` clears it; it answers
`ok`, or `refused` for a malformed set, which changes nothing. The outline is in the active border's
colours, the label on a pill in its first colour, in the box's top-left corner but kept inside what
is in view (the screen less the glasses' safe area), so a card partly off screen keeps its number.

**Windows that arrive in the Map.** `hyprctl tapestry-map arrive TITLE` asks for the next window
with exactly that title to open Map-only on its tapestry, as an agent's window does: it never tiles
first, and while the Map is open it only adds its card (any other window opening then leaves the
Map with only it, as an app launched from the Map). One window per request; a request no window
uses lapses after 10 s, and at most 16 wait. It answers `ok`, or `ignored` for an empty title or a
full queue.

### Focus borrowing

A client has one `wl_keyboard` focus and one `wl_pointer` focus. When the agent's window and the
user's are windows of one app, the agent's input can only reach its window if that app's focus is
lent to it for a moment. The plugin's `tapestry-focus-borrow` brokers this for deskpilot, in-process:

1. **The user isn't in the app**: input goes straight through, as before.
2. **The user is in the app**: the action waits until the user has been idle `idle` ms (no key,
   button, scroll or motion). It also waits while the app has a menu or popup open in a window the
   user can see, an input method is composing in it, a key or button is held, or the user is in the
   agent's window itself. It gives up after `wait` ms. A popup in the agent's own window, or in
   another Map-only window, doesn't count: the agent's own Escape or choice is what closes it.
3. **Borrow**: the plugin snapshots the user's window and draws the snapshot in its place, so the
   app's blur repaint (caret, selection colour) never shows. deskpilot enters the agent's window on
   the app's own keyboard or pointer, sends the input, and enters the user's surface again. The
   snapshot goes once the app has drawn twice after that. Hyprland's focus, the active window, the
   border and the IPC events never change.
4. **Preemption**: any user input ends a borrow. Between keystrokes the keyboard goes back before
   the input is delivered; mid-keystroke the user's keys are held to the end of that keystroke and
   replayed. The rest waits for the next idle moment.

The app still sees one blur and one focus per borrow: `blur`/`focus` handlers run (autosave,
onblur validation, a typing indicator stopping). Caret and selection come back as they were.

| Setting (`hl.config({ plugin = { tapestry = { ... } } })`) | Default | What |
| --- | --- | --- |
| `focus_borrow` | `""` | Per-app rules, first match wins: `APP=borrow\|wait-until-user-leaves-app\|refuse [idle:MS] [wait:MS] [method:keys\|paste\|ime] [chord:CHORD]; ...`. `APP` is a class glob (`*`, `?`); `*=...` sets the rest. Defaults: `borrow idle:1500 wait:30000 method:paste chord:ctrl+v` |
| `focus_borrow_freeze` | `1` | Draw the user's window from a snapshot during a borrow |
| `focus_borrow_defer` | `button,key,popup,ime` | Which states defer a borrow |
| `focus_borrow_ack_every` | `32` | Key events between waits for the app's ack |
| `focus_borrow_hold_ms`, `focus_borrow_gap_ms` | `0`, `0` | Key hold and keystroke gap while borrowed |
| `focus_borrow_thaw_commits`, `_thaw_settle_ms`, `_thaw_max_ms` | `2`, `32`, `400` | When the snapshot goes |

**Agents paste text by default.** `tapestry agent type ADDR TEXT` sends text that accessibility
(below) didn't take by the app's `method`:

- **`paste`**, the default, offers the text to that app alone and sends `chord`: one request
  whatever the length, about 40 ms for 3 KB into Chrome, where keys take about three seconds. A
  window tagged `terminal` gets `ctrl+shift+v` (as Omarchy's universal paste picks), and
  multi-line text into one is refused, since a pasted newline can run a command. The user's
  clipboard stays theirs. If the app owns it (they last copied there), the app would paste that
  instead, so deskpilot refuses with `owns_clipboard` before offering anything, and `type` falls
  back to keys (refusing multi-line text, whose newlines keys would send as Return). Any other
  refusal stops `type`, as the text may already be offered.
- **`keys`** types it, for an app a paste doesn't suit.
- **`ime`** commits the text in one text-input-v3 `commit_string`, only while borrowing the user's
  focus (otherwise it's pasted). Chrome and Electron accept it only when started with
  `--enable-wayland-ime`, and it stays opt-in until its interplay with fcitx5 is understood: with
  `--enable-wayland-ime`, a user's textarea once got a run of stray Enters.

A newline is text in a paste or commit, not a Return key. The output says which route the text
took (`typed by paste (ctrl+v)`).

deskpilot keeps a paste's offer until the app has read it for the chord (some 25 ms in Chrome),
including when the user moves into the app meanwhile, so the user's clipboard never lands in the
agent's page. The user's own paste into that app waits for it, never more than 150 ms. If the
app is still busy then, it is offered no clipboard until the agent's paste lands: the user's paste
pastes nothing (they paste again), and `type` exits 1 saying the agent's may not have landed.
deskpilot holds no other input of the user's for a paste, and a borrowed keystroke the app is slow
to acknowledge gives way after 140 ms, so the user is never held up more than 150 ms.

**Before any of these, accessibility.** For a GTK or Qt window (GNOME and KDE apps), `type` first
asks `tapestry-a11y-text` (`/usr/lib/omarchy-tapestry`, with hypruse's accessibility module) to put
the whole text into the window's one text field with AT-SPI `EditableText.InsertText`: no keys, no
focus and no borrowing, one call whatever the length, and the field read back at once. As typing
does, it replaces the field's selection (a GTK entry starts with all of its text selected), else
goes in at the caret. The output says `typed by accessibility (GTK), read back exact`. It applies
only when:

- the toolkit is GTK or Qt (Qt apps answer only with the session's accessibility switch on, which
  `tapestry enable` turns on). Chrome and Electron expose no `EditableText` on web fields, and a
  hidden Chrome's tree lags by seconds, so a read-back there would prove nothing; Firefox isn't GTK
  or Qt to this check;
- exactly one editable text field is showing in that window (no toolkit says which field has focus
  in a window without keyboard focus, so one field is the only place text surely goes), and it
  isn't a password field. A window that also holds a field from another process (a web view's
  page in a GTK 3 app) is skipped: the agent may mean the page's field;
- the user's keyboard focus isn't in that window (the text would land at their caret).

Line breaks go in whole only where the field says it's multi-line (GTK text views, Qt Widgets text
edits). Any other field gets the text with its line breaks removed, since a one-line field can't
hold one, and the output adds `line breaks removed: a one-line field`. Qt Quick says it of none of
its fields, so a Qt field that doesn't say gets the text whole first: a Qt Quick text area reads the
breaks back as U+2029 and keeps them; any other field is put back and gets the text without them.
Text that is only line breaks goes by keys, which press Return.

Otherwise nothing is sent, and `type` goes on with the method above (a paste, by default); so it
does when the text was sent but the field read back unchanged (a Qt web view's field takes none). If the field takes the
text differently (a length limit, a filter), the helper puts back what it held and `type` exits 1
rather than send it again; if the put-back doesn't hold, the error says to check the field.

## How it fits together

The packages, and what each one puts where:

```mermaid
flowchart LR
  T["omarchy-tapestry"] -->|"depends on"| P["passkey-push"] -->|"depends on"| B["cable-uhid-bridge"]
  T --> EN(["tapestry enable"])
  EN --> hypr
  EN --> omarchy
  P --> PAIR(["passkey-push pair"]) --> PP["Chromium extension,<br/>user services, pairing panel"]
  B --> KEY["virtual USB security key"]
  subgraph hypr["Hyprland"]
    direction TB
    SO["plugin: tapestry layout, Map,<br/>glasses ground, XREAL"]
    LUA["tapestry.lua: keys"]
  end
  subgraph omarchy["Omarchy shell"]
    direction TB
    SH["shell plugins: dock, notifications,<br/>omnibar, island, glasses-time, welcome"]
    MENU["menu rows"]
    HOOK["post-update hook"]
  end
```

How a release reaches a machine:

```mermaid
flowchart LR
  TAG["tag vX.Y.Z"] --> GHA["GitHub Actions<br/>x86_64, aarch64 × stable, rc, edge"]
  WATCH["every 6 h: new Hyprland build?"] --> GHA
  GHA --> REL["GitHub release<br/>packages, manifest.json, SHA256SUMS, install.sh"]
  REL --> INST["install.sh<br/>first install"]
  REL --> UPD["tapestry update<br/>run by omarchy update"]
  INST & UPD --> PAC["package for this CPU and Hyprland build,<br/>sha256 checked, one sudo pacman -U"]
```

## Layout

| Path | What |
| --- | --- |
| `canvas-core/` | The canvas engine (pure C++20, from HoloDesk's layout core) and its tests |
| `src/` | The Hyprland plugin: `tapestry` layout, Map session, input, rendering |
| `lua/tapestry.lua` | Loaded through Omarchy's toggles folder; loads the plugin and binds keys |
| `shell/notifications/` | The notifications shell plugin: Omarchy's own, top-center in glasses mode; a click with the Map open brings the sender's window |
| `shell/dock/` | The dock shell plugin: Omarchy's own, never shown on a tapestry |
| `shell/omnibar/` | The menu shell plugin: the omnibar on tapestries, Omarchy's own menu elsewhere; also its Jev server (`server/`, not packaged) and plan |
| `shell/welcome/` | The welcome window shell plugin: setup checklist, practice windows and the guided tour (`tour.js`) |
| `config/tapestry-glasses.lua` | Defaults for focus mode on XREAL glasses, copied to `~/.config/hypr/` |
| `bin/` | `tapestry` and the four-way `tapestry-layout-toggle` |
| `libexec/` | `xreal-ultrawide`, the one-shot that switches XREAL glasses to ultrawide; `tapestry-a11y-text`, `tapestry agent type`'s accessibility route for GTK and Qt text fields |
| `agents/skills/` | The `tapestry-agent` and `tapestry-present` skills for coding agents, installed to `/usr/share/omarchy-tapestry/skills/` and linked by `tapestry enable` (see [Agents](#agents)) |
| `passkey-push/` | The `passkey-push` package: the script, its user service, launcher entry, Chromium extension and pairing panel |
| `packaging/` | The split PKGBUILD (`omarchy-tapestry`, `passkey-push`) and their install scripts |
| `install.sh` | The installer and updater: prebuilt packages from the latest release, or a source build |
| `ci/` | `check.sh` runs every check; Linux checks run in a linux/amd64 Arch container with Omarchy's Hyprland, once for stable and once for rc. `build-release.sh` builds release packages (`build.Dockerfile` x86_64, `build-aarch64.Dockerfile` aarch64), `release-manifest.py` merges them into `manifest.json`, `hyprland-watch.sh` finds Hyprland builds the release lacks |
| `.github/workflows/` | `release.yml` (tags) and `hyprland-watch.yml` (every 6 hours) |

## Checks

```sh
tools/omarchy-vm/omarchy-vm gate   # the preferred merge gate: the container checks natively on a warm x86 cloud machine (docs/omarchy-vm.md)
ci/check.sh           # the fallback: host CTest + CLI tests (the tour test needs node), then per channel (stable, rc) in a linux/amd64 container (emulated on Apple Silicon): compile, CTest, symbol check, Lua, makepkg
ci/check.sh --host    # host only
bash tests/passkey_push/run.sh   # passkey-push, sealed (Linux; the container runs it too)
bash tests/install_test.sh       # install.sh and tapestry update, sealed: fake pacman, sudo and makepkg, release on loopback (Linux)
bash tests/release_test.sh       # release-manifest.py and hyprland-watch.sh against fixture databases (Linux)
bash tests/omarchy_vm_test.sh    # tools/omarchy-vm, sealed: fake coder, no AWS (macOS or Linux)
```

To see a change working in real Omarchy without a spare machine, `tools/omarchy-vm/omarchy-vm`
boots one in your own AWS account and records it: [omarchy-vm.md](omarchy-vm.md).

Not yet verified in a live Hyprland session.
