---
name: tapestry-present
description: >
  Presenting options in the Tapestry Map, on Hyprland (Omarchy with
  omarchy-tapestry). Load it when the user asks for options they will want to
  look at themselves: "show me options", "find me", "compare", "plan a trip",
  flights or trains to pick from, restaurants or bars to choose between. Then
  each candidate's own page opens as a window in the Map, grouped by category
  in unlabelled clusters, and the result is an HTML page you write and present
  beside your terminal. Bookings run in the background and stop at the final
  confirm step. A plain factual question doesn't qualify. Needs the
  tapestry-agent skill: load it first.
license: MIT
compatibility: Omarchy 4.6 or newer (Hyprland 0.57) with omarchy-tapestry installed (the tapestry command on PATH), and the tapestry-agent skill.
allowed-tools: Bash(tapestry agent:*)
---

# tapestry-present: options the user can see

The user asked for something to choose from. Rather than a list of links,
open each candidate's real page as a window in their Map, grouped by
category, and write the result as a page they can keep. Everything stays
**Map-only** until you present the result: their working set, focus,
pointer and keyboard never move.

**Load `tapestry-agent` first.** It covers `tapestry agent home` (and
`tapestry agent attach` when `home` exits 4), claiming,
`tapestry agent click|type`, running outside your sandbox and the exit
codes; none of that is repeated here. Find your home before anything else;
if you end up with none (attach finds no tapestry either), this skill
doesn't apply, so answer in text.

## 1. Does the request qualify?

| request | do |
|---|---|
| options the user will look at and pick from: "show me", "find me options", "compare", "plan a trip", "where should we eat" | this skill |
| a plain factual question: "how long is the train to New York?", "what time does it open?" | answer in text; open nothing |
| one known page: "open the Amtrak site" | `tapestry agent open -- URL`; no clusters |

## 2. Open one window per option, as you find it

```bash
tapestry agent option --group GROUP URL    # prints the window's address
```

Each option is its own window: the candidate's own page, never a search
results page that lists several. Open it the moment you have settled on
it, not in a batch at the end: the user watches the Map fill in while you
work. One `option` at a time: wait for each to print its address before the
next, never in parallel tool calls or a loop in the background. Keep
browser windows few (about 8 at once, as `tapestry-agent` says under "Keep
browser windows few"): links in the user's notes are a menu, not a list to
open, and a page you have ruled out or that failed gets closed before you
open more. `option` opens the page Map-only, claims it, and places it in its
group's cluster. Clusters carry no labels and no titles; don't add any
(no title pages, no note windows): position is the grouping.

| group | page to open | at most |
|---|---|---|
| `flights` | Google Flights: the itinerary page (or one results page) for that one flight option; open a link that already carries the search (`?q=` with route and date) rather than typing into the site's search form | 3 flights |
| `trains` | Amtrak: the page for that one train option; open a link that already carries the route and date when there is one | 3 trains |
| `restaurants` | that restaurant's own Yelp page | 4 restaurants |
| `bars` | that bar's own Yelp page | 4 bars |
| another kind (`hotels`): a short lowercase key | that option's own page | 4 |

Never open more than the maximum. When a better candidate turns up for a
full group, **swap, don't add**: replace the weakest one.

```bash
tapestry agent option --group bars --replace ADDR URL   # ADDR: the weaker bar's window
```

`option` exits 1 when the group is full (stderr says so; swap with
`--replace`) or the arguments are wrong (the usage text). Exit 4 is either
no home (as for every verb) or, from `tapestry agent open`, no window for
the page within 15 seconds: run it once more, then skip that option. It
prints the address and nothing else on stdout.
If the clusters have been moved about, `tapestry agent arrange` lays them
all out again; don't move option windows yourself.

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

Link every option it mentions to the page you opened for it. Open the
page early, so the clusters gather around it:

```bash
tapestry agent open --app -- file:///home/USER/Documents/tapestry/nyc-new-year.html   # prints its address
```

`--app` gives it a window of its own without the browser's tabs and bar.
It needs a Chromium-family default browser: when `open` refuses `--app`
(exit 1, stderr says the browser isn't Chromium), run it again without
`--app`. It opens Map-only, claimed, like the option windows.

## 4. Present the page when the work is done

When the options are open, the page is written and each booking is staged
(step 5), present the page:

```bash
tapestry agent present PAGE_ADDR                 # staged bookings after it: PAGE_ADDR BOOKING_ADDR ...
```

`present` moves the page into the user's working set without moving their
focus: as a column right of your terminal when your terminal is shown in
your home, and where the user's next window would go when you have none
(`tapestry agent window` exits 4, as when your home comes from
`TAPESTRY_AGENT_WORKSPACE` or `attach`). It works either way: no terminal is
never a reason to leave the page in the Map. A page you opened with
`open --app` may already be in the working set; leave it there (presenting
it again changes nothing).

**Always end with the page presented** in the user's working set. Never
`stow` it yourself at the end; `tapestry agent stow PAGE_ADDR` is only for
when the user asks for it back in the Map. Never pass `--focus`. The option
windows stay in the Map.

## 5. Book in the background, and stop at the final confirm

When the user asks you to book, or the plan says to, do it in the option's
window (or a booking page you `tapestry agent open`) through
`tapestry agent click|type`, following `tapestry-agent`'s booking steps:
drive it to the last review or cart screen, keep switching to other sites
or providers when one blocks you (at least three before you call it
blocked), and stop before the final button.

- **Always stop at the final confirm step.** Never press the final
  confirm, book, pay, reserve or place-order button. Never complete a real
  booking, purchase or reservation.
- Never sign in or type a password, card number, payment or personal
  detail. If a step needs one, stop there.
- Then update the page: list each staged booking, linked to its booking page,
  what it holds (date, time, party, fare) and the button that finishes it.
- Tell the user which booking is ready to confirm and which button to press.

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
