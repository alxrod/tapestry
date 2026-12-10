---
name: omarchy-vm
description: Prove a Tapestry change works in real Omarchy before it merges. Boots a throwaway cloud VM running Omarchy with this checkout's build, drives it with a real keyboard and mouse, and saves a screen recording plus a receipt that ties the video to the exact build. Use for any change a user can see or touch (layout, Map, keys, shell plugins, notifications, menus, passkey-push UI), and whenever the owner asks for a recording or a live check. Also runs the merge gate (`omarchy-vm gate`) natively on a warm x86 machine, the preferred way to run the checks before merging.
---

# Recording a change in a cloud Omarchy VM

`tools/omarchy-vm/omarchy-vm` (call it by that path from the checkout you are testing) boots one
Omarchy VM per workspace on a small EC2 machine, builds **this checkout as it is on disk** inside
it (`makepkg`, so the plugin is built against that VM's exact Hyprland), installs it and runs
`tapestry enable`. The owner watches your recording before deciding to merge.

## Before you start

1. `tools/omarchy-vm/omarchy-vm doctor`. If it says no server is set up, or the operator key is
   missing, stop and tell the owner: `server up` creates resources in their AWS account, and only
   they start it. Never run `server up`, `server down`, `server stop` or `server rotate-key`
   yourself unless asked, and never pass `--profile`: everything you need runs on the operator key.
2. Pick a workspace name from your branch: `tap-<topic>`, lowercase, at most 32 characters.
   Several agents can run at once (default limit: 8 machines per account).

## The run

```sh
vm=tools/omarchy-vm/omarchy-vm
$vm up tap-<topic>                 # ~3 min from the pool, ~5 min on a new machine: claim or create, boot, makepkg (ccache) with tests, install
$vm sh tap-<topic> tapestry status # every check uses the product's own commands
$vm shot tap-<topic> /tmp/before.png   # look at it (Read the PNG) to find pixel positions
```

The screen is 1920x1200; mouse coordinates are those pixels. Rehearse the interaction with
`key`, `type`, `mouse` and `shot` until it does what you want, then record it as one `play`
script, so the timing is smooth and there is no round trip between steps:

```sh
cat > /tmp/demo.play <<'EOF'
# One step per line: key, type, mouse, sleep, sh. Lines starting with # are skipped.
key super+return
sleep 1.5
type tapestry status
key return
sleep 1.5
key super+l
sleep 1
key super+e
sleep 2
mouse drag 1470 470 760 950
sleep 1.5
mouse hold shift
mouse click 436 700
mouse click 1128 700
mouse release shift
sleep 2
key esc
sleep 2
EOF
$vm record tap-<topic> start
$vm play tap-<topic> /tmp/demo.play
$vm record tap-<topic> stop        # prints the .mp4 and .json paths (~/Movies/omarchy-vm on macOS)
$vm down tap-<topic>
```

Show the change itself, start to finish, at a pace a person can follow: 1 to 2 seconds between
steps, and long enough at the end to see the result. Open terminals that show the state you rely
on (`tapestry status`, `hyprctl ...`) when that makes the proof clearer.

**Check the video before you report it.** You can't watch it, so pull frames and look at them:
`ffmpeg -loglevel error -i <mp4> -vf fps=1/3,scale=960:-1 /tmp/frame-%02d.png`. If a step missed
(wrong coordinates, a notification in the way), fix the script and record again.

**Always `down`**, also after a failure: a machine left up costs money until its 4-hour limit.
`down` parks an on-demand machine, stopped, as `pool-N` for the next `up` to reuse (or deletes it
when the pool is full); `$vm list` shows what is still up and what waits in the pool. Don't name
your own workspace `pool-N`, and leave the `pool-N` machines alone.

After changing the branch, `$vm reinstall tap-<topic>` rebuilds and reinstalls without a new
machine, then logs out and back in, because Hyprland loads a new plugin only in a new session; it
fails if that session isn't running the build it just installed. Windows open before it close.

## Reporting

- In your reply, embed the video by absolute path: `![what it shows](/abs/path/to.mp4)`, and say
  in a sentence or two what it shows.
- In the PR description, add a "Recorded in omarchy-vm" note with the receipt's key facts: the
  commit and whether there were uncommitted changes (`source`), the Omarchy channel and version,
  the Hyprland version and build ID, the package sha256s and the video's sha256.
- Never commit the video or the receipt to this repo, and never upload them anywhere unless the
  owner asks.

## Keys and facts worth knowing

- `super+return` terminal, `super+l` cycles the layout (dwindle, scrolling, floating, tapestry),
  `super+e` Map, `esc` leaves the Map, `super+1`..`super+9` workspaces, shift-click picks cards
  in the Map (`mouse hold shift` ... `mouse release shift`).
- `key` takes chords joined with `+`: `super+shift+return`, `ctrl+c`, `esc`, `f1`.
- `type` types US-layout text; Enter is `key return`.
- `sh` runs in the guest with the desktop session's environment, so `hyprctl`, `tapestry` and
  `omarchy-*` commands work. The guest's sudo password is `omarchy`.
- `--channel stable` tests Omarchy's stable image; the default is edge (Omarchy's nightly).
- The scroll wheel doesn't pan the Map through the virtual mouse yet; show panning another way.
- Machines are on-demand by default. A `--spot` machine is cheaper but can be interrupted; if
  `up` or a command fails because it is gone, `down` and `up` again.

## The merge gate

`$vm gate` runs the merge checks (the Linux half of `ci/check.sh`) natively on the warm gate
machine `tap-gate`, instead of under amd64 emulation in Docker on a Mac. **Use it as your merge
gate; `ci/check.sh` on Docker is the fallback.**

```sh
$vm gate                      # this checkout as it is on disk (uncommitted and untracked files too)
$vm gate --ref <ref>          # a commit instead
$vm gate --channel rc         # stable is the default; rc and edge also work
```

It pushes the commit over `coder ssh` (no credentials or remotes on the machine), runs detached,
and prints a PASS/FAIL summary with each step's time; the transcript, `/out` and the summary are in
`build-gate/<machine>/<commit>/`. The exit code is nonzero on a failure. Put the summary (commit,
channel, steps, wall-clock) in the PR description, and never commit `build-gate/`.

- If it says the machine is missing or stopped, tell the owner: it never creates, starts, stops or
  deletes a machine itself, and `--up` (which does) is the owner's call. Don't `down` the gate
  machine, ever.
- A warm gate compiles only what changed. `--clean` empties the compile cache and `--fresh-image`
  rebuilds the image; use them only when a result looks stale.
- Your own test machine (from `up`) can't run it: no Docker there. Always `gate` on `tap-gate`.
- Lanes share `tap-gate`: one gate runs at a time and a second prints "another gate is running on this machine; waiting for it" and starts when the first finishes (the compile cache is shared). A second machine, `$vm gate tap-gate-2`, is the owner's call (`--up`).
