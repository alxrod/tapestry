import QtQuick
import Quickshell
import qs.Commons
import qs.Commons as Commons

// One of the tour's practice windows: a real window titled "Tapestry practice N", so it tiles on
// the tapestry and has a Map card. Closed by hand mid-tour, Welcome.qml opens a new one.
FloatingWindow {
  id: win
  property int number: 1
  // Closing reports once, whichever of `closed` and the visibility change comes first.
  property bool gone: false
  signal closedByUser()

  function report() {
    if (win.gone) return
    win.gone = true
    win.closedByUser()
  }

  title: "Tapestry practice " + win.number
  color: Commons.Color.background
  implicitWidth: 640
  implicitHeight: 480
  visible: true

  onClosed: win.report()
  onVisibleChanged: if (!visible) win.report()

  // Padded on every side and wrapped, so no line touches or clips at the window's edges, in focus
  // mode or as a small Map card.
  Column {
    anchors.centerIn: parent
    width: parent.width - Style.spacing.xxl * 4
    spacing: Style.spacing.xxl
    Text {
      width: parent.width
      horizontalAlignment: Text.AlignHCenter
      text: String(win.number)
      color: Commons.Color.accent
      font.family: Style.font.family
      font.pixelSize: 160
      font.bold: true
    }
    Text {
      width: parent.width
      horizontalAlignment: Text.AlignHCenter
      wrapMode: Text.Wrap
      text: "Practice window " + win.number
      color: Commons.Color.foreground
      font.family: Style.font.family
      font.pixelSize: Style.font.heading
    }
    Text {
      width: parent.width
      horizontalAlignment: Text.AlignHCenter
      wrapMode: Text.Wrap
      text: "The tour's card at the bottom of the screen says what to do."
      color: Commons.Color.muted
      font.family: Style.font.family
      font.pixelSize: Style.font.body
    }
  }
}
