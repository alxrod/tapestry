import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// The feedback card. It draws the form and status it is given and reports what the user
// does; Panel.qml owns the window, the state and the helper.
//
// Keyboard first: the title has focus on open; Tab and Shift+Tab move through title, details,
// the logs box, Send, Close and the Bug/Feature switch; Space or Enter presses what has focus;
// Ctrl+Enter sends from anywhere; Esc closes and keeps the draft.
BorderSurface {
  id: card

  property var strings: null
  property string reportKind: "bug"
  property string reportTitle: ""
  property string reportDetails: ""
  property bool attachLogs: false
  property bool preparing: false
  property var sources: []
  property string draftPath: ""
  property int draftBytes: 0
  property string stripState: ""
  property string statusIssue: ""
  property string statusUrl: ""
  property string statusError: ""
  property string statusDetail: ""
  property real statusNotBefore: 0
  property string statusId: ""
  property int waiting: 0
  property var entries: []
  property bool hasEndpoint: true
  property bool busy: false

  signal kindEdited(string k)
  signal titleEdited(string t)
  signal detailsEdited(string t)
  signal attachLogsEdited(bool on)
  signal sendRequested()
  signal retryRequested()
  signal discardRequested(string id)
  signal issueRequested()
  signal closeRequested()

  // For tests and the panel.
  readonly property alias titleField: titleInput
  readonly property alias detailsField: detailsInput

  readonly property color text: Commons.Color.popups.text
  readonly property color dim: Util.alpha(text, 0.62)
  readonly property color accent: Commons.Color.accent
  readonly property color warn: "#e06c75"
  readonly property string sans: Style.font.family
  readonly property int gap: Style.space(14)

  function t(key) { return strings ? strings.t(key) : key }

  function focusTitle() { titleInput.forceActiveFocus() }

  // Esc and Ctrl+Enter, wherever focus is. True when used.
  function handleKey(event) {
    if (event.key === Qt.Key_Escape) { closeRequested(); return true }
    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier)) {
      sendRequested()
      return true
    }
    return false
  }

  function size(bytes) {
    if (bytes < 1024) return t("size.bytes").arg(bytes)
    return t("size.kib").arg((bytes / 1024).toFixed(bytes < 10240 ? 1 : 0))
  }

  function invalidText(code) {
    if (code === "title_required" || code === "title_too_long" || code === "description_too_long")
      return t("invalid." + code)
    return t("invalid.other").arg(code)
  }

  function waitUntil(seconds) {
    return Qt.formatDateTime(new Date(seconds * 1000), "ddd h:mm AP")
  }

  width: 640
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
    lineHeight: 1.1
  }

  component Hint: Line {
    color: card.dim
    font.pixelSize: Style.font.bodySmall
  }

  // A focusable button: Space or Enter presses it, as a click does.
  component Chip: Rectangle {
    id: chip
    property string label: ""
    property bool selected: false
    property bool primary: false
    property bool enabledChip: true
    signal activated()
    activeFocusOnTab: true
    implicitWidth: chipText.implicitWidth + 2 * Style.space(14)
    implicitHeight: chipText.implicitHeight + 2 * Style.space(7)
    radius: Style.cornerRadius
    opacity: enabledChip ? 1 : 0.5
    readonly property bool lit: selected || primary || pointer.containsMouse
    color: Util.alpha(lit ? card.accent : card.text, selected || primary ? 0.18 : (pointer.containsMouse ? 0.08 : 0.04))
    border.width: Math.max(1, activeFocus ? 2 * Style.normalBorderWidth : Style.normalBorderWidth)
    border.color: activeFocus ? card.accent : Util.alpha(lit ? card.accent : card.text, lit ? 0.6 : 0.18)
    Keys.onPressed: function(event) {
      if (card.handleKey(event)) { event.accepted = true; return }
      if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
        if (chip.enabledChip) chip.activated()
        event.accepted = true
      }
    }
    Text {
      id: chipText
      anchors.centerIn: parent
      textFormat: Text.PlainText
      text: chip.label
      color: chip.selected || chip.primary ? card.accent : card.text
      font.family: card.sans
      font.pixelSize: Style.font.body
      font.bold: chip.selected || chip.primary
    }
    MouseArea {
      id: pointer
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: chip.enabledChip ? Qt.PointingHandCursor : Qt.ArrowCursor
      onClicked: if (chip.enabledChip) chip.activated()
    }
  }

  // A text box's frame: lit while the box has focus.
  component Frame: Rectangle {
    property bool lit: false
    width: parent ? parent.width : 0
    radius: Style.cornerRadius
    color: Util.alpha(card.text, 0.05)
    border.width: Math.max(1, lit ? 2 * Style.normalBorderWidth : Style.normalBorderWidth)
    border.color: lit ? card.accent : Util.alpha(card.text, 0.2)
  }

  Column {
    id: column
    x: card.contentLeftInset
    y: card.contentTopInset
    width: card.width - card.contentLeftInset - card.contentRightInset
    spacing: card.gap

    // The heading, and the Bug / Feature switch the entry point preset.
    Item {
      width: parent.width
      implicitHeight: Math.max(heading.implicitHeight, kindRow.implicitHeight)
      Text {
        id: heading
        anchors.left: parent.left
        anchors.right: kindRow.left
        anchors.rightMargin: Style.space(12)
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        elide: Text.ElideRight
        text: card.t(card.reportKind === "feature" ? "heading.feature" : "heading.bug")
        color: card.text
        font.family: card.sans
        font.pixelSize: Style.font.title
        font.bold: true
      }
      Row {
        id: kindRow
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        spacing: Style.space(6)
        Chip {
          id: bugChip
          label: card.t("type.bug")
          selected: card.reportKind === "bug"
          onActivated: card.kindEdited("bug")
          KeyNavigation.tab: featureChip
          KeyNavigation.backtab: closeButton
        }
        Chip {
          id: featureChip
          label: card.t("type.feature")
          selected: card.reportKind === "feature"
          onActivated: card.kindEdited("feature")
          KeyNavigation.tab: titleInput
          KeyNavigation.backtab: bugChip
        }
      }
    }

    // Title: required, at most 200 characters.
    Column {
      width: parent.width
      spacing: Style.space(6)
      Item {
        width: parent.width
        implicitHeight: titleLabel.implicitHeight
        Text {
          id: titleLabel
          textFormat: Text.PlainText
          text: card.t("field.title")
          color: card.dim
          font.family: card.sans
          font.pixelSize: Style.font.bodySmall
        }
        Text {
          anchors.right: parent.right
          textFormat: Text.PlainText
          text: card.t("field.count").arg(card.reportTitle.trim().length).arg(200)
          color: card.reportTitle.trim().length > 200 ? card.warn : card.dim
          font.family: card.sans
          font.pixelSize: Style.font.bodySmall
        }
      }
      Frame {
        lit: titleInput.activeFocus
        height: titleInput.implicitHeight + 2 * Style.space(10)
        TextInput {
          id: titleInput
          x: Style.space(12)
          width: parent.width - 2 * Style.space(12)
          anchors.verticalCenter: parent.verticalCenter
          text: card.reportTitle
          onTextEdited: card.titleEdited(text)
          color: card.text
          selectionColor: Style.selectionFill
          selectedTextColor: card.text
          selectByMouse: true
          clip: true
          font.family: card.sans
          font.pixelSize: Style.font.body
          activeFocusOnTab: true
          KeyNavigation.tab: detailsInput
          KeyNavigation.backtab: featureChip
          Keys.onPressed: function(event) { if (card.handleKey(event)) event.accepted = true }
          Text {
            anchors.fill: parent
            visible: titleInput.text === ""
            textFormat: Text.PlainText
            text: card.t(card.reportKind === "feature" ? "field.titleHint.feature" : "field.titleHint")
            color: Util.alpha(card.text, 0.4)
            font: titleInput.font
            elide: Text.ElideRight
          }
        }
      }
    }

    // Details: up to 10,000 characters, scrolling past a few lines.
    Column {
      width: parent.width
      spacing: Style.space(6)
      Text {
        textFormat: Text.PlainText
        text: card.t("field.description")
        color: card.dim
        font.family: card.sans
        font.pixelSize: Style.font.bodySmall
      }
      Frame {
        id: detailsFrame
        lit: detailsInput.activeFocus
        height: Math.round(Style.font.body * 1.4 * 6) + 2 * Style.space(10)
        Flickable {
          id: detailsFlick
          anchors.fill: parent
          anchors.margins: Style.space(10)
          anchors.leftMargin: Style.space(12)
          anchors.rightMargin: Style.space(12)
          contentWidth: width
          contentHeight: detailsInput.implicitHeight
          clip: true
          boundsBehavior: Flickable.StopAtBounds
          function ensureVisible(r) {
            if (contentY >= r.y) contentY = r.y
            else if (contentY + height <= r.y + r.height) contentY = r.y + r.height - height
          }
          TextEdit {
            id: detailsInput
            width: detailsFlick.width
            text: card.reportDetails
            onTextChanged: if (text !== card.reportDetails) card.detailsEdited(text)
            onCursorRectangleChanged: detailsFlick.ensureVisible(cursorRectangle)
            textFormat: TextEdit.PlainText
            wrapMode: TextEdit.Wrap
            color: card.text
            selectionColor: Style.selectionFill
            selectedTextColor: card.text
            selectByMouse: true
            font.family: card.sans
            font.pixelSize: Style.font.body
            activeFocusOnTab: true
            Keys.onPressed: function(event) {
              if (card.handleKey(event)) { event.accepted = true; return }
              // Tab moves on, as in every other field, rather than typing a tab.
              if (event.key === Qt.Key_Tab) { logsBox.forceActiveFocus(); event.accepted = true }
              else if (event.key === Qt.Key_Backtab) { titleInput.forceActiveFocus(); event.accepted = true }
            }
            Text {
              anchors.left: parent.left
              anchors.right: parent.right
              visible: detailsInput.text === ""
              textFormat: Text.PlainText
              wrapMode: Text.Wrap
              text: card.t(card.reportKind === "feature" ? "field.descriptionHint.feature" : "field.descriptionHint")
              color: Util.alpha(card.text, 0.4)
              font: detailsInput.font
            }
          }
        }
      }
    }

    // Attach Tapestry logs: off by default. The consent line says what that means; what is
    // always sent is said under it either way.
    Column {
      width: parent.width
      spacing: Style.space(6)
      Rectangle {
        id: logsBox
        width: logsRow.implicitWidth + 2 * Style.space(6)
        height: logsRow.implicitHeight + 2 * Style.space(4)
        radius: Style.cornerRadius
        color: "transparent"
        border.width: activeFocus ? Math.max(1, 2 * Style.normalBorderWidth) : 0
        border.color: card.accent
        activeFocusOnTab: true
        KeyNavigation.tab: sendButton
        KeyNavigation.backtab: detailsInput
        Keys.onPressed: function(event) {
          if (card.handleKey(event)) { event.accepted = true; return }
          if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            card.attachLogsEdited(!card.attachLogs)
            event.accepted = true
          }
        }
        Row {
          id: logsRow
          x: Style.space(6)
          anchors.verticalCenter: parent.verticalCenter
          spacing: Style.space(10)
          Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: Style.space(18)
            height: width
            radius: Math.max(2, Style.cornerRadius / 3)
            color: card.attachLogs ? card.accent : "transparent"
            border.width: Math.max(1, Style.normalBorderWidth)
            border.color: card.attachLogs ? card.accent : Util.alpha(card.text, 0.5)
            Text {
              anchors.centerIn: parent
              visible: card.attachLogs
              text: "✓"
              color: Commons.Color.popups.background
              font.pixelSize: Style.font.bodySmall
              font.bold: true
            }
          }
          Text {
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            text: card.t("logs.label")
            color: card.text
            font.family: card.sans
            font.pixelSize: Style.font.body
          }
        }
        MouseArea {
          anchors.fill: parent
          cursorShape: Qt.PointingHandCursor
          onClicked: { logsBox.forceActiveFocus(); card.attachLogsEdited(!card.attachLogs) }
        }
      }
      Hint { text: card.t("logs.consent") }
      Hint { text: card.t("logs.alsoSent") }

      // What the logs are, once ticked: each source, then the file that is exactly what is sent.
      Column {
        width: parent.width
        visible: card.attachLogs
        spacing: Style.space(4)
        topPadding: Style.space(4)
        Hint {
          visible: card.preparing
          text: card.t("logs.preparing")
        }
        Repeater {
          model: card.preparing ? [] : card.sources
          delegate: Item {
            required property var modelData
            width: parent ? parent.width : 0
            implicitHeight: Math.max(pathText.implicitHeight, factsText.implicitHeight)
            Text {
              id: pathText
              anchors.left: parent.left
              anchors.right: factsText.left
              anchors.rightMargin: Style.space(10)
              textFormat: Text.PlainText
              elide: Text.ElideMiddle
              text: modelData.shown_path
              color: modelData.present ? card.text : card.dim
              font.family: card.sans
              font.pixelSize: Style.font.bodySmall
            }
            Text {
              id: factsText
              anchors.right: parent.right
              textFormat: Text.PlainText
              text: modelData.present
                ? card.t("logs.source").arg(modelData.lines).arg(card.size(modelData.bytes)).arg(modelData.redactions)
                : card.t("logs.notPresent")
              color: card.dim
              font.family: card.sans
              font.pixelSize: Style.font.bodySmall
            }
          }
        }
        Hint {
          visible: !card.preparing && card.draftPath !== ""
          topPadding: Style.space(4)
          text: card.t("logs.file")
        }
        TextEdit {
          visible: !card.preparing && card.draftPath !== ""
          width: parent.width
          readOnly: true
          selectByMouse: true
          textFormat: TextEdit.PlainText
          wrapMode: TextEdit.WrapAnywhere
          text: card.draftPath + "  (" + card.size(card.draftBytes) + ")"
          color: card.text
          selectionColor: Style.selectionFill
          selectedTextColor: card.text
          font.family: card.sans
          font.pixelSize: Style.font.bodySmall
        }
      }
    }

    // The status strip: what happened to the last report, and what is still waiting.
    Rectangle {
      id: strip
      width: parent.width
      visible: card.stripState !== "" || card.entries.length > 0
      height: visible ? stripColumn.implicitHeight + 2 * Style.space(10) : 0
      radius: Style.cornerRadius
      color: Util.alpha(card.stripState === "rejected" || card.stripState === "invalid" ? (card.warn) : card.accent, 0.08)
      border.width: Math.max(1, Style.normalBorderWidth)
      border.color: Util.alpha(card.text, 0.14)

      Column {
        id: stripColumn
        x: Style.space(12)
        y: Style.space(10)
        width: parent.width - 2 * Style.space(12)
        spacing: Style.space(6)

        Item {
          width: parent.width
          visible: card.stripState !== ""
          implicitHeight: Math.max(statusText.implicitHeight, statusActions.implicitHeight)
          Text {
            id: statusText
            anchors.left: parent.left
            anchors.right: statusActions.left
            anchors.rightMargin: Style.space(10)
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            font.family: card.sans
            font.pixelSize: Style.font.body
            font.bold: card.stripState === "filed" || card.stripState === "received"
            font.underline: card.stripState === "filed" && card.statusUrl !== "" && issueMouse.containsMouse
            color: card.stripState === "filed" && card.statusUrl !== "" ? card.accent : card.text
            text: {
              switch (card.stripState) {
              case "sending": return card.t("status.sending")
              case "filed": return card.t("status.filed").arg(card.statusIssue)
              case "received": return card.t("status.received")
              case "queued": return card.t("status.queued").arg(Math.max(1, card.waiting))
              case "rejected": return card.t("status.rejected").arg(card.statusDetail || card.statusError)
              case "invalid": return card.invalidText(card.statusError)
              }
              return ""
            }
            MouseArea {
              id: issueMouse
              anchors.fill: parent
              enabled: card.stripState === "filed" && card.statusUrl !== ""
              hoverEnabled: true
              cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
              onClicked: card.issueRequested()
            }
          }
          Row {
            id: statusActions
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: Style.space(6)
            Chip {
              visible: card.stripState === "queued"
              label: card.t("button.retry")
              enabledChip: !card.busy
              onActivated: card.retryRequested()
            }
            Chip {
              visible: card.stripState === "rejected" && card.statusId !== ""
              label: card.t("button.discard")
              onActivated: card.discardRequested(card.statusId)
            }
          }
        }
        Hint {
          visible: card.stripState === "queued" && (card.statusError === "no_endpoint" || !card.hasEndpoint)
          text: card.t("status.noEndpoint")
        }
        Hint {
          visible: card.stripState === "queued" && card.statusNotBefore * 1000 > Date.now()
          text: card.t("status.wait").arg(card.waitUntil(card.statusNotBefore))
        }

        // Every report still in the outbox, the one above included.
        Hint {
          visible: card.entries.length > 0
          topPadding: card.stripState !== "" ? Style.space(4) : 0
          text: card.t("pending.heading")
          font.bold: true
        }
        Repeater {
          model: card.entries
          delegate: Item {
            required property var modelData
            width: parent ? parent.width : 0
            implicitHeight: Math.max(entryText.implicitHeight, entryDiscard.visible ? entryDiscard.implicitHeight : 0)
            Text {
              id: entryText
              anchors.left: parent.left
              anchors.right: entryDiscard.left
              anchors.rightMargin: Style.space(10)
              anchors.verticalCenter: parent.verticalCenter
              textFormat: Text.PlainText
              elide: Text.ElideRight
              text: modelData.title + " — " + (modelData.state === "rejected"
                ? card.t("pending.rejected").arg(modelData.detail || modelData.error)
                : card.t("pending.waiting"))
              color: card.dim
              font.family: card.sans
              font.pixelSize: Style.font.bodySmall
            }
            Chip {
              id: entryDiscard
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              visible: modelData.state === "rejected"
              label: card.t("button.discard")
              onActivated: card.discardRequested(modelData.id)
            }
          }
        }
      }
    }

    // The keys, and Close / Send.
    Item {
      width: parent.width
      implicitHeight: Math.max(keysHint.implicitHeight, buttons.implicitHeight)
      Text {
        id: keysHint
        anchors.left: parent.left
        anchors.right: buttons.left
        anchors.rightMargin: Style.space(12)
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        text: card.t("keys")
        color: card.dim
        font.family: card.sans
        font.pixelSize: Style.font.bodySmall
      }
      Row {
        id: buttons
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        spacing: Style.space(8)
        Chip {
          id: closeButton
          label: card.t("button.close")
          onActivated: card.closeRequested()
          KeyNavigation.tab: bugChip
          KeyNavigation.backtab: sendButton
        }
        Chip {
          id: sendButton
          label: card.t("button.send")
          primary: true
          enabledChip: !card.busy
          onActivated: card.sendRequested()
          KeyNavigation.tab: closeButton
          KeyNavigation.backtab: logsBox
        }
      }
    }
  }
}
