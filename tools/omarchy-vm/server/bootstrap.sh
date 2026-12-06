#!/bin/bash
# First-boot setup of the omarchy-vm Coder server (EC2 user data; `omarchy-vm server up` prepends
# STACK and IDLE_MINUTES). It installs a pinned Coder and runs it with its built-in database and
# Coder's free tunnel for its public address (no access URL, no domain, no inbound ports). On
# first boot it creates the admin and an API token for the omarchy-vm CLI and keeps both in SSM
# Parameter Store as SecureStrings under /$STACK/. On every boot it publishes the tunnel address
# to /$STACK/url and starts an idle timer that powers the server off (the instance stops, it is
# not terminated) once no omarchy-vm workspace machine has run for IDLE_MINUTES.
set -euo pipefail
: "${STACK:?}" "${IDLE_MINUTES:?}"
exec > >(tee -a /var/log/omarchy-vm-bootstrap.log) 2>&1

coder_version=2.38.10
coder_sha256=9858299c1fef4b82cf7ac8a4bf5d5c0aad0a33378e27608753f2c9eaed178cd5 # coder_${coder_version}_linux_arm64.tar.gz

install -d -m 0755 /etc/omarchy-vm
printf 'STACK=%s\nIDLE_MINUTES=%s\n' "$STACK" "$IDLE_MINUTES" >/etc/omarchy-vm/env

# 2 GiB of swap: the server has 2 GiB of memory, and a Terraform run beside Coder's database can
# go over it.
if [[ ! -f /swapfile ]]; then
  fallocate -l 2G /swapfile && chmod 600 /swapfile && mkswap /swapfile >/dev/null
  echo '/swapfile none swap sw 0 0' >>/etc/fstab
fi
swapon -a

snap list aws-cli >/dev/null 2>&1 || snap install aws-cli --classic

work=$(mktemp -d)
curl -fsSL --retry 3 -o "$work/coder.tgz" \
  "https://github.com/coder/coder/releases/download/v${coder_version}/coder_${coder_version}_linux_arm64.tar.gz"
echo "$coder_sha256  $work/coder.tgz" | sha256sum -c --quiet
tar -xzf "$work/coder.tgz" -C "$work" ./coder
install -m 0755 "$work/coder" /usr/local/bin/coder
rm -rf "$work"

id coder >/dev/null 2>&1 || useradd --system --home-dir /var/lib/coder --shell /usr/sbin/nologin coder
install -d -m 0700 -o coder -g coder /var/lib/coder /var/cache/coder

cat >/etc/systemd/system/coder.service <<'EOF'
[Unit]
Description=Coder server for omarchy-vm (built-in database, Coder tunnel)
After=network-online.target
Wants=network-online.target

[Service]
User=coder
Group=coder
Environment=CODER_CONFIG_DIR=/var/lib/coder
Environment=CODER_CACHE_DIRECTORY=/var/cache/coder
Environment=CODER_HTTP_ADDRESS=127.0.0.1:3000
Environment=CODER_TELEMETRY_ENABLE=false
Environment=CODER_UPDATE_CHECK=false
# The omarchy-vm CLI's admin token lasts a year (Coder limits admin tokens to 7 days by default).
Environment=CODER_MAX_ADMIN_TOKEN_LIFETIME=8760h
ExecStart=/usr/local/bin/coder server
Restart=on-failure
RestartSec=5
UMask=0077
NoNewPrivileges=true
PrivateTmp=true
ProtectSystem=full
ReadWritePaths=/var/lib/coder /var/cache/coder
LimitNOFILE=65536

[Install]
WantedBy=multi-user.target
EOF

