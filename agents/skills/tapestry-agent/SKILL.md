---
name: tapestry-agent
description: >
  Computer use inside a Tapestry workspace on Hyprland (Omarchy with
  omarchy-tapestry). Load it before any computer use on Hyprland — opening an
  app, clicking, typing, reading or screenshotting an app window with
  hypruse — whether a Tapestry window started you or not (a T3 Code thread,
  ssh, cron). Your first command, `tapestry agent attach --name NAME`, names
  your session (the label on every window you claim; nothing claims without
  it) and gives it a home. Then the windows you work in stay out of the
  user's working set (they show as cards in the Map), and your clicks and
  typing go through `tapestry agent click|type` into the target window
  without taking the user's pointer or keyboard. Release each window when
  you are done with it, and always finish with `tapestry agent detach`,
  which releases the rest. Research with web search and fetch tools; open a browser window
  only when you need a real browser. Your windows are Map-only scratch,
  gathered in titled window groups (`tapestry agent group`) when they belong
  together; the one thing you put in the user's working set is the finished
  result, at the end. To find, compare
  or plan anything (a trip, dinner, bars, flights), also load
  tapestry-present. Covers booking and checkout too ("book me", "reserve"):
  driven in the page up to the final confirm, never past it.
license: MIT
compatibility: Omarchy 4.6 or newer (Hyprland 0.57) with omarchy-tapestry installed (the tapestry command on PATH), and hypruse for looking and launching.
allowed-tools: Bash(tapestry agent:*)
---

# tapestry-agent: computer use in your own tapestry

The user works in the same tapestry as you: your home, the one you were
started from or the one you attached. Everything here keeps your work out of
their way: windows you use are **Map-only** (hidden from their working set,
shown as cards in the Map with your ring on them), and your input goes
straight into the target window. Their pointer, focus and keyboard never
move.

**One `tapestry agent` command at a time.** Run each one and wait for its
result before the next: never in parallel tool calls, a background job or a
batch script. Opens run at once can hand back the wrong window.

**What goes where.** Nothing enters the user's working set while you work.

| what | how | where |
|---|---|---|
| research | web search, fetch and your other non-computer-use tools | no window |
| a working window, only when computer use is warranted (below) | `tapestry agent open -- URL` | map mode, never in the working set; `tapestry agent close ADDR` when done |
| an option you have decided to include (tapestry-present) | `tapestry agent open --group TITLE -- URL` when you decide, or `tapestry agent place ADDR --map --group TITLE` for one already open (a staged booking) | map mode, in its window group ("Flights") |
| the finished product (the itinerary or report page) | `tapestry agent place PAGE_ADDR --working`, alone, last | the user's working set |

**When computer use is warranted.** Look things up with web search and
fetch first. Open a browser window (`tapestry agent open`, then `click`,
`type` and screenshots) only when you truly need a real browser: a site
that needs one or blocks plain fetching, or a booking to drive to its stop
screen. Those windows are your scratch: map mode, never in the working set,
never options; close each when you are done with it
(`tapestry agent close ADDR`).

**Finding options or planning** (a trip, a dinner, bars, flights to pick
from): load the `tapestry-present` skill and follow it as well.

**Finish the task, not just the pages.** Don't end your turn having only
opened pages: finish each part (the options, the itinerary, each booking up
to its final confirm, step 6), or say concretely what blocked it after you
tried another way.

## 1. Name your session and find your home

```bash
tapestry agent attach --name nyc-flights   # prints: export TAPESTRY_AGENT_WORKSPACE=3
                                           #         export TAPESTRY_AGENT_NAME=nyc-flights
```

Run it first, every time, whether a Tapestry window started you or not.
The name is the label the user sees on every window you claim, so pick a
short one for **the task** (`nyc-flights`, `fix-login-bug`, `dinner-friday`),
not for yourself: 1 to 64 letters, digits, dots, dashes and underscores,
starting with a letter or digit. Without a name, every verb that claims or
acts on a window (`claim`, `open`, `click`, `type`, `hypruse click_ui`)
refuses with exit 1 and says to attach. `tapestry agent home` prints the home
workspace id afterwards, if you need it.

| exit | meaning | do |
|---|---|---|
| 0 | your session has its name and its home; stderr says which workspace and why | follow this skill |
| 4 | there is no tapestry on this machine (none on screen, none with a window) | ignore this skill and use hypruse as usual |
| 5 | you ran it inside your sandbox | rerun it outside (below); never fall back to stock hypruse |
| 6 | `tapestry agent hypruse` found no result, e.g. `launch` or `wait_for` timed out | look again with `desktop`; after a launch, step 5 |
| 1 | refused or failed; stderr (or the usage text) says why | fix the call, or tell the user what it asks for |
| 2, 3 | from `tapestry agent hypruse`: hypruse's own usage error or refusal | read its message and fix the call |

