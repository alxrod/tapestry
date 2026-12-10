#!/bin/bash
# First boot of an omarchy-vm workspace machine (cloud-init runcmd), for purpose test (an Omarchy VM
# under QEMU) or gate (Docker, for `omarchy-vm gate`). The lifetime timer comes
# first: if it can't be armed, the machine powers off instead of running without a limit. The
# Coder agent starts before the packages install, so `coder ssh` connects early; omvm-host waits
# for this script to finish (/var/lib/omarchy-vm/ready) before it does anything. On a machine
# booted from a baked image (`omarchy-vm image bake`) this runs again, as the first boot of a new
# instance; main.tf's bootcmd has cleared the ready mark the image carried, and the packages are
# already there.
set -euo pipefail
systemctl daemon-reload
if ! systemctl enable --now omarchy-vm-hard-stop.timer || ! systemctl is-active --quiet omarchy-vm-hard-stop.timer; then
  systemctl --no-block poweroff
  exit 1
fi
systemctl enable --now omarchy-vm-agent.service

export DEBIAN_FRONTEND=noninteractive
aptq() { apt-get -o DPkg::Lock::Timeout=300 -qq "$@"; }
if [[ $(cat /etc/omarchy-vm/purpose 2>/dev/null) == gate ]]; then
  # A merge gate runs Docker, not an Omarchy VM. The coder user is already in the docker group
  # (main.tf makes the group before the user), so the agent's sessions can use the daemon.
  aptq update
  aptq install -y docker.io docker-buildx jq git
  systemctl enable --now docker
else
  pkgs=(qemu-system-x86 qemu-utils jq zstd socat aria2 ffmpeg)
  # A machine booted from a baked image (omarchy-vm image bake) has them all: no apt at all.
  dpkg -s "${pkgs[@]}" >/dev/null 2>&1 || { aptq update && aptq install -y "${pkgs[@]}"; }
fi
install -d -m 0755 /var/lib/omarchy-vm
touch /var/lib/omarchy-vm/ready
