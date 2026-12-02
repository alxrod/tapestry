#!/usr/bin/env python3
# Owns com.superwhisper.ShellOverlay from the first frame until EOF/SIGTERM (exit releases it).
# stdin: one "OUTPUT X Y W H" line per change; output-local logical px (QML scene coords).
import sys
from gi.repository import Gio, GLib
XML = '<node><interface name="com.superwhisper.ShellOverlay"><property name="Frame" type="(siiii)" access="read"/></interface></node>'
PATH, IFACE = "/com/superwhisper/ShellOverlay", "com.superwhisper.ShellOverlay"
st = {"frame": None, "bus": None}
def on_bus(conn, _):
    st["bus"] = conn
    conn.register_object(PATH, Gio.DBusNodeInfo.new_for_xml(XML).interfaces[0], None, lambda *a: st["frame"], None)
def on_line(ch, _):
    line = ch.readline()
    if not line: loop.quit(); return False
    n, *xywh = line.split()
    st["frame"] = GLib.Variant("(siiii)", (n, *(round(float(v)) for v in xywh)))
    if st["bus"] is None:   # own only once a valid frame exists: owned + no frame hides the glow
        st["bus"] = False
        Gio.bus_own_name(Gio.BusType.SESSION, IFACE, Gio.BusNameOwnerFlags.NONE, on_bus, None, None)
    elif st["bus"]:
        st["bus"].emit_signal(None, PATH, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                              GLib.Variant("(sa{sv}as)", (IFACE, {"Frame": st["frame"]}, [])))
    return True
GLib.io_add_watch(GLib.IOChannel.unix_new(0), GLib.PRIORITY_DEFAULT, GLib.IO_IN | GLib.IO_HUP, on_line)
loop = GLib.MainLoop(); loop.run()