cat >/usr/local/sbin/omarchy-vm-publish <<'EOF'
#!/bin/bash
# Every boot: wait for Coder, make the admin and the CLI's token once, then publish the tunnel
# address. A stopped and started server can come back with a different address.
set -euo pipefail
. /etc/omarchy-vm/env
export AWS_REGION
AWS_REGION=$(curl -fsS -X PUT -H 'X-aws-ec2-metadata-token-ttl-seconds: 60' http://169.254.169.254/latest/api/token |
  curl -fsS -H "X-aws-ec2-metadata-token: $(cat)" http://169.254.169.254/latest/meta-data/placement/region)
put() { aws ssm put-parameter --name "/$STACK/$1" --type "$2" --value "$3" --overwrite >/dev/null; }

for _ in $(seq 1 300); do curl -fsS http://127.0.0.1:3000/healthz >/dev/null 2>&1 && break; sleep 1; done
curl -fsS http://127.0.0.1:3000/healthz >/dev/null

# Each step leaves a file behind, so a retry after a failure picks up where it stopped.
state=/var/lib/omarchy-vm-cli
cli=(env CODER_CONFIG_DIR=$state /usr/local/bin/coder)
install -d -m 0700 "$state"
[[ -s $state/admin-password ]] || (umask 077 && openssl rand -hex 24 >"$state/admin-password")
if [[ ! -s $state/session ]]; then
  "${cli[@]}" login http://127.0.0.1:3000 --first-user-username admin \
    --first-user-email admin@example.com --first-user-full-name "omarchy-vm admin" \
    --first-user-password "$(cat "$state/admin-password")" --first-user-trial=false >/dev/null
fi
if [[ ! -f $state/.published ]]; then
  "${cli[@]}" tokens remove omarchy-vm-cli >/dev/null 2>&1 || true
  token=$("${cli[@]}" tokens create --name omarchy-vm-cli --lifetime 8760h)
  put admin-password SecureString "$(cat "$state/admin-password")"
  put token SecureString "$token"
  touch "$state/.published"
fi

url=""
for _ in $(seq 1 120); do
  url=$(journalctl -u coder -b --no-pager -o cat | grep -oE 'https://[a-z0-9-]+\.[a-z0-9-]+\.try\.coder\.app' | tail -n 1 || true)
  [[ -n $url ]] && break
  sleep 1
done
[[ -n $url ]] || { echo "omarchy-vm-publish: Coder printed no tunnel address" >&2; exit 1; }
put url String "$url"
put boot-id String "$(cat /proc/sys/kernel/random/boot_id)"
echo "omarchy-vm-publish: $url"
EOF
chmod 0755 /usr/local/sbin/omarchy-vm-publish

cat >/etc/systemd/system/omarchy-vm-publish.service <<'EOF'
[Unit]
Description=Publish the omarchy-vm Coder address to SSM Parameter Store
After=coder.service
Requires=coder.service

[Service]
Type=oneshot
ExecStart=/usr/local/sbin/omarchy-vm-publish
Restart=on-failure
RestartSec=10

[Install]
WantedBy=multi-user.target
EOF

cat >/usr/local/sbin/omarchy-vm-idle <<'EOF'
#!/bin/bash
# Powers the server off once no omarchy-vm workspace machine has run for IDLE_MINUTES. The
# last-busy time lives in /run, so each boot starts the clock again.
set -euo pipefail
. /etc/omarchy-vm/env
export AWS_REGION
AWS_REGION=$(curl -fsS -X PUT -H 'X-aws-ec2-metadata-token-ttl-seconds: 60' http://169.254.169.254/latest/api/token |
  curl -fsS -H "X-aws-ec2-metadata-token: $(cat)" http://169.254.169.254/latest/meta-data/placement/region)
stamp=/run/omarchy-vm-last-busy
[[ -f $stamp ]] || date +%s >"$stamp"
busy=$(aws ec2 describe-instances \
  --filters "Name=tag:TapestryOmarchyVm,Values=$STACK" "Name=tag:OmarchyVmRole,Values=workspace" \
            "Name=instance-state-name,Values=pending,running,stopping,shutting-down" \
  --query 'length(Reservations[].Instances[])' --output text)
if [[ $busy != 0 ]]; then
  date +%s >"$stamp"
  exit 0
fi
idle=$(( $(date +%s) - $(cat "$stamp") ))
if (( idle >= IDLE_MINUTES * 60 )); then
  echo "omarchy-vm-idle: no workspace machine for $((idle / 60)) minutes; powering off"
  systemctl poweroff
fi
EOF
chmod 0755 /usr/local/sbin/omarchy-vm-idle

cat >/etc/systemd/system/omarchy-vm-idle.service <<'EOF'
[Unit]
Description=Power the omarchy-vm server off when idle

[Service]
Type=oneshot
ExecStart=/usr/local/sbin/omarchy-vm-idle
EOF

cat >/etc/systemd/system/omarchy-vm-idle.timer <<'EOF'
[Unit]
Description=Check every 5 minutes whether the omarchy-vm server is idle

[Timer]
OnBootSec=5min
OnUnitActiveSec=5min

[Install]
WantedBy=timers.target
EOF

systemctl daemon-reload
systemctl enable --now coder.service
systemctl enable omarchy-vm-idle.timer omarchy-vm-publish.service
systemctl start omarchy-vm-idle.timer
systemctl start --no-block omarchy-vm-publish.service
echo "omarchy-vm bootstrap: done"