Every `tapestry agent` command has to run outside your sandbox (it talks to
Hyprland and reads the process list), and so does hypruse, which you run as
`tapestry agent hypruse ...` so that one approval covers both.

**Run it plainly first.** When you have no sandbox (Codex in full access or
`danger-full-access`, Claude Code with its sandbox off, a T3 Code thread in
full-access mode), a plain run works, and asking for escalation there is
refused. Ask to run outside the sandbox only when a command exits 5, or when
you know you are sandboxed:

- **Codex** (sandboxed): run every `tapestry agent` command with
  `sandbox_permissions: "require_escalated"`, a short justification, and
  `prefix_rule: ["tapestry", "agent"]`, so the user approves it once.
- **Codex rejects the escalation itself** (the error says you cannot ask for
  escalated permissions under its approval policy): run it once without
  escalation; if that exits 0, you have no sandbox, so keep running it
  plainly. If it exits 5, stop. Tell the user plainly that computer use here
  has to run outside Codex's sandbox, and that they should choose **Ask for
  approval** in `/permissions` (or start Codex with `-a on-request`); then
  ask again. Never fall back to stock hypruse.
- **Claude Code** with its sandbox on: run it with
  `dangerouslyDisableSandbox: true`.

### More on attach

- Your home is a tapestry the user has: the workspace your own window is
  on when a Tapestry window started you, else the one on screen. Every later
  `tapestry agent` command of your session finds the home and the name,
  each in a fresh shell; you don't need to export the variables. In a shell
  that keeps running (an ssh login), `eval "$(tapestry agent attach --name
  NAME)"` also exports them for programs you start from there.
- `--workspace N` attaches workspace N, when the user names one.
- It is idempotent: run it again (with your name) whenever a verb exits 4
  saying your attached workspace is gone, and it attaches one afresh.
- If it exits 1 saying it can't tell which session runs the command, ask the
  user for the workspace and run every command as
  `TAPESTRY_AGENT_WORKSPACE=N TAPESTRY_AGENT_NAME=NAME tapestry agent ...`.
- When your task is finished, or you stop for any reason: `tapestry agent
  detach` (step 8).

Every `tapestry agent` verb answers 4 and 5 the same way. Once attach exits
0, this skill overrides the hypruse skill's advice on acting: don't run the
plain `hypruse` CLI; use `tapestry agent hypruse VERB ...`, which runs only
what this list allows. hypruse's MCP tools, if you have them, are fine for
the same operations (MCP servers run outside your sandbox).

**Allowed hypruse** (`tapestry agent hypruse VERB ...`): `desktop`, `ui`,
`screenshot`, `zoom`, `marks`, `wait_for` (observing); `launch --background`;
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
`tapestry agent` (step 6), and never focus it (step 7). A hidden app may draw
late: after an action, capture again rather than trusting an old frame.

## 3. Web pages: `tapestry agent open`

To show or use a web page (or a local HTML file), open it with
`tapestry agent open`, never with hypruse, `xdg-open`, `omarchy-launch-browser`
or the browser's own command. It is **the** way to open browser windows and
pages: the user's browser runs every window from one process, and only
`open` makes the new window yours while the user is reading in that browser.

```bash
tapestry agent open -- https://example.com/page     # prints the new window: 0xADDR
tapestry agent open --app -- file:///tmp/plan.html  # a Chromium app window (no tabs or toolbar)
tapestry agent open --json -- https://example.com   # {"address","class","title","pid","workspace"}
tapestry agent open -- APP [ARGS...]                # an app's new window, the same way
```

Each call opens a new window in map mode (Map-only in your home, with your
ring; `--group TITLE` puts it in that window group, below), and the user's
focus stays where it is. Exit 4 means no window came within 15
seconds (45 when the browser wasn't running yet and had to start cold): look
with `desktop` before trying again. To open several pages, run it once per
page, one after another, each after the last has printed its address. Don't open a page in a window you already have unless the
task needs that window. When you have a link that already carries the search
(a Google Flights `?q=` search, a booking page with the date and party size),
open it rather than typing into the site's own search form.

### Keep browser windows few

Every page is a browser window, and a machine short of memory kills the
whole browser at once: every page you opened, a staged booking with it.
Keep about **8 open at once at most**.

- Research with web search and fetch, not by opening pages; a list of links
  (in project notes, a prompt, a page) is reference, not a list to open.
- Only an option you have decided to include goes into a window group
  (tapestry-present); never open a page to explore it.
- Before opening more, close pages you have ruled out, and ones that are
  blocked or errored: `tapestry agent close ADDR`. Never close a
  staged booking or the itinerary page.

`tapestry agent window` prints your own terminal window's address (`--json`:
`{"address","class","workspace","pid"}`); exit 4 when you have none on this
machine (a T3 Code thread on another machine, ssh, cron). The windows you
claim carry it, so their name tabs give the user a button back to you.

