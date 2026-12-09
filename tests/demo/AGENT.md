# The demo agent on the VM: a T3 Code thread

The demo's agent is a T3 Code session running on the VM itself: its commands, `tapestry agent ...`
included, run there, it loads the Tapestry skills linked on the VM, and the omnibar's Ask row
starts it. This file records the ways to get there, what each one needs to sign in, and the one
the harness uses.

## How Omarchy starts "the default agent"

The omnibar's Ask row runs `omarchy-agent-prompt TEXT` (`shell/omnibar/Omnibar.qml`), which runs
`omarchy-agent --prompt TEXT`. That reads the default agent from
`~/.config/omarchy/defaults/agent` and opens a terminal running that agent's command line with the
prompt. Omarchy's list of agents is a closed `case` (claude, codex, opencode, pi, mcode, ...):
`omarchy-default-agent` refuses a name it doesn't know, and `omarchy-agent` says "Unsupported
default agent". There is no entry for T3 Code, and no hook for a custom one. So the harness
registers T3 under an id Omarchy knows (below); a proper "T3 Code" entry would be an Omarchy
change.

## Options

| | What runs where | Sign-in it needs | Fits the demo? |
|---|---|---|---|
| **(a) VM as a linked T3 environment** | `t3` server on the VM; the owner's T3 (on the build Mac) links it (`t3 environment link`, or the `t3_environment_link` tool, which asks the owner with a card). Threads started from the Mac's T3 run on the VM. | The VM's server must be reachable: T3 Connect (`t3 up --connect --headless` on the VM: the owner signs in to their T3 account with a URL and code; nothing is copied) or LAN/tailnet with a pairing code (`t3 pair`), which an EC2 machine behind NAT doesn't have. Then the provider sign-in on the VM (below): a linked environment runs its threads with that machine's own providers. | Good for watching the VM's thread from the Mac, but the omnibar doesn't start it: something on the VM still has to. Complements (c). |
| **(b) T3's CLI on the VM** | `t3 serve` on the VM, and `t3 thread start PROJECT MESSAGE` / `thread show` / `thread send` against it: the thread's tools run on the VM. | Only the provider sign-in on the VM. No T3 account: a local server needs none. | Yes: this is the engine of (c). |
| **(c) A default-agent wrapper** (chosen) | `tests/demo/t3-agent`, run by Omarchy's agent launcher: a terminal that starts the T3 server as its own child, starts the thread with the prompt, prints its messages and sends what you type. | As (b). | Yes: Ask row -> `omarchy-agent-prompt` -> terminal -> T3 thread on the VM. |

### The provider sign-in (all three)

