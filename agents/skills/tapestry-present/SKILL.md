---
name: tapestry-present
description: >
  Presenting options and a finished plan in the Tapestry Map, on Hyprland
  (Omarchy with omarchy-tapestry). Load it when the user asks for options they
  will want to look at themselves: "show me options", "find me", "compare",
  "plan a trip", flights or trains to pick from, restaurants or bars to choose
  between. Research with web search and fetch tools, not browser windows;
  open an option's page in the Map (grouped in unlabelled clusters) once you
  have decided to include it; and present one thing in the user's working
  set, the finished result page, at the end. Bookings stop at the final confirm step. A plain factual question
  doesn't qualify. Needs the tapestry-agent skill: load it first.
license: MIT
compatibility: Omarchy 4.6 or newer (Hyprland 0.57) with omarchy-tapestry installed (the tapestry command on PATH), and the tapestry-agent skill.
allowed-tools: Bash(tapestry agent:*)
---

# tapestry-present: options the user can see

The user asked for something to choose from. Rather than a list of links,
put the real pages of the options you decide on in their Map, grouped by
category, and write the result as a page they can keep. Nothing enters the
user's working set while you work: only the finished result page, at the
very end. Their focus, pointer and keyboard never move.

**Load `tapestry-agent` first.** It covers `tapestry agent home` (and
`tapestry agent attach` when `home` exits 4), claiming,
`tapestry agent click|type`, running outside your sandbox, bookings and the
exit codes; none of that is repeated here. Find your home before anything
else; if you end up with none (attach finds no tapestry either), this skill
doesn't apply, so answer in text.

## What goes where

| what | how | where |
|---|---|---|
| research: finding and comparing candidates | web search, fetch and your other non-computer-use tools | no window |
| a working window, only when you need a real browser (a site that needs one or blocks fetching, a booking to drive) | `tapestry agent open -- URL` | Map-only, never presented, never an option; closed when done |
| an option you have decided to include | `tapestry agent option --group G URL`, as soon as you decide | Map-only, in its group's cluster |
| a decided option already open as a working window (a booking at its review screen, a flight at its cart) | `tapestry agent option --group G --window ADDR` | Map-only, in its group's cluster |
| the finished product (the itinerary page) | `tapestry agent present PAGE_ADDR`, alone, last | the user's working set |

Run every command one at a time, waiting for each. Keep working windows few
(about 8 at once, as `tapestry-agent` says under "Keep browser windows
few").

## 1. Does the request qualify?

| request | do |
|---|---|
| options the user will look at and pick from: "show me", "find me options", "compare", "plan a trip", "where should we eat" | this skill |
| a plain factual question: "how long is the train to New York?", "what time does it open?" | answer in text; open nothing |
| one known page: "open the Amtrak site" | `tapestry agent open -- URL`; no clusters |

## 2. Research with tools, then open each option you decide on

Find and compare candidates with web search, fetch and your other
non-computer-use tools, not by opening their pages: a page you open is
something the user sees in their Map. Open a working window
(`tapestry agent open`) only when you truly need a real browser, such as a
site that needs one or blocks fetching, or a booking to drive (step 5).
Working windows stay Map-only, are never presented and never count as
options; close each when you are done with it
(`tapestry agent type ADDR --key ctrl+w`), never a staged booking or the
result page.

Once you have decided to include an option, open its page as one, right
then, even while you are still working on the rest: the Map fills in as
you decide, not as you explore.

```bash
tapestry agent option --group bars URL                    # an option you decided on
tapestry agent option --group restaurants --window ADDR   # one already open as a working window, e.g. a staged booking
```

Each option is one window showing that one candidate, never a search
results page that lists several, and never a page you are still deciding
about. Clusters carry no labels and no titles; don't add any (no title
pages, no note windows): position is the grouping.

| group | at most |
|---|---|
| `flights` | 3 flights |
| `trains` | 3 trains |
| `restaurants` | 4 restaurants |
| `bars` | 4 bars |
| another kind (`hotels`: a short lowercase key) | 4 |

When a better candidate turns up for a full group, **swap, don't add**:
`tapestry agent option --group bars --replace ADDR URL` (or `--window NEW`),
ADDR being the weaker option's window, which closes.

