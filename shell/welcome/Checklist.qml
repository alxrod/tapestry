import QtQuick
import QtQuick.Layouts
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// The setup checklist: `tapestry onboarding --json`, drawn. Every row that isn't done has its own
// fix button; the wear row is a switch. A fix runs its argv, then every row is read again. A
// failed fix shows its last stderr line on its row; pressing again retries. A detached fix
// (Turn on, Update, Refresh) may close or restart the shell this runs in, so nothing waits for
// it: the rows are read again a little later.
ColumnLayout {
  id: list
  spacing: Style.spacing.lg

  property var rows: []
  property bool showWhenEmpty: true
  property bool mapAvailable: true
  property bool pluginOn: true
  property string runningId: ""
  property var errors: ({})

  function reload() { if (!reader.running) reader.running = true }

  function run(rowId, argv, detached) {
    if (list.runningId !== "" || !argv || argv.length === 0) return
    var e = Object.assign({}, list.errors)
    delete e[rowId]
    list.errors = e
    if (detached) {
      Quickshell.execDetached(argv)
      later.restart()
      return
    }
    list.runningId = rowId
    fixer.command = argv
    fixer.running = true
  }

  Process {
    id: reader
    command: ["tapestry", "onboarding", "--json"]
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: {
        try {
          var j = JSON.parse(text)
          var rows = j.rows || []
          list.showWhenEmpty = j.show_when_empty !== false
          for (var i = 0; i < rows.length; i++) {
            if (rows[i].id === "map") list.mapAvailable = rows[i].state === "done"
            if (rows[i].id === "enabled") list.pluginOn = rows[i].state === "done"
          }
          list.rows = rows
        } catch (err) {
          list.rows = [{ id: "error", label: "Couldn't read the checklist", state: "unavailable",
                         detail: "tapestry onboarding --json: " + String(err) }]
        }
      }
    }
  }

  Process {
    id: fixer
    stderr: StdioCollector { id: fixerErr; waitForEnd: true }
    onExited: function(exitCode, exitStatus) {
      if (exitCode !== 0) {
        var lines = String(fixerErr.text || "").trim().split("\n")
        var e = Object.assign({}, list.errors)
        e[list.runningId] = lines[lines.length - 1] || ("Failed (exit " + exitCode + ")")
        list.errors = e
      }
      list.runningId = ""
      list.reload()
    }
  }

  // A detached fix gives no exit to wait for: read again shortly.
  Timer { id: later; interval: 2500; onTriggered: list.reload() }

  Repeater {
    model: list.rows
    delegate: RowLayout {
      id: row
      required property var modelData
      readonly property string fixError: list.errors[row.modelData.id] || ""
      Layout.fillWidth: true
      spacing: Style.spacing.xl

      Text {
        Layout.alignment: Qt.AlignTop
        Layout.preferredWidth: Style.font.heading * 1.4
        text: row.modelData.toggle ? "•"
            : row.modelData.state === "done" ? "✓"
            : row.modelData.state === "unavailable" ? "–"
            : row.modelData.state === "optional" ? "○" : "!"
        color: row.modelData.state === "done" ? Commons.Color.accent
             : row.modelData.state === "todo" ? Commons.Color.warning : Commons.Color.muted
        font.family: Style.font.family
        font.pixelSize: Style.font.heading
      }

      ColumnLayout {
        Layout.fillWidth: true
        spacing: Style.spacing.xs
        Text {
          Layout.fillWidth: true
          text: row.modelData.label
          color: Commons.Color.foreground
          font.family: Style.font.family
          font.pixelSize: Style.font.subtitle
          font.bold: true
          wrapMode: Text.Wrap
        }
        Text {
          Layout.fillWidth: true
          text: row.fixError !== "" ? row.fixError : (row.modelData.detail || "")
          color: row.fixError !== "" ? Commons.Color.urgent : Commons.Color.muted
          font.family: Style.font.family
          font.pixelSize: Style.font.caption
          wrapMode: Text.Wrap
        }
      }

      Button {
        visible: !!row.modelData.fix && row.modelData.state !== "done"
        Layout.alignment: Qt.AlignVCenter
        bordered: true
        opacity: list.runningId === "" || list.runningId === row.modelData.id ? 1 : 0.5
        text: list.runningId === row.modelData.id ? "Working…"
            : (row.modelData.fix ? row.modelData.fix.label : "")
        onClicked: {
          var fix = row.modelData.fix
          if (fix) list.run(row.modelData.id, fix.argv, !!fix.detached)
        }
      }

      ToggleSwitch {
        visible: !!row.modelData.toggle
        Layout.alignment: Qt.AlignVCenter
        checked: row.modelData.toggle ? row.modelData.toggle.on === true : false
        busy: list.runningId !== ""
        onToggled: {
          var t = row.modelData.toggle
          if (t) list.run(row.modelData.id, t.on ? t.off_argv : t.on_argv, false)
        }
      }
    }
  }
}
