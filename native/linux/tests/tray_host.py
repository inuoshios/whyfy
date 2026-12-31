#!/usr/bin/env python3
"""Minimal StatusNotifierWatcher tray host for the Linux live UI proof.

`serve` owns org.kde.StatusNotifierWatcher on the session bus and records the
StatusNotifierItem service the app registers. The client commands read the
item title and DBusMenu layout and send menu clicks, so tests drive the real
app's tray without a desktop panel.
"""
import argparse
import json
import os
import sys
import time

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

WATCHER_NAME = "org.kde.StatusNotifierWatcher"
WATCHER_PATH = "/StatusNotifierWatcher"
WATCHER_IFACE = "org.kde.StatusNotifierWatcher"
PROPS_IFACE = "org.freedesktop.DBus.Properties"
SNI_IFACE = "org.kde.StatusNotifierItem"
SNI_PATH = "/StatusNotifierItem"
MENU_IFACE = "com.canonical.dbusmenu"
MENU_PATH = "/MenuBar"


class Watcher(dbus.service.Object):
    def __init__(self, bus, state_file):
        self.state_file = state_file
        self.service = None
        super().__init__(bus, WATCHER_PATH)

    def _write_state(self):
        tmp = self.state_file + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            f.write((self.service or "") + "\n")
        os.replace(tmp, self.state_file)

    @dbus.service.method(WATCHER_IFACE, in_signature="s", out_signature="")
    def RegisterStatusNotifierItem(self, service):
        self.service = str(service)
        self._write_state()
        self.StatusNotifierItemRegistered(self.service)

    @dbus.service.method(WATCHER_IFACE, in_signature="s", out_signature="")
    def RegisterStatusNotifierHost(self, service):
        (void_service := str(service))  # host presence is always advertised
        self.StatusNotifierHostRegistered()

    @dbus.service.method(PROPS_IFACE, in_signature="ss", out_signature="v")
    def Get(self, interface, prop):
        if str(prop) == "IsStatusNotifierHostRegistered":
            return dbus.Boolean(True)
        if str(prop) == "ProtocolVersion":
            return dbus.Int32(0)
        if str(prop) == "RegisteredStatusNotifierItems":
            items = [self.service] if self.service else []
            return dbus.Array(items, signature="s")
        raise dbus.exceptions.DBusException(
            "No such property: %s" % prop,
            name="org.freedesktop.DBus.Error.UnknownProperty",
        )

    @dbus.service.method(PROPS_IFACE, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        items = [self.service] if self.service else []
        return {
            "IsStatusNotifierHostRegistered": dbus.Boolean(True),
            "ProtocolVersion": dbus.Int32(0),
            "RegisteredStatusNotifierItems": dbus.Array(items, signature="s"),
        }

    @dbus.service.method(PROPS_IFACE, in_signature="ssv", out_signature="")
    def Set(self, interface, prop, value):
        raise dbus.exceptions.DBusException(
            "Properties are read-only",
            name="org.freedesktop.DBus.Error.PropertyReadOnly",
        )

    @dbus.service.signal(WATCHER_IFACE, signature="s")
    def StatusNotifierItemRegistered(self, service):
        pass

    @dbus.service.signal(WATCHER_IFACE, signature="s")
    def StatusNotifierItemUnregistered(self, service):
        pass

    @dbus.service.signal(WATCHER_IFACE)
    def StatusNotifierHostRegistered(self):
        pass


def serve(args):
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    Watcher(bus, args.state_file)
    bus_name = dbus.service.BusName(WATCHER_NAME, bus)
    assert bus_name  # keep the name for the life of the main loop
    print("tray_host: serving %s state=%s" % (WATCHER_NAME, args.state_file), flush=True)
    GLib.MainLoop().run()


def read_service(args):
    deadline = time.time() + args.timeout
    while True:
        try:
            with open(args.state_file, encoding="utf-8") as f:
                service = f.read().strip()
            if service:
                return service
        except OSError:
            pass
        if time.time() >= deadline:
            raise SystemExit("tray_host: no StatusNotifierItem registered")
        time.sleep(0.05)


def props_get(service, path, iface, prop):
    bus = dbus.SessionBus()
    obj = bus.get_object(service, path, introspect=False)
    props = dbus.Interface(obj, PROPS_IFACE)
    return props.Get(iface, prop)


def cmd_title(args):
    service = read_service(args)
    value = props_get(service, SNI_PATH, SNI_IFACE, "Title")
    print(str(value), flush=True)


def parse_node(node):
    # Layout node is (id, props, children); children are variants of nodes.
    if getattr(node, "variant_level", 0):
        pass
    node_id = int(node[0])
    props = {}
    for key, value in node[1].items():
        k = str(key)
        if k == "toggle-state":
            props[k] = int(value)
        elif k in ("enabled", "visible"):
            props[k] = bool(value)
        else:
            props[k] = str(value)
    children = []
    for child in node[2]:
        children.append(parse_node(child))
    return {"id": node_id, "props": props, "children": children}


def cmd_layout(args):
    service = read_service(args)
    bus = dbus.SessionBus()
    obj = bus.get_object(service, MENU_PATH, introspect=False)
    menu = dbus.Interface(obj, MENU_IFACE)
    names = dbus.Array(["label", "enabled", "visible", "type", "children-display",
                        "toggle-type", "toggle-state"], signature="s")
    revision, layout = menu.GetLayout(dbus.Int32(0), dbus.Int32(-1), names)
    tree = parse_node(layout)

    def flatten(node, out):
        props = node["props"]
        if "label" in props or node["id"] == 0:
            out.append({
                "id": node["id"],
                "label": props.get("label", ""),
                "enabled": props.get("enabled"),
                "visible": props.get("visible"),
                "toggle_state": props.get("toggle-state"),
            })
        for child in node["children"]:
            flatten(child, out)

    items = []
    flatten(tree, items)
    print(json.dumps({"revision": int(revision), "items": items}), flush=True)


def cmd_property(args):
    service = read_service(args)
    bus = dbus.SessionBus()
    obj = bus.get_object(service, MENU_PATH, introspect=False)
    menu = dbus.Interface(obj, MENU_IFACE)
    value = menu.GetProperty(dbus.Int32(args.id), args.name)
    print(str(value), flush=True)


def cmd_click(args):
    service = read_service(args)
    bus = dbus.SessionBus()
    obj = bus.get_object(service, MENU_PATH, introspect=False)
    menu = dbus.Interface(obj, MENU_IFACE)
    menu.Event(dbus.Int32(args.id), args.event,
               dbus.Int32(0, variant_level=1), dbus.UInt32(0))
    print("clicked %d %s" % (args.id, args.event), flush=True)


def main():
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("serve")
    p.add_argument("--state-file", required=True)
    p.set_defaults(func=serve)

    for name, func in (("title", cmd_title), ("layout", cmd_layout)):
        p = sub.add_parser(name)
        p.add_argument("--state-file", required=True)
        p.add_argument("--timeout", type=float, default=10.0)
        p.set_defaults(func=func)

    p = sub.add_parser("property")
    p.add_argument("--state-file", required=True)
    p.add_argument("--id", type=int, required=True)
    p.add_argument("--name", required=True)
    p.add_argument("--timeout", type=float, default=10.0)
    p.set_defaults(func=cmd_property)

    p = sub.add_parser("click")
    p.add_argument("--state-file", required=True)
    p.add_argument("--id", type=int, required=True)
    p.add_argument("--event", default="clicked")
    p.add_argument("--timeout", type=float, default=10.0)
    p.set_defaults(func=cmd_click)

    args = parser.parse_args()
    args.func(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
