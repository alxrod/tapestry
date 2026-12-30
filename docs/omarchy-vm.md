# omarchy-vm: test Tapestry in a real Omarchy VM in the cloud

`tools/omarchy-vm/omarchy-vm` gives you (or an agent working for you) a throwaway machine running
real Omarchy with your checkout's Tapestry built and installed, a real virtual keyboard and mouse
to drive it, and Omarchy's own screen recorder to prove what happened. Every recording comes with
a receipt: the exact commit, Omarchy image, Hyprland build and package hashes it shows.

Everything runs in **your own AWS account**. Nothing is shared with the project or anyone else.

## How it fits together

```
your Mac/Linux box: omarchy-vm ──coder──▶ Coder server (t4g.small, one CloudFormation stack)
                                              │ launches, through its IAM role
                                              ▼
                     test machine: EC2 c7i-flex.xlarge with nested virtualization (one per test)
                                              │ QEMU/KVM
                                              ▼
                     Omarchy VM: Omarchy's published nightly image, your branch built inside it
```

- **The server** is a small Coder deployment. It uses Coder's built-in database and Coder's
  free tunnel for its HTTPS address, so it needs no domain and opens no inbound ports. It powers
  itself off after an hour with no test machine running, and `omarchy-vm` starts it again when
  needed (about a minute).
- **Test machines** are Intel 7th-generation instances (the small sizes with nested
  virtualization), on-demand by default; `up --spot` makes a cheaper one-time spot machine. Each
  runs one Omarchy VM from `nightly.omarchy.org` (edge by default, or stable), checked against its
  sha256. A machine powers itself off 4 hours after each boot: an on-demand machine is then
  stopped and returns to the pool at the next `up`; a spot machine is terminated. `omarchy-vm
  down` ends it sooner.
- **The pool.** `down` doesn't throw an on-demand machine away: it shuts the guest down, stops
  the machine and renames it `pool-N`, keeping its disk, the Omarchy image and the build cache
  on it (earlier runs' videos are cleared at the next boot, and only the two images used last
  are kept). `up` takes a stopped `pool-N` of the same instance type by renaming it to the new
  name and starts it; only when none waits does it create a machine. Coder's rename doesn't check the old name, so two agents renaming the same machine can
  both succeed: a claim lists the workspaces again a few seconds later and keeps the machine only
  if it still bears its name, and a lost claim tries the next one. A short window remains in
  which both could think they won. Up to 3 wait (`OMARCHY_VM_POOL_SIZE`); `down` deletes a
  machine instead when the pool is full, when it is a spot machine, or when its first-boot setup
  never finished. A claimed machine that fails to start goes back to the pool.
  `up` also reclaims on-demand test machines left behind past their lifetime (the template's
  `max_hours`, plus a margin), whatever their name, whose agent is gone: left running after their
  timer powered them off, or failed with nobody to `down` them. They are parked, or deleted when
  the pool is full. A `pool-N` left running is only stopped; gate machines are never touched.
  A stopped machine outside the pool is left alone (between a claim's rename and its start, the
  claimed machine looks exactly like that): `omarchy-vm list` and `doctor` flag one, and
  `omarchy-vm down NAME` puts it back. `list` shows the pool; `omarchy-vm down pool-N` deletes a
  parked machine.
  `template push` lets the template's workspaces be renamed, which the pool needs. A claim moves
  a parked machine to the template's active version (`coder update` instead of `coder start`
  when Coder marks it outdated), so a machine parked before a `template push` comes back on the
  new template.
- **The build cache.** Each test machine has a cache disk, a second virtual disk for the guest
  outside the run overlay, holding ccache (capped at 8 GB). Every boot starts from the clean
  Omarchy image, but the cache outlives it, so rebuilding a branch the machine has built before
  takes seconds. Measured makepkg: 330 s cold, 20 s for the same source, 127 s for a branch that
  changes three of the biggest files. The install prints `ccache: N hits, M misses`.

## Costs (us-east-2, December 2026)

