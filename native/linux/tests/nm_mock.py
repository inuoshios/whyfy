#!/usr/bin/env python3
"""Minimal NetworkManager D-Bus mock used only when mac80211_hwsim cannot load.

Started against a private dbus-daemon whose address is in
DBUS_SYSTEM_BUS_ADDRESS. It serves the org.freedesktop.NetworkManager objects
the Linux Whyfy backend calls, with one Wi-Fi device, visible/duplicate/hidden
APs, and saved connections whose profile names intentionally differ from their
SSIDs. Activating a connection moves the device to ACTIVATED on that SSID after
a short delay; special test SSIDs exercise polkit refusal and activation
failure. Set WF_MOCK_OFF_FILE to a path to simulate Wi-Fi being switched off.
"""
import os
import sys
import time

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

NM_SERVICE = "org.freedesktop.NetworkManager"
NM_PATH = "/org/freedesktop/NetworkManager"
NM_IFACE = "org.freedesktop.NetworkManager"
DEV_PATH = "/org/freedesktop/NetworkManager/Devices/0"
DEV_IFACE = "org.freedesktop.NetworkManager.Device"
WIFI_IFACE = "org.freedesktop.NetworkManager.Device.Wireless"
AP_IFACE = "org.freedesktop.NetworkManager.AccessPoint"
ACTIVE_PATH = "/org/freedesktop/NetworkManager/ActiveConnection/1"
ACTIVE_IFACE = "org.freedesktop.NetworkManager.Connection.Active"
SETTINGS_PATH = "/org/freedesktop/NetworkManager/Settings"
SETTINGS_IFACE = "org.freedesktop.NetworkManager.Settings"
CONN_IFACE = "org.freedesktop.NetworkManager.Settings.Connection"
PROPS_IFACE = "org.freedesktop.DBus.Properties"
MOCK_IFACE = "org.whyfy.Mock"

STATS_PATH = os.environ.get("WF_MOCK_STATS_FILE", "")
STATS = {"calls": 0, "saved_calls": 0, "props_calls": 0}


def count_call(saved=False, props=False):
    STATS["calls"] += 1
    if saved:
        STATS["saved_calls"] += 1
    if props:
        STATS["props_calls"] += 1


def write_stats():
    if STATS_PATH:
        tmp = STATS_PATH + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            f.write("calls=%d\nsaved_calls=%d\nprops_calls=%d\n"
                    % (STATS["calls"], STATS["saved_calls"], STATS["props_calls"]))
        os.replace(tmp, STATS_PATH)
    return True


def s(value):
    return dbus.String(value)


def u32(value):
    return dbus.UInt32(value)


def i64(value):
    return dbus.Int64(value)


def byte_array(data):
    return dbus.Array([dbus.Byte(b) for b in data], signature="y")


def obj(value):
    return dbus.ObjectPath(value)


def mock_delay_from(env_name):
    path = os.environ.get(env_name, "")
    if not path:
        return
    try:
        with open(path, encoding="utf-8") as f:
            text = f.read().strip()
        ms = float(text) if text else 0.0
    except (OSError, ValueError):
        return
    if ms > 0:
        time.sleep(ms / 1000.0)


def mock_delay():
    """Optional artificial delay for the slow-NetworkManager regression test."""
    mock_delay_from("WF_MOCK_DELAY_FILE")


def boot_ms():
    clock_id = getattr(time, "CLOCK_BOOTTIME", time.CLOCK_MONOTONIC)
    return int(time.clock_gettime(clock_id) * 1000)


