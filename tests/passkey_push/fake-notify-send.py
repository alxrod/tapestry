#!/usr/bin/env python3
"""notify-send and its notification server in one, for glasses.sh.

Each call appends what it shows to $FAKE_NOTIFY/notifications, one JSON line: id, replace,
summary, body, urgency, timeout, actions. New notifications get ids from 7 up; -r keeps the id.
With -p it prints the id. With -A it waits, as the real one does, until the notification goes:
the test writes "cancel" (the button: prints "cancel") or "dismiss" to $FAKE_NOTIFY/<id>. SIGINT
closes it, as the real one's does: "closed <id>" goes to $FAKE_NOTIFY/events, and every other
notify-send waiting on that id ends too.

While $FAKE_NOTIFY/silence exists, the server shows nothing: it closes each notification at once
with reason 2 (dismissed), as the Omarchy shell does under Do Not Disturb, so notify-send prints
the id and returns. "closed <id> reason 2" goes to $FAKE_NOTIFY/events. While $FAKE_NOTIFY/broken
exists, there is no server: notify-send fails, printing nothing.
"""
import json
import os
import signal
import sys
import time

state = os.environ["FAKE_NOTIFY"]
args = sys.argv[1:]
shown = {"replace": None, "urgency": "normal", "timeout": None, "actions": [], "app": None}
print_id = False
texts = []
with_value = {"-r": "replace", "-u": "urgency", "-t": "timeout", "-a": "app", "-A": "actions",
              "-h": None, "-i": None, "-c": None, "-n": None}
i = 0
while i < len(args):
    arg = args[i]
    if arg == "--":
        texts += args[i + 1:]
        break
    if arg in ("-p", "--print-id"):
        print_id = True
    elif arg in ("-e", "--transient", "-w", "--wait"):
        pass
    elif arg in with_value:
        i += 1
        key = with_value[arg]
        if key == "actions":
            shown["actions"].append(args[i])
        elif key:
            shown[key] = args[i]
    else:
        texts.append(arg)
    i += 1

if os.path.exists(os.path.join(state, "broken")):
    print("notify-send: no notification server", file=sys.stderr)
    sys.exit(1)

if shown["replace"]:
    nid = int(shown["replace"])
else:
    counter = os.path.join(state, "next-id")
    try:
        nid = int(open(counter).read())
    except FileNotFoundError:
        nid = 7
    with open(counter, "w") as f:
        f.write(str(nid + 1))
shown["id"] = nid
shown["summary"] = texts[0] if texts else ""
shown["body"] = texts[1] if len(texts) > 1 else ""
with open(os.path.join(state, "notifications"), "a") as f:
    f.write(json.dumps(shown) + "\n")
if print_id:
    print(nid, flush=True)
if os.path.exists(os.path.join(state, "silence")):
    with open(os.path.join(state, "events"), "a") as f:
        f.write(f"closed {nid} reason 2\n")
    sys.exit(0)
if not shown["actions"]:
    sys.exit(0)

control = os.path.join(state, str(nid))


def close(*_):
    with open(control, "w") as f:
        f.write("closed\n")
    with open(os.path.join(state, "events"), "a") as f:
        f.write(f"closed {nid}\n")
    sys.exit(0)


signal.signal(signal.SIGINT, close)
deadline = time.time() + 120
while time.time() < deadline and os.path.isdir(state):  # a finished test's scratch folder goes
    try:
        said = open(control).read().strip()
    except FileNotFoundError:
        said = ""
    if said == "cancel":
        print("cancel", flush=True)
        sys.exit(0)
    if said in ("dismiss", "closed"):
        sys.exit(0)
    time.sleep(0.05)
