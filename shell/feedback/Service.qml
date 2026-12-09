import QtQuick
import Quickshell
import Quickshell.Io

// Sends the reports Tapestry's feedback popup saved while they couldn't go: when the shell
// loads it, then every 15 minutes. All the work is tapestry-feedback.py's `flush`, which
// costs one Python start and no network while the outbox is empty, and skips a report whose
// server asked it to wait (Retry-After) until then. keepLoaded keeps this running whether or
// not the popup ever opens, and with the bar's button removed.
Item {
  id: root

  property var shell: null
  property var manifest: null

  readonly property string helper: decodeURIComponent(String(Qt.resolvedUrl("tapestry-feedback.py")).replace(/^file:\/\//, ""))

  Process {
    id: flush
    command: ["/usr/bin/python3", root.helper, "flush"]
  }

  Timer {
    interval: 15 * 60 * 1000
    repeat: true
    running: true
    triggeredOnStart: true
    onTriggered: if (!flush.running) flush.running = true
  }
}
