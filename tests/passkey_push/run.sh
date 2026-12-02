#!/usr/bin/env bash
# Run the passkey-push tests. Offline: fake ntfy and Bark servers on 127.0.0.1, fake topics
# and keys, a temp HOME, never ntfy.sh, api.day.app, the real services or the live desktop.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

echo "-- passkey-push watch / test (ntfy, Bark, both)"
bash test/watch.sh
echo "-- passkey-push pair (ntfy)"
bash test/pair.sh
echo "-- passkey-push pair (Bark)"
bash test/pair-bark.sh
echo "-- install.sh / uninstall.sh: the env file"
bash test/env-file.sh
echo "-- uninstall.sh"
bash test/uninstall.sh
echo "-- Omarchy menu (install.sh / uninstall.sh)"
bash test/menu.sh
