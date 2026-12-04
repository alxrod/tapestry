import QtQuick
import Quickshell
import Quickshell.Io

// The panel's line to `passkey-push pair --events`, which owns all the networking and
// the env file. The script prints one JSON state per line; commands go to its stdin, one
// per line: "send" (the ntfy test), "bark-key <key>", "bark-send" (the Bark test). The
// device key and the encryption key only ever travel over those pipes, never in argv.
// stop() ends it (and with it any wait for a tap).
QtObject {
  id: pairing

  property var command: ["/usr/bin/passkey-push", "pair", "--events"]

  // "starting" until the script says "ready", then "choose" (ntfy or Bark). After that:
  //   ntfy: idle, sending, waiting, connected, no-tap, error
  //   Bark: bark-key (typing the device key), checking, then idle (the encryption key
  //         is shown), sending, waiting, connected, no-tap, error
  // "broken" when the script ended or never started.
  property string phase: "starting"
  property string app: ""            // "ntfy" or "bark" once chosen
  property string topic: ""
  property string server: ""
  property bool barkSetUp: false     // the env file already has Bark settings
  property string barkUnavailable: "" // why Bark can't be used here (OpenSSL 3), or ""
  property string encryptionKey: ""  // to type into Bark's Encryption Settings
  property string algorithm: ""
  property string mode: ""
  property bool restarted: true      // after a Bark connect: the watcher was restarted
  property string message: ""
  readonly property bool busy: phase === "sending" || phase === "waiting" || phase === "checking"

  // Opening the panel again while it is open keeps the session it has.
  function start() {
    if (process.running) return
    phase = "starting"
    app = ""
    topic = ""
    server = ""
    barkSetUp = false
    barkUnavailable = ""
    encryptionKey = ""
    algorithm = ""
    mode = ""
    restarted = true
    message = ""
    process.running = true
  }

  function stop() {
    if (process.running) process.running = false
  }

  function choose(which) {
    if (!process.running || phase !== "choose") return
    if (which === "ntfy" && topic === "") return
    app = which
    message = ""
    phase = which === "bark" ? "bark-key" : "idle"
  }

  // One step back: from the encryption key to the device key, and from there (or from
  // ntfy) to the choice of app. Not while busy or once connected.
  function back() {
    if (busy || phase === "connected" || phase === "starting" || phase === "broken") return
    message = ""
    if (app === "bark" && phase !== "bark-key") {
      phase = "bark-key"
    } else {
      app = ""
      phase = "choose"
    }
  }

  function submitKey(text) {
    if (!process.running || phase !== "bark-key") return
    var key = String(text || "").replace(/[\r\n]/g, "").trim()
    if (key === "") {
      message = "Type your device key, or the whole URL from Bark."
      return
    }
    message = ""
    phase = "checking"
    process.write("bark-key " + key + "\n")
  }

  function send() {
    if (!process.running || busy) return
    if (phase !== "idle" && phase !== "no-tap" && phase !== "error") return
    phase = "sending"
    process.write(app === "bark" ? "bark-send\n" : "send\n")
  }

  function handleLine(line) {
    var event = null
    try { event = JSON.parse(line) } catch (e) { return }
    if (!event || typeof event.state !== "string") return
    switch (event.state) {
    case "ready":
      pairing.topic = String(event.topic || "")
      pairing.server = String(event.server || "")
      pairing.barkSetUp = event.bark === "set-up"
      pairing.barkUnavailable = String(event.barkUnavailable || "")
      pairing.phase = "choose"
      break
    case "bark-ready":
      pairing.encryptionKey = String(event.encryptionKey || "")
      pairing.algorithm = String(event.algorithm || "")
      pairing.mode = String(event.mode || "")
      pairing.message = ""
      pairing.phase = "idle"
      break
    case "invalid-key":
      pairing.message = String(event.message || "")
      pairing.phase = "bark-key"
      break
    case "connected":
      pairing.restarted = pairing.app !== "bark" || event.restarted === "1"
      pairing.phase = "connected"
      break
    case "sending":
    case "waiting":
    case "no-tap":
      pairing.phase = event.state
      break
    case "error":
      pairing.message = String(event.message || "")
      // Before "ready" there is nothing to retry.
      pairing.phase = pairing.phase === "starting" ? "broken" : "error"
      break
    }
  }

  property Process process: Process {
    command: pairing.command
    stdinEnabled: true
    stdout: SplitParser { onRead: function(line) { pairing.handleLine(line) } }
    onExited: function(exitCode) {
      if (pairing.phase === "broken") return
      pairing.phase = "broken"
      pairing.message = ""
    }
  }
}