`option` exits 1 when the group is full (stderr says so; swap with
`--replace`), when `--window`'s window can't be an option (stderr says
why), or when the arguments are wrong (the usage text). Exit 4 is either no
home (as for every verb) or, from `tapestry agent open`, no window for the
page within 15 seconds: run it once more, then skip that option. It prints
the address and nothing else on stdout. If the clusters have been moved
about, `tapestry agent arrange` lays them all out again; don't move option
windows yourself.

## 3. Write the result as one HTML page

Write the itinerary, comparison or plan as a single self-contained HTML
file (inline CSS, no external scripts), for example
`~/Documents/tapestry/nyc-new-year.html`. Write a first version as soon as
you know the shape (headings, the dates, placeholders), open it, then keep
editing the same file as you go: the page reloads itself to show your
edits. Put this in its `<head>`:

```html
<script>
// Reloads every 5 s to show the agent's edits, keeping the scroll; not while you use the page.
addEventListener("load", () => { const y = sessionStorage.getItem("y"); if (y) scrollTo(0, +y); });
setInterval(() => { if (!document.hasFocus()) { sessionStorage.setItem("y", scrollY); location.reload(); } }, 5000);
</script>
```

Link every option it mentions to its page. Open the page early (it stays
Map-only until step 4), so the clusters gather around it:

```bash
tapestry agent open --app -- file:///home/USER/Documents/tapestry/nyc-new-year.html   # prints its address
```

`--app` gives it a window of its own without the browser's tabs and bar.
It needs a Chromium-family default browser: when `open` refuses `--app`
(exit 1, stderr says the browser isn't Chromium), run it again without
`--app`.

## 4. Present the page, alone, when the work is done

When the options you decided on are in the Map, each booking is staged
(step 5) and the page is written, present the page, and only the page:

```bash
tapestry agent present PAGE_ADDR
```

`present` moves it into the user's working set without moving their focus:
as a column right of your terminal when your terminal is shown in your
home, and where the user's next window would go when you have none
(`tapestry agent window` exits 4, as when your home comes from
`TAPESTRY_AGENT_WORKSPACE` or `attach`). It works either way: no terminal is
never a reason to leave the page in the Map. If the page is already in the
working set, leave it there (presenting it again changes nothing).

**Always end with the page presented**, and nothing else: staged bookings
and options stay in the Map, where the user can look at them. Never `stow`
the page yourself at the end; `tapestry agent stow PAGE_ADDR` is only for
when the user asks for it back in the Map. Never pass `--focus`.

## 5. Book in the background, and stop at the final confirm

When the user asks you to book, or the plan says to, do it in a window you
`tapestry agent open` for it, through `tapestry agent click|type`, following
`tapestry-agent`'s booking steps: drive it to the last review or cart
screen, keep switching to other sites or providers when one blocks you (at
least three before you call it blocked), and stop before the final button.
Then make that window the option: `tapestry agent option --group G --window
ADDR` (step 2). It stays in the Map; don't present it.

- **Always stop at the final confirm step.** Never press the final
  confirm, book, pay, reserve or place-order button. Never complete a real
  booking, purchase or reservation.
- Never sign in or type a password, card number, payment or personal
  detail. If a step needs one, stop there.
- Then update the page: list each staged booking, linked to its booking page,
  what it holds (date, time, party, fare), the button that finishes it, and
  that its window is in the Map.
- Tell the user which booking is ready to confirm, which button to press,
  and that its window is in the Map.

**Wording.** You only reached the confirm page, so never say "booked",
"reserved" or "confirmed", in your reply or on the page.
Say "ready to confirm, I stopped before booking".

## 6. Never

- Never use hypruse's `keyboard`, `pointer`, `use_bind` or `sequence`, and
  never focus or activate a window: no `hypruse hypr focus_window`, no
  `hyprctl dispatch focus`. Present with `present`, which leaves the
  user's focus alone.
- Never message anyone: no email, text, chat, invitation or post, not even
  to the people the plan is for. Put what to send on the page instead.
- Never complete a booking or payment (step 5).
