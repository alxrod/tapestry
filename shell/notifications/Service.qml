// Omarchy's own notification service, unchanged, except where the deck sits: top-center under
// the clock while the bar is gathered around it for XREAL glasses (`omarchy-canvas bar glasses`
// marks those bar entries "canvasGlasses"). The surface stays anchored right and only gets a
// wider right margin, so nothing is remapped. Installed by `omarchy-canvas enable`.
//
// The marks are read from shell.json itself: the bar config the shell hands plugins lags one
// change behind (it is published from onShellConfigChanged, before shell.barConfig follows).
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

  function marginsFor(screenName) {
    var m = Delivery.deckMargins(barPosition, Delivery.barThickness(barRef, screenName, defaultBarSize), Style.gapsOut)
    if (!centered) return m
    var screen = Quickshell.screens.find(function(s) { return String(s.name) === screenName })
    return { top: m.top, right: screen ? Math.max(m.right, Math.round((screen.width - notificationWidth) / 2)) : m.right }
  }
}
