#!/usr/bin/env bash
# Render the "Connect your phone" card offscreen in each state, with the current Omarchy
# theme, to PNGs in build-passkey-panel/ at the top of the repo (gitignored), or the folder given
# as the first argument. Never opens a window on the
# desktop and never touches the running shell. Needs quickshell and $OMARCHY_PATH.
#
# Two sets:
#   card-*.png  the card with each state set directly: the choice of app, ntfy on ntfy.sh,
#               and Bark (device key, encryption key, then the test)
#   live-*.png  the card driven by the real Pairing.qml and `passkey-push pair --events`
#               against fake-ntfy.py (so a self-hosted server) and fake-bark.py, through
#               every state of both apps; a Bark tap must save the settings to a temp env
#               file and "restart" the watcher through a fake systemctl
#
#   panel-open.png       the whole panel (scrim and card) as Panel.qml builds it, in a plain
#                        window in place of its layer-shell one: the choice of app
#   panel-bark-key.png   the same after choosing Bark: the device key field, focused
# It also checks that closing the panel ends the pairing script and its curl.
set -uo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd "$here/../.." && pwd)
root=$repo/passkey-push
out=${1:-$repo/build-passkey-panel}
mkdir -p "$out"
: "${OMARCHY_PATH:?OMARCHY_PATH is not set}"

work=$(mktemp -d)
server_pid=""
bark_pid=""
cleanup() {
  [[ -z $server_pid ]] || kill "$server_pid" 2>/dev/null
  [[ -z $bark_pid ]] || kill "$bark_pid" 2>/dev/null
  rm -rf "$work"
}
trap cleanup EXIT

port=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
dead=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
bark_port=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
mkdir -p "$work/ntfy" "$work/config" "$work/fakebin"
# Rare keepalives, so a curl left behind by a closed panel isn't ended by its next
# write and stays visible to the check at the end. Both fakes share one state dir, so
# one "phone" file makes the phone tap for either.
python3 "$here/fake-ntfy.py" "$port" "$work/ntfy" 60 &
server_pid=$!
python3 "$here/fake-bark.py" "$bark_port" "$work/ntfy" &
bark_pid=$!
device_key=FakeDeviceKey23456789ab
echo "$device_key" >"$work/ntfy/device-key"
for _ in {1..50}; do [[ -e $work/ntfy/ready ]] && break; sleep 0.1; done
sleep 0.5
# Never the real services: a fake systemctl that only records.
printf '#!/usr/bin/env bash\necho "systemctl $*" >>"%s"\n' "$work/systemctl" >"$work/fakebin/systemctl"
chmod +x "$work/fakebin/systemctl"