class PropsObject(dbus.service.Object):
    def __init__(self, bus, path, props):
        self.props = props
        super().__init__(bus, path)

    def get_prop(self, interface, prop):
        key = (interface, prop)
        if key in self.props:
            return self.props[key]
        if prop in self.props:
            return self.props[prop]
        raise dbus.exceptions.DBusException(
            "No property %s on %s" % (prop, interface),
            name="org.freedesktop.DBus.Error.UnknownProperty",
        )

    @dbus.service.method(PROPS_IFACE, in_signature="ss", out_signature="v")
    def Get(self, interface, prop):
        count_call(props=True)
        mock_delay()
        return self.get_prop(interface, prop)

    @dbus.service.method(PROPS_IFACE, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        count_call(props=True)
        mock_delay()
        out = {}
        for key in list(self.props.keys()):
            if isinstance(key, tuple) and key[0] == interface:
                prop = key[1]
            elif isinstance(key, str):
                prop = key
            else:
                continue
            try:
                out[prop] = self.get_prop(interface, prop)
            except dbus.exceptions.DBusException:
                continue
        return out

    @dbus.service.signal(PROPS_IFACE, signature="sa{sv}as")
    def PropertiesChanged(self, interface, changed, invalidated):
        pass


class Manager(PropsObject):
    def __init__(self, bus, state):
        self.state = state
        super().__init__(
            bus,
            NM_PATH,
            {
                (NM_IFACE, "WirelessEnabled"): dbus.Boolean(True),
                (NM_IFACE, "WirelessHardwareEnabled"): dbus.Boolean(True),
            },
        )

    def get_prop(self, interface, prop):
        if interface == NM_IFACE and prop in ("WirelessEnabled", "WirelessHardwareEnabled"):
            if prop == "WirelessHardwareEnabled":
                hw_file = os.environ.get("WF_MOCK_HW_PROP_FILE", "")
                if hw_file:
                    try:
                        with open(hw_file, encoding="utf-8") as f:
                            mode = f.read().strip()
                    except OSError:
                        mode = ""
                    if mode == "missing":
                        raise dbus.exceptions.DBusException(
                            "No such property",
                            name="org.freedesktop.DBus.Error.UnknownProperty",
                        )
                    if mode == "error":
                        raise dbus.exceptions.DBusException(
                            "Property read failed",
                            name="org.freedesktop.DBus.Error.Failed",
                        )
            off_file = os.environ.get("WF_MOCK_OFF_FILE", "")
            enabled = not (off_file and os.path.exists(off_file))
            return dbus.Boolean(enabled)
        return super().get_prop(interface, prop)

    @dbus.service.method(NM_IFACE, in_signature="", out_signature="ao")
    def GetDevices(self):
        count_call()
        mock_delay()
        no_file = os.environ.get("WF_MOCK_NO_ADAPTER_FILE", "")
        if no_file and os.path.exists(no_file):
            return dbus.Array([], signature="o")
        return dbus.Array([obj(DEV_PATH)], signature="o")

    @dbus.service.signal(NM_IFACE, signature="o")
    def DeviceAdded(self, path):
        pass

    @dbus.service.signal(NM_IFACE, signature="o")
    def DeviceRemoved(self, path):
        pass

    @dbus.service.method(MOCK_IFACE, in_signature="o", out_signature="")
    def SetActiveAccessPoint(self, ap_path):
        count_call()
        mock_delay()
        self.state.set_active_ap(str(ap_path))

    @dbus.service.method(MOCK_IFACE, in_signature="uo", out_signature="")
    def SetSilentDeviceState(self, state, ap_path):
        count_call()
        mock_delay()
        self.state.set_device_state_silent(int(state), str(ap_path))

    @dbus.service.method(NM_IFACE, in_signature="ooo", out_signature="o")
    def ActivateConnection(self, connection, device, specific_object):
        count_call()
        mock_delay()
        mock_delay_from("WF_MOCK_ACTIVATE_DELAY_FILE")
        return self.state.activate(str(connection), str(device), str(specific_object))

    @dbus.service.method(NM_IFACE, in_signature="", out_signature="")
    def Reload(self):
        return None


class Device(PropsObject):
    def __init__(self, bus, state):
        self.state = state
        super().__init__(
            bus,
            DEV_PATH,
            {
                (DEV_IFACE, "DeviceType"): u32(2),
                (DEV_IFACE, "Interface"): s("wlan-mock0"),
                (DEV_IFACE, "State"): u32(30),
                (DEV_IFACE, "Managed"): dbus.Boolean(True),
                (DEV_IFACE, "ActiveConnection"): obj("/"),
                (DEV_IFACE, "StateReason"): dbus.Struct(
                    (u32(30), u32(0)), signature="uu"
                ),
                (WIFI_IFACE, "HwAddress"): s("02:00:00:00:00:aa"),
                (WIFI_IFACE, "Mode"): u32(2),
                (WIFI_IFACE, "ActiveAccessPoint"): obj("/"),
                (WIFI_IFACE, "Scanning"): dbus.Boolean(False),
                (WIFI_IFACE, "LastScan"): i64(state.last_scan),
                (WIFI_IFACE, "Bitrate"): u32(state.bitrate),
            },
        )

    def get_prop(self, interface, prop):
        if interface == DEV_IFACE and prop == "State":
            value = super().get_prop(interface, prop)
            self.state.note_device_state_read()
            return value
        if interface == WIFI_IFACE and prop == "ActiveAccessPoint":
            bad_file = os.environ.get("WF_MOCK_BAD_DETAILS_FILE", "")
            if bad_file and os.path.exists(bad_file):
                return obj("/")
        return super().get_prop(interface, prop)

    @dbus.service.method(WIFI_IFACE, in_signature="a{sv}", out_signature="")
    def RequestScan(self, options):
        count_call()
        mock_delay()
        mock_delay_from("WF_MOCK_REQUEST_SCAN_DELAY_FILE")
        self.state.request_scan()
        return None

    @dbus.service.method(WIFI_IFACE, in_signature="", out_signature="ao")
    def GetAccessPoints(self):
        count_call()
        mock_delay()
        return dbus.Array([obj(p) for p in self.state.visible_ap_paths()], signature="o")

    @dbus.service.method(DEV_IFACE, in_signature="", out_signature="")
    def Disconnect(self):
        count_call()
        mock_delay()
        self.state.disconnect()

    @dbus.service.signal(DEV_IFACE, signature="uuu")
    def StateChanged(self, new_state, old_state, reason):
        pass


class AccessPoint(PropsObject):
    def __init__(self, bus, path, ssid, bssid, strength, freq, rate, flags, wpa, rsn):
        super().__init__(
            bus,
            path,
            {
                (AP_IFACE, "Ssid"): byte_array(ssid),
                (AP_IFACE, "HwAddress"): s(bssid),
                (AP_IFACE, "Strength"): dbus.Byte(strength),
                (AP_IFACE, "Frequency"): u32(freq),
                (AP_IFACE, "MaxBitrate"): u32(rate),
                (AP_IFACE, "Flags"): u32(flags),
                (AP_IFACE, "WpaFlags"): u32(wpa),
                (AP_IFACE, "RsnFlags"): u32(rsn),
                (AP_IFACE, "LastSeen"): dbus.Int32(1),
            },
        )


    def get_prop(self, interface, prop):
        if interface == AP_IFACE and prop == "Flags":
            bad_file = os.environ.get("WF_MOCK_BAD_DETAILS_FILE", "")
            if bad_file and os.path.exists(bad_file):
                raise dbus.exceptions.DBusException(
                    "Property read failed",
                    name="org.freedesktop.DBus.Error.Failed",
                )
        return super().get_prop(interface, prop)


class ActiveConnection(PropsObject):
    def __init__(self, bus, path):
        super().__init__(
            bus,
            path,
            {
                (ACTIVE_IFACE, "State"): u32(4),
                (ACTIVE_IFACE, "Connection"): obj("/"),
                (ACTIVE_IFACE, "Devices"): dbus.Array([obj(DEV_PATH)], signature="o"),
            },
        )

    @dbus.service.signal(ACTIVE_IFACE, signature="uu")
    def StateChanged(self, state, reason):
        pass


class Settings(PropsObject):
    def __init__(self, bus, state):
        self.state = state
        super().__init__(bus, SETTINGS_PATH, {})

    @dbus.service.method(SETTINGS_IFACE, in_signature="", out_signature="ao")
    def ListConnections(self):
        count_call(saved=True)
        mock_delay()
        return dbus.Array([obj(path) for path in self.state.connection_order], signature="o")

    @dbus.service.method(SETTINGS_IFACE, in_signature="a{sa{sv}}", out_signature="o")
    def AddConnection(self, settings):
        count_call(saved=True)
        return self.state.add_connection(settings)

    @dbus.service.signal(SETTINGS_IFACE, signature="o")
    def NewConnection(self, path):
        pass

    @dbus.service.signal(SETTINGS_IFACE, signature="o")
    def ConnectionRemoved(self, path):
        pass


class Connection(PropsObject):
    def __init__(self, bus, path, conn_name, conn_type, ssid=None,
                 iface="wlan-mock0", mode="infrastructure", bssid=None,
                 refuse=False, broken=False, state=None):
        self.path = path
        self.state = state
        self.deleted = False
        self.broken = broken
        self.refuse = refuse
        self.conn_name = conn_name
        connection = {
            "id": s(conn_name),
            "type": s(conn_type),
            "uuid": s("00000000-0000-4000-8000-" + path.rsplit("/", 1)[-1].rjust(12, "0")),
        }
        if iface is not None:
            connection["interface-name"] = s(iface)
        settings = {"connection": connection}
        if ssid is not None:
            wireless = {
                "ssid": byte_array(ssid),
                "mode": s(mode),
            }
            if bssid is not None:
                wireless["bssid"] = s(bssid)
            settings["802-11-wireless"] = wireless
        self.settings = settings
        super().__init__(bus, path, {})

    @dbus.service.method(CONN_IFACE, in_signature="", out_signature="a{sa{sv}}")
    def GetSettings(self):
        count_call(saved=True)
        mock_delay()
        mock_delay_from("WF_MOCK_SETTINGS_DELAY_FILE")
        if self.deleted:
            raise dbus.exceptions.DBusException(
                "Unknown connection",
                name="org.freedesktop.NetworkManager.UnknownConnection",
            )
        if self.broken:
            raise dbus.exceptions.DBusException(
                "Cannot read connection settings",
                name="org.freedesktop.DBus.Error.Failed",
            )
        return self.settings

    @dbus.service.method(CONN_IFACE, in_signature="a{sa{sv}}", out_signature="")
    def Update(self, settings):
        count_call(saved=True)
        mock_delay()
        for section, values in settings.items():
            target = self.settings.setdefault(str(section), {})
            for key, value in values.items():
                target[str(key)] = value
        if self.state is not None:
            self.state.refresh_profile_metadata(self)
        self.Updated()

    @dbus.service.method(CONN_IFACE, in_signature="", out_signature="o")
    def Delete(self):
        count_call(saved=True)
        mock_delay()
        self.state.delete_connection(self.path)
        return obj(self.path)

    @dbus.service.signal(CONN_IFACE, signature="")
    def Updated(self):
        pass

    @dbus.service.signal(CONN_IFACE, signature="")
    def Removed(self):
        pass

class MockState:
    def __init__(self, bus):
        self.bus = bus
        self.last_scan = boot_ms() - 10000
        self.scan_source = None
        self.activation_counter = 0
        self.ap_paths = []
        self.aps = []  # (path, ssid bytes, strength)
        self.ap_objs = {}
        self.connections = {}  # path -> profile metadata
        self.connection_order = []
        self.conn_objs = {}
        self.next_conn_id = 0
        self.visible_filter = True
        self.active_target = None
        self.pending_source = None
        off_file = os.environ.get("WF_MOCK_OFF_FILE", "")
        self.off_state = bool(off_file and os.path.exists(off_file))
        no_file = os.environ.get("WF_MOCK_NO_ADAPTER_FILE", "")
        self.no_adapter_state = bool(no_file and os.path.exists(no_file))
        self.bitrate = 1000
        self.bitrate_ticks = 0
        self.failed_state_reads = 0

        # (path, ssid, bssid, strength, freq, rate, flags, wpa, rsn, advertised)
        ap_specs = [
            ("/org/freedesktop/NetworkManager/AccessPoint/0", b"whyfy-test-a",
             "02:00:00:00:00:01", 100, 2412, 54000, 1, 0, 0x00000100 | 0x00000080 | 0x00000008),
            ("/org/freedesktop/NetworkManager/AccessPoint/1", b"whyfy-test-b",
             "02:00:00:00:00:02", 50, 2437, 300000, 1, 0, 0x00000100 | 0x00000080 | 0x00000008),
            ("/org/freedesktop/NetworkManager/AccessPoint/2", b"whyfy-test-a",
             "02:00:00:00:00:03", 60, 5180, 300000, 1, 0, 0x00000100 | 0x00000080 | 0x00000008),
            ("/org/freedesktop/NetworkManager/AccessPoint/3", b"",
             "02:00:00:00:00:04", 90, 2412, 54000, 1, 0, 0x00000100),
            ("/org/freedesktop/NetworkManager/AccessPoint/4", b"<redacted>",
             "02:00:00:00:00:05", 90, 2412, 54000, 1, 0, 0x00000100),
            ("/org/freedesktop/NetworkManager/AccessPoint/5", b"\xff\xfe",
             "02:00:00:00:00:06", 90, 2412, 54000, 1, 0, 0x00000100),
            ("/org/freedesktop/NetworkManager/AccessPoint/6", b"whyfy-test-denied",
             "02:00:00:00:00:07", 40, 2412, 54000, 1, 0, 0x00000100),
            ("/org/freedesktop/NetworkManager/AccessPoint/7", b"whyfy-test-fail",
             "02:00:00:00:00:08", 40, 2412, 54000, 1, 0, 0x00000100),
            ("/org/freedesktop/NetworkManager/AccessPoint/8", b"whyfy-hotspot",
             "02:00:00:00:00:09", 50, 2412, 54000, 1, 0, 0x00000100),
            ("/org/freedesktop/NetworkManager/AccessPoint/9", b"whyfy-test-bssid",
             "02:00:00:00:00:0a", 60, 2412, 54000, 1, 0, 0x00000100),
            ("/org/freedesktop/NetworkManager/AccessPoint/10", b"whyfy-other-iface",
             "02:00:00:00:00:0b", 60, 2412, 54000, 1, 0, 0x00000100),
        ]
        if os.environ.get("WF_MOCK_AP_C"):
            ap_specs.append(
                ("/org/freedesktop/NetworkManager/AccessPoint/11", b"whyfy-test-c",
                 "02:00:00:00:00:0c", 55, 2462, 54000, 1, 0, 0x00000100)
            )
        self.manager = Manager(bus, self)
        self.device = Device(bus, self)
        self.active_counter = 0
        self.active_objs = {}
        self.active = ActiveConnection(bus, ACTIVE_PATH)
        self.active_objs[ACTIVE_PATH] = self.active
        self.settings = Settings(bus, self)
        for spec in ap_specs:
            path, ssid, bssid, strength, freq, rate, flags, wpa, rsn = spec
            self.ap_objs[path] = AccessPoint(bus, path, ssid, bssid, strength,
                                             freq, rate, flags, wpa, rsn)
            self.ap_paths.append(path)
            self.aps.append((path, ssid, strength))

        # Profile names deliberately do not equal SSIDs.
        # (name, type, ssid, iface, mode, bssid, refuse, broken)
        profiles = [
            ("Profile One", "802-11-wireless", b"whyfy-test-a", "wlan-mock0",
             "infrastructure", "02:00:00:00:00:01", False, False),
            ("Profile Refused", "802-11-wireless", b"whyfy-test-b", "wlan-mock0",
             "infrastructure", None, True, False),
            ("Profile Two", "802-11-wireless", b"whyfy-test-b", "wlan-mock0",
             "infrastructure", None, False, False),
            ("Profile Missing", "802-11-wireless", b"whyfy-test-missing", "wlan-mock0",
             "infrastructure", None, False, False),
            ("Profile Denied", "802-11-wireless", b"whyfy-test-denied", "wlan-mock0",
             "infrastructure", None, False, False),
            ("Profile Failing", "802-11-wireless", b"whyfy-test-fail", "wlan-mock0",
             "infrastructure", None, False, False),
            ("Wired Profile", "802-3-ethernet", None, "wlan-mock0",
             "infrastructure", None, False, False),
            ("Profile Hotspot", "802-11-wireless", b"whyfy-hotspot", "wlan-mock0",
             "ap", None, False, False),
            ("Profile Other Adapter", "802-11-wireless", b"whyfy-other-iface",
             "wlan-other", "infrastructure", None, False, False),
            ("Profile BSSID Wrong", "802-11-wireless", b"whyfy-test-bssid",
             "wlan-mock0", "infrastructure", "02:00:00:00:00:99", False, False),
            ("Profile BSSID Right", "802-11-wireless", b"whyfy-test-bssid",
             "wlan-mock0", "infrastructure", "02:00:00:00:00:0a", False, False),
            ("Profile Broken", "802-11-wireless", b"whyfy-test-broken", "wlan-mock0",
             "infrastructure", None, False, True),
        ]
        for idx, (name, ctype, ssid, iface, mode, bssid, refuse, broken) in enumerate(profiles):
            path = "/org/freedesktop/NetworkManager/Settings/%d" % idx
            conn = Connection(bus, path, name, ctype, ssid, iface=iface, mode=mode,
                              bssid=bssid, refuse=refuse, broken=broken, state=self)
            self.conn_objs[path] = conn
            self.connection_order.append(path)
            self.connections[path] = {
                "name": name,
                "ssid": ssid,
                "refuse": refuse,
            }
        self.next_conn_id = len(profiles)

        self.restart_activation_timer()
        GLib.timeout_add(100, self.poll_off_state)

    def set_props(self, obj, updates):
        by_iface = {}
        for iface, prop, value in updates:
            obj.props[(iface, prop)] = value
            by_iface.setdefault(iface, {})[prop] = value
        for iface, changed in by_iface.items():
            obj.PropertiesChanged(
                iface,
                dbus.Dictionary(changed, signature="sv"),
                dbus.Array([], signature="s"),
            )

    def poll_off_state(self):
        off_file = os.environ.get("WF_MOCK_OFF_FILE", "")
        state = bool(off_file and os.path.exists(off_file))
        if state != self.off_state:
            self.off_state = state
            self.set_props(self.manager, [
                (NM_IFACE, "WirelessEnabled", dbus.Boolean(not state)),
            ])
        no_file = os.environ.get("WF_MOCK_NO_ADAPTER_FILE", "")
        no_adapter = bool(no_file and os.path.exists(no_file))
        if no_adapter != self.no_adapter_state:
            self.no_adapter_state = no_adapter
            if no_adapter:
                self.manager.DeviceRemoved(obj(DEV_PATH))
            else:
                self.manager.DeviceAdded(obj(DEV_PATH))
        self.bitrate_ticks += 1
        if self.bitrate_ticks >= 10:
            self.bitrate_ticks = 0
            self.bitrate += 1000
            # NetworkManager emits Device.Wireless Bitrate changes while
            # connected; whyfy's snapshot must ignore them.
            self.set_props(self.device, [
                (WIFI_IFACE, "Bitrate", u32(self.bitrate)),
            ])
        return True

    def refresh_profile_metadata(self, conn):
        con = conn.settings.get("connection", {})
        wifi = conn.settings.get("802-11-wireless", {})
        meta = self.connections.get(conn.path)
        if meta is None:
            return
        if "id" in con:
            meta["name"] = str(con["id"])
        if "ssid" in wifi:
            raw = wifi["ssid"]
            meta["ssid"] = bytes(bytearray(int(b) for b in raw))

    def add_connection(self, settings):
        con = settings.get("connection", {})
        wifi = settings.get("802-11-wireless", {})
        name = str(con.get("id", "Profile Added"))
        ctype = str(con.get("type", "802-11-wireless"))
        iface_v = con.get("interface-name")
        iface = str(iface_v) if iface_v is not None else "wlan-mock0"
        ssid = None
        if "ssid" in wifi:
            ssid = bytes(bytearray(int(b) for b in wifi["ssid"]))
        mode = str(wifi.get("mode", "infrastructure"))
        bssid = str(wifi["bssid"]) if "bssid" in wifi else None
        path = "/org/freedesktop/NetworkManager/Settings/%d" % self.next_conn_id
        self.next_conn_id += 1
        conn = Connection(self.bus, path, name, ctype, ssid, iface=iface, mode=mode,
                          bssid=bssid, state=self)
        self.conn_objs[path] = conn
        self.connection_order.append(path)
        self.connections[path] = {
            "name": name,
            "ssid": ssid,
            "refuse": False,
        }
        self.settings.NewConnection(obj(path))
        return obj(path)

    def delete_connection(self, path):
        if path not in self.connections:
            raise dbus.exceptions.DBusException(
                "Unknown connection",
                name="org.freedesktop.NetworkManager.UnknownConnection",
            )
        conn = self.conn_objs.get(path)
        if conn is not None:
            conn.deleted = True
        del self.connections[path]
        if path in self.connection_order:
            self.connection_order.remove(path)
        if conn is not None:
            conn.Removed()
        self.settings.ConnectionRemoved(obj(path))

    def note_device_state_read(self):
        switch_file = os.environ.get("WF_MOCK_SWITCH_ON_ROLLBACK_FILE", "")
        if not switch_file or not os.path.exists(switch_file):
            self.failed_state_reads = 0
            return
        if int(self.device.props[(DEV_IFACE, "State")]) != 120:
            return
        self.failed_state_reads += 1
        if self.failed_state_reads == 2:
            try:
                with open(switch_file, encoding="utf-8") as f:
                    conn_path = f.read().strip()
            except OSError:
                conn_path = ""
            if conn_path == "disconnect":
                self.disconnect()
            elif conn_path and conn_path in self.connections:
                self.activate(conn_path, DEV_PATH, "/")

    def set_active_ap(self, path):
        if path in self.ap_objs:
            self.set_props(self.device, [
                (WIFI_IFACE, "ActiveAccessPoint", obj(path)),
            ])

    def set_device_state_silent(self, state, ap_path):
        self.device.props[(DEV_IFACE, "State")] = u32(state)
        self.device.props[(DEV_IFACE, "StateReason")] = dbus.Struct(
            (u32(state), u32(0)), signature="uu"
        )
        self.device.props[(WIFI_IFACE, "ActiveAccessPoint")] = obj(
            ap_path if ap_path else "/")

    def disconnect(self):
        self.restart_activation_timer()
        old_state = int(self.device.props[(DEV_IFACE, "State")])
        if self.active is not None:
            self.set_props(self.active, [
                (ACTIVE_IFACE, "State", u32(4)),
            ])
            self.active.StateChanged(u32(4), u32(2))  # USER_DISCONNECTED
        self.set_props(self.device, [
            (DEV_IFACE, "State", u32(30)),
            (DEV_IFACE, "StateReason",
             dbus.Struct((u32(30), u32(39)), signature="uu")),
            (DEV_IFACE, "ActiveConnection", obj("/")),
            (WIFI_IFACE, "ActiveAccessPoint", obj("/")),
        ])
        self.device.StateChanged(u32(30), u32(old_state), u32(39))

    def visible_ap_paths(self):
        return self.ap_paths

    def emit_scan_changed(self):
        # Polling is used by the backend; no signal emission needed.
        return None

    def ap_for_ssid(self, ssid):
        best = None
        best_strength = -1
        for path, ap_ssid, strength in self.aps:
            if ap_ssid == ssid and strength > best_strength:
                best = path
                best_strength = strength
        return best

    def scan_mode(self):
        path = os.environ.get("WF_MOCK_SCAN_CONTROL", "")
        if not path:
            return "immediate"
        try:
            with open(path, encoding="utf-8") as f:
                text = f.read().strip()
        except OSError:
            return "immediate"
        return text or "immediate"

    def cancel_scan_timer(self):
        if self.scan_source is not None:
            GLib.source_remove(self.scan_source)
            self.scan_source = None

    def finish_scan(self):
        self.scan_source = None
        now = boot_ms()
        self.last_scan = now
        self.set_props(self.device, [
            (WIFI_IFACE, "LastScan", i64(now)),
            (WIFI_IFACE, "Scanning", dbus.Boolean(False)),
        ])
        return False

    def request_scan(self):
        mode = self.scan_mode()
        if mode == "never":
            return
        self.cancel_scan_timer()
        if mode.startswith("delay:"):
            try:
                delay_ms = int(mode.split(":", 1)[1])
            except ValueError:
                delay_ms = 0
            if delay_ms > 0:
                self.set_props(self.device, [
                    (WIFI_IFACE, "Scanning", dbus.Boolean(True)),
                ])
                self.scan_source = GLib.timeout_add(delay_ms, self.finish_scan)
                return
        self.finish_scan()

    def restart_activation_timer(self):
        if self.pending_source is not None:
            GLib.source_remove(self.pending_source)
            self.pending_source = None

    def schedule(self, delay_ms, fn):
        self.restart_activation_timer()
        self.pending_source = GLib.timeout_add(delay_ms, self._run_scheduled, fn)

    def _run_scheduled(self, fn):
        self.pending_source = None
        fn()
        return False

    def activate(self, conn_path, dev_path, specific):
        if dev_path != DEV_PATH:
            raise dbus.exceptions.DBusException(
                "Unknown device", name="org.freedesktop.NetworkManager.UnknownDevice"
            )
        if conn_path not in self.connections:
            raise dbus.exceptions.DBusException(
                "Unknown connection",
                name="org.freedesktop.NetworkManager.UnknownConnection",
            )
        profile = self.connections[conn_path]
        ssid = profile["ssid"]
        log_path = os.environ.get("WF_MOCK_ACTIVATION_LOG", "")
        if log_path:
            with open(log_path, "a", encoding="utf-8") as f:
                f.write(profile["name"] + "\n")
        if profile["refuse"]:
            raise dbus.exceptions.DBusException(
                "Connection is not compatible",
                name="org.freedesktop.NetworkManager.Device.IncompatibleConnection",
            )
        if ssid == b"whyfy-test-denied":
            raise dbus.exceptions.DBusException(
                "Not authorized to activate connection",
                name="org.freedesktop.NetworkManager.PermissionDenied",
            )
        if ssid is None:
            raise dbus.exceptions.DBusException(
                "Incompatible connection",
                name="org.freedesktop.NetworkManager.Device.IncompatibleConnection",
            )

        self.active_counter += 1
        active_path = "/org/freedesktop/NetworkManager/ActiveConnection/%d" % (
            self.active_counter + 1)
        act = ActiveConnection(self.bus, active_path)
        self.active_objs[active_path] = act
        self.active = act
        old_state = int(self.device.props[(DEV_IFACE, "State")])
        self.set_props(act, [
            (ACTIVE_IFACE, "Connection", obj(conn_path)),
            (ACTIVE_IFACE, "State", u32(1)),  # ACTIVATING
        ])
        self.set_props(self.device, [
            (DEV_IFACE, "State", u32(50)),  # CONFIG
            (DEV_IFACE, "ActiveConnection", obj(active_path)),
        ])
        act.StateChanged(u32(1), u32(1))  # NONE
        self.device.StateChanged(u32(50), u32(old_state), u32(0))

        hang_file = os.environ.get("WF_MOCK_HANG_FILE", "")
        if hang_file:
            try:
                with open(hang_file, encoding="utf-8") as f:
                    hang_ssid = f.read().strip()
            except OSError:
                hang_ssid = ""
            if ssid is not None and hang_ssid and ssid == hang_ssid.encode("utf-8"):
                return obj(active_path)

        if ssid == b"whyfy-test-fail":
            def fail():
                dev_reason = 8
                active_reason = 9
                reason_file = os.environ.get("WF_MOCK_FAIL_REASON_FILE", "")
                if reason_file:
                    try:
                        with open(reason_file, encoding="utf-8") as f:
                            parts = f.read().split()
                        if len(parts) >= 2:
                            dev_reason = int(parts[0])
                            active_reason = int(parts[1])
                    except (OSError, ValueError):
                        pass
                old = int(self.device.props[(DEV_IFACE, "State")])
                self.set_props(act, [
                    (ACTIVE_IFACE, "State", u32(4)),  # DEACTIVATED
                ])
                self.set_props(self.device, [
                    (DEV_IFACE, "State", u32(120)),  # FAILED
                    (DEV_IFACE, "StateReason",
                     dbus.Struct((u32(120), u32(dev_reason)), signature="uu")),
                    (DEV_IFACE, "ActiveConnection", obj("/")),
                    (WIFI_IFACE, "ActiveAccessPoint", obj("/")),
                ])
                act.StateChanged(u32(4), u32(active_reason))
                self.device.StateChanged(u32(120), u32(old), u32(dev_reason))
            self.schedule(250, fail)
            return obj(active_path)

        ap_path = self.ap_for_ssid(ssid)
        if ap_path is None:
            def fail_missing():
                old = int(self.device.props[(DEV_IFACE, "State")])
                self.set_props(act, [
                    (ACTIVE_IFACE, "State", u32(4)),
                ])
                self.set_props(self.device, [
                    (DEV_IFACE, "State", u32(120)),
                    (DEV_IFACE, "StateReason",
                     dbus.Struct((u32(120), u32(53)), signature="uu")),
                    (DEV_IFACE, "ActiveConnection", obj("/")),
                    (WIFI_IFACE, "ActiveAccessPoint", obj("/")),
                ])
                act.StateChanged(u32(4), u32(3))  # DEVICE_DISCONNECTED
                self.device.StateChanged(u32(120), u32(old), u32(53))
            self.schedule(250, fail_missing)
            return obj(active_path)

        def succeed():
            old = int(self.device.props[(DEV_IFACE, "State")])
            self.set_props(act, [
                (ACTIVE_IFACE, "State", u32(2)),  # ACTIVATED
            ])
            self.set_props(self.device, [
                (DEV_IFACE, "State", u32(100)),  # ACTIVATED
                (DEV_IFACE, "ActiveConnection", obj(active_path)),
                (WIFI_IFACE, "ActiveAccessPoint", obj(ap_path)),
                (DEV_IFACE, "StateReason",
                 dbus.Struct((u32(100), u32(0)), signature="uu")),
            ])
            act.StateChanged(u32(2), u32(1))
            self.device.StateChanged(u32(100), u32(old), u32(0))
        self.schedule(350, succeed)
        return obj(active_path)


def main():
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    address = os.environ.get("DBUS_SYSTEM_BUS_ADDRESS")
    if not address:
        print("DBUS_SYSTEM_BUS_ADDRESS is required", file=sys.stderr)
        return 2
    bus = dbus.bus.BusConnection(address)
    bus_name = dbus.service.BusName(NM_SERVICE, bus)
    MockState(bus)
    ready = os.environ.get("WF_MOCK_READY", "")
    if STATS_PATH:
        write_stats()
        GLib.timeout_add(100, write_stats)
    if ready:
        with open(ready, "w", encoding="utf-8") as f:
            f.write("ready\n")
    print("nm_mock: ready on %s" % address, flush=True)
    GLib.MainLoop().run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
