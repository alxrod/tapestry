import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Wayland
import Quickshell.Hyprland
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// The tour's coach: a transparent overlay on the tour's monitor with a card at the bottom (the
// step, a hint after a wrong try, Skip and Exit). Only the card takes input; every other click
// and swipe goes to the Map or the windows, and it never takes the keyboard, so SUPER reaches the
// Map. The numbered outlines on the practice windows the step points at are the tapestry
// plugin's: the coach only says which windows and what label (`hyprctl tapestry-tour-highlight`),
// and the plugin draws them in its render pass where the window or its Map card is on each
// frame, so they keep up with every pan, drag and swipe.
PanelWindow {
  id: coach
  // Whether the coach is showing. Drive this instead of visible: a remap hides it for a turn.
  property bool shown: false
  property bool remapping: false
  property bool closeRecoveryAttempted: false
  property var step: null          // tour.js STEPS entry
  property bool last: false        // the last step: its button ends the tour
  property string hint: ""
  property var practice: ({})      // n -> address (lower-case hex, no 0x)
  property string monitorName: ""  // the monitor the tour started on
  property int workspace: 0        // the tour's workspace id
  // What the plugin outlines: "ADDR=LABEL;..." (tour.js highlights), "" for nothing.
  property string highlight: ""
  signal next()
  signal exit()

  // The tour's monitor, not the focused one: focus follows the pointer between monitors, and the
  // coach shouldn't follow it away from the practice windows. If that monitor is gone, the
  // focused one.
  readonly property string screenName: {
    var screens = Quickshell.screens
    for (var i = 0; i < screens.length; i++)
      if (screens[i].name === coach.monitorName) return coach.monitorName
    return Hyprland.focusedMonitor ? Hyprland.focusedMonitor.name : ""
  }
  screen: {
    var screens = Quickshell.screens
    for (var i = 0; i < screens.length; i++)
      if (screens[i].name === coach.screenName) return screens[i]
    return screens.length > 0 ? screens[0] : null
  }
  visible: coach.shown && !coach.remapping && Quickshell.screens.length > 0

  // The compositor closes a layer surface whose monitor goes away. Map it again once, on the
  // next turn, so it lands on a live monitor (as Omarchy's Ui/OverlayWindow.qml does).
  function remap() {
    coach.remapping = true
    Qt.callLater(function() { if (coach) coach.remapping = false })
  }
  onClosed: {
    if (coach.shown && !coach.remapping && !coach.closeRecoveryAttempted) {
      coach.closeRecoveryAttempted = true
      coach.remap()
    }
  }
  onShownChanged: {
    coach.remapping = false
    coach.closeRecoveryAttempted = false
    coach.sendHighlight()
  }
  Connections {
    target: Quickshell
    function onScreensChanged() {
      coach.closeRecoveryAttempted = false
      if (coach.shown && !coach.remapping && !coach.visible) coach.remap()
    }
  }
  anchors { top: true; bottom: true; left: true; right: true }
  color: "transparent"
  exclusionMode: ExclusionMode.Ignore
  WlrLayershell.layer: WlrLayer.Overlay
  WlrLayershell.keyboardFocus: WlrKeyboardFocus.None
  WlrLayershell.namespace: "tapestry-welcome-coach"
  mask: Region { item: card }

  // Tell the plugin, one command at a time; the latest set wins.
  property string sentHighlight: ""
  function sendHighlight() {
    var want = coach.shown ? coach.highlight : ""
    if (outliner.running || want === coach.sentHighlight) return
    coach.sentHighlight = want
    outliner.command = ["hyprctl", "tapestry-tour-highlight", want === "" ? "clear" : want]
    outliner.running = true
  }
  onHighlightChanged: coach.sendHighlight()
  Component.onDestruction: Quickshell.execDetached(["hyprctl", "tapestry-tour-highlight", "clear"])
  Process {
    id: outliner
    onExited: coach.sendHighlight()
  }

  BorderSurface {
    id: card
    anchors.horizontalCenter: parent.horizontalCenter
    anchors.bottom: parent.bottom
    anchors.bottomMargin: 96
    width: Math.min(parent.width - 64, 720)
    height: content.implicitHeight + Style.spacing.xxl * 2
    radius: Style.cornerRadius
    color: Commons.Color.popups.background
    borderSpec: Border.surfaceSpec("popups", "border", Commons.Color.popups.border, Math.max(1, Style.space(2)))

    Column {
      id: content
      anchors.fill: parent
      anchors.margins: Style.spacing.xxl
      spacing: Style.spacing.lg
      Text {
        width: parent.width
        text: coach.step ? coach.step.text : ""
        color: Commons.Color.popups.text
        font.family: Style.font.family
        font.pixelSize: Style.font.heading
        wrapMode: Text.Wrap
      }
      Text {
        width: parent.width
        visible: text !== ""
        text: coach.hint !== "" ? coach.hint : (coach.step ? coach.step.alt : "")
        color: coach.hint !== "" ? Commons.Color.warning : Commons.Color.muted
        font.family: Style.font.family
        font.pixelSize: Style.font.body
        wrapMode: Text.Wrap
      }
      Row {
        spacing: Style.spacing.lg
        Button {
          bordered: true
          text: coach.step && coach.step.button ? coach.step.button : "Skip"
          onClicked: coach.next()
        }
        Button {
          visible: !coach.last
          text: "Exit tour"
          onClicked: coach.exit()
        }
      }
    }
  }
}
