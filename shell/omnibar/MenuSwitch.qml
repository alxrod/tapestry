import QtQuick
import Quickshell
import Quickshell.Hyprland
import "file:///usr/share/omarchy/shell/plugins/menu" as Stock

// The omarchy.menu clone: the omnibar on a canvas workspace, Omarchy's own menu anywhere else.
// The host only sets omarchyPath/shell/manifest, calls open(payload)/close() and methods by name,
// and reads opened, so both menus stay loaded (+3.6 MB) and each open picks one.
Item {
  id: sw
  property string omarchyPath: Quickshell.env("OMARCHY_PATH")
  property var shell: null
  property var manifest: null
  property var pending: []
  // True while a pick is pending too, so a second toggle in that window closes instead of opening twice.
  readonly property bool opened: stock.opened || omni.opened || pending.length > 0

  Stock.Menu { id: stock; omarchyPath: sw.omarchyPath; shell: sw.shell; manifest: sw.manifest }
  Omnibar { id: omni; omarchyPath: sw.omarchyPath; shell: sw.shell; manifest: sw.manifest }

  function layout() {
    var ws = Hyprland.focusedWorkspace
    return ws && ws.lastIpcObject ? String(ws.lastIpcObject.tiledLayout || "") : ""
  }
  // An open menu keeps the payload (pickers its rows open); otherwise the workspace decides.
  function deliver() {
    pick.stop()
    var queue = sw.pending; sw.pending = []
    for (var i = 0; i < queue.length; i++) {
      var target = stock.opened ? stock : omni.opened ? omni : sw.layout() === "canvas" ? omni : stock
      target.open(queue[i])
    }
  }
  // Hyprland sends no event when SUPER+L changes a layout, so every open refreshes the workspaces
  // and picks when the answer lands (under 1 ms; lastIpcObjectChanged fires on every refresh).
  // A Hyprland slower than 50 ms gets the cached layout.
  function open(payloadJson) {
    sw.pending = sw.pending.concat([payloadJson])
    if (pick.running) return
    pick.restart()
    Hyprland.refreshWorkspaces()
  }
  Connections {
    target: Hyprland.focusedWorkspace
    function onLastIpcObjectChanged() { if (pick.running) sw.deliver() }
  }
  Timer { id: pick; interval: 50; onTriggered: sw.deliver() }
  function close() { sw.pending = []; pick.stop(); stock.close(); omni.close() }
  function refresh() { stock.refresh(); return omni.refresh() }
  function ping() { return "ok" }
}
