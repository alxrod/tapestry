import QtQuick
import Quickshell
import Quickshell.Wayland
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// "Connect your phone" for passkey-push: one card on the focused monitor that sets up
// ntfy (shows the topic to subscribe to) or Bark (takes the device key, shows the
// encryption key) and confirms the phone works by a tapped test notification.
// `passkey-push pair` summons it:
//   omarchy-shell shell summon alex.passkey-push '{}'
// Esc or a close button hides it, which unloads it and ends the pairing script.
Item {
  id: root

  property var shell: null
  property var manifest: null
  property bool opened: false

  function open(payloadJson) {
    root.opened = true
    pairing.start()
    Qt.callLater(function() { keys.forceActiveFocus() })
  }

  function close() {
    root.opened = false
    pairing.stop()
  }

  function dismiss() {
    root.close()
    if (root.shell && typeof root.shell.hide === "function")
      root.shell.hide((root.manifest && root.manifest.id) || "alex.passkey-push")
  }

  Component.onDestruction: pairing.stop()

  Pairing { id: pairing }

  OverlayWindow {
    id: window
    shown: root.opened
    WlrLayershell.namespace: "alex-passkey-push"

    Rectangle {
      anchors.fill: parent
      color: Commons.Color.menu.scrim
    }

    // A stray click outside the card does nothing: a wait for the tap shouldn't be
    // lost to it. Esc and the close buttons close.
    MouseArea { anchors.fill: parent }

    FocusScope {
      id: keys
      anchors.fill: parent
      focus: true
      Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Escape) {
          root.dismiss()
          event.accepted = true
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
          // The device key field passes Enter on, so it submits the key.
          card.primary()
          event.accepted = true
        } else if (card.handleKey(event.key)) {
          event.accepted = true
        }
      }

      // Typing goes to the device key field while it shows; otherwise keys come here,
      // so Esc and Enter keep working.
      Connections {
        target: pairing
        function onPhaseChanged() {
          if (pairing.phase !== "bark-key" && pairing.phase !== "checking")
            Qt.callLater(function() { keys.forceActiveFocus() })
        }
      }

      Card {
        id: card
        anchors.centerIn: parent
        width: Math.min(Style.space(600), parent.width - 2 * Style.space(24))
        phase: pairing.phase
        app: pairing.app
        topic: pairing.topic
        server: pairing.server
        barkSetUp: pairing.barkSetUp
        barkUnavailable: pairing.barkUnavailable
        encryptionKey: pairing.encryptionKey
        algorithm: pairing.algorithm
        mode: pairing.mode
        restarted: pairing.restarted
        message: pairing.message
        onChooseRequested: function(app) { pairing.choose(app) }
        onKeySubmitted: function(text) { pairing.submitKey(text) }
        onSendRequested: pairing.send()
        onBackRequested: pairing.back()
        onCloseRequested: root.dismiss()
      }
    }
  }
}
