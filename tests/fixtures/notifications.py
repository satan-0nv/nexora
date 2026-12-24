"""Stands in for the desktop: writes down each notification, and can click on one.

Usage: notifications.py LOG    then write "ID ACTION" in LOG.click
"""
import json
import os
import sys

from gi.repository import Gio, GLib

log = sys.argv[1]
xml = """<node><interface name="org.freedesktop.Notifications">
<method name="Notify"><arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/>
<arg type="s" direction="in"/><arg type="as" direction="in"/><arg type="a{sv}" direction="in"/><arg type="i" direction="in"/><arg type="u" direction="out"/></method>
<signal name="ActionInvoked"><arg type="u"/><arg type="s"/></signal><signal name="NotificationClosed"><arg type="u"/><arg type="u"/></signal>
</interface></node>"""
count = 0


def called(bus, sender, path, interface, method, values, invocation):
    global count
    count += 1
    _, _, icon, title, body, actions, hints, _ = values.unpack()
    with open(log, "a", encoding="utf-8") as file:
        file.write(json.dumps({"id": count, "icon": icon, "title": title, "body": body, "actions": actions, "urgency": hints.get("urgency")}, ensure_ascii=False) + "\n")
    invocation.return_value(GLib.Variant("(u)", (count,)))


def look(bus):
    click = log + ".click"
    if os.path.exists(click):
        with open(click, encoding="utf-8") as file:
            number, action = file.read().split()
        os.remove(click)
        bus.emit_signal(None, "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "ActionInvoked", GLib.Variant("(us)", (int(number), action)))
    return True


def ready(bus, name):
    bus.register_object("/org/freedesktop/Notifications", Gio.DBusNodeInfo.new_for_xml(xml).interfaces[0], called, None, None)
    GLib.timeout_add(200, look, bus)


Gio.bus_own_name(Gio.BusType.SESSION, "org.freedesktop.Notifications", Gio.BusNameOwnerFlags.NONE, ready, None, None)
GLib.MainLoop().run()
