import QtQuick
import QtQuick.Layouts
import Quickshell
import Quickshell.Io
import Quickshell.Hyprland
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "tour.js" as TourLogic

// The welcome window: the setup checklist, "Don't show again", and the guided tour (Coach.qml
// over three Practice.qml windows). A real window, so it sits on the tapestry with the user's
// windows and has a Map card. `tapestry welcome` summons it (again while it's open: that only
// reads the checklist again); closing it hides the panel, which ends a running tour.
Item {
  id: root
  property var shell: null
  property var manifest: null
  property var service: null
  property bool opened: false
  property bool closingFromHost: false

  property var tour: null           // tour.js state while touring
  property var practice: ({})       // n -> address, from openwindow events
  // The practice windows to show, one key per window: "N", or "N#k" for the k-th replacement of
  // a window closed mid-tour (a new key makes Variants open a new window).
  property var practiceKeys: []
  property int replaced: 0
  property string tourMonitor: ""
  property int tourWorkspace: 0
  readonly property bool touring: root.tour !== null

  function pluginId() { return (root.manifest && root.manifest.id) || "tapestry.welcome" }

  function open(payloadJson) {
    root.closingFromHost = false
    root.opened = true
    checklist.reload()
  }
  function close() {
    root.closingFromHost = true
    root.stopTour()
    root.opened = false
  }

  function startTour() {
    if (root.touring) return
    root.practice = ({})
    root.tourMonitor = Hyprland.focusedMonitor ? Hyprland.focusedMonitor.name : ""
    root.tourWorkspace = Hyprland.focusedWorkspace ? Number(Hyprland.focusedWorkspace.id) : 0
    coach.rects = ({})
    root.tour = TourLogic.start({}, checklist.mapAvailable, root.tourWorkspace)
    root.practiceKeys = ["1", "2", "3"]
  }
  function stopTour() {
    root.tour = null
    root.practiceKeys = []
    root.practice = ({})
    coach.rects = ({})
  }
  function endTour() {
    root.stopTour()
    checklist.reload()
  }

  function feed(ev) {
    if (!root.tour) return
    root.tour = TourLogic.advance(root.tour, ev)
    coach.locate()
    settle.restart()
  }

  // A practice window closed by hand mid-tour: open a new one in its place. Later, not inside
  // the closing window's own signal, since replacing its key destroys it.
  function practiceClosed(key) {
    Qt.callLater(function() {
      if (!root.touring) return
      var i = root.practiceKeys.indexOf(key)
      if (i === -1) return
      var keys = root.practiceKeys.slice()
      root.replaced += 1
      keys[i] = key.split("#")[0] + "#" + root.replaced
      root.practiceKeys = keys
    })
  }

  // Positions move while the Map animates: look again once it has settled.
  Timer { id: settle; interval: 450; onTriggered: if (root.touring) coach.locate() }

  // The tour moves on plugin events only (tapestry>>...). Focus events don't count: the pointer
  // passing over a window fires them too.
  Connections {
    target: Hyprland
    function onRawEvent(event) {
      if (!root.touring) return
      var name = event.name, data = String(event.data)
      if (name === "tapestry") {
        root.feed(TourLogic.parseTapestry(data))
      } else if (name === "openwindow") {
        var f = data.split(",")
        var m = /^Tapestry practice (\d)$/.exec(f.slice(3).join(","))
        if (m) {
          var p = Object.assign({}, root.practice)
          p[m[1]] = TourLogic.addr(f[0])
          root.practice = p
          var t = JSON.parse(JSON.stringify(root.tour))
          t.practice = p
          root.tour = t
        }
        coach.locate()
        settle.restart()
      } else if (name === "closewindow" || name === "movewindowv2" || name === "workspacev2") {
        coach.locate()
        settle.restart()
      }
    }
  }

  // The tour's practice windows, numbered 1 to 3, while touring.
  Variants {
    model: root.practiceKeys
    delegate: Practice {
      required property var modelData
      number: parseInt(String(modelData).split("#")[0])
      onClosedByUser: root.practiceClosed(String(modelData))
    }
  }

  Coach {
    id: coach
    visible: root.touring
    step: root.tour ? TourLogic.current(root.tour) : null
    hint: root.tour ? root.tour.hint : ""
    practice: root.practice
    monitorName: root.tourMonitor
    workspace: root.tourWorkspace
    onNext: {
      if (!root.tour) return
      if (TourLogic.current(root.tour).id === "done") { root.endTour(); return }
      root.tour = TourLogic.next(root.tour)
      coach.locate()
    }
    onExit: root.endTour()
  }

  FloatingWindow {
    id: window
    visible: root.opened
    title: "Welcome to Tapestry"
    color: Commons.Color.background
    implicitWidth: 560
    implicitHeight: 640

    onVisibleChanged: {
      if (!visible && !root.closingFromHost && root.shell && typeof root.shell.hide === "function")
        root.shell.hide(root.pluginId())
    }

    Flickable {
      id: flick
      anchors.fill: parent
      anchors.margins: Style.spacing.xxl * 2
      contentWidth: width
      contentHeight: page.implicitHeight
      clip: true

      ColumnLayout {
        id: page
        width: flick.width
        spacing: Style.spacing.xxl

        Text {
          Layout.fillWidth: true
          text: "Welcome to Tapestry"
          color: Commons.Color.foreground
          font.family: Style.font.family
          font.pixelSize: Style.font.display
          font.bold: true
        }
        Text {
          Layout.fillWidth: true
          text: "Every window on this workspace lives on one canvas. The Map (SUPER+E) shows them all; pick some and they come back as a row you scroll sideways."
          color: Commons.Color.muted
          font.family: Style.font.family
          font.pixelSize: Style.font.body
          wrapMode: Text.Wrap
        }

        RowLayout {
          Layout.fillWidth: true
          spacing: Style.spacing.lg
          Button {
            bordered: true
            enabled: !root.touring && checklist.pluginOn
            opacity: enabled ? 1 : 0.5
            text: root.touring ? "Tour running…" : "Take the tour"
            onClicked: root.startTour()
          }
          Text {
            Layout.fillWidth: true
            visible: !checklist.pluginOn
            text: "Turn Tapestry on below to take the tour."
            color: Commons.Color.muted
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            wrapMode: Text.Wrap
          }
          Text {
            Layout.fillWidth: true
            visible: checklist.pluginOn && !checklist.mapAvailable
            text: "The Map is off on this machine, so the tour shows only the row."
            color: Commons.Color.muted
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            wrapMode: Text.Wrap
          }
        }

        Text {
          text: "Setup"
          color: Commons.Color.foreground
          font.family: Style.font.family
          font.pixelSize: Style.font.title
          font.bold: true
        }

        Checklist {
          id: checklist
          Layout.fillWidth: true
        }

        RowLayout {
          Layout.fillWidth: true
          spacing: Style.spacing.xl
          Button {
            text: "Re-check"
            onClicked: checklist.reload()
          }
          Item { Layout.fillWidth: true }
          // "Don't show again": opens on an empty tapestry only while unchecked.
          Rectangle {
            id: box
            implicitWidth: 18
            implicitHeight: 18
            radius: 3
            color: "transparent"
            border.color: Commons.Color.foreground
            border.width: 1
            Text {
              anchors.centerIn: parent
              visible: !checklist.showWhenEmpty
              text: "✓"
              color: Commons.Color.accent
              font.pixelSize: 14
            }
            MouseArea {
              anchors.fill: parent
              cursorShape: Qt.PointingHandCursor
              onClicked: dontShow.toggle()
            }
          }
          Text {
            text: "Don't show again"
            color: Commons.Color.foreground
            font.family: Style.font.family
            font.pixelSize: Style.font.body
            MouseArea {
              anchors.fill: parent
              cursorShape: Qt.PointingHandCursor
              onClicked: dontShow.toggle()
            }
          }
        }
      }
    }
  }

  Process {
    id: dontShow
    function toggle() {
      if (dontShow.running) return
      dontShow.command = ["tapestry", "welcome", checklist.showWhenEmpty ? "off" : "on"]
      dontShow.running = true
    }
    onExited: checklist.reload()
  }
}
