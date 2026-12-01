#!/usr/bin/env python3
# A fake org.titan2.Gnss1 (the Titan 2's GNSS service) on the session bus for the GNSS tests:
# the same names and types; the receiver off. The test drives it through org.fieldsignal.FakeGnss
# (Switch: the receiver on with a fix or off; Calls: the methods called).
import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
IFACE = "org.titan2.Gnss1"
PROPS = "org.freedesktop.DBus.Properties"
calls = []


class AccessDenied(dbus.DBusException):
    _dbus_error_name = "org.freedesktop.DBus.Error.AccessDenied"


def off():
    return {
        "ReceiverState": "off", "ServiceRunning": dbus.Boolean(True),
        "Clients": dbus.Array([], signature="(uss)"), "SessionStarted": dbus.Int64(0), "TTFF": -1.0,
        "LastFix": dbus.Struct((48.85, 2.35, float("nan"), 12.0, dbus.Int64(1700000000000)), signature="ddddx"),
        "SatellitesInView": dbus.UInt32(0), "SatellitesWithSignal": dbus.UInt32(0), "SatellitesUsed": dbus.UInt32(0),
        "Constellations": dbus.Array([], signature="(suuu)"), "Satellites": dbus.Array([], signature="(sudddb)"),
        "Mode": "standalone", "EngineVersion": "MNL_TEST", "Chip": "TEST-CHIP",
        "AgpsFiles": dbus.Array([dbus.Struct(("EPO", True, dbus.Int64(1700000000), dbus.Int64(1700259200), dbus.Int64(1700001000),
                                              "https://example.invalid/EPO.DAT"), signature="sbxxxs"),
                                 dbus.Struct(("QEPO GPS", False, dbus.Int64(0), dbus.Int64(0), dbus.Int64(0), ""), signature="sbxxxs")],
                                signature="(sbxxxs)"),
        "AgpsLastFetch": dbus.Struct((dbus.Int64(1700001000), "ok", "fetched: EPO"), signature="xss"),
        "AgpsMetered": "no", "AgpsOverMobile": dbus.Boolean(False), "TimeSynced": dbus.Boolean(True),
        "LastTimeInjection": dbus.Struct((dbus.Int64(1700000000000), 1000, True), signature="xib"),
        "CoclockCalibrated": dbus.Boolean(True),
    }


class Gnss(dbus.service.Object):
    def __init__(self):
        super().__init__(bus, "/org/titan2/Gnss1")
        self.props = off()

    def change(self, values):
        self.props.update(values)
        self.PropertiesChanged(IFACE, dbus.Dictionary(values, signature="sv"), dbus.Array([], signature="s"))

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        calls.append("GetAll")
        return dbus.Dictionary(self.props, signature="sv")

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, interface, name):
        return self.props[name]

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, interface, changed, invalidated):
        pass

    @dbus.service.method(IFACE, out_signature="s")
    def RefreshAgps(self):
        calls.append("RefreshAgps")
        return "started"

    @dbus.service.method(IFACE, in_signature="s", out_signature="s")
    def DeleteAidingData(self, what):
        calls.append(f"DeleteAidingData {what}")
        return "ok: " + what

    @dbus.service.method(IFACE, in_signature="b")
    def SetAgpsOverMobile(self, allow):
        if self.props.get("deny"):
            raise AccessDenied("not allowed")
        calls.append(f"SetAgpsOverMobile {bool(allow)}")
        self.change({"AgpsOverMobile": dbus.Boolean(allow), "AgpsMetered": "yes" if allow else "no"})


class Control(dbus.service.Object):
    def __init__(self):
        super().__init__(bus, "/org/fieldsignal/FakeGnss")

    @dbus.service.method("org.fieldsignal.FakeGnss", out_signature="as")
    def Calls(self):
        return dbus.Array(calls, signature="s")

    @dbus.service.method("org.fieldsignal.FakeGnss", in_signature="b")
    def Switch(self, on):
        if not on:
            gnss.change({k: v for k, v in off().items() if k in ("ReceiverState", "Clients", "Satellites", "Constellations",
                                                                 "SatellitesInView", "SatellitesWithSignal", "SatellitesUsed")})
            return
        gnss.change({
            "ReceiverState": "fix",
            "Clients": dbus.Array([dbus.Struct((dbus.UInt32(10), "user", "geoclue"), signature="uss"),
                                   dbus.Struct((dbus.UInt32(11), "user", "maps"), signature="uss")], signature="(uss)"),
            "SatellitesInView": dbus.UInt32(20), "SatellitesWithSignal": dbus.UInt32(9), "SatellitesUsed": dbus.UInt32(7),
            "Constellations": dbus.Array([dbus.Struct(("GPS", dbus.UInt32(12), dbus.UInt32(6), dbus.UInt32(5)), signature="suuu"),
                                          dbus.Struct(("Galileo", dbus.UInt32(8), dbus.UInt32(3), dbus.UInt32(2)), signature="suuu")],
                                         signature="(suuu)"),
            "Satellites": dbus.Array([dbus.Struct(("GPS", dbus.UInt32(5), 37.5, 45.0, 120.0, True), signature="sudddb"),
                                      dbus.Struct(("Galileo", dbus.UInt32(12), 0.0, 10.0, 300.0, False), signature="sudddb")],
                                     signature="(sudddb)"),
        })


gnss = Gnss()
Control()
name = dbus.service.BusName("org.titan2.Gnss1", bus)
GLib.MainLoop().run()