| What | Price |
|---|---|
| Server running | $0.0168/hour ($12/month if it never stopped; it stops when idle) |
| Server stopped | its 20 GiB disk, about $1.60/month |
| Test machine, spot | about $0.07/hour |
| Test machine, on-demand | $0.17/hour |
| Pool machine, stopped | about $3.20/month each (40 GiB gp3), up to 3 |
| Gate machine (on-demand c7i.xlarge, kept up) | about $0.18/hour, $4.30/day |
| A typical 20-minute test | 2 to 6 cents |

`server up --budget-email you@example.com` adds an AWS Budget that emails you at 80% of a
monthly amount (`--budget-usd`, default 25) and when the forecast passes it.

## Setup, once per AWS account

You need bash 4 or newer, `git`, `jq`, `curl`, the AWS CLI v2 with an admin profile (one that
can create CloudFormation stacks, IAM users and roles, and EC2 instances), and the Coder CLI
(`coder`, any v2.38 build; https://coder.com/docs/install/cli).

### Rebuild after teardown

Use the same steps for first setup and after `server down`. If the server is only
stopped, the next `up` wakes it. A rebuild creates a fresh Coder database and operator
key from the checkout. No baked image is required. Old workspaces, build caches and
recordings left on the machines are gone.

From a full Tapestry checkout, choose the admin profile and verify the account.

```sh
profile=default
vm=tools/omarchy-vm/omarchy-vm
aws sts get-caller-identity --profile "$profile" --query Account --output text
```

**The next step starts AWS charges.** In the same shell, create the controller in
Ohio with a one-hour idle timeout. Setup checks for nested virtualization on
`c7i-flex.xlarge` and a default VPC, deploys the stack, waits for Coder (usually
3 to 5 minutes) and pushes the workspace template.

```sh
"$vm" server up --profile "$profile" --region us-east-2 --stack omarchy-vm --idle-minutes 60
"$vm" doctor
```

Check the server and vCPU quota results. Create only the machine you need.

- For [a test run](#a-test-run), use `"$vm" up tap-test`. The first boot downloads
  the guest image and builds from a cold cache.
- For [the merge gate](#the-merge-gate-omarchy-vm-gate), the owner can run
  `"$vm" gate --up --ref HEAD` to create the gate and check the committed revision.

Run `server up` again after pulling changes to `server/` to update the stack.
When you are finished, [remove the stack](#removing-everything) to end storage charges.

### Your admin profile is used only for setup

The stack includes an **operator** IAM user, and `server up` saves a key for it in
`~/.config/tapestry/omarchy-vm/aws-operator` (mode 0600). Every command except `server up`,
`server down`, `server rotate-key` and `image bake` runs as that user, and never reads your own
AWS profiles or `AWS_*` environment variables. Those four commands need `--profile` every time; the admin
profile is never saved. So agents running tests never hold credentials that can change your
account, even when your only profile is an admin one.

The operator user can only:
- read the stack and its parameters (the server's address and Coder token)
- start and stop the server instance, and no other
- read instances and vCPU quotas (for `doctor`)

It can't launch, terminate or delete anything. Test machines are launched by the server's own
IAM role through Coder.

`server rotate-key --profile "$profile"` replaces the key; copies elsewhere stop working. To
use the same server from a second computer, run `server up --profile "$profile"` there with
the same region: it finds the stack and adds a key for that computer (AWS allows two per user;
a third replaces the oldest).

The Coder token kept next to it (`session`, mode 0600) is a separate login from any
`coder login` of your own.

`omarchy-vm doctor` checks the tools, your vCPU quotas (each test machine needs 4 vCPUs; new or
quiet accounts sometimes allow fewer than 16 for spot or on-demand), the server and any machines
still running. The template lets 8 test machines run at once (`max_running` in
`template/main.tf`); all 8 plus the server need 34 vCPUs, and a lower quota stops new machines
before the template's own limit does.

## A test run

```sh
vm=tools/omarchy-vm/omarchy-vm
$vm up tap-mytopic                  # about 3 minutes from the pool, 5 on a new machine
$vm sh tap-mytopic tapestry status
$vm record tap-mytopic start
$vm key tap-mytopic super+e         # or: $vm play tap-mytopic steps.play
$vm record tap-mytopic stop         # ~/Movies/omarchy-vm/<time>-tap-mytopic.{mp4,json}
$vm down tap-mytopic
```

`omarchy-vm` with no arguments lists every command. `.agents/skills/omarchy-vm/SKILL.md` is the
agents' guide and covers the `play` script format, coordinates and the keys.

A site that refuses the cloud machine's address (a captcha, "unusual traffic") can be reached
through your own network instead: `omarchy-vm socks tap-mytopic 1080` holds a SOCKS5 proxy open
on the guest's `127.0.0.1:1080` that leaves from the machine you run it on, until Ctrl-C. Nothing
in the guest uses it unless told to; `tests/demo/browser.sh --proxy socks5://127.0.0.1:1080`
starts a browser that does, DNS included. `tests/demo/README.md` has the demo harness built on
this (live-site preflight, consent warm-up, the agent's setup and the omnibar trigger).

## The baked image: `omarchy-vm image bake`

A machine made from stock Ubuntu spends about a minute installing QEMU and the rest, then about
a minute and a half downloading the Omarchy image, and its first build has a cold cache. New test
machines (spot ones too) boot the newest image baked for the stack instead, when there is one:

```sh
vm=tools/omarchy-vm/omarchy-vm
$vm up tap-bake --channel stable     # an on-demand machine, one build done
$vm image bake tap-bake --profile "$profile"
$vm down tap-bake
```

The bake shuts the guest down, clears that run's files (the overlay, state, timings, source
record, videos) and keeps the Omarchy images (the two used last), the cache disk with ccache and
the installed packages. AWS reboots the machine to image its disk, so its guest is off
afterwards and its lifetime timer has started over: `down` it now (it goes to the pool), or
`down` and `up` again to keep testing. The image
and its snapshot are tagged with the stack; older baked images and their snapshots are removed
once the new one is available, never before, and `server down` removes them all. A stored image
costs its snapshot, $0.05 per GiB-month of the blocks the disk has written (at most its 40 GiB,
so at most $2 a month).

- **When to bake:** each `up` still asks for its channel's latest image and downloads it unless
  that exact image is already on the disk, so the baked one saves the download only while it is
  the latest. Edge changes nightly and stable rarely: bake from a `--channel stable` run, and
  again when stable changes or the template's packages do. Machines that already exist, parked
  ones included, keep their own disks; only new machines boot the new image.
- **Admin profile:** making and deleting images is beyond the operator key, which stays
  read-only; the server's role only launches the image.
- **The first read is slow.** A disk made from a snapshot fetches each block from S3 the first
  time it is read, so the first boot of the Omarchy image and the first build on a new machine
  read more slowly than on a warm one. Fast Snapshot Restore would avoid that but costs about
  $0.75 an hour per zone while it is on, far more than it saves here; it is left off.
- **Gate machines** still boot stock Ubuntu: they run Docker, not QEMU.
- **One machine-id.** Machines made from the image share the source machine's
  `/etc/machine-id`. That is harmless on AWS (addresses come from the instance, not the id);
  clearing it before imaging needs root, which the bake doesn't have on the machine.

## The merge gate: `omarchy-vm gate`

The checks a change needs before it merges (the Linux half of `ci/check.sh`) run natively on a
long-lived x86 machine in your AWS account instead of under amd64 emulation in Docker on an Apple
Silicon Mac, where they take 20 to 40 minutes and the compile gets OOM-killed. **This is the
preferred gate for lanes; `ci/check.sh` on Docker is the fallback** (no gate machine, or the host
CLI test on macOS).

```sh
vm=tools/omarchy-vm/omarchy-vm
$vm gate --up                  # once: creates tap-gate (on-demand c7i.xlarge), then runs a gate
$vm gate                       # every gate after that: this checkout as it is on disk
$vm gate --ref origin/main     # a commit instead of the working tree
$vm gate --channel rc          # the rc image instead of stable (also: edge)
```

### What a run does

1. **Ship.** The commit is pushed into a git repo kept on the machine (`~/gate/repo.git`) with
   `git push` over `coder ssh`, so only the objects the machine lacks cross the wire. Without
   `--ref`, uncommitted and untracked files go too, as a throwaway commit on top of HEAD. Nothing
   is pushed to any remote, and no credentials, tokens, AWS keys or git remotes reach the machine.
   It checks the commit out into `~/gate/src`, which the container mounts read-only as `/src`.
2. **Run, detached.** The checks run under `setsid nohup` on the machine and the command polls
   the transcript, so a dropped `coder ssh` costs a poll, not the gate. One gate at a time per
   machine (a second waits for the first).
3. **Report.** The transcript, the container's `/out` (`compile.log`, `build-env.txt`, the plugin
   and the two packages) and a summary with each step's status and wall-clock are copied to
   `build-gate/<machine>/<commit>/` (gitignored; `--out DIR` changes it). The command prints the
   summary, `GATE PASS` or `GATE FAIL`, and exits nonzero on a failure. The summary also shows the
   machine's free disk and what the image and caches take.

### What it covers, against `ci/check.sh`

| Check | `omarchy-vm gate` | `ci/check.sh` |
|---|---|---|
| Compile the plugin against the channel's Hyprland headers, CTest | yes, in the container | host CTest, then in the container |
| Symbol check, pkgver check, `tapestry.lua` test, shellcheck | yes (container) | same, in the container |
| `tests/cli_test.sh` | yes, in the container (Arch userland, real `lua`) | on the host (macOS or Linux), and in the container |
| `install.sh`, release and passkey-push sealed tests, `makepkg` + `namcap` + package contents | yes (container) | same, in the container |
| `tests/omarchy_vm_test.sh`, sealed | yes, in the image (shellcheck included) | on the host |
| No plan documents tracked | yes | yes |
| Channels | one per run: stable by default, `--channel rc` or `edge` | stable then rc |
| Host-OS CLI test on macOS (BSD tools) | no | yes |

So for a change that touches nothing macOS-specific, a green gate on stable (and on rc when the
change is sensitive to Hyprland or OpenSSL: `--channel rc`) is the same evidence as a green
`ci/check.sh`. Both leave the image pinned to the channel's snapshot, so results match.

### Warm and cold

The machine keeps, between runs: the Docker image (rebuilt only when `ci/build.Dockerfile`, the
channel or `--fresh-image` changes; labelled with the Dockerfile's hash), a ccache of the compiles
(`~/gate/ccache-<channel>`, mounted into the container; it is keyed by the preprocessed source, so
a change can't be missed, and linking, CTest and every check after the compile run every time;
`--clean` empties it), and the git repo. The first gate on a new machine is the **cold** one
(Docker install and image build, then a full compile that fills the cache); after that **warm**
gates compile only what changed. Parallel compiles are `min(vCPUs, memory / 1.5 GB)`; `CI_JOBS=N`
overrides.

### Several lanes on one machine

Lanes share `tap-gate` by default: each gate pushes its own commit and a lock on the machine
(`~/gate/lock`) runs one gate at a time, in the order they ask. A gate that finds the machine busy
prints `another gate is running on this machine; waiting for it` in its transcript and starts when
the other finishes, so its wall-clock includes the wait. The checkout (`~/gate/src`), the image and
the compile cache are shared, which is why they can't overlap; the cache only helps, since a
different branch's unchanged files hit it. For gates that must run in parallel, make a second
machine with `omarchy-vm gate tap-gate-2 --up` and point some lanes at it
(`omarchy-vm gate tap-gate-2`); each machine has its own cache, warm after its first run.

### The gate machine

- `omarchy-vm gate` never creates, starts, stops or deletes a machine. If the machine is missing,
  stopped or has lost its instance, it says so and names `omarchy-vm gate <name> --up`, which
  creates it (on-demand, never spot; `--type` picks c7i.xlarge or c7i-flex.xlarge), starts a
  stopped one, or restarts one whose instance is gone, then prepares it and runs the gate.
  Starting a stopped machine gives a fresh disk, so that first gate is cold again.
  `--prepare` builds the image on a machine that is already up and stops there (for a second
  channel, say). Another name works: `omarchy-vm gate tap-gate-2 --up` makes a second machine so
  two gates run in parallel. Test machines made with `up` are not gate machines (no Docker, and
  the `coder` user has no sudo), so a lane can't gate on its own test machine.
- The machine is the template's `purpose = gate`: Ubuntu with Docker, the `coder` user in the
  `docker` group, and a lifetime of 7 days (`gate_max_hours` in `template/main.tf`) instead of the
  4 hours of a test machine, so it stays warm. On-demand c7i.xlarge is about $0.18 an hour, $4.30
  a day, while it is up; it counts toward the 8 machines and 4 vCPUs each like any other. When
  its week is up it powers off and terminates; `gate --up` makes a new one.
- Only c7i.xlarge and c7i-flex.xlarge (4 vCPU, 8 GiB) are allowed: the Coder server's IAM role is
  limited to them. A larger gate machine needs both the template's `instance_type` options and
  the stack's `ec2:InstanceType` list widened by an admin (`server up --profile`).
- The root volume is 40 GiB. A stable image is about 3 GB and the caches 1 to 2 GB; a run needs
  at least 4 GiB free and prunes dangling images and old runs below 6.

## Agents in the cloud

An agent without AWS credentials can use a running server:

```sh
tools/omarchy-vm/omarchy-vm server status --show-token   # prints the two variables below
export OMARCHY_VM_CODER_URL=... OMARCHY_VM_CODER_TOKEN=...
```

That token is the server's admin token: give it only to agents you trust with your account's test
machines. If the server has stopped itself, someone with the operator key runs
`omarchy-vm server start`.

## Removing everything

`down NAME` can park a machine in the pool. `server stop` stops only the controller.
Both can leave billable disks. To end recurring costs, wait for jobs to finish,
copy out any work and recordings, and confirm the stack and admin profile from setup.
**The following command permanently deletes the Coder database and workspace disks.**

```sh
tools/omarchy-vm/omarchy-vm server down --profile "$profile"
```

It deletes the workspaces, terminates any test machine still tagged
`TapestryOmarchyVm=<stack>`, deletes their security groups, the baked images and their
snapshots, the server's SSM parameters and the operator's keys, then deletes the stack (the server, its disk, IAM role, security group, the
operator user and any stack budget). Check that CloudFormation finished deleting the stack
and that no project volumes or snapshots remain in the region. To start again,
[rebuild from the checkout](#rebuild-after-teardown).

## Security

- Everyday commands run as the operator user (above), not your admin profile.
- The server's IAM role can launch only the two allowed instance types, only with the stack's
  tag, IMDSv2 and encrypted gp3 disks of at most 60 GiB, and can stop or terminate only machines
  carrying that tag. It can't touch anything else in the account.
- Test machines have no IAM role and no inbound ports; the Coder agent signs in with the
  instance identity document.
- The Coder server's address is public (Coder's tunnel) and protected by its login. There is one
  account, `admin`, with a random password (`omarchy-vm server password` shows it, for the web UI).
- The Omarchy VM can reach the test machine's instance metadata through QEMU's user network.
  With no IAM role, that exposes only the instance identity document.

## Capacity: the demo's load

The demo keeps a lot open at once: an agent (Claude Code, a node process) in a terminal, 12 to 16
browser windows the agent opened in the background (flights, trains, restaurants, bars, and the
itinerary page on screen), most of them Map-only windows it has claimed, which keep drawing while
hidden. `omarchy-vm capacity` measures that load on a VM and was used to size it:

```sh
vm=tools/omarchy-vm/omarchy-vm
$vm sh tap-x tapestry default tapestry        # the agent's home must be a tapestry
$vm capacity tap-x itinerary                  # a heavy page on screen (keeps the screen awake)
$vm capacity tap-x agent                      # a terminal with a ~400 MB node process
$vm capacity tap-x open 16 --real             # 16 Map-only windows, as an agent opens them
$vm capacity tap-x measure                    # memory, load, OOM kills, vmstat, latencies, fps
$vm capacity tap-x hidden-fps 5               # the demo setting below
$vm capacity tap-x close
```

`open` opens each window the way the `tapestry-agent` skill does, in the background, then
`tapestry agent claim --home` brings it home Map-only. Half are real sites (Google Flights,
Amtrak, Yelp, Tripadvisor, Kayak, OpenTable, Google Maps, Wanderu) and half `capacity/heavy.html`,
a local stand-in for a results page: a 120 MB heap about as compressible as a real one, 3000 rows
of DOM updated twice a second, 60 decoded images and a canvas animated every frame, reporting its
own frame rate. `measure` claims every window again first (a claim the agent stops using expires,
and its hidden window stops drawing), so it samples the worst case: everything drawing.

### Measured (December 2026)

c7i-flex.xlarge spot (4 vCPU, 8 GiB), the default machine type; the Omarchy VM has 4 vCPUs and 6 GiB,
and Omarchy's own zram swap (zstd, as large as RAM). Omarchy edge 2026.12.08, Hyprland 0.57.2,
Google Chrome 158, node 26. Each row adds windows to the last, half of them real sites, with the
node agent and the itinerary page on screen throughout; each sample was taken a minute after its
windows opened, with the screen unlocked and lit (a screenshot at every sample shows it). Latencies
are median (worst) of 20 runs, 5 for `tapestry status`. OOM kills are the kernel's + systemd-oomd's.
"Browser RSS" adds every Chrome process's RSS, so shared memory counts more than once. "Hidden
pages" is the lowest frame rate a hidden heavy page reported; the real sites don't report theirs.

Hyprland's defaults, hidden windows drawing at 15 fps:

| windows | available | swap (zram) | load 1m | CPU idle | run queue | browser RSS | OOM kills | hyprctl dispatch | tapestry status | on-screen page | hidden pages |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 0 | 3528 MB | 68 MB | 2.68 | 63% | 1.6 | 1636 MB | 0+0 | 11 (14) ms | 78 (92) ms | 75.0 fps | - |
| 4 | 2033 MB | 68 MB | 3.93 | 56% | 3.7 | 4178 MB | 0+0 | 12 (21) ms | 92 (95) ms | 74.8 fps | 2 at >= 14.9 fps |
| 8 | 959 MB | 94 MB | 4.26 | 51% | 2.2 | 6048 MB | 0+0 | 13 (20) ms | 99 (112) ms | 74.6 fps | 4 at >= 15.0 fps |
| 12 | 672 MB | 1060 MB | 5.06 | 37% | 7.9 | 6459 MB | 0+0 | 11 (23) ms | 133 (146) ms | 67.4 fps | 6 at >= 14.8 fps |
| 16 | 395 MB | 2010 MB | 7.73 | 28% | 5.0 | 7657 MB | 0+0 | 13 (21) ms | 139 (212) ms | 61.2 fps | 8 at >= 14.7 fps |

With hidden windows drawing at 5 fps (`capacity hidden-fps 5`):

| windows | available | swap (zram) | load 1m | CPU idle | run queue | browser RSS | OOM kills | hyprctl dispatch | tapestry status | on-screen page | hidden pages |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 0 | 3530 MB | 68 MB | 5.07 | 64% | 0.1 | 1630 MB | 0+0 | 11 (13) ms | 80 (91) ms | 74.8 fps | - |
| 4 | 2080 MB | 68 MB | 3.52 | 59% | 2.5 | 4220 MB | 0+0 | 9 (12) ms | 82 (99) ms | 72.8 fps | 2 at >= 5.0 fps |
| 8 | 1034 MB | 68 MB | 3.46 | 52% | 3.8 | 5995 MB | 0+0 | 17 (26) ms | 113 (117) ms | 70.6 fps | 4 at >= 5.0 fps |
| 12 | 593 MB | 699 MB | 4.61 | 49% | 4.2 | 7065 MB | 0+0 | 11 (23) ms | 127 (155) ms | 68.8 fps | 6 at >= 4.9 fps |
| 16 | 527 MB | 1943 MB | 5.19 | 44% | 4.3 | 7543 MB | 0+0 | 10 (28) ms | 109 (142) ms | 66.6 fps | 8 at >= 5.0 fps |

What this says:

- **Memory holds.** No OOM kill, by the kernel or systemd-oomd, in the whole 110-minute boot,
  most of it at 12 to 16 windows. Omarchy's zram takes the overflow: about 1.9 GB swapped at 16
  windows, compressed 4.6 times into about 400 MB, with swap-in averaging 100 to 200 KB/s, so
  nothing waits on it. Available memory stays near 400 MB. The idle node agent is what gets
  swapped first (34 MB resident of its 400 MB); it comes back from zram, which is memory, not
  disk, when it works again. A bigger guest isn't needed, and the 8 GiB machine has no room for one: QEMU
  holds 6.4 GB of it and the host keeps under 1 GB free.
- **CPU is the limit.** The VM has no GPU, so Hyprland and Chrome composite on the CPU, and
  Hyprland alone takes most of one vCPU at 16 windows. With hidden windows at Hyprland's
  15 fps, 16 windows leave 28% of the CPU idle, the page on screen drops from 75 to 61 fps and
  `tapestry status` takes 139 ms against 78 ms with nothing open. Hyprland stays quick
  throughout: a `hyprctl` dispatch answers in 10 to 17 ms.
- **Hidden windows at 5 fps** give back about a sixth of the CPU at 16 windows: 44% idle
  instead of 28%, load 5.2 instead of 7.7, the page on screen at 67 fps instead of 61 and
  `tapestry status` at 109 ms instead of 139. A Map card or an agent's screenshot is then up to 200 ms old instead of 67 ms, which nobody sees in the demo;
  windows on screen are unaffected.
- **Not adopted:** `--disable-gpu` for Chrome (software compositing instead of Chrome's
  emulated GL) showed no clear gain, though only in early runs that a locked screen flawed (see
  "Keep the screen awake" below); it wasn't measured again.

### Settings for the demo

- **The machine: keep the default** c7i-flex.xlarge (on-demand, $0.17/hour; `--spot` about
  $0.07/hour); the demo adds no cost.
- **Hidden windows at 5 fps:** `omarchy-vm capacity <name> hidden-fps 5` after `up` (it lasts
  until Hyprland reloads). It changes what Tapestry does with hidden windows, so it is a demo
  setting, not the VM's default: a test VM should behave like a real machine.
- **At most 16 browser windows** with the terminal, as the demo's own caps give: 3 flights,
  3 trains, 4 restaurants, 4 bars and the itinerary. That is what was measured; beyond it the
  page on screen keeps slowing.
- **Keep the screen awake.** Omarchy locks the screen five minutes after the last input and then
  turns the display off, and a VM gets no input between scripted steps. A locked or dark screen
  composites only the lock, so frame rates measured behind it look better than they are.
  `capacity itinerary` turns on Omarchy's stay-awake (`omarchy toggle idle stay-awake`; the
  coffee cup in the bar), and `measure` turns a dark display back on and says so.
- **More CPU, if it is ever needed:** c7i-flex.2xlarge (8 vCPU, 16 GiB) would double the CPU for
  about twice the price (on-demand $0.34/hour against $0.17; spot about $0.14 against $0.07). It
  needs the instance type added to both `template/main.tf` and the server's IAM role in
  `server/stack.json` (the sealed test checks they match), then `server up --profile <admin>` to
  update the role, `template push`, and `omvm-host boot` sizing the guest from the machine (it
  is fixed at 4 vCPU and 6 GiB). Not done: the default machine carries the demo.

## Limits

- Edge stands in for Tapestry's rc channel; there is no published rc image.
- A gate machine can't be a larger instance than c7i.xlarge until an admin widens the stack's IAM
  instance-type list.
- Mouse-wheel events from the virtual tablet don't pan the Map.
- The Omarchy VM renders on the CPU, so a recording keeps about 3.5 of the machine's 4 vCPUs busy.
- Server settings (`--idle-minutes`) apply when the server is created; `server down` and
  `server up` to change them.
