<p align="center"><img src="docs/logo.svg" width="128" height="128" alt="Tapestry logo: a white curved screen on black dots"></p>

# Tapestry

Tapestry is an infinite-canvas workspace layout for [Omarchy](https://omarchy.org), built as a
Hyprland plugin and tuned for XREAL glasses. It adds a fourth layout and changes no Omarchy files.

```sh
curl -fsSL https://github.com/alxrod/tapestry/releases/latest/download/install.sh | bash
```

Needs Omarchy, on any channel (Hyprland 0.56 or newer). Site: https://tapestry.alexbrodriguez.net

## What's included

- **Tapestry layout** (`SUPER+L` cycles to it): the windows you pick sit in a row that scrolls
  sideways with three fingers.
- **Map** (`SUPER+E`): every window as a card on an infinite canvas. Pan, drag, resize, pick.
- **Window groups**: Shift+click cards in the Map to gather them into one named card with a Map of
  its own inside.
- **XREAL glasses**: One, One Pro and 1S switch to 32:9 ultrawide when plugged in. The bar becomes
  an island, the theme turns light ([or dark](docs/reference.md#the-glasses-look)) and the ground
  goes black, which is see-through on the glasses. `tapestry wear on` hands the screen back to the
  laptop when you take them off.
- **Omnibar** (`SUPER+SPACE` on a tapestry): one search line instead of Omarchy's menu.
- **Agents** (Hyprland 0.57 or newer): a coding agent can work in your app windows without moving
  your cursor or focus. A ring marks the windows it is using.
- **passkey-push**: sign in with your phone's passkeys by tapping a notification.

Every feature, key and setting: [docs/reference.md](docs/reference.md).

## Install

Install as your own user, not root, in a terminal where you can type the sudo password.

1. Run the command above. It checks the machine first and stops with the reason if it can't
   install; if Hyprland is too old, run `omarchy update` and try again. On Hyprland 0.57 or newer it
   also sets up the tools coding agents need. [What it installs, and its
   options](docs/reference.md#install).
2. Run `tapestry status`. Installed, enabled and loaded should all say yes; if loaded says no, log
   out and back in.
3. Press `SUPER+L` until the workspace shows Tapestry. A welcome window checks the setup and offers
   a tour.
4. Optional: `passkey-push pair` connects your phone for passkeys. Restart Chromium afterwards.

On ARM (aarch64) the Map and [a few other features](docs/reference.md#arm-aarch64) are off.

**Update.** `omarchy update` updates Tapestry too; `tapestry update` does it by hand. After a new
plugin is installed, log out and back in: until then Hyprland runs the old one, and
`tapestry status` says `STALE`.

**Uninstall.**

```sh
passkey-push unpair                    # only if paired
tapestry disable
sudo pacman -R omarchy-tapestry passkey-push cable-uhid-bridge
uv tool uninstall hypruse deskpilot    # the agent tools, if installed and not used elsewhere
```

## Contributing

Working rules: [AGENTS.md](AGENTS.md). The reference has the
[source layout](docs/reference.md#layout), the [checks](docs/reference.md#checks),
[dev mode](docs/reference.md#testing-a-branch-dev-mode) (run a branch without building a package)
and [glasses mode without glasses](docs/reference.md#glasses-mode-without-glasses).
[docs/omarchy-vm.md](docs/omarchy-vm.md) covers testing in real Omarchy in the cloud and the merge
gate.

MIT license.
