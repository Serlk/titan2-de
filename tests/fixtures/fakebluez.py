#!/usr/bin/env python3
# A fake BlueZ for the Bluetooth tests. BluezQt's test mode (bluezqt_initFakeBluezTestRun) looks
# for BlueZ on the session bus as org.kde.bluezqt.fakebluez; the objects and interfaces are
# BlueZ's own. One adapter; headphones (not paired, a battery), a phone (paired, not trusted),
# a keyboard (not paired). The test drives it through /org/fieldsignal/FakeBluez.
import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
OM = "org.freedesktop.DBus.ObjectManager"
PROPS = "org.freedesktop.DBus.Properties"
ADAPTER = "org.bluez.Adapter1"
DEVICE = "org.bluez.Device1"
AGENT = "org.bluez.Agent1"
calls = []            # what happened, for the test: "Pair dev_…", "dev_… Trusted=True", …
agent = {}            # the registered agent: sender, path
objects = {}


class Rejected(dbus.DBusException):
    _dbus_error_name = "org.bluez.Error.Rejected"


class AlreadyExists(dbus.DBusException):
    _dbus_error_name = "org.bluez.Error.AlreadyExists"


class AuthenticationRejected(dbus.DBusException):
    _dbus_error_name = "org.bluez.Error.AuthenticationRejected"


class Failed(dbus.DBusException):
    _dbus_error_name = "org.bluez.Error.Failed"


class InProgress(dbus.DBusException):
    _dbus_error_name = "org.bluez.Error.InProgress"


failures = {}         # device path → the errors its next Connect calls raise ("page-timeout", "in-progress")


def empty():
    return dbus.Dictionary({}, signature="sv")


def short(path):
    return str(path).rsplit("/", 1)[-1]


def shown(value):
    return str(bool(value)) if isinstance(value, dbus.Boolean) else str(value)


def agent_object():
    return bus.get_object(agent["sender"], agent["path"], introspect=False)


class Obj(dbus.service.Object):
    def __init__(self, path, interfaces):
        super().__init__(bus, path)
        self.path = path
        self.interfaces = interfaces
        objects[path] = self

    def tree(self):
        return dbus.Dictionary({i: dbus.Dictionary(p, signature="sv") for i, p in self.interfaces.items()}, signature="sa{sv}")

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, interface, name):
        return self.interfaces[interface][name]

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        return dbus.Dictionary(self.interfaces.get(interface, {}), signature="sv")

    @dbus.service.method(PROPS, in_signature="ssv")
    def Set(self, interface, name, value):
        calls.append(f"{short(self.path)} {name}={shown(value)}")
        self.change(interface, {name: value})

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, interface, changed, invalidated):
        pass

    def change(self, interface, values):
        self.interfaces[interface].update(values)
        self.PropertiesChanged(interface, dbus.Dictionary(values, signature="sv"), dbus.Array([], signature="s"))


