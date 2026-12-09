import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Wayland
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Tapestry's feedback popup: report a bug or request a feature. One card over the focused
// screen, opened from the Omarchy menu (Tapestry > Report a bug, `tapestry feedback bug`) or
// the bar's button:
//   omarchy-shell shell summon tapestry.feedback '{"type":"bug"}'
// An overlay, not a window: on a tapestry every app window tiles as a card.
//
// Everything that reads logs or uses the network is tapestry-feedback.py, run once per step
// (prepare, send, flush, discard) with one JSON answer each. The popup only shows what it says.
// keepLoaded keeps this item across hides, so Esc keeps the draft; nothing here clears the form
// except a report the helper took (sent, or saved in its outbox).
Item {
  id: root

  property var shell: null
  property var manifest: null
  property bool opened: false

  readonly property string helper: decodeURIComponent(String(Qt.resolvedUrl("tapestry-feedback.py")).replace(/^file:\/\//, ""))

  // The form.
  property string kind: "bug"
  property string title: ""
  property string description: ""
  property bool attachLogs: false
  property string draft: ""          // the outbox id of the redacted logs `prepare` wrote
  property string draftPath: ""
  property int draftBytes: 0
  property var sources: []
  property bool preparing: false
  property bool sendWhenPrepared: false  // Send came while the logs were still being collected

  // The status strip: "", sending, filed, received, queued, rejected, invalid.
  property string status: ""
  property string statusIssue: ""
  property string statusUrl: ""
  property string statusError: ""
  property string statusDetail: ""
  property real statusNotBefore: 0
  property string statusId: ""
  property int waiting: 0
  property var entries: []           // reports still in the outbox: waiting or rejected
  property bool hasEndpoint: true
  property bool busy: false

  Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  function open(payloadJson) {
    var payload = {}
    try { payload = JSON.parse(payloadJson || "{}") || {} } catch (e) { payload = {} }
    if (payload.type === "bug" || payload.type === "feature") root.kind = payload.type
    // A finished report's status gives way to the next one.
    if (root.status === "filed" || root.status === "received" || root.status === "invalid") root.status = ""
    root.opened = true
    root.flush()
    if (root.attachLogs && root.draft === "" && !root.preparing) root.prepare()
    Qt.callLater(function() { card.focusTitle() })
  }

  // Never clears the form: Esc keeps the draft for the next open.
  function close() {
    root.opened = false
  }

  function dismiss() {
    root.close()
    if (root.shell && typeof root.shell.hide === "function")
      root.shell.hide((root.manifest && root.manifest.id) || "tapestry.feedback")
  }

  // --- the helper ------------------------------------------------------------------------

  Component {
    id: runner
    Process {
      id: proc
      property var done: null
      property string input: ""
      stdinEnabled: input !== ""
      stdout: StdioCollector {
        waitForEnd: true
        onStreamFinished: {
          var answer = null
          try { answer = JSON.parse(text) } catch (e) { answer = null }
          if (proc.done) proc.done(answer)
          proc.destroy()
        }
      }
      onStarted: if (input !== "") write(input + "\n")
    }
  }

  function run(args, input, done) {
    var p = runner.createObject(root, { command: ["/usr/bin/python3", root.helper].concat(args), input: input || "", done: done })
    p.running = true
  }

  function takeEntries(answer) {
    if (!answer) return
    if (answer.entries !== undefined) root.entries = answer.entries || []
    if (answer.waiting !== undefined) root.waiting = answer.waiting
    if (answer.endpoint !== undefined) root.hasEndpoint = !!answer.endpoint
  }

  function prepare() {
    root.preparing = true
    run(["prepare"], "", function(answer) {
      root.preparing = false
      if (answer && answer.draft && !root.attachLogs) {
        // Unticked while it ran: the logs it wrote go.
        run(["discard", answer.draft], "", root.takeEntries)
      } else if (answer) {
        root.draft = String(answer.draft || "")
        root.draftPath = String(answer.path || "")
        root.draftBytes = Number(answer.bytes || 0)
        root.sources = answer.sources || []
      }
      // A Send pressed meanwhile goes now (without a draft, the helper collects again).
      if (root.sendWhenPrepared) {
        root.sendWhenPrepared = false
        root.send()
      }
    })
  }

  function setAttachLogs(on) {
    if (root.attachLogs === on) return
    root.attachLogs = on
    // Unticked while a Send waits for the logs: it still goes when they are ready, without them.
    if (on) {
      if (root.draft === "" && !root.preparing) root.prepare()
    } else if (root.draft !== "") {
      run(["discard", root.draft], "", root.takeEntries)
      root.draft = ""
      root.draftPath = ""
      root.sources = []
    }
  }

  function validate() {
    var t = root.title.trim()
    if (t.length === 0) return "title_required"
    if (t.length > 200) return "title_too_long"
    if (root.description.length > 10000) return "description_too_long"
    return ""
  }

  function send() {
    if (root.busy) return
    var problem = validate()
    if (problem !== "") {
      root.status = "invalid"
      root.statusError = problem
      return
    }
    if (root.preparing) {
      root.sendWhenPrepared = true
      root.status = "sending"
      return
    }
    root.busy = true
    root.status = "sending"
    var report = { type: root.kind, title: root.title, description: root.description,
                   logs: root.attachLogs, draft: root.attachLogs ? root.draft : "" }
    run(["send"], JSON.stringify(report), function(answer) {
      root.busy = false
      if (!answer) {
        root.status = "invalid"
        root.statusError = "no answer"
        return
      }
      if (answer.state === "invalid") {
        root.status = "invalid"
        root.statusError = String(answer.error || "")
        return
      }
      root.showResult(answer)
      root.takeEntries(answer)
      // The helper has the report now (sent, or in its outbox): the form starts over.
      root.title = ""
      root.description = ""
      root.attachLogs = false
      root.draft = ""
      root.draftPath = ""
      root.sources = []
      card.focusTitle()
    })
  }

  function showResult(r) {
    root.status = r.state === "filed" || r.state === "received" || r.state === "rejected" ? r.state : "queued"
    root.statusIssue = String(r.issue || "")
    root.statusUrl = String(r.url || "")
    root.statusError = String(r.error || "")
    root.statusDetail = String(r.detail || "")
    root.statusNotBefore = Number(r.not_before || 0)
    root.statusId = String(r.id || "")
  }

  // On open, and Retry now: send what is due and list what is left.
  function flush() {
    if (root.busy) return
    root.busy = root.status === "queued"
    run(["flush"], "", function(answer) {
      root.busy = false
      if (!answer) return
      root.takeEntries(answer)
      var sent = answer.sent || []
      if (sent.length > 0) root.showResult(sent[sent.length - 1])
      else if (root.status === "queued") {
        root.statusError = root.hasEndpoint ? root.statusError : "no_endpoint"
        if (root.waiting === 0) root.status = ""
      }
    })
  }

  function discard(id) {
    run(["discard", id], "", function(answer) {
      root.takeEntries(answer)
      if (root.statusId === id) root.status = ""
    })
  }

  function openIssue() {
    if (root.statusUrl === "") return
    var url = root.statusUrl
    root.dismiss()
    Qt.openUrlExternally(url)
  }

  OverlayWindow {
    id: window
    shown: root.opened
    WlrLayershell.namespace: "tapestry-feedback"

    Rectangle {
      anchors.fill: parent
      color: Commons.Color.menu.scrim
    }

    // A click outside the card closes it, keeping the draft, like Esc.
    MouseArea {
      anchors.fill: parent
      onClicked: root.dismiss()
    }

    FocusScope {
      id: keys
      anchors.fill: parent
      focus: true
      Keys.onPressed: function(event) {
        if (card.handleKey(event)) event.accepted = true
      }

      Card {
        id: card
        anchors.centerIn: parent
        // Clear of the glasses' edge fade on every screen: the fade and its rounded corners
        // reach 0.30·H in from each side, so a centered card leaves 0.6·H free.
        width: Math.max(Style.space(320), Math.min(640, parent.width - 0.6 * parent.height, parent.width - 2 * Style.space(16)))
        strings: strings
        reportKind: root.kind
        reportTitle: root.title
        reportDetails: root.description
        attachLogs: root.attachLogs
        preparing: root.preparing
        sources: root.sources
        draftPath: root.draftPath
        draftBytes: root.draftBytes
        stripState: root.status
        statusIssue: root.statusIssue
        statusUrl: root.statusUrl
        statusError: root.statusError
        statusDetail: root.statusDetail
        statusNotBefore: root.statusNotBefore
        statusId: root.statusId
        waiting: root.waiting
        entries: root.entries
        hasEndpoint: root.hasEndpoint
        busy: root.busy
        onKindEdited: function(k) { root.kind = k }
        onTitleEdited: function(t) { root.title = t; if (root.status === "invalid") root.status = "" }
        onDetailsEdited: function(t) { root.description = t }
        onAttachLogsEdited: function(on) { root.setAttachLogs(on) }
        onSendRequested: root.send()
        onRetryRequested: root.flush()
        onDiscardRequested: function(id) { root.discard(id) }
        onIssueRequested: root.openIssue()
        onCloseRequested: root.dismiss()
      }
    }
  }
}
