---
name: tapestry-agent
description: >
  Computer use inside the Tapestry workspace you were started from, on
  Hyprland (Omarchy with omarchy-tapestry). Load it before any computer use
  on Hyprland — opening an app, clicking, typing, reading or screenshotting
  an app window with hypruse — whenever you might have been started from a
  Tapestry workspace. Your first command, `tapestry agent home`, says whether
  it applies. When it does, the windows you work in stay out of the user's
  working set (they show as cards in the Map), and your clicks and typing go
  through `tapestry agent click|type` into the target window without taking
  the user's pointer or keyboard. When it doesn't, use hypruse as usual.
license: MIT
compatibility: Omarchy 4.6 or newer (Hyprland 0.57) with omarchy-tapestry installed (the tapestry command on PATH), and hypruse for looking and launching.
allowed-tools: Bash(tapestry agent:*)
---

# tapestry-agent: computer use in your own tapestry

The user works in the same tapestry you were started from. Everything here
keeps your work out of their way: windows you use are **Map-only** (hidden
from their working set, shown as cards in the Map with your ring on them),
and your input goes straight into the target window. Their pointer, focus
and keyboard never move.

## 1. Does this apply?

```bash
tapestry agent home      # prints the home workspace id, e.g. 3
```

| exit | meaning | do |
|---|---|---|
| 0 | you are in a tapestry; the output is your home workspace | follow this skill |
| 4 | not started from a tapestry | ignore this skill; use hypruse as usual |
| 5 | you ran it inside your sandbox | rerun it outside (below); never fall back to stock hypruse |
| 6 | `tapestry agent hypruse` found no result, e.g. `launch` or `wait_for` timed out | look again with `desktop`; after a launch, step 4 |
| 1 | refused or failed; stderr (or the usage text) says why | fix the call, or tell the user what it asks for |
| 2, 3 | from `tapestry agent hypruse`: hypruse's own usage error or refusal | read its message and fix the call |

Every `tapestry agent` command has to run outside your sandbox (it talks to
Hyprland and reads the process list), and so does hypruse, which you run as
`tapestry agent hypruse ...` so that one approval covers both:

- **Codex**: run every `tapestry agent` command with
  `sandbox_permissions: "require_escalated"`, a short justification, and
  `prefix_rule: ["tapestry", "agent"]`, so the user approves it once.
- **Codex rejects the escalation itself** (the error says you cannot ask for
  escalated permissions under its approval policy): stop. Tell the user
  plainly that computer use here has to run outside Codex's sandbox, and
  that they should choose **Ask for approval** in `/permissions` (or start
  Codex with `-a on-request`); then ask again. Never fall back to stock
  hypruse.
- **Claude Code** with its sandbox on: run it with
  `dangerouslyDisableSandbox: true`.

Every `tapestry agent` verb answers 4 and 5 the same way. When `home` exits
0, this skill overrides the hypruse skill's advice on acting: don't run the
plain `hypruse` CLI; use `tapestry agent hypruse VERB ...`, which runs only
what this list allows. hypruse's MCP tools, if you have them, are fine for
the same operations (MCP servers run outside your sandbox).

**Allowed hypruse** (`tapestry agent hypruse VERB ...`): `desktop`, `ui`,
`screenshot`, `zoom`, `marks`, `wait_for` (observing); `launch --background`
(never a browser: step 4a);
`click_ui ... --background` on an XWayland window you claimed. Nothing else.

## 2. Look with hypruse

```bash
tapestry agent hypruse desktop                   # windows: address, class, title, at, size, flags
tapestry agent hypruse ui --window ADDR          # named controls, with global points @x,y
tapestry agent hypruse screenshot --window ADDR  # line 2: {"geometry":[x,y,w,h],"scale":S,"image":[w,h]}
```

A window marked `hidden` is Map-only: it is fine to read, screenshot with
`screenshot --window ADDR`, and act on. hypruse may call it "an inactive tab
in a group": it isn't grouped, that is just how hypruse reads `hidden`. When
hypruse says it is "not on screen" and suggests focusing it, bringing it
forward or pressing controls with `click_ui`, ignore that: act through
`tapestry agent` (step 5), and never focus it (step 6). A hidden app may draw
late: after an action, capture again rather than trusting an old frame.

## 3. The app already has a window: use it where it is

If the app has a window on **any** workspace, use that one. Don't launch
another, don't move it, don't ask the user:

```bash
tapestry agent claim ADDR           # your ring on it; it is yours to act on
```

**Except the user's browser.** Every window of the user's Chrome, Chromium
or Brave (class `google-chrome`, `chromium`, `brave-browser`, and the web
apps `omarchy-launch-webapp` opened, class `chrome-<site>-<profile>`) is one
process with the window the user is working in: your clicks and keys are
refused there ("the user's pointer is on another window of this app"), or
would take their focus. Never claim or act on those; open the page in your
own browser (step 4a) instead.

