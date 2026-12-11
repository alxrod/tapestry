// Omarchy's own notification service, unchanged, except where the deck sits: top-center under
// the clock while the bar is gathered around it for XREAL glasses (`tapestry bar glasses`
// marks those bar entries "canvasGlasses"). The surface stays anchored right and only gets a
// wider right margin, so nothing is remapped. Installed by `tapestry enable`.
//
// And on the glasses the deck keeps inside the tapestry plugin's safe area, clear of the black
// fade at the screen's sides: $XDG_RUNTIME_DIR/tapestry/safe-area.json, by screen name,
// { left, top, right, bottom, reach } in logical px (all 0 off the glasses). In its top-right
// corner the deck takes the right inset and, being within `reach` of the side, the top one;
// centered under the clock it is far from both sides and needs neither.
//
// The marks are read from shell.json itself: the bar config the shell hands plugins lags one
// change behind (it is published from onShellConfigChanged, before shell.barConfig follows).
//
// And passkey-push's sign-in notification gets through quiet (Do Not Disturb, or a fullscreen
// window): on the glasses it stands in for the hidden QR window, with the only Cancel on screen,
// and the user started that sign-in a moment ago. Everything else keeps Omarchy's rule.
// tests/notifications_quiet_test.sh checks it against the installed Omarchy plugin.
//
// And with tapestry's Map open, a click on a notification takes focus mode with only the
// sender's window (`hyprctl tapestry-map window ADDR`): the Map glides to its card first. On any
// answer but `ok` (no Map open on that window's tapestry, a window on another workspace, an
// agent's window, an older plugin) Omarchy focuses it as always.
import QtQuick
import Quickshell
import Quickshell.Hyprland
import Quickshell.Io
import qs.Commons
import "file:///usr/share/omarchy/shell/plugins/notifications" as Omarchy
import "file:///usr/share/omarchy/shell/plugins/notifications/Delivery.js" as Delivery

Omarchy.Service {
  id: canvasNotifications
  property bool centered: false

  FileView {
    path: Quickshell.env("HOME") + "/.config/omarchy/shell.json"
    watchChanges: true
    printErrors: false
    onFileChanged: reload()
    onLoaded: canvasNotifications.centered = text().indexOf('"canvasGlasses"') !== -1
    onLoadFailed: canvasNotifications.centered = false
  }

  property var safeAreas: ({})

  FileView {
    path: (Quickshell.env("XDG_RUNTIME_DIR") || "/nonexistent") + "/tapestry/safe-area.json"
    watchChanges: true
    printErrors: false
    onFileChanged: reload()
    onLoaded: {
      try { canvasNotifications.safeAreas = JSON.parse(text()) || {} } catch (e) { canvasNotifications.safeAreas = {} }
    }
    onLoadFailed: canvasNotifications.safeAreas = {}
  }

  // Omarchy's Service.qml asks Delivery.quietReason, through its own import of Delivery.js,
  // whether a card shows, and this file can't override that call. So the exception is wrapped
  // around the very script instance it calls. Each URL a script is loaded under is a separate
  // instance, and a shell may load Omarchy's files under another URL than this file's import
  // names: Omarchy's shell (OmarchyLoadPatch) loads them as qs://, not file://. So the URL is
  // the one Omarchy's Service.qml was compiled from, as a Component declared in it reports it
  // (Qt.resolvedUrl would hand back file:// again), and a small helper imports Delivery.js
  // relative to it, as that file does. The helper is this service's child: it unwraps when the
  // service goes, and only its own wrap, so a reload that makes the next copy before dropping
  // this one keeps the next copy's.
  property QtObject quietException: null

  function omarchyServiceUrl() {
    var path = function(url) { return String(url).replace(/^[a-z]+:\/\//, "") }
    var ownDir = path(Qt.resolvedUrl("."))
    var objects = canvasNotifications.data
    for (var i = 0; i < objects.length; i++) {
      var candidates = [objects[i], objects[i].delegate]
      for (var c = 0; c < candidates.length; c++) {
        var component = candidates[c]
        if (!component || String(component).indexOf("QQmlComponent") !== 0) continue
        var url = String(component.url)
        if (/\.qml$/.test(url) && path(url).indexOf(ownDir) !== 0) return url
      }
    }
    return ""
  }

  Component.onCompleted: {
    var url = omarchyServiceUrl()
    if (!url) {
      console.warn("tapestry.notifications: Omarchy's notification service not found; passkey-push stays quiet")
      return
    }
    quietException = Qt.createQmlObject(
      'import QtQml\n' +
      'import "Delivery.js" as Delivery\n' +
      'QtObject {\n' +
      '  property var wrap: null\n' +
      '  Component.onCompleted: {\n' +
      '    var omarchy = Delivery.quietReason.omarchy || Delivery.quietReason\n' +
      '    var w = function(row, doNotDisturb, fullscreen) {\n' +
      '      if (String((row && row.app) || "") === "passkey-push") return ""\n' +
      '      return omarchy(row, doNotDisturb, fullscreen)\n' +
      '    }\n' +
      '    w.omarchy = omarchy\n' +
      '    Delivery.quietReason = w\n' +
      '    wrap = w\n' +
      '  }\n' +
      '  Component.onDestruction: {\n' +
      '    if (wrap && Delivery.quietReason === wrap) Delivery.quietReason = wrap.omarchy\n' +
      '  }\n' +
      '}\n',
      canvasNotifications, url.replace(/[^\/]*$/, "TapestryQuietException.qml"))
  }

  // Omarchy's click focuses the sender's window here, found by pid or source, or raised by the
  // sender after its default action. Tapestry is asked first; its `ok` means it took the window.
  function focusWindow(win) {
    if (!win || !/^0x[0-9a-f]+$/i.test(String(win.address || ""))) return
    // A click while tapestry is still answering an earlier one: this newer choice wins, so the
    // earlier one's fallback is dropped (else an `ignored` arriving after it would focus that one).
    if (mapBring.running) { mapBring.win = null; omarchyFocusWindow(win); return }
    mapBring.win = win
    mapBring.answer = ""
    mapBring.command = ["hyprctl", "tapestry-map", "window", String(win.address)]
    mapBring.running = true
  }
  // Omarchy's own focusWindow (QML has no super call): by address, as a class is not an identity.
  function omarchyFocusWindow(win) {
    Hyprland.dispatch('hl.dsp.focus({window = hl.get_window("address:' + win.address + '")})')
  }
  Process {
    id: mapBring
    property var win: null
    property string answer: ""
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: mapBring.answer = text
    }
    onExited: function(exitCode, exitStatus) {
      var win = mapBring.win
      mapBring.win = null
      if (win && mapBring.answer.trim() !== "ok") canvasNotifications.omarchyFocusWindow(win)
    }
  }

  function marginsFor(screenName) {
    var m = Delivery.deckMargins(barPosition, Delivery.barThickness(barRef, screenName, defaultBarSize), Style.gapsOut)
    if (centered) {
      var screen = Quickshell.screens.find(function(s) { return String(s.name) === screenName })
      if (screen) m = { top: m.top, right: Math.max(m.right, Math.round((screen.width - notificationWidth) / 2)) }
    }
    var safe = canvasNotifications.safeAreas[screenName]
    if (!safe) return m
    var right = Math.max(m.right, Number(safe.right) || 0)
    return { top: right < (Number(safe.reach) || 0) ? Math.max(m.top, Number(safe.top) || 0) : m.top, right: right }
  }
}
