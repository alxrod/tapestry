import QtQuick
import QtQuick.Layouts
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// The setup checklist: `tapestry onboarding --json`, drawn in two sections, Setup and Optional
// features (the rows with "section": "optional"). It lists only what the user can act on (the CLI
// leaves out the rest). Every row has a subtitle, what Tapestry does for it; a row that isn't done
// adds what's missing and its own fix button; the default layout and wear rows are switches. A fix
// runs its argv, then every row is read again. A failed fix shows its last stderr line on its row;
// pressing again retries. Each row's fix runs on its own, so one that waits holds up only its row
// (the switches wait). A detached fix (Turn on, Update, Refresh, Connect phone) may close or
// restart the shell this runs in, or open a terminal or a panel that outlives the window, so
// nothing waits for it: the rows are read again a little later.
ColumnLayout {
  id: list
  spacing: Math.round((Style.spacing.xs + Style.spacing.lg) / 2)

  property var rows: []
  readonly property var setupRows: list.rows.filter(function(r) { return r.section !== "optional" })
  readonly property var optionalRows: list.rows.filter(function(r) { return r.section === "optional" })
  property bool showWhenEmpty: true
  property bool mapAvailable: true
  // Off until the first read lands, so the tour can't start before the checklist says it can.
  property bool pluginOn: false
  // The focused workspace is a tapestry (the CLI decides, from the saved layout): the tour runs
  // only on one.
  property bool tapestryHere: false
  property var busyRows: ({})       // row id -> true while its fix runs
  property var errors: ({})
  property bool readAgain: false
  // The first read has landed (rows or an error): the window waits for it, so it is sized for the
  // whole checklist from its first frame.
  property bool loaded: false

  // A read already running may have started before the change being looked for: read once more
  // when it ends.
  function reload() {
    if (reader.running) list.readAgain = true
    else reader.running = true
  }

  function setBusy(rowId, busy) {
    var b = Object.assign({}, list.busyRows)
    if (busy) b[rowId] = true
    else delete b[rowId]
    list.busyRows = b
  }

  function setError(rowId, text) {
    var e = Object.assign({}, list.errors)
    if (text) e[rowId] = text
    else delete e[rowId]
    list.errors = e
  }

  function run(rowId, argv, detached) {
    if (list.busyRows[rowId] || !argv || argv.length === 0) return
    list.setError(rowId, "")
    if (detached) {
      Quickshell.execDetached(argv)
      later.restart()
      return
    }
    var p = fixer.createObject(list, { rowId: rowId, command: argv })
    if (!p) {
      list.setError(rowId, "Couldn't run " + argv[0])
      return
    }
    list.setBusy(rowId, true)
    p.running = true
  }

  Process {
    id: reader
    command: ["tapestry", "onboarding", "--json"]
    onRunningChanged: {
      if (!running && list.readAgain) {
        list.readAgain = false
        Qt.callLater(function() { if (!reader.running) reader.running = true })
      }
    }
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: {
        try {
          var j = JSON.parse(text)
          var rows = j.rows || []
          list.showWhenEmpty = j.show_when_empty !== false
          list.tapestryHere = j.tapestry_here === true
          list.mapAvailable = j.map_available !== false
          list.pluginOn = j.plugin_on === true
          list.rows = rows
        } catch (err) {
          list.rows = [{ id: "error", label: "Couldn't read the checklist", state: "unavailable",
                         detail: "tapestry onboarding --json: " + String(err) }]
        }
        list.loaded = true
      }
    }
  }

  // One process per running fix, for its row. A command that fails to start gives no exit, so
  // the end is taken from running going false; the exit only supplies the error text.
  Component {
    id: fixer
    Process {
      id: proc
      property string rowId: ""
      property bool done: false
      function finish() {
        if (proc.done) return
        proc.done = true
        list.setBusy(proc.rowId, false)
        list.reload()
        proc.destroy()
      }
      stderr: StdioCollector { id: procErr; waitForEnd: true }
      onExited: function(exitCode, exitStatus) {
        if (exitCode === 0) return
        var lines = String(procErr.text || "").trim().split("\n")
        list.setError(proc.rowId, lines[lines.length - 1] || ("Failed (exit " + exitCode + ")"))
      }
      // Later, so the exit's error text is in first.
      onRunningChanged: if (!running) Qt.callLater(function() { proc.finish() })
      // In case a command that can't start never reports running at all: by now a started one
      // is running, or has finished.
      property Timer startCheck: Timer {
        interval: 1000
        running: true
        onTriggered: if (!proc.running) proc.finish()
      }
    }
  }

  // A detached fix gives no exit to wait for: read again shortly.
  Timer { id: later; interval: 2500; onTriggered: list.reload() }

  component SectionTitle: Text {
    color: Commons.Color.foreground
    font.family: Style.font.family
    font.pixelSize: Style.font.title
    font.bold: true
  }

  SectionTitle { text: "Setup" }
  Repeater { model: list.setupRows; delegate: rowDelegate }

  SectionTitle {
    visible: list.optionalRows.length > 0
    Layout.topMargin: Style.spacing.xl
    text: "Optional features"
  }
  Repeater { model: list.optionalRows; delegate: rowDelegate }

  Component {
    id: rowDelegate
    RowLayout {
      id: row
      required property var modelData
      readonly property string fixError: list.errors[row.modelData.id] || ""
      readonly property bool busy: list.busyRows[row.modelData.id] === true
      Layout.fillWidth: true
      spacing: Style.spacing.xl

      Text {
        Layout.alignment: Qt.AlignTop
        Layout.preferredWidth: Style.font.heading * 1.4
        // A switch (the default layout, wear detection) has state done when on and off when off: a
        // check or a cross.
        text: row.modelData.state === "done" ? "✓"
            : row.modelData.state === "off" ? "✗"
            : row.modelData.toggle ? "•"
            : row.modelData.state === "unavailable" ? "–"
            : row.modelData.state === "optional" ? "○" : "!"
        color: row.modelData.state === "done" ? Commons.Color.accent
             : row.modelData.state === "todo" || row.modelData.state === "off" ? Commons.Color.warning
             : Commons.Color.muted
        font.family: Style.font.family
        font.pixelSize: Style.font.heading
      }

      ColumnLayout {
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignVCenter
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
        // A row's subtitle (what it is) shows done or not.
        Text {
          Layout.fillWidth: true
          visible: !!row.modelData.subtitle
          text: row.modelData.subtitle || ""
          color: Commons.Color.muted
          font.family: Style.font.family
          font.pixelSize: Style.font.caption
          wrapMode: Text.Wrap
        }
        // A done row's detail is left out; a failed fix's error always shows.
        Text {
          Layout.fillWidth: true
          visible: text !== ""
          text: row.fixError !== "" ? row.fixError
              : row.modelData.state === "done" ? "" : (row.modelData.detail || "")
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
        enabled: !row.busy
        text: row.busy ? "Working…" : (row.modelData.fix ? row.modelData.fix.label : "")
        onClicked: {
          var fix = row.modelData.fix
          if (fix) list.run(row.modelData.id, fix.argv, !!fix.detached)
        }
      }

      ToggleSwitch {
        visible: !!row.modelData.toggle
        Layout.alignment: Qt.AlignVCenter
        checked: row.modelData.toggle ? row.modelData.toggle.on === true : false
        busy: row.busy
        onToggled: {
          var t = row.modelData.toggle
          if (t) list.run(row.modelData.id, t.on ? t.off_argv : t.on_argv, false)
        }
      }
    }
  }
}
