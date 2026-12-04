import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// The "Connect your phone" card. It only draws the pairing state it is given and
// reports what the user does; Panel.qml owns the window and Pairing.qml the script.
BorderSurface {
  id: card

  // See Pairing.qml: starting, choose, bark-key, checking, idle, sending, waiting,
  // connected, no-tap, error, broken.
  property string phase: "starting"
  property string app: ""            // "ntfy" or "bark" once chosen
  property string topic: ""
  property string server: ""
  property bool barkSetUp: false
  property string barkUnavailable: "" // why Bark can't be used on this system, when it can't
  property string encryptionKey: ""
  property string algorithm: "AES256"
  property string mode: "CBC"
  property bool restarted: true
  property string message: ""

  // The app the keyboard points at on the choice screen: 0 Bark, 1 ntfy.
  property int highlighted: 0
  // The device key field, for tests.
  property alias keyText: keyField.text
  readonly property bool keyFocused: keyField.activeFocus
  readonly property bool keyHasFocus: keyField.focus

  signal chooseRequested(string app)
  signal keySubmitted(string text)
  signal sendRequested()
  signal backRequested()
  signal closeRequested()

  readonly property bool busy: phase === "sending" || phase === "waiting" || phase === "checking"
  readonly property bool choosing: phase === "choose" || phase === "starting"
  readonly property bool barkKeyStep: app === "bark" && (phase === "bark-key" || phase === "checking")
  readonly property bool ntfyAvailable: topic !== ""
  readonly property bool otherServer: server !== "" && server !== "https://ntfy.sh"
  readonly property color text: Commons.Color.popups.text
  readonly property color dim: Util.alpha(text, 0.62)
  // Omarchy's shell font is the fontconfig "monospace" alias (Style.font.family), so the
  // topic and keys are monospaced along with everything else.
  readonly property string sans: Style.font.family
  readonly property string mono: Style.font.family
  readonly property int gap: Style.spacing.panelGap

  // What Enter does: pick the highlighted app, take the device key, send (again), or
  // close once connected.
  function primary() {
    if (phase === "connected") closeRequested()
    else if (phase === "choose") choose(highlighted === 0 && barkUnavailable === "" ? "bark" : "ntfy")
    else if (phase === "bark-key") keySubmitted(keyField.text)
    else if (phase === "idle" || phase === "no-tap" || phase === "error") sendRequested()
  }

  function choose(which) {
    if (phase !== "choose" || (which === "ntfy" && !ntfyAvailable) || (which === "bark" && barkUnavailable !== "")) return
    chooseRequested(which)
  }

  // Keys the panel doesn't handle itself (it has Esc and Enter). True when used.
  function handleKey(key) {
    if (phase !== "choose") return false
    if (key === Qt.Key_1 || key === Qt.Key_B) { choose("bark"); return true }
    if (key === Qt.Key_2 || key === Qt.Key_N) { choose("ntfy"); return true }
    if (key === Qt.Key_Up || key === Qt.Key_Down || key === Qt.Key_Tab || key === Qt.Key_Backtab) {
      highlighted = highlighted === 0 && ntfyAvailable ? 1 : barkUnavailable === "" ? 0 : 1
      return true
    }
    return false
  }

  onPhaseChanged: {
    if (phase === "choose") highlighted = barkUnavailable === "" ? 0 : 1
    if (phase === "bark-key") Qt.callLater(function() { keyField.forceActiveFocus() })
    else if (phase !== "checking") keyField.focus = false
  }

  width: Style.space(600)
  height: column.implicitHeight + contentTopInset + contentBottomInset
  color: Commons.Color.popups.background
  borderSpec: Border.surfaceSpec("popups", "border", Commons.Color.popups.border, Math.max(1, Style.space(2)))
  radius: Style.cornerRadius
  padding: Style.space(24)

  // Clicks on the card stay on the card.
  MouseArea { anchors.fill: parent }

  component Line: Text {
    textFormat: Text.PlainText
    width: parent ? parent.width : 0
    wrapMode: Text.Wrap
    color: card.text
    font.family: card.sans
    font.pixelSize: Style.font.body
    lineHeight: 1.15
  }

  component Hint: Line {
    color: card.dim
    font.pixelSize: Style.font.bodySmall
  }

  // A numbered step: the number in a ring at the left, its content beside it.
  component Step: Item {
    id: step
    property string number: ""
    default property alias content: body.data
    width: parent ? parent.width : 0
    implicitHeight: Math.max(badge.height, body.implicitHeight)

    Rectangle {
      id: badge
      width: Style.space(22)
      height: width
      radius: width / 2
      color: "transparent"
      border.width: Math.max(1, Style.normalBorderWidth)
      border.color: Util.alpha(card.text, 0.45)
      Text {
        anchors.centerIn: parent
        textFormat: Text.PlainText
        text: step.number
        color: card.text
        font.family: card.sans
        font.pixelSize: Style.font.bodySmall
        font.bold: true
      }
    }

    Column {
      id: body
      x: badge.width + Style.space(12)
      width: step.width - x
      spacing: Style.space(6)
    }
  }

  // A secret to copy from the screen: alone and large, so Live Text reads it cleanly. It
  // shrinks to fit rather than wrap: a broken line would copy as two pieces.
  component CopyBox: Rectangle {
    id: box
    property string value: ""
    width: parent ? parent.width : 0
    height: valueText.implicitHeight + Style.space(24)
    radius: Style.cornerRadius
    color: Util.alpha(card.text, 0.06)
    border.width: Math.max(1, Style.normalBorderWidth)
    border.color: Util.alpha(card.text, 0.14)

    TextMetrics {
      id: valueWidth
      font.family: card.mono
      font.pixelSize: Style.font.displayLarge
      text: box.value
    }

    TextEdit {
      id: valueText
      anchors.centerIn: parent
      textFormat: TextEdit.PlainText
      readOnly: true
      selectByMouse: true
      persistentSelection: false
      text: box.value !== "" ? box.value : "…"
      color: card.text
      selectionColor: Style.selectionFill
      selectedTextColor: card.text
      font.family: card.mono
      font.pixelSize: {
        var room = box.width - Style.space(40)
        var natural = Style.font.displayLarge
        return valueWidth.width > room ? Math.max(Style.font.body, Math.floor(natural * room / valueWidth.width)) : natural
      }
    }
  }

  // One app on the choice screen: its number, name and what it suits.
  component Choice: Rectangle {
    id: choice
    property int index: 0
    property string name: ""
    property string detail: ""
    property string note: ""
    property bool available: true
    signal picked()
    readonly property bool lit: available && card.phase === "choose"
      && (card.highlighted === index || pointer.containsMouse)

    width: parent ? parent.width : 0
    height: choiceColumn.implicitHeight + 2 * Style.space(12)
    radius: Style.cornerRadius
    opacity: available && card.phase === "choose" ? 1 : 0.5
    color: Util.alpha(lit ? Commons.Color.accent : card.text, lit ? 0.10 : 0.04)
    border.width: Math.max(1, Style.normalBorderWidth)
    border.color: Util.alpha(lit ? Commons.Color.accent : card.text, lit ? 0.6 : 0.14)

    MouseArea {
      id: pointer
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: choice.available ? Qt.PointingHandCursor : Qt.ArrowCursor
      onClicked: if (choice.available) choice.picked()
    }

    Column {
      id: choiceColumn
      x: Style.space(12)
      y: Style.space(12)
      width: parent.width - 2 * Style.space(12)
      spacing: Style.space(4)

      Row {
        spacing: Style.space(10)
        Text {
          textFormat: Text.PlainText
          text: String(choice.index + 1)
          color: card.dim
          font.family: card.sans
          font.pixelSize: Style.font.title
          font.bold: true
        }
        Text {
          id: nameText
          textFormat: Text.PlainText
          text: choice.name
          color: choice.lit ? Commons.Color.accent : card.text
          font.family: card.sans
          font.pixelSize: Style.font.title
          font.bold: true
        }
        Text {
          visible: choice.note !== ""
          anchors.baseline: nameText.baseline
          textFormat: Text.PlainText
          text: choice.note
          color: card.dim
          font.family: card.sans
          font.pixelSize: Style.font.bodySmall
        }
      }
      Line { text: choice.detail; color: card.dim }
    }
  }

  Column {
    id: column
    x: card.contentLeftInset
    y: card.contentTopInset
    width: card.width - card.contentLeftInset - card.contentRightInset
    spacing: card.gap

    // Title and close button.
    Item {
      width: parent.width
      height: Math.max(title.implicitHeight, closeButton.height)

      Text {
        id: title
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: "Connect your phone"
        color: card.text
        font.family: card.sans
        font.pixelSize: Style.font.display
        font.bold: true
      }

      Button {
        id: closeButton
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        iconText: "\u{F0156}"
        tooltipText: "Close (Esc)"
        onClicked: card.closeRequested()
      }
    }

    Hint {
      text: card.app === "bark" ? "Sign-in links from this laptop arrive on your phone as Bark notifications."
        : card.app === "ntfy" ? "Sign-in links from this laptop arrive on your phone as ntfy notifications."
        : card.phase === "broken" ? "Sign-in links from this laptop arrive on your phone as notifications."
        : "Sign-in links from this laptop arrive on your phone as notifications. Which app should get them?"
    }

    // Choice of app ----------------------------------------------------------------------------
    Hint {
      visible: card.phase === "choose" && card.barkUnavailable !== "" && !card.ntfyAvailable
      text: "Neither app can be used here: Bark needs OpenSSL 4, and no ntfy topic is set up. Run passkey-push pair in a terminal to make one."
    }

    Choice {
      visible: card.choosing
      index: 0
      name: "Bark"
      note: card.barkUnavailable !== "" ? "needs OpenSSL 4" : card.barkSetUp ? "set up" : ""
      available: card.barkUnavailable === ""
      detail: card.barkUnavailable !== "" ? card.barkUnavailable
        : "iPhone only. Delivered straight through Apple, so it’s fastest when the phone is locked."
      onPicked: card.choose("bark")
    }

    Choice {
      visible: card.choosing
      index: 1
      name: "ntfy"
      note: card.ntfyAvailable || card.phase === "starting" ? "" : "not set up"
      available: card.ntfyAvailable || card.phase === "starting"
      detail: card.ntfyAvailable || card.phase === "starting" ? "iPhone or Android."
        : "iPhone or Android. No ntfy topic is set up: run passkey-push pair in a terminal to make one."
      onPicked: card.choose("ntfy")
    }

    // ntfy ---------------------------------------------------------------------------------------
    Step {
      visible: card.app === "ntfy"
      number: "1"
      Line { text: "Install ntfy from the App Store (or Play Store), open it, and allow notifications." }
      Hint { text: "Fastest banners: Settings > Notifications > ntfy > Immediate Delivery." }
    }

    Step {
      visible: card.app === "ntfy"
      number: "2"
      Line {
        text: card.otherServer
          ? "In ntfy, tap +, turn on “Use another server”, and enter this server:"
          : "In ntfy, tap +, and enter this topic exactly:"
      }

      // A URL wraps after its slashes, so the server gets a line of its own.
      TextEdit {
        visible: card.otherServer
        width: parent.width
        textFormat: TextEdit.PlainText
        readOnly: true
        selectByMouse: true
        wrapMode: TextEdit.WrapAnywhere
        text: card.server
        color: card.text
        selectionColor: Style.selectionFill
        selectedTextColor: card.text
        font.family: card.mono
        font.pixelSize: Style.font.title
        font.bold: true
      }

      Line {
        visible: card.otherServer
        text: "Then enter this topic exactly:"
      }

      CopyBox { value: card.topic }

      Hint { text: "Point the iPhone camera at it and tap the text button to copy it." }
      Hint { text: "This topic is your only secret. Anyone who has it can see your sign-in links." }
    }

    Step {
      visible: card.app === "ntfy"
      number: "3"
      Line { text: "Send a test notification and tap it on your phone. The tap tells this laptop the phone is connected." }
    }

    // Bark: the app and the device key ---------------------------------------------------------
    Step {
      visible: card.barkKeyStep
      number: "1"
      Line { text: "Install Bark from the App Store, open it, and allow notifications." }
      Hint { text: "Then in the iPhone’s Settings > Notifications > Bark, turn on Time Sensitive Notifications and Immediate Delivery." }
    }

    Step {
      visible: card.barkKeyStep
      number: "2"
      Line { text: "Bark’s home screen shows URLs like https://api.day.app/<device key>/… Type your device key here, or the whole URL:" }

      TextField {
        id: keyField
        width: parent.width
        readOnly: card.phase !== "bark-key"
        font.family: card.mono
        font.pixelSize: Style.font.title
        verticalPadding: Style.space(8)
        placeholderText: "Device key"
        placeholderTextColor: Util.alpha(card.text, 0.38)
        inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase | Qt.ImhSensitiveData
      }

      Line {
        visible: card.message !== "" && card.barkKeyStep
        color: Commons.Color.urgent
        text: card.message
      }
    }

    // Bark: encryption, then the test ----------------------------------------------------------
    Step {
      visible: card.app === "bark" && !card.barkKeyStep
      number: "3"
      Line { text: "In Bark, open Encryption Settings. Choose Algorithm " + card.algorithm + " and Mode " + card.mode + ", enter this key, and tap Done:" }
      CopyBox { value: card.encryptionKey }
      Hint { text: "Point the iPhone camera at it and tap the text button to copy it. Bark needs no IV: each notification brings its own." }
      Hint { text: "With this key, Bark’s server can’t read your sign-in links. Keep it to yourself." }
    }

    Step {
      visible: card.app === "bark" && !card.barkKeyStep
      number: "4"
      Line { text: "Send a test notification and tap it on your phone. The tap tells this laptop the phone is connected, and only then are these settings saved." }
    }

    // Status ---------------------------------------------------------------------------------
    Rectangle {
      id: status
      width: parent.width
      height: statusColumn.implicitHeight + 2 * Style.space(12)
      visible: card.phase === "sending" || card.phase === "waiting" || card.phase === "connected"
        || card.phase === "no-tap" || card.phase === "error" || card.phase === "broken"
      radius: Style.cornerRadius

      // Color.warning is missing on Omarchy 4.5 (stable): urgent stands in. Delete the fallback once stable ships 4.6.
      readonly property color tone: card.phase === "connected" ? Commons.Color.accent
        : card.phase === "no-tap" ? (Commons.Color.warning ?? Commons.Color.urgent)
        : (card.phase === "error" || card.phase === "broken") ? Commons.Color.urgent
        : card.text

      color: Util.alpha(status.tone, card.busy ? 0.05 : 0.10)
      border.width: Math.max(1, Style.normalBorderWidth)
      border.color: Util.alpha(status.tone, card.busy ? 0.2 : 0.5)

      Column {
        id: statusColumn
        x: Style.space(12)
        y: Style.space(12)
        width: parent.width - 2 * Style.space(12)
        spacing: Style.space(6)

        Row {
          width: parent.width
          spacing: Style.space(10)

          // Busy: three dots that breathe in turn. Otherwise a glyph for the outcome.
          Item {
            id: mark
            width: Style.space(24)
            height: headline.implicitHeight

            Row {
              anchors.centerIn: parent
              spacing: Style.space(3)
              visible: card.busy
              Repeater {
                model: 3
                Rectangle {
                  required property int index
                  width: Style.space(5)
                  height: width
                  radius: width / 2
                  color: card.text
                  opacity: 0.3
                  SequentialAnimation on opacity {
                    running: card.busy && !Style.reduceMotion
                    loops: Animation.Infinite
                    PauseAnimation { duration: index * 180 }
                    NumberAnimation { to: 1; duration: 360; easing.type: Easing.OutCubic }
                    NumberAnimation { to: 0.3; duration: 540; easing.type: Easing.OutCubic }
                    PauseAnimation { duration: (2 - index) * 180 }
                  }
                }
              }
            }

            Text {
              anchors.centerIn: parent
              visible: !card.busy
              textFormat: Text.PlainText
              text: card.phase === "connected" ? "\u{F012C}" : card.phase === "no-tap" ? "\u{F0026}" : "\u{F0028}"
              color: status.tone
              font.family: card.sans
              font.pixelSize: Style.font.heading
            }
          }

          Line {
            id: headline
            width: parent.width - mark.width - parent.spacing
            font.pixelSize: Style.font.title
            font.bold: true
            color: card.busy ? card.text : status.tone
            text: card.phase === "sending" ? "Sending a test notification…"
              : card.phase === "waiting" ? "Tap the notification on your phone"
              : card.phase === "connected" ? "Connected"
              : card.phase === "no-tap" ? "No tap arrived"
              : card.phase === "error" ? "Couldn’t send the test"
              : card.phase === "broken" ? "passkey-push isn’t ready"
              : ""
          }
        }

        Column {
          x: mark.width + Style.space(10)
          width: parent.width - x
          spacing: Style.space(4)

          Line {
            visible: text !== ""
            color: card.text
            text: card.phase === "waiting" ? "Waiting up to 2 minutes."
              : card.phase === "connected" && card.app === "bark"
                ? (card.restarted
                  ? "Bark received the notification and opened its link. The settings are saved, and sign-in links now go to Bark. You can close the page it opened."
                  : "Bark received the notification and opened its link, and the settings are saved. Restart passkey-push to use them: systemctl --user restart passkey-push.service")
              : card.phase === "connected" ? "Your phone received the notification and opened its link. You can close the page it opened."
              : card.phase === "no-tap" ? "Check that:"
              : card.phase === "error" ? card.message
              : card.phase === "broken" ? (card.message !== "" ? card.message : "Couldn’t start passkey-push. Run passkey-push pair in a terminal.")
              : ""
          }

          Repeater {
            model: card.phase !== "no-tap" ? []
              : card.app === "bark" ? [
                "the notification arrived. “Decryption Failed” means Bark’s Encryption Settings don’t match " + card.algorithm + ", " + card.mode + " and the key above",
                "Bark may send notifications (Settings > Notifications > Bark)",
                "Focus or Do Not Disturb isn’t hiding it"
              ] : [
                "the topic in ntfy matches the one above exactly",
                "ntfy may send notifications (Settings > Notifications > ntfy)",
                "Focus or Do Not Disturb isn’t hiding it"
              ]
            Line {
              required property string modelData
              text: "•  " + modelData
            }
          }
        }
      }
    }

    // Buttons --------------------------------------------------------------------------------
    Item {
      width: parent.width
      height: closeButtonRow.height

      Button {
        id: backButton
        anchors.left: parent.left
        visible: card.app !== "" && !card.busy && card.phase !== "connected" && card.phase !== "broken"
        bordered: true
        fontSize: Style.font.subtitle
        horizontalPadding: Style.space(16)
        verticalPadding: Style.space(8)
        text: "Back"
        onClicked: card.backRequested()
      }

      Button {
        id: primaryButton
        anchors.right: parent.right
        visible: card.phase !== "broken" && !card.choosing
        enabled: !card.busy
        opacity: enabled ? 1 : 0.5
        bordered: true
        focusable: true
        hasCursor: enabled
        foreground: Commons.Color.accent
        fontSize: Style.font.subtitle
        horizontalPadding: Style.space(16)
        verticalPadding: Style.space(8)
        text: card.phase === "connected" ? "Done"
          : card.barkKeyStep ? "Next"
          : card.phase === "no-tap" ? "Send again"
          : card.phase === "error" ? "Try again"
          : card.app === "bark" ? "I’ve saved it, send a test"
          : "I’ve subscribed, send a test"
        onClicked: card.primary()
      }

      Button {
        id: closeButtonRow
        anchors.right: primaryButton.visible ? primaryButton.left : parent.right
        anchors.rightMargin: primaryButton.visible ? Style.space(8) : 0
        visible: card.phase !== "connected"
        bordered: true
        fontSize: Style.font.subtitle
        horizontalPadding: Style.space(16)
        verticalPadding: Style.space(8)
        text: "Close"
        onClicked: card.closeRequested()
      }
    }
  }
}