class Root(dbus.service.Object):
    def __init__(self):
        super().__init__(bus, "/")

    @dbus.service.method(OM, out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        return dbus.Dictionary({dbus.ObjectPath(p): o.tree() for p, o in objects.items()}, signature="oa{sa{sv}}")

    @dbus.service.signal(OM, signature="oa{sa{sv}}")
    def InterfacesAdded(self, path, interfaces):
        pass

    @dbus.service.signal(OM, signature="oas")
    def InterfacesRemoved(self, path, interfaces):
        pass


class Managers(Obj):
    def __init__(self):
        super().__init__("/org/bluez", {"org.bluez.AgentManager1": empty(), "org.bluez.ProfileManager1": empty()})

    @dbus.service.method("org.bluez.AgentManager1", in_signature="os", sender_keyword="sender")
    def RegisterAgent(self, path, capability, sender=None):
        if agent.get("sender") == sender and agent.get("path") == path:
            raise AlreadyExists("Already Exists")
        agent.update(sender=sender, path=path)
        calls.append(f"RegisterAgent {capability}")

    @dbus.service.method("org.bluez.AgentManager1", in_signature="o", sender_keyword="sender")
    def UnregisterAgent(self, path, sender=None):
        if agent.get("sender") == sender and agent.get("path") == path:
            agent.clear()
        calls.append("UnregisterAgent")

    @dbus.service.method("org.bluez.AgentManager1", in_signature="o")
    def RequestDefaultAgent(self, path):
        calls.append("RequestDefaultAgent")

    @dbus.service.method("org.bluez.ProfileManager1", in_signature="osa{sv}")
    def RegisterProfile(self, path, uuid, options):
        pass


class Adapter(Obj):
    def __init__(self):
        super().__init__("/org/bluez/hci0", {ADAPTER: {
            "Address": "AA:BB:CC:00:00:01", "AddressType": "public", "Name": "titan", "Alias": "Titan",
            "Class": dbus.UInt32(0), "Powered": dbus.Boolean(True), "Discoverable": dbus.Boolean(False),
            "DiscoverableTimeout": dbus.UInt32(180), "Pairable": dbus.Boolean(True), "PairableTimeout": dbus.UInt32(0),
            "Discovering": dbus.Boolean(False), "UUIDs": dbus.Array([], signature="s"), "Modalias": ""}})

    @dbus.service.method(ADAPTER)
    def StartDiscovery(self):
        calls.append("StartDiscovery")
        self.change(ADAPTER, {"Discovering": dbus.Boolean(True)})

    @dbus.service.method(ADAPTER)
    def StopDiscovery(self):
        calls.append("StopDiscovery")
        self.change(ADAPTER, {"Discovering": dbus.Boolean(False)})

    @dbus.service.method(ADAPTER, in_signature="o")
    def RemoveDevice(self, path):
        calls.append(f"RemoveDevice {short(path)}")
        device = objects.pop(str(path))
        root.InterfacesRemoved(path, dbus.Array(list(device.interfaces), signature="s"))
        device.remove_from_connection()

    @dbus.service.method(ADAPTER, in_signature="a{sv}")
    def SetDiscoveryFilter(self, filter):
        pass

    @dbus.service.method(ADAPTER, out_signature="as")
    def GetDiscoveryFilters(self):
        return dbus.Array([], signature="s")


class Device(Obj):
    def __init__(self, address, name, icon, paired, battery=None):
        path = "/org/bluez/hci0/dev_" + address.replace(":", "_")
        interfaces = {DEVICE: {
            "Address": address, "AddressType": "public", "Name": name, "Alias": name, "Icon": icon,
            "Class": dbus.UInt32(0), "Appearance": dbus.UInt16(0), "Paired": dbus.Boolean(paired),
            "Trusted": dbus.Boolean(False), "Blocked": dbus.Boolean(False), "LegacyPairing": dbus.Boolean(False),
            "Connected": dbus.Boolean(False), "ServicesResolved": dbus.Boolean(False), "RSSI": dbus.Int16(-50),
            "UUIDs": dbus.Array([], signature="s"), "Modalias": "", "Adapter": dbus.ObjectPath("/org/bluez/hci0")}}
        if battery is not None:
            interfaces["org.bluez.Battery1"] = {"Percentage": dbus.Byte(battery)}
        super().__init__(path, interfaces)

    @dbus.service.method(DEVICE, async_callbacks=("ok", "fail"))
    def Pair(self, ok, fail):
        calls.append(f"Pair {short(self.path)}")
        if self.interfaces[DEVICE]["Paired"]:
            fail(AlreadyExists("Already Exists"))
            return
        if not agent:
            fail(AuthenticationRejected("no agent"))
            return

        def confirmed(*_):
            self.change(DEVICE, {"Paired": dbus.Boolean(True)})
            ok()

        agent_object().RequestConfirmation(dbus.ObjectPath(self.path), dbus.UInt32(123456), dbus_interface=AGENT,
                                           reply_handler=confirmed,
                                           error_handler=lambda e: fail(AuthenticationRejected("rejected")), timeout=60)

    @dbus.service.method(DEVICE)
    def CancelPairing(self):
        calls.append(f"CancelPairing {short(self.path)}")

    @dbus.service.method(DEVICE)
    def Connect(self):
        calls.append(f"Connect {short(self.path)}")
        queue = failures.get(self.path, [])
        if queue:
            error = queue.pop(0)
            if error == "in-progress":
                # the device connecting by itself: done a moment later
                GLib.timeout_add(800, lambda: (self.change(DEVICE, {"Connected": dbus.Boolean(True)}), False)[1])
                raise InProgress("In Progress")
            raise Failed("br-connection-page-timeout")
        self.change(DEVICE, {"Connected": dbus.Boolean(True)})

    @dbus.service.method(DEVICE)
    def Disconnect(self):
        calls.append(f"Disconnect {short(self.path)}")
        self.change(DEVICE, {"Connected": dbus.Boolean(False)})

    @dbus.service.method(DEVICE, in_signature="s")
    def ConnectProfile(self, uuid):
        pass

    @dbus.service.method(DEVICE, in_signature="s")
    def DisconnectProfile(self, uuid):
        pass


class Control(dbus.service.Object):
    """The test's handle: what happened, and BlueZ's own requests to the agent."""
    def __init__(self):
        super().__init__(bus, "/org/fieldsignal/FakeBluez")

    @dbus.service.method("org.fieldsignal.FakeBluez", out_signature="as")
    def Calls(self):
        return dbus.Array(calls, signature="s")

    @dbus.service.method("org.fieldsignal.FakeBluez", in_signature="os")
    def AskService(self, device, uuid):
        """A device connecting a profile by itself: AuthorizeService to the default agent."""
        agent_object().AuthorizeService(device, uuid, dbus_interface=AGENT, timeout=60,
                                        reply_handler=lambda *_: calls.append(f"service {short(device)} accepted"),
                                        error_handler=lambda e: calls.append(f"service {short(device)} rejected"))

    @dbus.service.method("org.fieldsignal.FakeBluez", in_signature="o")
    def AskConfirmation(self, device):
        """A confirmation the shell did not start a pairing for."""
        agent_object().RequestConfirmation(device, dbus.UInt32(111111), dbus_interface=AGENT, timeout=60,
                                           reply_handler=lambda *_: calls.append(f"confirm {short(device)} accepted"),
                                           error_handler=lambda e: calls.append(f"confirm {short(device)} rejected"))

    @dbus.service.method("org.fieldsignal.FakeBluez", in_signature="oas")
    def FailConnect(self, device, errors):
        failures[str(device)] = [str(e) for e in errors]

    @dbus.service.method("org.fieldsignal.FakeBluez", in_signature="ob")
    def SetConnected(self, device, connected):
        objects[str(device)].change(DEVICE, {"Connected": dbus.Boolean(connected)})

    @dbus.service.method("org.fieldsignal.FakeBluez", in_signature="oy")
    def SetBattery(self, device, percent):
        objects[str(device)].change("org.bluez.Battery1", {"Percentage": dbus.Byte(percent)})


root = Root()
Managers()
Adapter()
Device("11:11:11:11:11:11", "Buds", "audio-headphones", False, battery=70)
Device("22:22:22:22:22:22", "Phone", "phone", True)
Device("33:33:33:33:33:33", "Keys", "input-keyboard", False)
Control()
name = dbus.service.BusName("org.kde.bluezqt.fakebluez", bus)
GLib.MainLoop().run()
