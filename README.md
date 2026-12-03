<p align="center"><img src="docs/logo.svg" width="128" height="128" alt="Tapestry logo: a white curved screen on black dots"></p>

# Tapestry

Tapestry is an infinite-canvas workspace layout for [Omarchy](https://omarchy.org), built as a
Hyprland plugin and tuned for XREAL glasses. It adds a fourth layout and changes no Omarchy files.

```sh
curl -fsSL https://github.com/alxrod/tapestry/releases/latest/download/install.sh | bash
```

Needs Omarchy on the rc or edge channel (Hyprland 0.57+). Site: https://tapestry.alexbrodriguez.net

## What's included

- **Tapestry layout**: `SUPER+L` cycles a workspace through dwindle, scrolling, floating and
  tapestry. The windows you pick in the Map sit in a row that scrolls sideways
  with three fingers.
- **Map** (`SUPER+E`): every window as a card on an infinite dotted ground. Pan, drag, resize,
  pick.
- **Glasses mode**: on XREAL glasses the bar becomes an island at the clock, the theme switches to
  Omarchy's light Lupine, and the ground goes black with dots. Black is see-through on the glasses.
- **XREAL support**: One, One Pro and 1S switch to 32:9 ultrawide when plugged in. With wear
  detection on (`tapestry wear on`), take them off and the laptop screen takes over.
- **Omnibar**: `SUPER+SPACE` on a tapestry opens one search line instead of Omarchy's menu.
- **Welcome window**: the first time a workspace becomes a tapestry, a window shows what is set
  up (with a button that fixes each thing that isn't), XREAL wear detection's switch, and a
  guided tour of the Map and Working mode on practice windows. It comes back on an empty
  tapestry until you tick "Don't show again"; Omarchy menu > Tapestry > Help opens it any time.
- **passkey-push**: sign in with your phone's passkeys by tapping a notification. On the glasses
  the QR window stays hidden and a notification (with Cancel sign-in) takes its place.
- **Post-update hook**: `omarchy update` also installs a newer Tapestry release, or the plugin
  built for a new Hyprland.

Everything else: [docs/reference.md](docs/reference.md).

## How it fits together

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

```mermaid
flowchart LR
  TAG["tag vX.Y.Z"] --> GHA["GitHub Actions<br/>x86_64, aarch64 × rc, edge"]
  WATCH["every 6 h: new Hyprland build?"] --> GHA
  GHA --> REL["GitHub release<br/>packages, manifest.json, SHA256SUMS, install.sh"]
  REL --> INST["install.sh<br/>first install"]
  REL --> UPD["tapestry update<br/>run by omarchy update"]
  INST & UPD --> PAC["package for this CPU and Hyprland build,<br/>sha256 checked, one sudo pacman -U"]
```

## Install (for agents)

Run as the desktop user, in a terminal where they can type the sudo password.

**1. Check.** `install.sh` checks these too and stops with the reason.

```sh
test -d /usr/share/omarchy && echo "Omarchy: ok"
pacman -Q hyprland           # needs 0.57.1 or newer
uname -m                     # x86_64 or aarch64
test "$(id -u)" -ne 0 && echo "not root: ok"
```

On aarch64 the Map and a few other features are off; see [ARM](docs/reference.md#arm-aarch64).

**2. Switch channel**, only if Hyprland is older than 0.57.1 (Omarchy stable):

```sh
omarchy-channel-set rc       # switches and runs the update
omarchy update               # if the switch stopped before updating
```

Reboot if it asks.

**3. Install.** One `sudo pacman -U` installs omarchy-tapestry, passkey-push and
cable-uhid-bridge, then `tapestry enable` loads the plugin. No logout needed.

```sh
curl -fsSL https://github.com/alxrod/tapestry/releases/latest/download/install.sh | bash
```

Or download it, read it, run it:

```sh
curl -fsSLO https://github.com/alxrod/tapestry/releases/latest/download/install.sh
bash install.sh
```

Options: `--no-enable` skips `tapestry enable`, `--source` builds from source, `--update` updates
an installed Tapestry. With no prebuilt package for this Hyprland it builds from source, which
takes a few minutes. Passing an option to the piped form:

```sh
curl -fsSL https://github.com/alxrod/tapestry/releases/latest/download/install.sh | bash -s -- --no-enable
```

**4. Verify.**

```sh
tapestry status              # installed: yes, enabled: yes, loaded: yes
hyprctl plugin list          # lists tapestry
```

If `loaded: no`, log out and back in.

**5. Use.** `SUPER+L` until the workspace shows Tapestry, then `SUPER+E` for the Map.

**6. Update.** Automatic with `omarchy update`. By hand: `tapestry update`.

**Optional.** `passkey-push pair` connects a phone for passkeys (per user; restart Chromium after).

**Uninstall.**

```sh
passkey-push unpair          # only if paired
tapestry disable
sudo pacman -R omarchy-tapestry passkey-push cable-uhid-bridge
```

## Contributing

Build, checks and source layout: [docs/reference.md](docs/reference.md). Working rules:
[AGENTS.md](AGENTS.md). MIT license.

### Testing a branch

Dev mode runs tapestry.lua, the `tapestry` commands, the shell plugins and passkey-push's watcher
from a checkout, with no package and no sudo:

```sh
~/git/tapestry-topic/bin/tapestry dev ~/git/tapestry-topic   # the checkout's own the first time
tapestry dev off                                             # back to the package
```

The compiled plugin, cable-uhid-bridge, and the helpers under `/usr` stay packaged; changes to
those need a package build. Details:
[docs/reference.md](docs/reference.md#testing-a-branch-dev-mode).
