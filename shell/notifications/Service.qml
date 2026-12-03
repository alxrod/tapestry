// Omarchy's own notification service, unchanged, except where the deck sits: top-center under
// the clock while the bar is gathered around it for XREAL glasses (`tapestry bar glasses`
// marks those bar entries "canvasGlasses"). The surface stays anchored right and only gets a
// wider right margin, so nothing is remapped. Installed by `tapestry enable`.
//
// The marks are read from shell.json itself: the bar config the shell hands plugins lags one
// change behind (it is published from onShellConfigChanged, before shell.barConfig follows).
//
// And passkey-push's sign-in notification gets through quiet (Do Not Disturb, or a fullscreen
// window): on the glasses it stands in for the hidden QR window, with the only Cancel on screen,
// and the user started that sign-in a moment ago. Everything else keeps Omarchy's rule.
// tests/notifications_quiet_test.sh checks it against the installed Omarchy plugin.
import QtQuick
import Quickshell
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

  // Delivery.js is a shared library (Omarchy's Service.qml imports the same file), so wrapping its
  // quietReason here changes the one the service calls. The wrap remembers Omarchy's function,
  // never wraps twice, and is taken off again when this service unloads.
  Component.onCompleted: {
    var omarchy = Delivery.quietReason.omarchy || Delivery.quietReason
    var wrapped = function(row, doNotDisturb, fullscreen) {
      if (String((row && row.app) || "") === "passkey-push") return ""
      return omarchy(row, doNotDisturb, fullscreen)
    }
    wrapped.omarchy = omarchy
    Delivery.quietReason = wrapped
  }
  Component.onDestruction: {
    if (Delivery.quietReason.omarchy) Delivery.quietReason = Delivery.quietReason.omarchy
  }

  function marginsFor(screenName) {
    var m = Delivery.deckMargins(barPosition, Delivery.barThickness(barRef, screenName, defaultBarSize), Style.gapsOut)
    if (!centered) return m
    var screen = Quickshell.screens.find(function(s) { return String(s.name) === screenName })
    return { top: m.top, right: screen ? Math.max(m.right, Math.round((screen.width - notificationWidth) / 2)) : m.right }
  }
}
