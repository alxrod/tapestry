import QtQuick
import Quickshell
import qs.Commons
import "file:///usr/share/omarchy/shell/plugins/menu" as Stock

// Omnibar: the stock Omarchy menu, inherited whole; its card is placed and its
// rows drawn here, and shape() decides which rows show. Edit, then `omarchy restart shell`.
Stock.Menu {
  id: bar

  // ---- placement -------------------------------------------------------
  property string monitor: ""          // output name; "" = focused (stock)
  property real alignX: 0.5            // 0 = left edge .. 1 = right edge
  property real alignY: 1              // 0 = top edge .. 1 = bottom edge
  property real offsetX: 0             // px, or between -1 and 1 for a fraction of the screen width
  property real offsetY: -0.05         // px, or between -1 and 1 for a fraction of the screen height
  property real widthSpec: 760         // px, or <= 1 for a fraction of the screen
  property bool resultsUp: true        // input at the bottom, best match nearest it
  property real maxRowsFraction: 0.6   // results list is at most this share of the screen height
  scrim: "transparent"                 // screen behind does not dim

  // ---- skin ------------------------------------------------------------
  // Colors follow the theme (menu.* in colors.toml) until set here, e.g.
  // background: "#e01e1e2e"; foreground: "#cdd6f4"; border: "#89b4fa"
  // selectedBackground: "#45475a"; selectedText: "#ffffff"; fontFamily: "JetBrainsMono Nerd Font"
  baseRowHeight: 40
  detailRowHeight: 52
  rowSpacing: 2
  contentMargin: 10
  property int radius: 14
  property int inputPx: 22
  property int labelPx: 15
  property int detailPx: 11
  property int iconPx: 18

  // ---- results ---------------------------------------------------------
  // Return the rows to show. ctx = { mode, menu, filter }. Hide/cap with filter/slice,
  // pin with splice or a sort that tiebreaks on index (QV4 sort is unstable), rename by
  // setting fields (rows are rebuilt each time). Inject { itemId, label, icon, action } or
  // { kind: "link", target } only when ctx.mode is "menu" (dmenu modes return the label).
  function shape(rows, ctx) { return rows }
  // The root menu opens as just the input: tap Shift to show or hide its options.
  // Typing searches them either way. Shown options reset when the omnibar closes.
  property bool defaultsShown: false
  readonly property bool collapsed: mode === "menu" && activeMenu === "root" && !filterText.trim() && !defaultsShown
  Connections { target: bar; function onOpenedChanged() { if (!bar.opened) bar.defaultsShown = false } }
  Translations { id: strings; directory: Qt.resolvedUrl("i18n") }
  Text {                                 // right-aligned hint in the empty search line
    id: shiftHint
    textFormat: Text.PlainText
    text: strings.t("shiftHint")
    visible: !!bar.ui.header && bar.mode === "menu" && bar.activeMenu === "root" && !bar.filterText
    anchors.right: parent ? parent.right : undefined
    anchors.rightMargin: Style.space(12)
    anchors.verticalCenter: parent ? parent.verticalCenter : undefined
    color: bar.foreground
    opacity: 0.45
    font.family: bar.fontFamily
    font.pixelSize: bar.labelPx
  }
  onDisplayRowsChanged: {
    var rows = bar.displayRows, out = bar.collapsed ? [] : bar.shape(rows.slice(), { mode: bar.mode, menu: bar.activeMenu, filter: bar.filterText.trim() })
    if (!Array.isArray(out)) { console.warn("omnibar: shape() must return an array"); return }
    rows.length = 0
    for (var i = 0; i < out.length; i++) rows.push(out[i])
  }

  // ---- reach into the stock card --------------------------------------
  property var ui: ({})                // panel, card, list, input, header once found
  function child(list, p) { return Array.prototype.find.call(list || [], function(o) { return !!o && p in o }) }
  Component.onCompleted: {
    var panel = child(bar.data, "effectiveCardTop"), card = panel && child(panel.contentItem.children, "contentTopInset")
    var column = card && child(card.children, "spacing"), header = column && column.children[0]
    var input = header && child(header.children, "keyHandler"), list = column && child(column.children[1].children, "positionViewAtIndex")
    var api = ["activateIndex", "selectFromPointer", "altVariantFor", "labelFor", "rowHeightForDetail", "select", "rebuildDisplay", "rowListHeight", "dmenuRowListHeight"].every(function(f) { return typeof bar[f] === "function" })
    if (!list || !input || !api) { console.warn("omnibar: stock menu changed; showing the stock look"); return }
    bar.cardWidth = Qt.binding(function() { return Math.min(bar.widthSpec <= 1 ? Math.round(panel.width * bar.widthSpec) : bar.widthSpec, panel.width - Style.gapsOut * 2) })
    card.anchors.horizontalCenter = undefined
    function px(v, size) { return Math.abs(v) < 1 ? v * size : v }
    card.x = Qt.binding(function() { return Math.round((panel.width - card.width) * bar.alignX + px(bar.offsetX, panel.width)) })
    // Stock caps the card at the top it froze on the first keystroke (centered); ignore that.
    card.height = Qt.binding(function() { return Math.min(bar.cardHeight, panel.height - Style.gapsOut * 2) })
    card.y = Qt.binding(function() { return Math.round((panel.height - card.height) * bar.alignY + px(bar.offsetY, panel.height)) })
    card.radius = Qt.binding(function() { return bar.radius })
    input.font.pixelSize = Qt.binding(function() { return bar.inputPx })
    var hint = child(header.children, "textFormat")      // placeholder Text
    if (hint) hint.font.pixelSize = Qt.binding(function() { return bar.inputPx })
    if (bar.resultsUp) {
      header.parent = card; header.parent = column        // search line to the bottom
      list.verticalLayoutDirection = ListView.BottomToTop
    }
    input.Keys.forwardTo = [upDown, input.keyHandler]     // our keys first, then stock's
    var rowsBox = list.parent, spacing = bar.contentSpacing         // collapsed: input only
    rowsBox.visible = Qt.binding(function() { return !bar.collapsed })
    bar.contentSpacing = Qt.binding(function() { return bar.collapsed ? 0 : spacing })
    bar.visibleRowsHeight = Qt.binding(function() {
      return bar.collapsed ? 0 : bar.dmenuActive ? bar.dmenuRowListHeight(bar.layoutSerial, bar.filterText) : bar.rowListHeight(bar.layoutSerial, bar.filterText, bar.searchDivider)
    })
    panel.shownChanged.connect(function() {               // runs after stock picks the focused output
      if (!panel.shown || !bar.monitor) return
      var s = Quickshell.screens.find(function(x) { return x.name === bar.monitor }) || null
      try { panel.targetScreen = s || panel.targetScreen } // 4.6.0rc1: screen follows targetScreen
      catch (e) { panel.screen = s }                      // newer: targetScreen is read-only and follows screen; null = focused
    })
    list.delegate = rowDelegate
    shiftHint.parent = header
    ui = { panel: panel, card: card, list: list, input: input, header: header }
  }
  // Stock caps the list at the height it had on the first keystroke, which is 0 while
  // collapsed; cap it by screen height instead.
  function availableRowsHeight() { return Math.round((bar.ui.panel ? bar.ui.panel.height : 800) * bar.maxRowsFraction) }
  Item {
    id: upDown
    property bool shiftTap: false        // Shift pressed and released with no other key
    Keys.onPressed: function(e) {
      upDown.shiftTap = e.key === Qt.Key_Shift
      var step = !bar.resultsUp ? 0 : e.key === Qt.Key_Up ? 1 : e.key === Qt.Key_Down ? -1 : e.key === Qt.Key_PageUp ? 6 : e.key === Qt.Key_PageDown ? -6 : 0
      if (step && !bar.deleteConfirmOpen) { bar.select(step); e.accepted = true }   // Up walks away from the input
    }
    Keys.onReleased: function(e) {
      var tap = e.key === Qt.Key_Shift && upDown.shiftTap
      upDown.shiftTap = false
      if (tap && bar.mode === "menu" && bar.activeMenu === "root" && !bar.filterText.trim()) {
        bar.defaultsShown = !bar.defaultsShown
        bar.rebuildDisplay()
      }
    }
  }

  Component {
    id: rowDelegate
    Rectangle {
      id: row
      required property int index
      required property string itemId
      required property string kind
      required property string icon
      required property string iconFont
      required property string appIcon
      required property string label
      required property string detail
      required property bool disabled
      readonly property bool cur: bar.cursorActive && index === bar.selectedIndex
      readonly property var alt: bar.altHeld && kind === "action" ? bar.altVariantFor(itemId) : null
      width: ListView.view.width
      height: bar.rowHeightForDetail(detail)
      radius: Math.max(0, bar.radius - 4)
      opacity: disabled ? 0.4 : 1
      color: cur ? bar.selectedBackground : "transparent"
      Text {
        textFormat: Text.PlainText
        x: 10; width: 28; anchors.verticalCenter: parent.verticalCenter
        visible: kind !== "app"
        text: row.alt ? row.alt.icon : row.icon
        font.family: (row.alt ? row.alt.iconFont : row.iconFont) || bar.fontFamily
        font.pixelSize: bar.iconPx
        color: row.cur ? bar.selectedText : bar.foreground
      }
      Image {
        x: 10; width: bar.iconPx; height: bar.iconPx; anchors.verticalCenter: parent.verticalCenter
        sourceSize: Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)  // decode small, not 512 px
        visible: kind === "app"
        source: kind === "app" && bar.appLibrary ? bar.appLibrary.iconSource(row.appIcon) : ""
        asynchronous: true
      }
      Column {
        x: 44; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 60
        Text { textFormat: Text.PlainText; width: parent.width; elide: Text.ElideRight; text: row.alt ? bar.labelFor(row.alt) : row.label; color: row.cur ? bar.selectedText : bar.foreground; font.family: bar.fontFamily; font.pixelSize: bar.labelPx }
        Text { textFormat: Text.PlainText; width: parent.width; elide: Text.ElideRight; text: row.detail; visible: (bar.filterText || row.kind === "dmenu") && row.detail.length > 0; color: bar.foreground; opacity: 0.55; font.family: bar.fontFamily; font.pixelSize: bar.detailPx }
      }
      Text { textFormat: Text.PlainText; anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter; text: (kind === "menu" || kind === "link") ? "›" : ""; color: bar.foreground; opacity: 0.4; font.pixelSize: bar.labelPx }
      MouseArea {
        id: ma
        anchors.fill: parent
        hoverEnabled: true
        onEntered: bar.selectFromPointer(row.index, row, { x: ma.mouseX, y: ma.mouseY })
        onPositionChanged: function(m) { bar.selectFromPointer(row.index, row, m) }
        onClicked: function(m) {
          if (row.disabled) return
          bar.altHeld = (m.modifiers & Qt.AltModifier) !== 0
          bar.cursorActive = true; bar.selectedIndex = row.index
          bar.activateIndex(row.index, ma.mapToItem(null, m.x, m.y))
        }
      }
    }
  }
}