## 4. Otherwise launch it into your home

```bash
pgrep -x NAME                                                # is the app's process already running?
tapestry agent claim --pid PID                               # if so, and it has no window: right before launch
tapestry agent hypruse launch --background -- APP [ARGS...]  # (MCP: background=true); no --workspace
tapestry agent claim --home ADDR                             # the address launch printed
```

`claim --home` claims the window and moves it to your home workspace without
taking the user's view along; it arrives Map-only, sized for you (the whole
laptop screen, or a 16:10 window on glasses), and keeps that size when the
user puts glasses on or takes them off, so don't resize it. Don't move it with
hypruse: with `HYPRUSE_BACKGROUND=1` its `move_window` refuses the user's
workspaces. `claim --pid` holds for 30 seconds, so run it just before the
launch. If `launch` times out (exit 6), find the window with `desktop`, then
`claim --home` it.

## 4a. Web pages and web apps: your own browser

```bash
tapestry agent browser --app https://discord.com/channels/@me   # a web app window, as omarchy-launch-webapp opens
tapestry agent browser https://www.reddit.com/                  # a normal browser window
```

It prints the window's address, already claimed, home and Map-only: act on
it with `tapestry agent click|type` (step 5). The window comes from a browser
instance of your own (its own profile and process, class
`tapestry-agent-browser` for normal windows), never the user's, so your
input and theirs don't collide. Its profile started as a copy of the user's
sign-ins, so you are signed in where they are. Never use
`omarchy-launch-webapp`, `omarchy-launch-browser`, `xdg-open` or `chromium` /
`google-chrome` for a page: they open it in the user's browser
(`tapestry agent hypruse launch` refuses them). If a site isn't signed in,
tell the user: they can run `tapestry agent browser --reseed` once it is
closed. `--browser chrome|chromium|brave` picks another than the user's
default.

**Copying doesn't work.** A "Copy link" button or ctrl+c in your window
never reaches any clipboard: deskpilot drops an agent's copy so the user's
clipboard stays theirs. Read the link or text from the page instead
(`ui`, a screenshot, or open it in a normal window and read the address bar).

## 5. Act through tapestry agent

```bash
tapestry agent click ADDR X Y [--button left|right|middle]
tapestry agent type ADDR 'some text'
tapestry agent type ADDR --key ctrl+l      # Return, Tab, Escape, ctrl+shift+t, alt+F4
```

The first click or type installs deskpilot with uv and builds its plugin,
which can take a minute or two; later ones are quick.

`X Y` are **window-local logical pixels** from the window's top-left, rounded
down to whole pixels:

- from `screenshot --window ADDR`: `X = image_x / scale`, `Y = image_y / scale`
  (the scale on its line 2);
- from `ui`'s global `@gx,gy`: `X = gx - at_x`, `Y = gy - at_y` (the window's
  `at` from `desktop`).

Never use `hypruse keyboard` (type or key), `pointer`, `use_bind`, or their
steps in a `sequence`: they move the user's focus with every key or take
their cursor. Verify each action with `ui` or a fresh screenshot.

- **XWayland windows** (`xwayland` in `desktop`): `tapestry agent click` and
  `type` refuse them. Claim the window, then use
  `tapestry agent hypruse click_ui NAME --window ADDR --background`
  (`--text TEXT` to set a field's whole text; MCP: background=true). With
  `HYPRUSE_BACKGROUND=1`, hypruse confines `click_ui` to its own agent
  workspaces too, so it may refuse a window in your home: tell the user.
- **New windows** the app opens from your clicks (dialogs, file choosers)
  land Map-only and are claimed for you, unless the user is in that app:
  find them with `desktop` and carry on. A dialog of a Map-only window is
  hidden with it (`hidden` in `desktop`), and so are your app's dialogs on
  their window's workspace while the user has its Map open or that
  window's tile is scrolled out of view: act on them the same way.
- **Menus** work. Some apps close a menu as soon as they lose focus (a page's
  dropdown in Chrome): there, prefer the keyboard (`--key Down`, `--key Return`,
  or type the option's text).

## 6. Never

- Never `hypruse hypr focus_window`, or anything else that focuses or
  activates a Map-only window: it pulls the window into the user's working
  set and closes their Map.
- Never `deskpilot launch` or any other `deskpilot` command: tapestry drives
  deskpilot for you, and apps deskpilot launches close when you stop.

## 7. Done with a window

```bash
tapestry agent release ADDR
```

A claim also lapses after 2 minutes without an action; any click or type
claims the window again.
