import QtQuick
import Quickshell.Io
import Quickshell.Hyprland

// The welcome plugin's service: notices a tapestry becoming empty (switching to an empty one, or
// its last window closing or moving away) and runs `tapestry welcome --auto`, which decides
// (first time, "Don't show again"). The welcome window and the tour's practice windows closing
// never count, so the window can't reopen itself.
Item {
  id: watcher
  property var shell: null
  property var manifest: null

  // Our own windows, by address, learnt from openwindow events.
  property var own: ({})
  property bool wasEmpty: false
  property var lastWorkspace: null
  // When one of our own windows last closed (ms). A tapestry that empties within moments of it
  // emptied because of it. A time, not a flag, so a workspace refresh that lands between the
  // close and its effect can't use the skip up.
  property real ownClosedAt: 0

  function addr(a) { return String(a || "").toLowerCase().replace(/^0x/, "") }

  Connections {
    target: Hyprland
    function onRawEvent(event) {
      var name = event.name
      if (name === "openwindow") {
        var f = String(event.data).split(",")
        var title = f.slice(3).join(",")
        if (/^(Welcome to Tapestry|Tapestry practice \d)$/.test(title)) {
          var mine = Object.assign({}, watcher.own)
          mine[watcher.addr(f[0])] = true
          watcher.own = mine
        }
        look.restart()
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
    var empty = String(o.tiledLayout || "") === "tapestry" && Number(o.windows) === 0
    var became = empty && (!watcher.wasEmpty || o.id !== watcher.lastWorkspace)
    var skip = Date.now() - watcher.ownClosedAt < 1500
    watcher.wasEmpty = empty
    watcher.lastWorkspace = o.id
    if (became && !skip && !opener.running) opener.running = true
  }

  Process { id: opener; command: ["tapestry", "welcome", "--auto"] }
}