T3 Code doesn't run a model itself: a thread runs on a provider, Codex (`codex` driver) or
Claude (`claudeAgent` driver, Claude Code's SDK), each signed in on the machine that runs it.
None of the options avoids that, and the harness never copies a credential onto the VM. The ways
to sign in there without copying anything:

- **Codex with a ChatGPT account, device code** (`--provider codex`, the default):
  in a VM terminal, `codex login --device-auth`; it prints a URL and a one-time code, the owner
  opens the URL on their own machine, signs in and enters the code. The VM gets its own tokens.
- **Claude Code with a Claude subscription** (`--provider claude`): in a VM terminal, `claude`
  then `/login`; it prints a URL, the owner signs in on their own machine and pastes the code it
  shows back into the VM terminal (`omarchy-vm type NAME CODE`, or the owner at the VM's screen).
  This is a normal subscription login, not an API key or a long-lived token.

Either is the owner's step and stays the owner's decision: the sign-in belongs to their account,
and the VM is thrown away after the recording (`omarchy-vm down` deletes it with its tokens;
signing out first, `codex logout` / `/logout`, also revokes them).

## What the harness does (option c)

`agent-setup.sh` (in the guest; `tests/demo/demo-vm run NAME agent-setup.sh`):

1. installs `t3` (the self-contained Linux build of the pinned version, `T3_VERSION`, default the
   one the owner runs, checked against the release's SHA256SUMS) into `~/.local/bin`;
2. installs the provider's CLI with Omarchy's own installer (`omarchy-install-ai-cli`);
3. writes a launcher under an id Omarchy knows (`DEMO_AGENT_ID`, default `mcode`, which the
   machine doesn't otherwise have) that runs `t3-agent`, and names it the default agent: so
   `omarchy agent prompt TEXT` opens Omarchy's agent terminal running `t3-agent TEXT`;
4. trusts `~/Work/nyc-trip` for both providers and marks Claude Code's onboarding done, so no
   first-run screens appear, and writes `~/Work/nyc-trip/AGENTS.md` (Codex reads it at the start
   of a thread there; `CLAUDE.md` links to it): the pinned search links from `sites.env`, as
   reference links carrying the route, date and party size (use one when that page is needed,
   never open them all; the tapestry skills say how to open pages and what to show), and the
   stop-before-confirm text from `GUARD.md`;
5. creates `~/.claude/skills`, `~/.codex/skills` and `~/.agents/skills`, then `tapestry refresh`,
   which links tapestry's skills (`tapestry-agent`, and any other under `agents/skills/`) into
   each, and checks `tapestry-agent` is there;
6. installs deskpilot at tapestry's pin and loads its plugin (what `tapestry agent click|type`
   would do on first use, minutes of build), and runs `hypruse doctor`.

`t3-agent` then, per prompt: starts `t3 serve` as its child, so the provider's processes descend
from the agent's terminal and `tapestry agent home` and `tapestry agent window` resolve through
that window (it sets `TAPESTRY_AGENT_WORKSPACE` only when no ancestor process has a window, as
`agent window` then has nothing to answer); starts the thread in `~/Work/nyc-trip`
with the prompt; and prints the thread's messages as they arrive. `t3-agent --shim` runs
`shim-agent.sh` in the same terminal instead, with no provider at all.

Known limits:

- `t3 thread show` gives messages' text, not tool calls, so the terminal shows what the agent
  says, not each command it runs (T3's own UI, through option (a), shows those).
- The terminal's dock and menu label is Omarchy's name for the borrowed id ("MiniMax Code" for
  `mcode`); its title is set to "Agent: New Year's in New York".

## Decision and evidence

The owner chose **Codex with a ChatGPT account, by device code** (2026-12-08): `codex login
--device-auth` in the VM, approved by the owner on their own machine. `codex login status` then
answered "Logged in using ChatGPT"; nothing was copied onto the VM.

The dry run on an omarchy-vm workspace (Omarchy 4.6 dev, Hyprland 0.57.2, tapestry 0.1.4):
SUPER+SPACE, a short prompt typed into the omnibar, Enter on the Ask row (the selected row, with no
Down presses) opened Omarchy's agent terminal (`org.omarchy.agent`) on tapestry workspace 2, in the
working set, running `t3-agent`. Its T3 thread ran on Codex (`gpt-6-luna`; the account didn't
offer `gpt-6.1-sol`, and `t3-agent` falls back to the first model the provider advertises), in
T3's full-access mode. The agent read `~/.codex/skills/tapestry-agent/SKILL.md`, then ran only
`tapestry agent ...` commands: `home`, `hypruse desktop`, `hypruse launch --background --
google-chrome-stable URL`, `claim --home ADDR`, `hypruse screenshot|ui --window ADDR`, and `click`
and `type` through deskpilot. Its browser window stayed Map-only and claimed; the user's pointer
and focus never moved.

What that run found, and what changed since:

- **The skill's Codex rule blocked it under T3 full-access.** The tapestry-agent skill told Codex
  to request escalation (`sandbox_permissions: "require_escalated"`) for every `tapestry agent`
  command; in T3's full-access mode Codex has no sandbox and approval policy "never", so it
  refused the request and the agent stopped. The skill now runs the command plainly first and
  escalates only on exit 5 (#82). With that skill and the demo's full prompt, nothing about
  sandboxes in it, the agent ran `tapestry agent home` and `tapestry agent open -- URL` plainly.
- **Search forms.** Driving Google Flights' own search form was slow and error-prone (its date
  picker stayed open). The trip folder's `AGENTS.md` now lists the pinned links, and the skill
  says to open a link that already carries the search: the full-prompt run opened the pinned
  Google Flights links with `tapestry agent open -- URL`.
- `t3 thread start --provider` needs `--model` with it.
