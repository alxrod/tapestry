import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Ui

// The bar's button for Tapestry's feedback popup. Only a button: the popup and the retry
// service are the tapestry.feedback plugin, so taking this off the bar leaves the menu's
// Tapestry > Report a bug and the retries working. A plugin may summon only itself, so the
// button asks the shell through its command line, as `tapestry feedback` does.
BarWidget {
  id: root
  moduleName: "tapestry.feedback-bar"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  Process {
    id: summon
    command: ["omarchy-shell", "shell", "summon", "tapestry.feedback", "{}"]
  }

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: ""
    tooltipText: strings.t("tooltip")
    onPressed: function(b) { if (!summon.running) summon.running = true }
  }
}
