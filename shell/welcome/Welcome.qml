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
  // The window's close was passed to the shell once already (closed and visible both report it).
  property bool hideSent: false
  // False once this panel is being unloaded: deferred work checks it first.
  property bool alive: true
  Component.onDestruction: root.alive = false

  property var tour: null           // tour.js state while touring
  property var practice: ({})       // n -> address, from openwindow events
  // The practice windows to show, one key per window: "N", or "N#k" for the k-th replacement of
  // a window closed mid-tour (a new key makes Variants open a new window).
  property var practiceKeys: []
  property int replaced: 0
  property string tourMonitor: ""
  property int tourWorkspace: 0
  readonly property bool touring: root.tour !== null

  // The tapestry plugin's safe area per screen ({ left, top, right, bottom }, logical px; all 0
  // off the glasses), which the window keeps inside.
  property var safeAreas: ({})
  FileView {
    path: (Quickshell.env("XDG_RUNTIME_DIR") || "/nonexistent") + "/tapestry/safe-area.json"
    watchChanges: true
    printErrors: false
    onFileChanged: reload()
    onLoaded: { try { root.safeAreas = JSON.parse(text()) || {} } catch (e) { root.safeAreas = {} } }
    onLoadFailed: root.safeAreas = {}
  }

  function pluginId() { return (root.manifest && root.manifest.id) || "tapestry.welcome" }

  function open(payloadJson) {
    root.closingFromHost = false
    root.hideSent = false
    root.opened = true
    checklist.reload()
    if (!checklist.loaded) loadWait.restart()
  }
  // Shown anyway if the checklist's first read takes longer than this.
  property bool loadWaited: false
  Timer { id: loadWait; interval: 4000; onTriggered: root.loadWaited = true }
  function close() {
    root.closingFromHost = true
    root.stopTour()
    root.opened = false
  }

  function startTour() {
    if (root.touring || !checklist.tapestryHere) return
    root.practice = ({})
    root.tourMonitor = Hyprland.focusedMonitor ? Hyprland.focusedMonitor.name : ""
    root.tourWorkspace = Hyprland.focusedWorkspace ? Number(Hyprland.focusedWorkspace.id) : 0
    root.tour = TourLogic.start({}, checklist.mapAvailable, root.tourWorkspace)
    // The tour starts in the Map, and the practice windows appear in it as cards: the Map opens
    // first, and the plugin is asked to bring each practice window straight to it (Map-only), so
    // none shows in focus mode first. Without the Map they simply tile.
    if (checklist.mapAvailable) root.arrive(["1", "2", "3"], true)
    else root.practiceKeys = ["1", "2", "3"]
  }

  // Ask the plugin for these practice windows to open Map-only (`hyprctl tapestry-map arrive`),
  // opening the Map first when `openMap`, then open them.
  property var arriving: []
  function arrive(keys, openMap) {
    var cmd = ""
    for (var i = 0; i < keys.length; i++)
      cmd += "hyprctl tapestry-map arrive 'Tapestry practice " + parseInt(String(keys[i]).split("#")[0]) + "' >/dev/null; "
    if (openMap) cmd += "hyprctl tapestry-map open >/dev/null; "
    root.arriving = keys
    arriver.command = ["sh", "-c", cmd]
    arriver.running = true
  }
  Process {
    id: arriver
    onExited: {
      if (!root.touring) return
      // Each key not shown yet is added (a replacement keeps the others' keys as they are).
      var keys = root.practiceKeys.slice()
      for (var i = 0; i < root.arriving.length; i++) {
        var k = root.arriving[i]
        var n = String(k).split("#")[0]
        var at = -1
        for (var j = 0; j < keys.length; j++) if (String(keys[j]).split("#")[0] === n) at = j
        if (at === -1) keys.push(k); else keys[at] = k
      }
      root.arriving = []
      root.practiceKeys = keys
    }
  }
  function stopTour() {
    root.tour = null
    root.practiceKeys = []
    root.practice = ({})
  }
  function endTour() {
    root.stopTour()
    checklist.reload()
    // The tour's picks left this window Map-only: once the practice windows are gone, bring it back
    // into focus mode (`tapestry welcome --focus` focuses it, which does that).
    refocus.restart()
  }
  Timer {
    id: refocus
    interval: 400
    onTriggered: if (root.opened) Quickshell.execDetached(["tapestry", "welcome", "--focus"])
  }

  // The user closed the window: hide the panel, once.
  function windowGone() {
    if (root.closingFromHost || root.hideSent) return
    if (!root.shell || typeof root.shell.hide !== "function") return
    root.hideSent = true
    root.shell.hide(root.pluginId())
  }

  // A practice window's address, from its title.
  function notePractice(address, title) {
    var m = /^Tapestry practice (\d)$/.exec(title)
    if (!m || !root.tour) return
    var a = TourLogic.addr(address)
    if (root.practice[m[1]] === a) return
    var p = Object.assign({}, root.practice)
    p[m[1]] = a
    root.practice = p
    var t = JSON.parse(JSON.stringify(root.tour))
    t.practice = p
    root.tour = t
  }

  function feed(ev) {
    if (!root.tour) return
    root.tour = TourLogic.advance(root.tour, ev)
  }

  // A practice window closed by hand mid-tour: open a new one in its place. Later, not inside
  // the closing window's own signal, since replacing its key destroys it.
  function practiceClosed(key) {
    Qt.callLater(function() {
      // The panel may have been unloaded meanwhile (its object gone, or going).
      if (typeof root === "undefined" || !root || !root.alive || !root.touring) return
      var i = root.practiceKeys.indexOf(key)
      if (i === -1) return
      root.replaced += 1
      var fresh = key.split("#")[0] + "#" + root.replaced
      // In a Map step the replacement arrives in the Map as a card too.
      if (TourLogic.current(root.tour).map && !root.tour.skipMap) {
        var left = root.practiceKeys.slice()
        left.splice(i, 1)
        root.practiceKeys = left
        root.arrive([fresh], false)
        return
      }
      var keys = root.practiceKeys.slice()
      keys[i] = fresh
      root.practiceKeys = keys
    })
  }

  // Whether the focused workspace is a tapestry, asked again when it changes while the window is
  // open (Hyprland's own tiledLayout lags a change and keeps it under floating).
  Timer { id: rehere; interval: 300; onTriggered: if (root.opened) checklist.reload() }
  Connections {
    target: Hyprland
    function onRawEvent(event) {
      if (root.opened && (event.name === "workspacev2" || event.name === "focusedmonv2")) rehere.restart()
    }
  }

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
        root.notePractice(f[0], f.slice(3).join(","))
      } else if (name === "windowtitlev2") {
        // In case a title arrives only after the window opened.
        var w = data.split(",")
        root.notePractice(w[0], w.slice(1).join(","))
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
    shown: root.touring
    step: root.tour ? TourLogic.current(root.tour) : null
    last: root.tour ? TourLogic.isLast(root.tour) : false
    highlight: TourLogic.highlights(root.tour)
    hint: root.tour ? root.tour.hint : ""
    practice: root.practice
    monitorName: root.tourMonitor
    workspace: root.tourWorkspace
    onNext: {
      if (!root.tour) return
      if (TourLogic.isLast(root.tour)) { root.endTour(); return }
      root.tour = TourLogic.next(root.tour)
    }
    onExit: root.endTour()
  }

  FloatingWindow {
    id: window
    // Mapped once the checklist's first read has landed (or after a short wait if it doesn't):
    // its height follows the page, and a tapestry sizes a tiled window from the maximum it asks
    // for as it maps, so a window shown before the rows came would ask for a short page.
    visible: root.opened && (checklist.loaded || root.loadWaited)
    title: "Welcome to Tapestry"
    color: Commons.Color.background
    // At most half the screen wide (inside the glasses' safe area there), so on a tapestry, whose
    // row would give a window alone the whole view, it stays a compact window centered in its
    // place (the plugin's row keeps a window to its maximum size). As tall as the whole checklist
    // needs, so it never scrolls, up to the screen's height inside the safe area less a margin;
    // only a screen too short for it scrolls. Never so small that it stops being readable.
    readonly property var safe: {
      var a = root.safeAreas[window.screen ? String(window.screen.name) : ""]
      return a || ({ left: 0, top: 0, right: 0, bottom: 0 })
    }
    readonly property int padTop: Style.spacing.xxl * 2
    readonly property int padSide: Style.spacing.xxl * 2
    readonly property int padBottom: Style.spacing.xxl
    // TourLogic.windowSize: half the width, the page's height up to the screen's (tests/
    // welcome_tour_test.mjs). Before the screen is known, the page's own size.
    readonly property var size: window.screen
      ? TourLogic.windowSize(window.screen.width, window.screen.height, window.safe, page.implicitHeight,
                             window.padTop, window.padBottom, Style.spacing.lg)
      : ({ width: 600, height: Math.ceil(page.implicitHeight) + window.padTop + window.padBottom })
    readonly property int maxW: window.size.width
    readonly property int maxH: window.size.height
    maximumSize: Qt.size(window.maxW, window.maxH)
    implicitWidth: Math.min(600, window.maxW)
    implicitHeight: window.maxH

    onVisibleChanged: if (!visible) root.windowGone()
    onClosed: root.windowGone()

    Flickable {
      id: flick
      anchors.fill: parent
      anchors.topMargin: window.padTop
      anchors.leftMargin: window.padSide
      anchors.rightMargin: window.padSide
      anchors.bottomMargin: window.padBottom
      contentWidth: width
      contentHeight: page.implicitHeight
      clip: true

      ColumnLayout {
        id: page
        width: flick.width
        spacing: Style.spacing.xl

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
          text: "Every window on this workspace lives on one canvas. The Map (SUPER+E) shows them all; pick the ones to work on and they come back in focus mode, a row you scroll sideways."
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
            enabled: !root.touring && checklist.pluginOn && checklist.tapestryHere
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
            visible: checklist.pluginOn && !checklist.tapestryHere && !root.touring
            text: "SUPER+L makes this workspace a tapestry first"
            color: Commons.Color.muted
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            wrapMode: Text.Wrap
          }
          Text {
            Layout.fillWidth: true
            visible: checklist.pluginOn && checklist.tapestryHere && !checklist.mapAvailable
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
