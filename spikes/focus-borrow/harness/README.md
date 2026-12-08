# Focus-borrowing harness

What the focus-borrowing spike measured with, in an omarchy-vm guest. Nothing here ships. The
results are in the PR that added it.

| File | Runs in | What |
| --- | --- | --- |
| `server.py` | guest | Serves `/user` and `/agent` on 127.0.0.1:8000 and collects their events in `/log` |
| `user.html` | guest (the user's Chrome window) | Textarea, contenteditable, code-editor-like and `<select>` cases (`?case=`), counters for blur, focus, hover, autosave, onblur validation, a typing indicator, caret and selection restore, and a button that copies text, HTML and a PNG |
| `agent.html` | guest (the agent's web app, same Chrome process) | One textarea and one button that count what reaches them |
| `agent-text.sh` | guest | Agent bursts through deskpilot: `keys`, `paste` or `ime`, of any length |
| `agent-bursts.sh` | guest | The first runs' agent bursts (keys only) |
| `user-typist.sh` | workspace host | The scripted user: words on the VM's virtual keyboard (QMP), random pauses |
| `clip-state.sh` | guest | Clipboard and primary selection: every offered type and its bytes' sha256 |
| `clipwatch.sh` | guest | Logs every clipboard change a clipboard manager (wlr-data-control) would see |
| `watch.sh` | guest (a terminal in the recording) | Live borrow counts and durations, and the agent page |
| `summarize.py` | here | One run's result: user and agent text exact or not, borrow timings, side effects |
| `frame_flashes.py` | here | Frames of a recording in which a still region differs from its resting state |
| `electron/` | guest | One Electron app (one process) with a user window and an agent window |

To run them again:

1. Boot a VM with `tools/omarchy-vm/omarchy-vm up`.
2. Copy this directory to `~/fb/harness` in the guest.
3. Start `server.py`.
4. Open `/user?case=textarea` in Chrome, and `/agent` with `omarchy-launch-webapp`.
5. Move the agent's window to another workspace.
6. Run `agent-text.sh AGENT_ADDR N PAUSE_MS METHOD LEN` while `user-typist.sh` types on the host.
