import QtQuick
import Quickshell
import qs.Ui

// One end of the bar's island on XREAL glasses. `omarchy-canvas bar glasses` puts one at each
// outer end of the widgets it gathers beside the clock ({ "edge": "start" } and { "edge": "end" }),
// and the canvas plugin fills the bar beyond them with the ground's color. Each is a little blank
// space, the island's padding, that tells the plugin where its outer edge is on its screen.
BarWidget {
  id: root
  moduleName: "omarchy-canvas.island"

  readonly property string edge: settings && settings.edge === "end" ? "end" : "start"
  readonly property int span: settings && settings.size !== undefined ? Number(settings.size) : 14

  implicitWidth: vertical ? barSize : span
  implicitHeight: vertical ? span : barSize

  // What the plugin was last told, so only a move is sent.
  property string sentScreen: ""
  property int sentX: -1

  function screenName() {
    var window = root.QsWindow.window
    return window && window.screen ? String(window.screen.name || "") : ""
  }

  function send(screen, value) {
    Quickshell.execDetached(["env", "-u", "MALLOC_CONF", "hyprctl", "canvas-island", screen, root.edge, value])
  }

  function forget() {
    if (root.sentScreen === "") return
    send(root.sentScreen, "none")
    root.sentScreen = ""
    root.sentX = -1
  }

  function report() {
    var screen = screenName()
    if (screen === "" || root.vertical || !root.visible || root.width <= 0) {
      forget()
      return
    }
    var point = root.mapToItem(null, 0, 0)
    var x = Math.round(root.edge === "start" ? point.x : point.x + root.width)
    if (screen === root.sentScreen && x === root.sentX) return
    if (root.sentScreen !== "" && root.sentScreen !== screen) forget()
    root.sentScreen = screen
    root.sentX = x
    send(screen, String(x))
  }

  // The group grows and shrinks with the clock, the tray and the workspaces, and nothing signals
  // that it moved: look twice a second. Only a change runs hyprctl.
  Timer {
    interval: 500
    running: true
    repeat: true
    triggeredOnStart: true
    onTriggered: root.report()
  }

  Component.onDestruction: forget()
}