A window you `open` is claimed under your name (ringed, labelled, and
drawing in the Map) until you release it, it closes, or two minutes pass
without an action of yours on it.

### Arranging your cards in the Map

```bash
tapestry agent cards            # ADDR STATE X Y W H TITLE, one per card in your home's Map
tapestry agent cards --json     # [{"address","class","title","pid","workspace","state",
                                #   "claimed","agent","placed","window_group","x","y","w","h"}, ...]
tapestry agent place ADDR X Y   # move a Map-only card's top-left there; prints where it went
```

`state` is `working` (the user's working set: never move or close those) or
`map` (Map-only). Positions are Map world units: `x` runs along the Map
without limit, `y` from 0 to 2905 down it; the working set's cards show you
where the user's work is. `window_group` is the user's window group holding
the card (`"g3"`), or null in the top Map; a grouped window's `x`,`y` are in
its window group's own Map, so compare positions only within one
`window_group`. `place` never overlaps cards: when the spot is
taken it uses the nearest free one and prints it. Cards you place stay where
you put them, also when the Map opens, closes, or the glasses come or go,
until the user drags them. To gather related windows, put them in a window
group (below) rather than placing them near each other.

### Map mode and working mode

```bash
tapestry agent place ADDR --working          # into the user's working set, right of your terminal if shown
tapestry agent place ADDR --map              # back to map mode (to where you placed it, if you did)
tapestry agent close ADDR                    # close it
```

`place --working` adds a column beside your terminal (with no terminal of
yours, as when `tapestry agent window` exits 4, where the user's next window
would go: it works without one) and leaves the rest of the user's working set
alone; their focus stays where it is. Put one thing in working mode, once, at
the end: the finished product (an itinerary or report page), alone. Never
scratch pages, options or staged bookings: those stay in the Map, where the
user can look at them.

### Window groups

A window group is a titled card in the Map with a Map of its own inside; the
user makes them too (they pick cards in the Map and type a title). Gather
what belongs together in one: options by kind, the pages of one task.

```bash
tapestry agent open --group Flights -- URL               # a new window, into the group titled Flights
tapestry agent place ADDR --map --group Flights          # a window you have, into it
tapestry agent group create "Trip to Boston" ADDR ADDR   # a group at the top, holding those windows
tapestry agent group move "Trip to Boston" g3            # group g3 nested inside it
tapestry agent group move top ADDR                       # a window (or group) back out to the top
tapestry agent group rename g3 "Return flights"
tapestry agent group list                                # ID PARENT X Y W H TITLE, one per group
tapestry agent group close g3                            # close every window in it
tapestry agent place g3 X Y                              # move the group's card
```

- **Ids and titles.** `group move`, `rename` and `close` and `--group`
  take a group's id (`g3`: from `group list`, or the `window_group` of a
  card in `cards --json` and `open --json`) or its title; `group create`
  takes a title only, and `place` an id only. A title matches whole and in any case
  (`flights` finds "Flights"). `--group TITLE` and `group create TITLE` make
  the group, at the top level, when no group has that title, and add to the
  one that has it, so options of one kind opened one by one with one title
  share one group. Title groups in words, as the user would say them
  ("Flights", "Hotels near the park"): 64 characters at most, never `--` as
  a word, never an id like `g3`. Once you know a group's id, use it.
- **Groups are shared by title.** Titles belong to the workspace, not to
  you: a group the user or another agent session made with your title is
  the one you add to. When two groups have the same title, a title is
  refused (exit 1, listing their ids, nothing opened or moved): name the one
  you mean by its id.
- **Nesting.** `group move G ITEM...` puts windows (addresses) and groups
  (ids) into G, so `group move gParent gChild` nests one group in another;
  `group move top ITEM...` takes them out to the top level.
- **Positions.** A grouped window's card is in its group's own Map: `cards`
  gives its `window_group`, and its `x`,`y` count in that Map, so
  `place ADDR X Y` moves it within its group. `group list` gives each
  group's card (`X Y W H`, in its parent's Map: the top's, or the group it
  is nested in); `place gN X Y` moves it, and it stays there.
- **Closing.** `group close G` closes every window in G and in the groups
  inside it, as their own close buttons do (an app may ask first), and
  prints each address; the group goes once it is empty. It is refused
  (exit 1) while any of those windows is in the user's working set. Close
  only groups you made.
