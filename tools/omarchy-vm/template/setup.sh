#!/bin/bash
# First boot of an omarchy-vm workspace machine (cloud-init runcmd). The lifetime timer comes
# first: if it can't be armed, the machine powers off instead of running without a limit. The
# Coder agent starts before the packages install, so `coder ssh` connects early; omvm-host waits
# for this script to finish (/var/lib/omarchy-vm/ready) before it does anything.
set -euo pipefail
systemctl daemon-reload
if ! systemctl enable --now omarchy-vm-hard-stop.timer || ! systemctl is-active --quiet omarchy-vm-hard-stop.timer; then
  systemctl --no-block poweroff
  exit 1
fi
systemctl enable --now omarchy-vm-agent.service

export DEBIAN_FRONTEND=noninteractive
apt-get -o DPkg::Lock::Timeout=300 -qq update
apt-get -o DPkg::Lock::Timeout=300 -qq install -y qemu-system-x86 qemu-utils jq zstd socat aria2 ffmpeg
install -d -m 0755 /var/lib/omarchy-vm
touch /var/lib/omarchy-vm/ready
