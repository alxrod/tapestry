import QtQuick
import Quickshell
import Quickshell.Hyprland
import "file:///usr/share/omarchy/shell/plugins/menu" as Stock

// Prototype of the register's R12 switch: the omarchy.menu clone that opens the omnibar on a
// canvas workspace and Omarchy's own menu anywhere else.
Item {
  id: sw
  property string omarchyPath: Quickshell.env("OMARCHY_PATH")
  property var shell: null
  property var manifest: null
  property string forceLayout: ""            // spike only
  readonly property bool opened: stock.opened || omni.opened
  property var pending: []
  property real askedAt: 0
  property real lastPickMs: -1

  Stock.Menu { id: stock; omarchyPath: sw.omarchyPath; shell: sw.shell; manifest: sw.manifest }
  Omnibar { id: omni; omarchyPath: sw.omarchyPath; shell: sw.shell; manifest: sw.manifest }

  function layout() {
    if (sw.forceLayout) return sw.forceLayout
    var ws = Hyprland.focusedWorkspace
    return ws && ws.lastIpcObject ? String(ws.lastIpcObject.tiledLayout || "") : ""
  }
  function deliver() {
    pick.stop()
    var queue = sw.pending; sw.pending = []
    for (var i = 0; i < queue.length; i++) {
      var target = stock.opened ? stock : omni.opened ? omni : sw.layout() === "canvas" ? omni : stock
      target.open(queue[i])
    }
    sw.lastPickMs = Date.now() - sw.askedAt
  }
  // Freshest layout: ask Hyprland once per open, open when it answers (about 1 ms) or after 50 ms.
  function open(payloadJson) {
    sw.pending = sw.pending.concat([payloadJson])
    if (pick.running) return
    sw.askedAt = Date.now()
    pick.restart()
    Hyprland.refreshWorkspaces()
  }
  Connections {
    target: Hyprland.focusedWorkspace
    function onLastIpcObjectChanged() { if (pick.running) sw.deliver() }
  }
  Timer { id: pick; interval: 50; onTriggered: sw.deliver() }
  function close() { pending = []; pick.stop(); stock.close(); omni.close() }
  function refresh() { stock.refresh(); return omni.refresh() }
  function ping() { return "ok" }
}