- **Presenting takes a window out of its group.** `place --working` moves
  a window into the level the user's working set shows, out of its group,
  and `place ADDR --map` doesn't put it back. To return it, re-file it by
  title: `place ADDR --map --group TITLE`.

## 4. The app already has a window: use it where it is

If the app has a window on **any** workspace, use that one. Don't launch
another, don't move it, don't ask the user:

```bash
tapestry agent claim ADDR           # your ring on it; it is yours to act on
```

## 5. Otherwise launch it into your home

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

## 6. Act through tapestry agent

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
  dropdown in Chrome): there, prefer the keyboard (`--key Down`, `--key Return`).
  Text doesn't pick an option: it goes in as a paste, not keys.
- **A window of the app the user is in** (a web app in the same Chrome as
  theirs): `click` and `type` wait until the user pauses, then borrow that
  app's focus for a moment without them seeing it. That may take a few
  seconds; an action the user keeps you from for 30 s exits 1 with the reason.
- **Text goes in whole, not key by key.** In a GTK or Qt app with one text
  field showing, `type` puts it in by accessibility and reads it back
  (`typed by accessibility`); elsewhere it pastes it, one chord whatever the
  length (`typed by paste`), and your text never touches the user's
  clipboard. So a one-key shortcut always needs `--key`, not text. A
  newline is text in a field, but multi-line text into a terminal is
  refused: send the lines one at a time. If `type` exits 1 saying the paste
  may not have landed (the user pasted into the same app while it was
  busy), check the field with `ui` or a fresh screenshot before typing
  again. An app the user set to type keys instead (`method:keys`) is typed
  key by key; never change that config yourself.

### Booking and checkout ("book me", "reserve")

Drive it through in the page with `click` and `type`, checking each step
with a fresh screenshot: pick the date, time and party size, select the
fare or table, accept an upsell's default choice. Go on to the last review
or cart screen, then **stop**:

- Never press the final button: confirm, purchase, book, reserve, "Reserve
  Now", "Continue to checkout", "Place order".
- Never sign in, and never enter payment or personal details. If a step
  needs them, stop there.
- At that stop screen (the review, the cart, or a sign-in wall right
  before confirming), leave the window open. With a result page
  (tapestry-present), put the decided booking in its group as it is:
  `tapestry agent place ADDR --map --group TITLE`; it stays in the Map, and the
  page says which button finishes it. When the booking is the whole task, it
  is the finished product: `place ADDR --working`, alone, at the end.
- Tell the user which button finishes it and where its window is. Say it
  is ready to confirm, never that it is booked.

**A flight whose aggregator step fails** (the booking handoff or a fare's
"select" errors): go to the airline's own site with a deep link that
carries the route and date, opened with `tapestry agent open`, for example

```
https://www.jetblue.com/booking/flights?from=NYC&to=BOS&depart=YYYY-MM-DD&isMultiCity=false&noOfRoute=1&lang=en&adults=1&children=0&infants=0&sharedMarket=false&roundTripFaresFlag=false&usePoints=false
```

(other airlines' sites likewise). Accept the cookie banner, pick the
cheapest fare, take the upsell's basic choice, and stop at the cart or trip
summary. You must have tried this before you report a flight couldn't be
staged.

**A site that blocks or fails** (Access Denied, a captcha, "something went
wrong", a booking handoff that errors, a page that won't load): don't stop.
Work through the alternatives until one reaches its review or cart screen,
and try **at least three** before you report it blocked:

- a flight: each other airline that flies the route (nonstop first), on its
  own site or a deep link carrying the date, rather than an aggregator's
  booking step;
- a table: the same restaurant on another booking platform or its own site,
  then comparable restaurants nearby at the same time and party size;
- anything else: the same thing from another seller, then a close
  substitute.

When you report one blocked, name each site you tried and what stopped it.
A slow page isn't a failure: wait and look again (time slots can take 20
seconds to appear) rather than reloading.

## 7. Never

- Never `hypruse hypr focus_window`, or anything else that focuses or
  activates a Map-only window: it pulls the window into the user's working
  set and closes their Map.
- Never `deskpilot launch` or any other `deskpilot` command: tapestry drives
  deskpilot for you, and apps deskpilot launches close when you stop.

## 8. Release what you are done with, and always detach

As soon as you are done working in a window, release it (it stays open;
your ring and label go):

```bash
tapestry agent release ADDR
```

When the task is finished, and before you end your turn for any other
reason (blocked, a question for the user, an error), detach. It releases
every window still claimed under your name, the finished product included
(it stays where you put it), and forgets your home:

```bash
tapestry agent detach
```

Attach again with your name before any later computer use. Anything you
forget is released anyway two minutes after your last action on it; any
click or type claims the window again, under your name.
