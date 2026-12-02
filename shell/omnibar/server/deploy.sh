#!/usr/bin/env bash
# Deploy the omnibar-jev Worker with the Cloudflare API (curl + jq, no wrangler) and enrol this device.
# Needs CF_ACCOUNT_ID and CF_TOKEN_FILE (a temporary file holding an API token with Account > Workers Scripts > Edit;
# deleted when this exits). Pushes typesafe-key and jev-model as secrets when those files exist; other secrets are kept.
# Revoke a device: DELETE .../workers/scripts/omnibar-jev/secrets/DEVICE_<id> (GET .../secrets lists them).
set -euo pipefail
trap 'rm -f "$CF_TOKEN_FILE"' EXIT
CONF=${CONF:-$HOME/.config/alex.omnibar} NAME=omnibar-jev
API=${CF_API:-https://api.cloudflare.com/client/v4}/accounts/$CF_ACCOUNT_ID/workers
tok=$(<"$CF_TOKEN_FILE")   # read once; only shell builtins ever see it, never argv
api() { curl -sS -H @<(printf 'Authorization: Bearer %s\n' "$tok") "$@"; }
cf() { api "$@" | jq -ec 'if .success then {success} else error(tostring) end'; }
secret() { jq -Rsc --arg n "$1" '{name: $n, type: "secret_text", text: rtrimstr("\n")}' |
  cf -X PUT -H 'Content-Type: application/json' --data-binary @- "$API/scripts/$NAME/secrets"; }
sub=$(api "$API/subdomain" | jq -r '.result.subdomain // error("no workers.dev subdomain (register one in the dashboard) or bad token: \(.errors)")')
[ -f "$CONF/jev-model" ] || api "$API/scripts/$NAME/secrets" | jq -e 'any(.result[]?; .name == "MODEL")' >/dev/null ||
  { echo "first deploy needs $CONF/jev-model" >&2; exit 2; }
cf -X PUT "$API/scripts/$NAME" \
  -F 'metadata={"main_module":"index.js","compatibility_date":"2026-11-01","keep_bindings":["secret_text"]};type=application/json' \
  -F "index.js=@$(dirname "$0")/src/index.js;filename=index.js;type=application/javascript+module"
for s in TYPESAFE_KEY:typesafe-key MODEL:jev-model; do
  if [ -f "$CONF/${s#*:}" ]; then secret "${s%%:*}" < "$CONF/${s#*:}"; fi
done
if [ ! -s "$CONF/server-token" ]; then
  (umask 077; openssl rand -hex 32 > "$CONF/server-token.new")
  id=${DEVICE_ID:-$(hostname)}; id=${id//[^A-Za-z0-9]/_}
  secret "DEVICE_${id^^}" < "$CONF/server-token.new"
  mv "$CONF/server-token.new" "$CONF/server-token"
fi
cf -X POST -H 'Content-Type: application/json' --data '{"enabled": true, "previews_enabled": false}' "$API/scripts/$NAME/subdomain"
echo "https://$NAME.$sub.workers.dev" | tee "$CONF/server-url"
