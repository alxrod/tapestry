// Omarchy's own dock, unchanged, except that it never shows on a tapestry: not even at the
// screen edge, where the pointer often goes while panning. Other workspaces keep the dock as the
// user set it, screen by screen. Installed by `tapestry enable`.
//
// On the glasses, a dock on the left or right edge stands in from it by the tapestry plugin's safe
// area ($XDG_RUNTIME_DIR/tapestry/safe-area.json, by screen name, logical px; all 0 elsewhere),
// clear of the black fade down the glasses' sides. A dock on the top or bottom edge is centered
// on it, far from the sides, and stays where it is.
//
// The dock already reads each workspace's mode (omarchy-hyprland-workspace-layout-current, which
// reports "tapestry") and is told to read them again by the layout commands. Each screen's window
// is mapped while it is `present`; on a tapestry it is not mapped at all.
import QtQuick
import Quickshell
import Quickshell.Hyprland
import Quickshell.Io
import "file:///usr/share/omarchy/shell/plugins/dock" as Omarchy

Omarchy.Dock {
  id: canvasDock

  property var safeAreas: ({})

  FileView {
    path: (Quickshell.env("XDG_RUNTIME_DIR") || "/nonexistent") + "/tapestry/safe-area.json"
    watchChanges: true
    printErrors: false
    onFileChanged: reload()
    onLoaded: { try { canvasDock.safeAreas = JSON.parse(text()) || {} } catch (e) { canvasDock.safeAreas = {} } }
    onLoadFailed: canvasDock.safeAreas = {}
  }

  // How far a dock window on `side` ("left" or "right") stands in from its screen's edge.
  function sideInset(window, side) {
    if (window.position !== side || !window.screen) return 0
    var safe = canvasDock.safeAreas[String(window.screen.name)]
    return safe ? Number(safe[side]) || 0 : 0
  }

  function isCanvas(workspaceId) {
    return canvasDock.modes[workspaceId] === "tapestry"
  }

  // Each screen's dock window: the instances of the dock's Variants whose delegates carry
  // `present` (the move preview's do not).
  function hideOnCanvas() {
    var objects = canvasDock.resources
    for (var i = 0; i < objects.length; i++) {
      var windows = objects[i] && objects[i].instances
      if (!windows) continue
      for (var j = 0; j < windows.length; j++) {
        var window = windows[j]
        if (!window || window.present === undefined || window.workspaceId === undefined) continue
        window.visible = Qt.binding(function(w) {
          return function() { return w.present && !canvasDock.isCanvas(w.workspaceId) }
        }(window))
        if (!window.margins) continue
        window.margins.left = Qt.binding(function(w) { return function() { return canvasDock.sideInset(w, "left") } }(window))
        window.margins.right = Qt.binding(function(w) { return function() { return canvasDock.sideInset(w, "right") } }(window))
      }
    }
  }

  // The dock reads the modes of the workspaces there are; one made since (an empty one switched
  // to) is read as it appears, so a new tapestry hides the dock without a refresh.
  function readNewModes() {
    var workspaces = Hyprland.workspaces.values
    for (var i = 0; i < workspaces.length; i++) canvasDock.readMode(workspaces[i].id)
  }

  Component.onCompleted: {
    var objects = canvasDock.resources
    for (var i = 0; i < objects.length; i++) {
      if (objects[i] && objects[i].instancesChanged) objects[i].instancesChanged.connect(canvasDock.hideOnCanvas)
    }
    hideOnCanvas()
  }

  Connections {
    target: Hyprland.workspaces
    function onValuesChanged() { canvasDock.readNewModes() }
  }
}
