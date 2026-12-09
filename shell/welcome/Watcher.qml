import QtQuick
import Quickshell.Io
import Quickshell.Hyprland

// The welcome plugin's service: notices the focused workspace becoming empty (switching to an
// empty one, or its last window closing or moving away) and runs `tapestry welcome --auto`, which
// decides the rest: whether it's a tapestry (from the saved layout; Hyprland's tiledLayout lags a
// change and keeps the tiled layout under floating), first time, "Don't show again". The welcome
// window and the tour's practice windows closing never count, so the window can't reopen itself.
// As the shell starts it also runs `tapestry welcome --login`, which opens the window once per
// Hyprland session (a login), windows or not; the first sighting of a workspace below counts for
// nothing, so without it a login onto an empty tapestry would never open it.
Item {
  id: watcher
  property var shell: null
  property var manifest: null

  // Our own windows, by address, learnt from their titles (openwindow, windowtitlev2).
  property var own: ({})
  // Per monitor, the workspace last seen focused there and whether it was empty.
  // Focus follows the pointer, so crossing to another monitor changes the focused workspace
  // without anything emptying: each monitor is compared with itself only.
  property var seen: ({})
  // When one of our own windows last closed (ms). A tapestry that empties within moments of it
  // emptied because of it. A time, not a flag, so a workspace refresh that lands between the
  // close and its effect can't use the skip up.
  property real ownClosedAt: 0

  function addr(a) { return String(a || "").toLowerCase().replace(/^0x/, "") }

  function noteTitle(address, title) {
    if (!/^(Welcome to Tapestry|Tapestry practice \d)$/.test(title)) return
    var a = watcher.addr(address)
    if (watcher.own[a]) return
    var mine = Object.assign({}, watcher.own)
    mine[a] = true
    watcher.own = mine
  }

  Connections {
    target: Hyprland
    // A workspace whose last refresh changed nothing gives no lastIpcObjectChanged below.
    function onFocusedWorkspaceChanged() { watcher.check() }
    function onRawEvent(event) {
      var name = event.name
      if (name === "openwindow") {
        var f = String(event.data).split(",")
        watcher.noteTitle(f[0], f.slice(3).join(","))
        look.restart()
      } else if (name === "windowtitlev2") {
        // In case a title arrives only after the window opened.
        var t = String(event.data).split(",")
        watcher.noteTitle(t[0], t.slice(1).join(","))
      } else if (name === "closewindow") {
        var a = watcher.addr(event.data)
        if (watcher.own[a]) {
          var rest = Object.assign({}, watcher.own)
          delete rest[a]
          watcher.own = rest
          watcher.ownClosedAt = Date.now()
        }
        look.restart()
      } else if (name === "workspacev2" || name === "focusedmonv2" || name === "movewindowv2") {
        look.restart()
      }
    }
  }

  // A close comes with a focus change, and a switch with several events: look once they settle.
  Timer { id: look; interval: 150; onTriggered: Hyprland.refreshWorkspaces() }

  Connections {
    target: Hyprland.focusedWorkspace
    function onLastIpcObjectChanged() { watcher.check() }
  }

  function check() {
    var ws = Hyprland.focusedWorkspace
    var o = ws ? ws.lastIpcObject : null
    if (!o || o.id === undefined) return
    var empty = Number(o.windows) === 0
    var key = String(o.monitor || "")
    // The first sighting of a monitor only records it, so a shell start or reload doesn't count.
    var prev = watcher.seen[key]
    var became = empty && !!prev && (!prev.empty || prev.id !== o.id)
    var skip = Date.now() - watcher.ownClosedAt < 1500
    var next = Object.assign({}, watcher.seen)
    next[key] = { id: o.id, empty: empty }
    watcher.seen = next
    if (became && !skip && !opener.running) opener.running = true
  }

  Process { id: opener; command: ["tapestry", "welcome", "--auto"] }

  // At login the shell may start before it can open its own panels: try for a while. Once it
  // opened (or a shell restart in the same session found it had), `--login` exits 0.
  property int loginTries: 0
  Component.onCompleted: loginTimer.start()
  Timer {
    id: loginTimer
    interval: 2000
    onTriggered: { if (!login.running) login.running = true }
  }
  Process {
    id: login
    command: ["tapestry", "welcome", "--login"]
    onExited: function(code) {
      watcher.loginTries += 1
      if (code !== 0 && watcher.loginTries < 10) loginTimer.restart()
    }
  }
}
