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

You need bash 4 or newer, `git`, `jq`, `curl`, the AWS CLI v2 with a profile that can create
CloudFormation stacks, IAM roles and EC2 instances, and the Coder CLI (`coder`, any v2.38 build;
https://coder.com/docs/install/cli).

```sh
tools/omarchy-vm/omarchy-vm server up --profile <profile> --region us-east-2
```

This checks that the region offers `c7i-flex.xlarge` with nested virtualization and has a default
VPC, deploys the stack, waits for Coder (3 to 5 minutes the first time) and pushes the workspace
template. Settings are kept in `~/.config/tapestry/omarchy-vm/`; the Coder token there is mode
0600 and is a separate login from any `coder login` of your own.

`omarchy-vm doctor` checks the tools, your vCPU quotas (each test machine needs 4 vCPUs; new or
quiet accounts sometimes allow fewer than 16 for spot or on-demand), the server and any machines
still running.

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

## Agents in the cloud

An agent without AWS credentials can use a running server:

```sh
tools/omarchy-vm/omarchy-vm server status --show-token   # prints the two variables below
export OMARCHY_VM_CODER_URL=... OMARCHY_VM_CODER_TOKEN=...
```

That token is the server's admin token: give it only to agents you trust with your account's test
machines. If the server has stopped itself, someone with AWS access runs `omarchy-vm server start`.

## Removing everything

```sh
tools/omarchy-vm/omarchy-vm server down
```

It deletes the workspaces, terminates any test machine still tagged
`TapestryOmarchyVm=<stack>`, deletes their security groups and the server's SSM parameters,
then deletes the stack (the server, its disk, IAM role, security group and the budget). Your
account is left as it was. `omarchy-vm server stop` only stops the server, if you'd rather keep
it.

## Security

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