for item in "$OMARCHY_PATH"/shell/*; do
  [[ $(basename "$item") == "shell.qml" ]] || ln -s "$item" "$work/config/$(basename "$item")"
done

topic=pk-0123456789abcdef01234567
# Offscreen Qt doesn't resolve fontconfig aliases, and the shell draws in "monospace";
# name the family it resolves to on the desktop.
mono=$(fc-match -f '%{family[0]}' monospace 2>/dev/null || echo monospace)
# The pairing script, with a fake topic and server, for the live set. Single quotes in
# values are not expected here (temp paths and fixed strings).
cat >"$work/pair" <<EOF
#!/usr/bin/env bash
export HOME='$work/home' XDG_CONFIG_HOME='$work/home/.config' PATH='$work/fakebin':"\$PATH"
export NTFY_TOPIC='$topic' NTFY_SERVER="\${FAKE_SERVER:-http://127.0.0.1:$port}" PASSKEY_PUSH_PAIR_TIMEOUT=3
unset BARK_KEY BARK_SERVER BARK_ENCRYPTION_KEY
exec '$root/passkey-push' pair --events
EOF
chmod +x "$work/pair"

cat >"$work/config/shell.qml" <<EOF
import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons

ShellRoot {
  id: shellRoot
  property int step: 0
  property int waited: 0

  FloatingWindow {
    implicitWidth: 700
    implicitHeight: 1000
    color: "black"
    Rectangle {
      id: frame
      width: 660
      height: cardLoader.item ? cardLoader.item.height + 60 : 100
      color: Commons.Color.background
      Loader { id: cardLoader; x: 30; y: 30; width: 600; source: "file://$root/plugin/Card.qml" }
    }
  }
  readonly property var card: cardLoader.item

  Loader { id: pairingLoader; source: "file://$root/plugin/Pairing.qml" }
  readonly property var pairing: pairingLoader.item

  function setFile(path, text) { writer.path = path; writer.setText(text) }
  readonly property string barkKey: "abcdefghjkmnpqrstuvwxyz234567892"
  function live(name) { shellRoot.card[name] = Qt.binding(function() { return shellRoot.pairing[name] }) }
  FileView { id: writer; atomicWrites: false }
  FileView { id: keyWriter; atomicWrites: false }

  // Each step: set things up, wait for a condition, then shoot.
  readonly property var steps: [
    { shot: "card-starting", set: { phase: "starting", app: "", topic: "" } },
    { shot: "card-choose", set: { phase: "choose", app: "", barkSetUp: false } },
    { shot: "card-choose-bark-set-up", set: { phase: "choose", app: "", barkSetUp: true } },
    { shot: "card-choose-no-ntfy", set: { phase: "choose", app: "", topic: "", barkSetUp: false } },
    { shot: "card-idle", set: { phase: "idle", app: "ntfy", server: "https://ntfy.sh" } },
    { shot: "card-sending", set: { phase: "sending", app: "ntfy" } },
    { shot: "card-waiting", set: { phase: "waiting", app: "ntfy" } },
    { shot: "card-connected", set: { phase: "connected", app: "ntfy" } },
    { shot: "card-no-tap", set: { phase: "no-tap", app: "ntfy" } },
    { shot: "card-error", set: { phase: "error", app: "ntfy", message: "Couldn’t reach https://ntfy.sh. Check the network and try again." } },
    { shot: "card-broken", set: { phase: "broken", app: "", message: "" } },
    { shot: "card-self-hosted", set: { phase: "idle", app: "ntfy", server: "https://ntfy.example.org" } },
    { shot: "card-long-topic", set: { phase: "idle", app: "ntfy", server: "https://ntfy.sh", topic: "pk-0123456789abcdef0123456789abcdef0123456789abcdef0123456789ab" } },
    { shot: "card-bark-key", set: { phase: "bark-key", app: "bark", message: "", keyText: "" } },
    { shot: "card-bark-key-typed", set: { phase: "bark-key", app: "bark", message: "", keyText: "https://api.day.app/FakeDeviceKey23456789ab/" } },
    { shot: "card-bark-key-invalid", set: { phase: "bark-key", app: "bark", keyText: "not a key", message: "That isn’t a Bark device key: the letters and digits after the server in Bark’s URLs, usually 22." } },
    { shot: "card-bark-key-unknown", set: { phase: "bark-key", app: "bark", keyText: "FakeDeviceKey23456789ab", message: "Bark doesn't know this device key. Check it in the Bark app." } },
    { shot: "card-bark-encryption", set: { phase: "idle", app: "bark", message: "", encryptionKey: "abcdefghjkmnpqrstuvwxyz234567892", algorithm: "AES256", mode: "CBC" } },
    { shot: "card-bark-sending", set: { phase: "sending", app: "bark" } },
    { shot: "card-bark-waiting", set: { phase: "waiting", app: "bark" } },
    { shot: "card-bark-connected", set: { phase: "connected", app: "bark", restarted: true } },
    { shot: "card-bark-connected-not-restarted", set: { phase: "connected", app: "bark", restarted: false } },
    { shot: "card-bark-no-tap", set: { phase: "no-tap", app: "bark" } },
    { shot: "card-bark-error", set: { phase: "error", app: "bark", message: "Couldn't reach https://api.day.app." } },
    { live: true, run: "start", until: "choose", shot: "live-choose" },
    { run: "choose-ntfy", until: "idle", shot: "live-idle" },
    { phone: "none", run: "send", until: "waiting", shot: "live-waiting" },
    { until: "no-tap", shot: "live-no-tap" },
    { phone: "tap", run: "send", until: "connected", shot: "live-connected" },
    { run: "restart-dead", until: "choose" },
    { run: "choose-ntfy", until: "idle" },
    { run: "send", until: "error", shot: "live-error" },
    // Bark, live: a bad key, the right one, no tap, then a tap that saves.
    { run: "restart-live", until: "choose" },
    { run: "choose-bark", until: "bark-key", shot: "live-bark-key" },
    { run: "key-bad", until: "bark-key", message: true, shot: "live-bark-key-invalid" },
    { run: "key-good", until: "idle", shot: "live-bark-encryption" },
    { run: "phone-learns-key", phone: "none" },
    { run: "send", until: "waiting", shot: "live-bark-waiting" },
    { until: "no-tap", shot: "live-bark-no-tap" },
    { phone: "tap", run: "send", until: "connected", shot: "live-bark-connected" },
    { run: "back-check" },
    // Closing mid-wait must end the script and its curl; the shell script checks after.
    { run: "restart-live", until: "choose" },
    { run: "choose-ntfy", until: "idle" },
    { phone: "none", run: "send", until: "waiting" },
    { run: "stop-check", pause: 10 }
  ]

  Timer {
    interval: 100
    repeat: true
    running: true
    onTriggered: {
      if (!shellRoot.card || !shellRoot.pairing) return
      var s = shellRoot.steps[shellRoot.step]
      if (!s) { console.log("RENDER_DONE"); Qt.quit(); return }
      if (!s.started) {
        s.started = true
        shellRoot.waited = 0
        if (s.set) {
          shellRoot.card.topic = "$topic"
          for (var k in s.set) shellRoot.card[k] = s.set[k]
        }
        if (s.live) {
          ["phase", "app", "topic", "server", "barkSetUp", "encryptionKey", "algorithm", "mode", "restarted", "message"]
            .forEach(shellRoot.live)
          shellRoot.card.keyText = ""
          shellRoot.card.sendRequested.connect(shellRoot.pairing.send)
          shellRoot.card.chooseRequested.connect(shellRoot.pairing.choose)
          shellRoot.card.keySubmitted.connect(shellRoot.pairing.submitKey)
          shellRoot.card.backRequested.connect(shellRoot.pairing.back)
          shellRoot.pairing.command = ["$work/pair"]
        }
        if (s.phone) shellRoot.setFile("$work/ntfy/phone", s.phone + "\n")
        if (s.run === "start") shellRoot.pairing.start()
        if (s.run === "send") shellRoot.card.primary()
        if (s.run === "choose-ntfy") shellRoot.card.choose("ntfy")
        if (s.run === "choose-bark") shellRoot.card.choose("bark")
        if (s.run === "key-bad") { shellRoot.card.keyText = "not a key"; shellRoot.card.primary() }
        if (s.run === "key-good") { shellRoot.card.keyText = "http://127.0.0.1:$bark_port/$device_key/Hello"; shellRoot.card.primary() }
        if (s.run === "phone-learns-key") {
          console.log("RENDER_KEY_SHOWN " + shellRoot.card.encryptionKey.length + " " + shellRoot.card.algorithm + " " + shellRoot.card.mode)
          keyWriter.path = "$work/ntfy/encryption-key"
          keyWriter.setText(shellRoot.card.encryptionKey + "\n")
        }
        if (s.run === "back-check") {
          shellRoot.pairing.back()
          console.log("RENDER_BACK_AFTER_CONNECTED " + shellRoot.pairing.phase)
        }
        if (s.run === "restart-dead") {
          shellRoot.pairing.stop()
          shellRoot.pairing.command = ["env", "FAKE_SERVER=http://127.0.0.1:$dead", "$work/pair"]
          restartTimer.start()
        }
        if (s.run === "restart-live") {
          shellRoot.pairing.stop()
          shellRoot.pairing.command = ["$work/pair"]
          restartTimer.start()
        }
        if (s.run === "stop-check") {
          shellRoot.pairing.stop()
          console.log("RENDER_STOPPED")
        }
        return
      }
      if (s.pause && shellRoot.waited++ < s.pause) return
      if (s.until && (shellRoot.card.phase !== s.until || (s.message && shellRoot.card.message === ""))) {
        if (++shellRoot.waited > 150) { console.log("RENDER_ERROR step " + shellRoot.step + " stuck in " + shellRoot.card.phase); Qt.quit() }
        return
      }
      if (s.shot && !s.shotTaken) {
        s.shotTaken = true
        // Let the layout and any animation frame settle first.
        shotTimer.name = s.shot
        shotTimer.start()
        return
      }
      if (s.shot && !s.saved) return
      shellRoot.step++
    }
  }
  Timer { id: restartTimer; interval: 300; onTriggered: shellRoot.pairing.start() }
  Timer {
    id: shotTimer
    property string name: ""
    interval: 400
    onTriggered: frame.grabToImage(function(result) {
      result.saveToFile("$out/" + name + ".png")
      console.log("RENDER_SAVED " + name + " " + Math.round(shellRoot.card.width) + "x" + Math.round(shellRoot.card.height))
      shellRoot.steps[shellRoot.step].saved = true
    })
  }

  Component.onCompleted: Style.fontFamily = "$mono"
}
EOF

render() { # render CONFIG-DIR [env...]: run quickshell offscreen on it, appending to the log
  local config=$1
  shift
  env "$@" QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QT_QPA_PLATFORMTHEME='' QT_STYLE_OVERRIDE='' \
    timeout 90 quickshell -p "$config" --no-color >>"$work/log" 2>&1 </dev/null
}
render "$work/config"
status=$?

# The whole panel. Its layer-shell window can't exist offscreen, so a copy swaps it for a
# plain window, and Pairing.qml runs the fake-topic wrapper in place of /usr/bin/passkey-push;
# everything else is the panel as shipped. HOME is a temp one, with the theme and font
# settings linked in read-only.
mkdir -p "$work/home/.local/state" "$work/home/.config/omarchy" "$work/panel"
[[ ! -e $HOME/.local/state/omarchy ]] || ln -s "$HOME/.local/state/omarchy" "$work/home/.local/state/omarchy"
[[ ! -e $HOME/.config/fontconfig ]] || ln -s "$HOME/.config/fontconfig" "$work/home/.config/fontconfig"
for f in shell.toml language; do
  [[ ! -e $HOME/.config/omarchy/$f ]] || ln -s "$HOME/.config/omarchy/$f" "$work/home/.config/omarchy/$f"
done
cp "$root"/plugin/*.qml "$work/panel/"
sed -i "s|\"/usr/bin/passkey-push\", \"pair\", \"--events\"|\"$work/pair\"|" "$work/panel/Pairing.qml"
grep -qF "[\"$work/pair\"]" "$work/panel/Pairing.qml" || { echo "RENDER_ERROR couldn't point Pairing.qml at the fake"; exit 1; }
sed -i -e 's/^  OverlayWindow {/  FloatingWindow {\n    property bool shown\n    visible: shown\n    implicitWidth: 1280\n    implicitHeight: 800/' \
  -e '/WlrLayershell.namespace/d' "$work/panel/Panel.qml"
mkdir -p "$work/config-panel"
for item in "$work"/config/*; do
  [[ $(basename "$item") == "shell.qml" ]] || ln -s "$(readlink "$item")" "$work/config-panel/$(basename "$item")"
done
cat >"$work/config-panel/shell.qml" <<EOF
import QtQuick
import Quickshell
import qs.Commons

ShellRoot {
  id: shellRoot
  property var panel: null
  property var pairing: null
  property int tick: 0
  FloatingWindow {
    implicitWidth: 1280
    implicitHeight: 800
    Item { id: host; width: 1280; height: 800 }
  }
  QtObject {
    id: fakeShell
    function hide(id) { console.log("RENDER_HIDE " + id); if (shellRoot.panel) shellRoot.panel.close() }
  }
  Timer {
    interval: 500
    repeat: true
    running: true
    onTriggered: {
      shellRoot.tick++
      if (shellRoot.tick === 1) {
        var c = Qt.createComponent("file://$work/panel/Panel.qml")
        if (c.status !== Component.Ready) { console.log("RENDER_ERROR Panel.qml: " + c.errorString()); Qt.quit(); return }
        shellRoot.panel = c.createObject(null, { shell: fakeShell, manifest: { id: "alex.passkey-push" } })
        shellRoot.panel.open("{}")
      } else if (shellRoot.tick === 5) {
        // A window's own content item can't be grabbed, so move what the panel's window
        // shows into one of ours, at the same size, and grab that.
        var win = null
        shellRoot.panel.data.forEach(function(d) { if (d && d.contentItem) win = d })
        var items = win.contentItem.children.slice()
        items.forEach(function(item) { item.parent = host })
      } else if (shellRoot.tick === 6) {
        host.grabToImage(function(result) {
          result.saveToFile("$out/panel-open.png")
          console.log("RENDER_SAVED panel-open")
        })
      } else if (shellRoot.tick === 7) {
        // Choose Bark, as a click or the 1 key would: the device key field takes the keys.
        shellRoot.panel.data.forEach(function(d) { if (d && typeof d.choose === "function") shellRoot.pairing = d })
        console.log("RENDER_PANEL_PHASE " + shellRoot.pairing.phase)
        shellRoot.pairing.choose("bark")
      } else if (shellRoot.tick === 8) {
        // The card, wherever it is under host: the item with the device key field.
        var find = function(item) {
          if (item && item.keyText !== undefined) return item
          var kids = item ? item.children : []
          for (var i = 0; i < kids.length; i++) { var f = find(kids[i]); if (f) return f }
          return null
        }
        var panelCard = find(host)
        console.log("RENDER_PANEL_KEY_FOCUS " + (panelCard ? panelCard.keyHasFocus : "no-card"))
        host.grabToImage(function(result) {
          result.saveToFile("$out/panel-bark-key.png")
          console.log("RENDER_SAVED panel-bark-key")
        })
      } else if (shellRoot.tick === 9) {
        console.log("RENDER_PANEL_RUNNING " + shellRoot.panel.opened + " " + shellRoot.pairing.phase)
        shellRoot.panel.dismiss()
      } else if (shellRoot.tick === 11) {
        console.log("RENDER_PANEL_DONE")
        Qt.quit()
      }
    }
  }
  Component.onCompleted: Style.fontFamily = "$mono"
}
EOF
render "$work/config-panel" HOME="$work/home"
pgrep -f "$root/passkey-push pair --events" >/dev/null && echo "RENDER_ERROR the pairing script outlived the panel"
grep -E "RENDER_|WARN|ERROR|rror" "$work/log" | grep -v "^.*INFO" | sed "s|$work|<work>|g"
sleep 0.5
leftover=$(pgrep -f "curl -sN .*127.0.0.1:($port|$dead)/pk-pair-" || true)
[[ -z $leftover ]] || echo "RENDER_ERROR a pairing curl outlived the panel: $leftover"
leftover=$(pgrep -f "$root/passkey-push pair --events" || true)
[[ -z $leftover ]] || echo "RENDER_ERROR the pairing script outlived the panel: $leftover"
# The live Bark tap saved the settings to the temp env file and "restarted" the watcher.
saved=$work/home/.config/passkey-push/env
bark_ok=1
grep -qxF "BARK_KEY=$device_key" "$saved" 2>/dev/null || { echo "RENDER_ERROR the Bark tap didn't save BARK_KEY"; bark_ok=""; }
grep -qxF "BARK_SERVER=http://127.0.0.1:$bark_port" "$saved" 2>/dev/null || { echo "RENDER_ERROR the Bark tap didn't save BARK_SERVER"; bark_ok=""; }
grep -qE '^BARK_ENCRYPTION_KEY=[a-z2-9]{32}$' "$saved" 2>/dev/null || { echo "RENDER_ERROR the Bark tap didn't save BARK_ENCRYPTION_KEY"; bark_ok=""; }
grep -qF "systemctl --user restart passkey-push.service" "$work/systemctl" 2>/dev/null || { echo "RENDER_ERROR the Bark tap didn't restart the watcher"; bark_ok=""; }
python3 -c 'import json,sys
rows=[json.loads(l) for l in open(sys.argv[1])]
bad=[r for r in rows if r.get("problems")]
sys.exit(1 if bad or not rows else 0)' "$work/ntfy/pushes" || { echo "RENDER_ERROR a Bark push wasn't as it should be"; bark_ok=""; }
echo "quickshell exited $status; PNGs in $out"
grep -q RENDER_DONE "$work/log" && grep -q RENDER_PANEL_DONE "$work/log" && grep -q "RENDER_HIDE alex.passkey-push" "$work/log" &&
  grep -q "RENDER_KEY_SHOWN 32 AES256 CBC" "$work/log" && grep -q "RENDER_BACK_AFTER_CONNECTED connected" "$work/log" &&
  grep -q "RENDER_PANEL_RUNNING true bark-key" "$work/log" && grep -q "RENDER_PANEL_KEY_FOCUS true" "$work/log" &&
  ! grep -q RENDER_ERROR "$work/log" && [[ -z $leftover && -n $bark_ok ]]
