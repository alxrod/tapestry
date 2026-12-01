// Omarchy's own dock, unchanged, except that it never shows on a canvas workspace: not even at the
// screen edge, where the pointer often goes while panning. Other workspaces keep the dock as the
// user set it, screen by screen. Installed by `omarchy-canvas enable`.
//
// The dock already reads each workspace's mode (omarchy-hyprland-workspace-layout-current, which
// reports "canvas") and is told to read them again by the layout commands. Each screen's window
// is mapped while it is `present`; on a canvas workspace it is not mapped at all.
import QtQuick
import Quickshell
import Quickshell.Hyprland
import "file:///usr/share/omarchy/shell/plugins/dock" as Omarchy

Omarchy.Dock {
  id: canvasDock

  function isCanvas(workspaceId) {
    return canvasDock.modes[workspaceId] === "canvas"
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
      }
    }
  }

  // The dock reads the modes of the workspaces there are; one made since (an empty one switched
  // to) is read as it appears, so a new canvas workspace hides the dock without a refresh.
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
