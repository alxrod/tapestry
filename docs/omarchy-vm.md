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
  virtualization), spot priced by default. Each runs one Omarchy VM from
  `nightly.omarchy.org` (edge by default, or stable), checked against its sha256. A machine
  terminates itself 4 hours after boot whatever happens; `omarchy-vm down` ends it sooner.

## Costs (us-east-2, December 2026)

| What | Price |
|---|---|
| Server running | $0.0168/hour ($12/month if it never stopped; it stops when idle) |
| Server stopped | its 20 GiB disk, about $1.60/month |
| Test machine, spot | about $0.07/hour |
| Test machine, on-demand | $0.17/hour |
| A typical 20-minute test | 2 to 6 cents |

`server up --budget-email you@example.com` adds an AWS Budget that emails you at 80% of a
monthly amount (`--budget-usd`, default 25) and when the forecast passes it.

## Setup, once per AWS account

You need bash 4 or newer, `git`, `jq`, `curl`, the AWS CLI v2 with an admin profile (one that
can create CloudFormation stacks, IAM users and roles, and EC2 instances), and the Coder CLI
(`coder`, any v2.38 build; https://coder.com/docs/install/cli).

```sh
tools/omarchy-vm/omarchy-vm server up --profile <admin profile> --region us-east-2
```

This checks that the region offers `c7i-flex.xlarge` with nested virtualization and has a default
VPC, deploys the stack, waits for Coder (3 to 5 minutes the first time) and pushes the workspace
template. Run it again after pulling changes to `server/`; it updates the stack in place.

### Your admin profile is used only for setup

The stack includes an **operator** IAM user, and `server up` saves a key for it in
`~/.config/tapestry/omarchy-vm/aws-operator` (mode 0600). Every command except `server up`,
`server down` and `server rotate-key` runs as that user, and never reads your own AWS profiles or
`AWS_*` environment variables. Those three commands need `--profile` every time; the admin
profile is never saved. So agents running tests never hold credentials that can change your
account, even when your only profile is an admin one.

The operator user can only:
- read the stack and its parameters (the server's address and Coder token)
- start and stop the server instance, and no other
- read instances and vCPU quotas (for `doctor`)

It can't launch, terminate or delete anything. Test machines are launched by the server's own
IAM role through Coder.

`server rotate-key --profile <admin profile>` replaces the key; copies elsewhere stop working. To
use the same server from a second computer, run `server up --profile <admin profile>` there with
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
$vm up tap-mytopic                  # about 7 minutes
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

```sh
tools/omarchy-vm/omarchy-vm server down --profile <admin profile>
```

It deletes the workspaces, terminates any test machine still tagged
`TapestryOmarchyVm=<stack>`, deletes their security groups, the server's SSM parameters and the
operator's keys, then deletes the stack (the server, its disk, IAM role, security group, the
operator user and the budget). Your
account is left as it was. `omarchy-vm server stop` only stops the server, if you'd rather keep
it.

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

## Limits

- Edge stands in for Tapestry's rc channel; there is no published rc image.
- Mouse-wheel events from the virtual tablet don't pan the Map.
- The Omarchy VM renders on the CPU, so a recording keeps about 3.5 of the machine's 4 vCPUs busy.
- Server settings (`--idle-minutes`) apply when the server is created; `server down` and
  `server up` to change them.
