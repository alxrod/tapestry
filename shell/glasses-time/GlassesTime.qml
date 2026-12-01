import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Today's time in the XREAL glasses, from the log omarchy-canvas keeps:
// ~/.local/state/omarchy-canvas/glasses-time.tsv, one tab-separated line a day,
// `date  connected  in_use` as h:mm:ss in local time. "In use" is the glasses worn (by their wear
// and motion sensors) with the session unlocked; "connected" is plugged in. The plugin rewrites the file about once a minute while the glasses are in,
// and the widget reloads on each change; a timer only rolls it over to the new day at midnight.
BarWidget {
  id: root
  moduleName: "omarchy-canvas.glasses-time"
  // `"show": false` on this widget's entry in ~/.config/omarchy/shell.json hides it and keeps its
  // place on the bar; true, or no key, shows it.
  readonly property bool shown: !settings || settings.show === undefined || settings.show === true
  visible: shown
  implicitWidth: shown ? button.implicitWidth : 0
  implicitHeight: shown ? button.implicitHeight : 0

  // Seconds today, from the file.
  property int inUseSeconds: 0
  property int connectedSeconds: 0
  property string fileText: ""
  property string today: dayKey(new Date())

  Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  function dayKey(d) {
    function two(n) { return n < 10 ? "0" + n : String(n) }
    return d.getFullYear() + "-" + two(d.getMonth() + 1) + "-" + two(d.getDate())
  }

  // "h:mm:ss" -> seconds; anything else is 0. The file is the plugin's, but read it defensively.
  function seconds(field) {
    var m = /^(\d{1,6}):([0-5]\d):([0-5]\d)$/.exec(String(field || "").trim())
    return m ? Number(m[1]) * 3600 + Number(m[2]) * 60 + Number(m[3]) : 0
  }

  function readToday() {
    var inUse = 0, connected = 0
    var lines = String(root.fileText || "").split("\n")
    for (var i = 0; i < lines.length && i < 10000; i++) {
      var fields = lines[i].split("\t")
      if (fields.length >= 3 && fields[0] === root.today) {
        connected = seconds(fields[1])
        inUse = seconds(fields[2])
      }
    }
    root.connectedSeconds = connected
    root.inUseSeconds = inUse
  }

  function duration(total) {
    var h = Math.floor(total / 3600)
    var m = Math.floor((total % 3600) / 60)
    return h > 0
      ? strings.t("duration.hm").arg(Commons.I18n.formatNumber(h)).arg(Commons.I18n.formatNumber(m))
      : strings.t("duration.m").arg(Commons.I18n.formatNumber(m))
  }

  onFileTextChanged: readToday()
  onTodayChanged: readToday()

  FileView {
    path: (Quickshell.env("XDG_STATE_HOME") || Quickshell.env("HOME") + "/.local/state") + "/omarchy-canvas/glasses-time.tsv"
    watchChanges: true
    printErrors: false
    onFileChanged: reload()
    onLoaded: root.fileText = text()
    onLoadFailed: root.fileText = ""
  }

  function msToMidnight() {
    var now = new Date()
    var next = new Date(now.getFullYear(), now.getMonth(), now.getDate() + 1, 0, 0, 5)
    return Math.max(1000, next.getTime() - now.getTime())
  }

  // Wakes once a day, just after midnight, to start the new day at zero.
  Timer {
    id: midnight
    repeat: false
    Component.onCompleted: { interval = root.msToMidnight(); start() }
    onTriggered: {
      root.today = root.dayKey(new Date())
      interval = root.msToMidnight()
      start()
    }
  }

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: "\uedfa"
    labelText: root.duration(root.inUseSeconds)
    tooltipText: strings.t("tooltip").arg(root.duration(root.inUseSeconds)).arg(root.duration(root.connectedSeconds))
  }
}
