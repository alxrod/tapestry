---
name: tapestry-present
description: >
  Presenting options and a finished plan in the Tapestry Map, on Hyprland
  (Omarchy with omarchy-tapestry). Load it when the user asks for options they
  will want to look at themselves: "show me options", "find me", "compare",
  "plan a trip", flights or trains to pick from, restaurants or bars to choose
  between. Research with web search and fetch tools, not browser windows;
  open an option's page in the Map, in a titled window group per kind
  ("Flights", "Hotels", "Restaurants"), once you have decided to include it; and present one thing in the user's working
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

**Load `tapestry-agent` first.** It covers naming your session and finding
your home (`tapestry agent attach --name NAME`), releasing windows and
`detach` at the end, claiming,
`tapestry agent click|type`, running outside your sandbox, bookings and the
exit codes; none of that is repeated here. Find your home before anything
else; if you end up with none (attach finds no tapestry either), this skill
doesn't apply, so answer in text.

## What goes where

| what | how | where |
|---|---|---|
| research: finding and comparing candidates | web search, fetch and your other non-computer-use tools | no window |
| a working window, only when you need a real browser (a site that needs one or blocks fetching, a booking to drive) | `tapestry agent open -- URL` | map mode, never in the working set, never an option; `tapestry agent close ADDR` when done |
| an option you have decided to include | `tapestry agent open --group TITLE -- URL`, as soon as you decide | map mode, in its window group |
| a decided option already open as a working window (a booking at its review screen, a flight at its cart) | `tapestry agent place ADDR --map --group TITLE` | map mode, in its window group |
| the finished product (the itinerary page) | `tapestry agent place PAGE_ADDR --working`, alone, last | the user's working set |

Run every command one at a time, waiting for each. Keep working windows few
(about 8 at once, as `tapestry-agent` says under "Keep browser windows
few").

## 1. Does the request qualify?

| request | do |
|---|---|
| options the user will look at and pick from: "show me", "find me options", "compare", "plan a trip", "where should we eat" | this skill |
| a plain factual question: "how long is the train to New York?", "what time does it open?" | answer in text; open nothing |
| one known page: "open the Amtrak site" | `tapestry agent open -- URL`; no group |

## 2. Research with tools, then open each option you decide on

Find and compare candidates with web search, fetch and your other
non-computer-use tools, not by opening their pages: a page you open is
something the user sees in their Map. Open a working window
(`tapestry agent open`) only when you truly need a real browser, such as a
site that needs one or blocks fetching, or a booking to drive (step 5).
Working windows stay in map mode, never go to the working set and never
count as options; close each when you are done with it
(`tapestry agent close ADDR`), never a staged booking or the result page.

Once you have decided to include an option, open its page as one, right
then, even while you are still working on the rest: the Map fills in as
you decide, not as you explore.

```bash
tapestry agent open --group Bars -- URL                 # an option you decided on
tapestry agent place ADDR --map --group Restaurants     # one already open as a working window, e.g. a staged booking
```

Each option is one window showing that one candidate, never a search
results page that lists several, and never a page you are still deciding
about. Options go into titled window groups, one per kind, and the title is
the label the user reads on the group's card: title it as they would say it
("Flights", "Trains", "Hotels", "Restaurants", "Bars"; "Return flights" for
a second leg), and use the same title for every option of that kind so they
share one group (a title matches in any case). Don't add title pages or note
windows. Window groups are shared by title (see `tapestry-agent`): a
"Flights" group already in the Map is the one you add to. `open --json`
prints the card with its group's id (`window_group`); after a title is
refused as several groups' (exit 1), use the id of the one you mean.

| group | at most |
|---|---|
| Flights | 3 flights |
| Trains | 3 trains |
| Restaurants | 4 restaurants |
| Bars | 4 bars |
| another kind (Hotels: a title in words) | 4 |

Never put more than that in a group. When a better candidate turns up for a
full group, **swap, don't add**: `tapestry agent close ADDR` the weaker
option's window, then open the better one into the group.

`open` prints the address and nothing else on stdout. Exit 4 is either no
home (as for every verb) or no window for the page within 15 seconds: run it
once more, then skip that option. `place` exits 1 when the window can't go
there (stderr says why). Don't move option windows within their group. If it
helps the user, place the groups themselves: `tapestry agent group list`
shows each group's card (`ID PARENT X Y W H TITLE`, in Map world units), and
`tapestry agent place gN X Y` moves one, say the transport groups to one side
of the result page and the places to the other.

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
Map-only until step 4), in no group:

```bash
tapestry agent open --app -- file:///home/USER/Documents/tapestry/nyc-new-year.html   # prints its address
```

`--app` gives it a window of its own without the browser's tabs and bar.
It needs a Chromium-family default browser: when `open` refuses `--app`
(exit 1, stderr says the browser isn't Chromium), run it again without
`--app`.

## 4. Present the page, alone, when the work is done

When the options you decided on are in the Map, each booking is staged
(step 5) and the page is written, put the page, and only the page, in
working mode:

```bash
tapestry agent place PAGE_ADDR --working
```

That moves it into the user's working set without moving their focus:
as a column right of your terminal when your terminal is shown in your
home, and where the user's next window would go when you have none
(`tapestry agent window` exits 4, as when your home comes from
`TAPESTRY_AGENT_WORKSPACE` or `attach`). It works either way: no terminal is
never a reason to leave the page in the Map. If the page is already in the
working set, leave it there (placing it there again changes nothing).

**Always end with the page in working mode**, and nothing else: staged
bookings and options stay in the Map, where the user can look at them.
Never move the page back to the Map yourself at the end;
`tapestry agent place PAGE_ADDR --map` is only for when the user asks.

## 5. Book in the background, and stop at the final confirm

When the user asks you to book, or the plan says to, do it in a window you
`tapestry agent open` for it, through `tapestry agent click|type`, following
`tapestry-agent`'s booking steps: drive it to the last review or cart
screen, keep switching to other sites or providers when one blocks you (at
least three before you call it blocked), and stop before the final button.
Then put that window in its group: `tapestry agent place ADDR --map --group
TITLE` (step 2). It stays in the Map; never in working mode.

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
  `hyprctl dispatch focus`. Use `place --working`, which leaves the
  user's focus alone.
- Never message anyone: no email, text, chat, invitation or post, not even
  to the people the plan is for. Put what to send on the page instead.
- Never complete a booking or payment (step 5).
