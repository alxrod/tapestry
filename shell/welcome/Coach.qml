import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Wayland
import Quickshell.Hyprland
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// The tour's coach: a transparent overlay on the tour's monitor with a card at the bottom (the
// step, a hint after a wrong try, Skip and Exit) and a numbered outline on each practice window
// or Map card the step points at. Only the card takes input; every other click and swipe goes to
// the Map or the windows, and it never takes the keyboard, so Shift reaches the Map.
PanelWindow {
  id: coach
  // Whether the coach is showing. Drive this instead of visible: a remap hides it for a turn.
  property bool shown: false
  property bool remapping: false
  property bool closeRecoveryAttempted: false
  property var step: null          // tour.js STEPS entry
  property string hint: ""
  property var practice: ({})      // n -> address (lower-case hex, no 0x)
  property string monitorName: ""  // the monitor the tour started on
  property int workspace: 0        // the tour's workspace id
  property var rects: ({})         // n -> {x, y, w, h} on this monitor, or absent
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

  function addr(a) { return String(a || "").toLowerCase().replace(/^0x/, "") }

  function monitor() {
    var monitors = Hyprland.monitors.values
    for (var i = 0; i < monitors.length; i++)
      if (monitors[i].name === coach.screenName) return monitors[i]
    return null
  }

  // Where the practice windows are: Map cards while the Map is open on this monitor, else their
  // window geometry.
  function locate() { if (!cards.running) cards.running = true }

  Process {
    id: cards
    command: ["hyprctl", "tapestry-cards"]
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: {
        var j = null
        try { j = JSON.parse(text) } catch (e) { j = null }
        if (j && j.map_open && j.monitor === coach.screenName && Array.isArray(j.cards)) {
          var r = {}
          for (var n in coach.practice)
            for (var i = 0; i < j.cards.length; i++)
              if (coach.addr(j.cards[i].address) === coach.practice[n]) r[n] = j.cards[i]
          coach.rects = r
        } else if (!clients.running) {
          clients.running = true
        }
      }
    }
  }

  Process {
    id: clients
    command: ["hyprctl", "clients", "-j"]
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: {
        var list = []
        try { list = JSON.parse(text) } catch (e) { list = [] }
        var mon = coach.monitor()
        var ox = mon ? Number(mon.x) : 0, oy = mon ? Number(mon.y) : 0
        var r = {}
        for (var n in coach.practice)
          for (var i = 0; i < list.length; i++) {
            var c = list[i]
            if (coach.addr(c.address) !== coach.practice[n] || c.hidden) continue
            if (coach.workspace && (!c.workspace || c.workspace.id !== coach.workspace)) continue
            r[n] = { x: c.at[0] - ox, y: c.at[1] - oy, w: c.size[0], h: c.size[1] }
          }
        coach.rects = r
      }
    }
  }

  // Outlines on the windows or cards this step points at.
  Repeater {
    model: coach.step && coach.step.target ? coach.step.target : []
    delegate: Rectangle {
      id: outline
      required property var modelData
      readonly property var r: coach.rects[outline.modelData]
      visible: !!outline.r
      x: outline.r ? outline.r.x - 4 : 0
      y: outline.r ? outline.r.y - 4 : 0
      width: outline.r ? outline.r.w + 8 : 0
      height: outline.r ? outline.r.h + 8 : 0
      color: "transparent"
      radius: Style.cornerRadius + 4
      border.color: Commons.Color.accent
      border.width: 3
      Rectangle {
        x: 12; y: 12
        width: 44; height: 44; radius: 22
        color: Commons.Color.accent
        Text {
          anchors.centerIn: parent
          text: String(outline.modelData)
          color: Commons.Color.background
          font.family: Style.font.family
          font.pixelSize: Style.font.display
          font.bold: true
        }
      }
    }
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
          visible: !(coach.step && coach.step.id === "done")
          text: "Exit tour"
          onClicked: coach.exit()
        }
      }
    }
  }
}
