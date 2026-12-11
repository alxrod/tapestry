# Demo harness: New Year's in New York

Scripts that set up, check and drive the Tapestry demo in an omarchy-vm workspace: a prompt
dictated into the omnibar's Ask row starts the default agent in a terminal, which researches
trips and restaurants in Map-only browser windows grouped by category, presents an HTML itinerary
beside its terminal, and drives two bookings up to (never past) the final confirm: a restaurant's
reservation, and a return flight home (NYC to Boston on Sunday Jan 3 or Monday Jan 4 2027, the
economical option, through Google Flights to the airline's or agency's checkout). The return
flight joined the prompt on 2026-12-08: `prompt.txt`, `sites.env` (two return searches, window group
`Return flights`), the guard's flight-purchase patterns, `GUARD.md` and the shim's return steps all
carry it.

Nothing here is part of the product. The product verbs the demo needs (`tapestry agent window`,
`open`, `cards`, `place`, `present`, `stow`) land separately; the scripts detect which ones the
installed build has and skip the rest with a message.

| File | Runs on | What |
|---|---|---|
| `sites.env` | both | The pinned live links (flights, Amtrak, Yelp, Resy/OpenTable/Tock), one place for all scripts |
| `prompt.txt` | driver | The demo prompt, as typed into the omnibar |
| `demo-vm` | driver | Copies `tests/demo/` into a workspace's guest, runs a script there, fetches results |
| `browser.sh` | guest | The demo's one headed Chromium (start, open, stop), optionally through a proxy |
| `preflight.sh` | guest | Opens every pinned site in that browser and classifies it (ok, consent, captcha, ...) |
| `warmup.sh` | guest | Accepts consent banners once so the recording starts clean; lists what needs a human |
| `agent-setup.sh` | guest | Installs and wires the demo agent (see `AGENT.md`), links the skills, pre-warms deskpilot and hypruse |
| `t3-agent` | guest | The Omarchy default agent the Ask row starts: a terminal that runs the prompt as a T3 Code thread |
| `trigger-omnibar.sh` | driver | SUPER+SPACE, type the prompt, Enter on Ask; asserts the agent's terminal appears |
| `shim-agent.sh` | guest | Deterministic stand-in for the agent: the same `tapestry agent` calls, pass/skip/fail per step |
| `assert-not-booked.sh` | guest | The stop-at-confirm guard: exit 1 if the booking window shows a confirmation |
| `GUARD.md` | | The stop-at-confirm text for the agent's skill or prompt |
| `AGENT.md` | | How the agent runs on the VM: the options, their auth, the one chosen |

## Run order

```sh
vm=tools/omarchy-vm/omarchy-vm
d=tests/demo/demo-vm
$vm list                                   # the account's machine cap is shared: check first
$vm up tap-demo                            # 1. a VM with this checkout built and installed
                                           #    (or in the guest: ./install.sh --source, for the install beat)
$d unlock tap-demo                          # wake and unlock the screen (run and preflight do it too)
                                           # DEMO_PREWARM=0 below: no browser prewarm (a cold start)
$d run tap-demo agent-setup.sh             # 2. the agent, its default-agent entry, skills, deskpilot, hypruse
$d preflight tap-demo                      # 3. are the live sites usable from here? table + screenshots
$d run tap-demo warmup.sh                  # 4. accept consent banners in the demo browser's profile
tests/demo/trigger-omnibar.sh tap-demo     # 5a. the real beat: omnibar -> Ask -> agent terminal
$d run tap-demo t3-agent --shim            # 5b. or the deterministic shim in a terminal on the tapestry
$vm sh tap-demo 'bash ~/tapestry/tests/demo/assert-not-booked.sh'   # after any booking step
$vm down tap-demo                          # always
```

After `omarchy-vm reinstall` of a build with the same version, the session still runs the old
plugin: `$vm sh tap-demo 'tapestry disable && tapestry enable'` loads the new one (check with a
verb the new plugin adds, e.g. `hyprctl -- tapestry-agent claim-pid 999999 2 force` answers
`ok`, not `usage:`).

`$d run` copies `tests/demo/` into the guest first, so script edits need no rebuild. Results land
in the guest's `~/demo-out/` and, through `demo-vm preflight` or `demo-vm fetch`, in
`./demo-out/` here (gitignored).

## Egress: PROXY

Some sites refuse a cloud machine's address (captchas, "unusual traffic", Access Denied), and
which ones changes from run to run and address to address. On 2026-12-08, from two EC2 addresses
in us-east-2: Google Flights (both directions), Amtrak, Yelp and Resy loaded in the real browser
every time; OpenTable's restaurant page was Access Denied every time, its home page once; Tock's
home page once showed Cloudflare's "Verify you are human". Through a home connection Tock loaded
and OpenTable's restaurant page loaded once in two tries. Resy, the default booking site, needs no
proxy; run `preflight.sh` before each recording session. The browser, and only
the browser, can leave through the driver machine's own network:

```sh
$vm socks tap-demo 1080 &                  # SOCKS5 on the guest's 127.0.0.1:1080, leaving from here
$d run tap-demo preflight.sh --proxy socks5://127.0.0.1:1080
$d run tap-demo warmup.sh --proxy socks5://127.0.0.1:1080
$vm sh tap-demo 'bash ~/tapestry/tests/demo/browser.sh start --proxy socks5://127.0.0.1:1080'
```

`--proxy URL` (or `PROXY=URL` in the environment) is taken by `browser.sh`, `preflight.sh`,
`warmup.sh` and `shim-agent.sh`. The browser is started with `--proxy-server`; Chrome hands host
names to a socks5 proxy, so DNS goes the same way (not `--host-resolver-rules`, which makes Chrome
show an "unsupported command-line flag" bar in the recording). pacman, curl, the agent and
everything else on the machine keep the direct route. Chrome reads these flags only at its
first start, so `browser.sh` restarts a browser that runs with other settings, and every later
window (the agent's `tapestry agent open` included, which opens new windows of the running
browser) goes the same way. preflight's first line shows both addresses: the browser's (from an
IP-echo page) and curl's.

`omarchy-vm socks` holds an SSH session open: OpenSSH on the driver serves the SOCKS proxy for a
remote dynamic forward to the workspace machine, which forwards the guest's loopback port to it.
Stop it with Ctrl-C (or kill the background job) when the recording is done.

## Booking: never past the final confirm

The demo stops on the review screen of a real booking site, and on the last review or payment
screen of a real flight checkout. `GUARD.md` has the text the agent is
given; `assert-not-booked.sh` is the check a play script runs after each booking step (exit 1:
the page shows a confirmation; stop the recording and cancel on the site).
