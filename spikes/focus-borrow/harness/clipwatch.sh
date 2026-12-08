#!/usr/bin/env bash
# In the guest: logs every clipboard change a clipboard manager would see (wl-paste --watch is a
# wlr-data-control client, like Omarchy's own capture), with its first 60 bytes. Pid in /tmp/clipwatch.pid.
case ${1:-start} in
  start)
    : >/tmp/clipwatch.log
    setsid -f bash -c 'echo $$ >/tmp/clipwatch.pid; exec wl-paste --watch bash -c "printf \"%s %s\n\" \"\$(date +%s%3N)\" \"\$(head -c 60 | tr -d \"\\n\")\" >> /tmp/clipwatch.log"' </dev/null >/dev/null 2>&1 ;;
  stop) [[ -s /tmp/clipwatch.pid ]] && kill "$(cat /tmp/clipwatch.pid)" 2>/dev/null; rm -f /tmp/clipwatch.pid ;;
esac
