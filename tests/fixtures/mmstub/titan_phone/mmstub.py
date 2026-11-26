"""Заглушка модема: изображает ModemManager (org.freedesktop.ModemManager1) на D-Bus.

Как на Titan 2 с 16.11.2026 (плагин mtk-ccci, docs/modemmanager-frontend.md): каждая SIM —
отдельный модем MM. SIM 1 — Device «mtk-ccci» (t2, 25020, данные), SIM 2 — «mtk-ccci-sim2»
(OperatorName — только код «25002», имя DE берёт из своей таблицы). У каждого модема свои
сигнал, регистрация, Voice, Messaging, SIM, PowerState, режимы сети, Signal.

    TITAN_MM_BUS=session python3 -m titan_phone.mmstub            служба
    python3 -m titan_phone.mmstub call [1|2] +79991234567          входящий звонок на SIM
    python3 -m titan_phone.mmstub sms [1|2] +79991234567 "Привет"  входящая SMS на SIM
    python3 -m titan_phone.mmstub answer | hangup | busy           собеседник отвечает / кладёт трубку / занято
    python3 -m titan_phone.mmstub signal [1|2] 40                  сила сигнала, %
    python3 -m titan_phone.mmstub restart [1|2]                    модем SIM пропадает и появляется под новым путём
    python3 -m titan_phone.mmstub dsds on|off                      политика DSDS: входящий на другую SIM во время разговора
                                                                   отклоняется плагином (terminated, refused-or-busy)

Переменные: TITAN_STUB_SINGLE=1 — одиночный режим (один модем, SimSlots, SetPrimarySimSlot
пересоздаёт модем); TITAN_STUB_NO_SIM2=1 — модема SIM 2 нет; TITAN_STUB_LATENCY=2.5 — смена
состояний звонка с задержкой; TITAN_STUB_STATE_SIGNAL_ONLY=1 — состояние звонка только сигналом
StateChanged; TITAN_STUB_MULTIPART=1 — SMS сначала «receiving», потом собранная;
TITAN_STUB_DENY_CONTROL=1 — политика polkit Titan 2: Device.Control запрещён всем, кроме
titan-modem-control (владельца org.titan.ModemControl).

Управление — интерфейс org.titan.ModemStub на /org/titan/ModemStub той же шины.
"""

import datetime
import os
import sys

from gi.repository import Gio, GLib

from . import mm

CONTROL_PATH = "/org/titan/ModemStub"
CONTROL_IFACE = "org.titan.ModemStub"
ANSWER_AFTER_S = 3          # исходящий: собеседник «берёт трубку» через столько секунд
RESTART_S = 1               # перезапуск модема / смена слота: пропадает и появляется под новым путём
LATENCY_S = float(os.environ.get("TITAN_STUB_LATENCY", "0") or 0)
SINGLE = bool(os.environ.get("TITAN_STUB_SINGLE"))
DENY_CONTROL = bool(os.environ.get("TITAN_STUB_DENY_CONTROL"))
CONTROL_METHODS = {"Enable", "SetPowerState", "SetCurrentModes", "Setup", "SendPin", "SendPuk", "SetPrimarySimSlot"}

POWER_LOW, POWER_ON = 2, 3
MODE_2G, MODE_3G, MODE_4G, MODE_5G = 2, 4, 8, 16
SUPPORTED = [(MODE_5G | MODE_4G | MODE_3G | MODE_2G, MODE_5G), (MODE_4G | MODE_3G | MODE_2G, MODE_4G),
             (MODE_3G | MODE_2G, MODE_3G), (MODE_2G, 0)]
LOCK_NONE, LOCK_PIN = 1, 2

XML = f"""
<node>
  <interface name="org.freedesktop.DBus.ObjectManager">
    <method name="GetManagedObjects"><arg type="a{{oa{{sa{{sv}}}}}}" direction="out"/></method>
    <signal name="InterfacesAdded"><arg type="o"/><arg type="a{{sa{{sv}}}}"/></signal>
    <signal name="InterfacesRemoved"><arg type="o"/><arg type="as"/></signal>
  </interface>
  <interface name="{mm.I_MODEM}">
    <method name="Enable"><arg type="b" direction="in"/></method>
    <method name="SetPowerState"><arg type="u" direction="in"/></method>
    <method name="SetCurrentModes"><arg type="(uu)" direction="in"/></method>
    <method name="SetPrimarySimSlot"><arg type="u" direction="in"/></method>
    <property name="Device" type="s" access="read"/>
    <property name="State" type="i" access="read"/>
    <property name="StateFailedReason" type="u" access="read"/>
    <property name="PowerState" type="u" access="read"/>
    <property name="SimSlots" type="ao" access="read"/>
    <property name="PrimarySimSlot" type="u" access="read"/>
    <property name="EquipmentIdentifier" type="s" access="read"/>
    <property name="Revision" type="s" access="read"/>
    <property name="SignalQuality" type="(ub)" access="read"/>
    <property name="AccessTechnologies" type="u" access="read"/>
    <property name="SupportedModes" type="a(uu)" access="read"/>
    <property name="CurrentModes" type="(uu)" access="read"/>
    <property name="UnlockRequired" type="u" access="read"/>
    <property name="UnlockRetries" type="a{{uu}}" access="read"/>
    <property name="OwnNumbers" type="as" access="read"/>
    <property name="Manufacturer" type="s" access="read"/>
    <property name="Model" type="s" access="read"/>
    <property name="Sim" type="o" access="read"/>
  </interface>
  <interface name="{mm.I_3GPP}">
    <property name="OperatorName" type="s" access="read"/>
    <property name="OperatorCode" type="s" access="read"/>
    <property name="RegistrationState" type="u" access="read"/>
  </interface>
  <interface name="{mm.I_USSD}">
    <method name="Initiate"><arg type="s" direction="in"/><arg type="s" direction="out"/></method>
    <method name="Cancel"/>
  </interface>
  <interface name="{mm.I_VOICE}">
    <method name="ListCalls"><arg type="ao" direction="out"/></method>
    <method name="CreateCall"><arg type="a{{sv}}" direction="in"/><arg type="o" direction="out"/></method>
    <method name="DeleteCall"><arg type="o" direction="in"/></method>
    <method name="HangupAll"/>
    <signal name="CallAdded"><arg type="o"/></signal>
    <signal name="CallDeleted"><arg type="o"/></signal>
    <property name="Calls" type="ao" access="read"/>
  </interface>
  <interface name="{mm.I_MESSAGING}">
    <method name="List"><arg type="ao" direction="out"/></method>
    <method name="Create"><arg type="a{{sv}}" direction="in"/><arg type="o" direction="out"/></method>
    <method name="Delete"><arg type="o" direction="in"/></method>
    <signal name="Added"><arg type="o"/><arg type="b"/></signal>
    <signal name="Deleted"><arg type="o"/></signal>
    <property name="Messages" type="ao" access="read"/>
  </interface>
  <interface name="{mm.I_SIM}">
    <method name="SendPin"><arg type="s" direction="in"/></method>
    <method name="SendPuk"><arg type="s" direction="in"/><arg type="s" direction="in"/></method>
    <property name="Active" type="b" access="read"/>
    <property name="OperatorName" type="s" access="read"/>
    <property name="OperatorIdentifier" type="s" access="read"/>
    <property name="SimIdentifier" type="s" access="read"/>
    <property name="Imsi" type="s" access="read"/>
  </interface>
  <interface name="{mm.I_SIGNAL}">
    <method name="Setup"><arg type="u" direction="in"/></method>
    <property name="Rate" type="u" access="read"/>
    <property name="Lte" type="a{{sv}}" access="read"/>
  </interface>
  <interface name="{mm.I_CALL}">
    <method name="Start"/>
    <method name="Accept"/>
    <method name="Hangup"/>
    <method name="SendDtmf"><arg type="s" direction="in"/></method>
    <signal name="StateChanged"><arg type="i"/><arg type="i"/><arg type="u"/></signal>
    <signal name="DtmfReceived"><arg type="s"/></signal>
    <property name="State" type="i" access="read"/>
    <property name="StateReason" type="i" access="read"/>
    <property name="Direction" type="i" access="read"/>
    <property name="Number" type="s" access="read"/>
  </interface>
  <interface name="{mm.I_SMS}">
    <method name="Send"/>
    <method name="Store"><arg type="u" direction="in"/></method>
    <property name="State" type="u" access="read"/>
    <property name="PduType" type="u" access="read"/>
    <property name="Number" type="s" access="read"/>
    <property name="Text" type="s" access="read"/>
    <property name="Timestamp" type="s" access="read"/>
  </interface>
  <interface name="{CONTROL_IFACE}">
    <method name="IncomingCall"><arg type="s" direction="in"/></method>
    <method name="IncomingCallOn"><arg type="u" direction="in"/><arg type="s" direction="in"/></method>
    <method name="IncomingSms"><arg type="s" direction="in"/><arg type="s" direction="in"/></method>
    <method name="IncomingSmsOn"><arg type="u" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/></method>
    <method name="RemoteAnswer"/>
    <method name="RemoteHangup"/>
    <method name="RemoteBusy"/>
    <method name="SetSignal"><arg type="u" direction="in"/></method>
    <method name="SetSignalOn"><arg type="u" direction="in"/><arg type="u" direction="in"/></method>
    <method name="RestartModem"><arg type="u" direction="in"/></method>
    <method name="SetDsdsPolicy"><arg type="b" direction="in"/></method>
    <method name="FailSend"><arg type="u" direction="in"/><arg type="b" direction="in"/></method>
    <method name="LockSim"><arg type="u" direction="in"/></method>
    <method name="Calls"><arg type="a(usii)" direction="out"/></method>
  </interface>
</node>
"""

NODE = Gio.DBusNodeInfo.new_for_xml(XML)
IFACES = {i.name: i for i in NODE.interfaces}
PROP_TYPES = {i.name: {p.name: p.signature for p in i.properties} for i in NODE.interfaces}
# как у пользователя: SIM 1 — t2 (имя есть), SIM 2 — МегаФон (только код)
SIMS = {1: {"OperatorName": "t2", "OperatorIdentifier": "25020", "SimIdentifier": "89701200000000000001",
            "Imsi": "250200000000001"},
        2: {"OperatorName": "", "OperatorIdentifier": "25002", "SimIdentifier": "89700200000000000002",
            "Imsi": "250020000000002"}}
OPERATORS = {1: ("t2", "25020"), 2: ("25002", "25002")}


def _now():
    return datetime.datetime.now().astimezone().isoformat(timespec="seconds")


class Stub:
    def __init__(self, conn):
        self.conn = conn
        self.props = {}
        self.reg = {}
        self.next_id = {"Call": 0, "SMS": 0, "Modem": 0, "SIM": 0}
        self.modems = {}            # slot → путь модема (в одиночном режиме — ключ 1)
        self.owner = {}             # путь звонка / SMS → путь модема
        self.primary = 1
        self.dsds = False
        self.fail_send = set()
        self.sim_paths = {}
        self._register(mm.ROOT, "org.freedesktop.DBus.ObjectManager")
        self._register(CONTROL_PATH, CONTROL_IFACE)
        for slot in (1, 2):
            path = f"{mm.ROOT}/SIM/{slot - 1}"
            self.sim_paths[slot] = path
            self.props[path] = {mm.I_SIM: dict(SIMS[slot], Active=True)}
            self._register(path, mm.I_SIM)
        self.next_id["SIM"] = 2
        if SINGLE:
            self._make_modem(1, announce=False)
        else:
            self._make_modem(1, announce=False)
            if not os.environ.get("TITAN_STUB_NO_SIM2"):
                self._make_modem(2, announce=False)

    # ---------------------------------------------------------- модемы

    def _make_modem(self, slot, announce=True):
        """Модем SIM под новым путём /Modem/N (как ModemManager после перезапуска / reprobe)."""
        n = self.next_id["Modem"]
        self.next_id["Modem"] += 1
        path = f"{mm.ROOT}/Modem/{n}"
        sim_slot = self.primary if SINGLE else slot
        name, code = OPERATORS[sim_slot]
        modem = {"State": 8, "StateFailedReason": 0, "PowerState": POWER_ON, "SignalQuality": (72 - 20 * (slot - 1), True),
                 "AccessTechnologies": mm.LTE, "OwnNumbers": ["+7999000000%d" % sim_slot],
                 "Manufacturer": "MediaTek", "Model": "Titan 2", "Revision": "MOLY.stub",
                 "EquipmentIdentifier": "35000000000000%d" % slot, "Sim": self.sim_paths[sim_slot],
                 "Device": "mtk-ccci" if SINGLE or slot == 1 else "mtk-ccci-sim2",
                 "SimSlots": list(self.sim_paths.values()) if SINGLE else [],
                 "PrimarySimSlot": self.primary if SINGLE else 0,
                 "SupportedModes": SUPPORTED, "CurrentModes": SUPPORTED[0],
                 "UnlockRequired": LOCK_NONE, "UnlockRetries": {LOCK_PIN: 3}}
        self.props[path] = {
            mm.I_MODEM: modem,
            mm.I_3GPP: {"OperatorName": name, "OperatorCode": code, "RegistrationState": 1},
            mm.I_USSD: {},
            mm.I_VOICE: {"Calls": []},
            mm.I_MESSAGING: {"Messages": []},
            mm.I_SIGNAL: {"Rate": 0, "Lte": {}},
        }
        for iface in self.props[path]:
            self._register(path, iface)
        self.modems[slot] = path
        if announce:
            self._signal(mm.ROOT, "org.freedesktop.DBus.ObjectManager", "InterfacesAdded", "(oa{sa{sv}})",
                         path, self._managed(path))
        return path

    def _drop_modem(self, slot):
        path = self.modems.pop(slot, None)
        if not path:
            return
        for c in [p for p, o in self.owner.items() if o == path]:
            self.owner.pop(c, None)
            self.props.pop(c, None)
            self._unregister(c)
        self._drop(path)

    def _modem_of(self, path):
        return self.owner.get(path, path)

    def _slot_of(self, modem_path):
        for slot, path in self.modems.items():
            if path == modem_path:
                return slot
        return 0

    # ---------------------------------------------------------- D-Bus

    def _register(self, path, iface):
        rid = self.conn.register_object(path, IFACES[iface], self._call, self._get, None)
        self.reg.setdefault(path, []).append(rid)

    def _unregister(self, path):
        for rid in self.reg.pop(path, []):
            self.conn.unregister_object(rid)

    def _owner_of(self, name):
        try:
            return self.conn.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                       "GetNameOwner", GLib.Variant("(s)", (name,)), None,
                                       Gio.DBusCallFlags.NONE, 1000, None).unpack()[0]
        except GLib.Error:
            return None

    def _get(self, conn, sender, path, iface, prop):
        return GLib.Variant(PROP_TYPES[iface][prop], self.props[path][iface][prop])

    def _set(self, path, iface, **changed):
        if path not in self.props:
            return
        self.props[path][iface].update(changed)
        variants = {k: GLib.Variant(PROP_TYPES[iface][k], v) for k, v in changed.items()}
        self.conn.emit_signal(None, path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                              GLib.Variant("(sa{sv}as)", (iface, variants, [])))

    def _signal(self, path, iface, name, sig, *args):
        self.conn.emit_signal(None, path, iface, name, GLib.Variant(sig, args))

    def _managed(self, path):
        return {iface: {k: GLib.Variant(PROP_TYPES[iface][k], v) for k, v in props.items()}
                for iface, props in self.props[path].items()}

    def _call(self, conn, sender, path, iface, method, params, inv):
        # TITAN_STUB_DENY_CONTROL=1: the Titan 2 polkit policy — Device.Control refused to the
        # session user, allowed to titan-modem-control (root on the phone)
        if DENY_CONTROL and method in CONTROL_METHODS and sender != self._owner_of("org.titan.ModemControl"):
            inv.return_dbus_error("org.freedesktop.ModemManager1.Error.Core.Unauthorized",
                                  "PolicyKit authorization failed: not authorized for "
                                  "'org.freedesktop.ModemManager1.Device.Control'")
            return
        try:
            out = getattr(self, "m_" + method)(path, *params.unpack())
        except Exception as e:  # ошибку — вызывающему, служба живёт дальше
            inv.return_dbus_error("org.freedesktop.ModemManager1.Error.Core.Failed", str(e))
            return
        if out is None:
            inv.return_value(None)
        else:
            sig, value = out
            inv.return_value(GLib.Variant(f"({sig})", (value,)))

    # ---------------------------------------------------------- объекты

    def _new(self, kind, iface, props, modem):
        n = self.next_id[kind]
        self.next_id[kind] += 1
        path = f"{mm.ROOT}/{kind}/{n}"
        self.props[path] = {iface: props}
        self.owner[path] = modem
        self._register(path, iface)
        return path

    def _drop(self, path):
        ifaces = list(self.props.pop(path, {}))
        self._unregister(path)
        self.owner.pop(path, None)
        if mm.I_MODEM in ifaces:
            self._signal(mm.ROOT, "org.freedesktop.DBus.ObjectManager", "InterfacesRemoved", "(oas)", path, ifaces)

    def _calls(self, modem=None):
        return [p for p in self.props if "/Call/" in p and (modem is None or self.owner.get(p) == modem)]

    def _sms_list(self, modem):
        return [p for p in self.props if "/SMS/" in p and self.owner.get(p) == modem]

    def _call_state(self, path, new, reason, delayed=False):
        if LATENCY_S and not delayed and new != mm.CALL_TERMINATED:
            GLib.timeout_add(int(LATENCY_S * 1000), lambda: (path in self.props and
                                                           self._call_state(path, new, reason, True), False)[1])
            return
        if path not in self.props:
            return
        old = self.props[path][mm.I_CALL]["State"]
        if os.environ.get("TITAN_STUB_STATE_SIGNAL_ONLY"):
            self.props[path][mm.I_CALL].update(State=new, StateReason=reason)
        else:
            self._set(path, mm.I_CALL, State=new, StateReason=reason)
        self._signal(path, mm.I_CALL, "StateChanged", "(iiu)", old, new, reason)
        if new == mm.CALL_TERMINATED:
            GLib.timeout_add(5000, self._delete_call, path)   # если DE не удалил сам (DeleteCall)

    def _delete_call(self, path):
        modem = self.owner.get(path)
        if path in self.props and modem:
            self._drop(path)
            self._set(modem, mm.I_VOICE, Calls=self._calls(modem))
            self._signal(modem, mm.I_VOICE, "CallDeleted", "(o)", path)
        return False

    def _add_call(self, modem, number, direction, state, reason=None):
        path = self._new("Call", mm.I_CALL, {"State": state,
                                              "StateReason": mm.REASON_UNKNOWN if reason is None else reason,
                                              "Direction": direction, "Number": number}, modem)
        self._set(modem, mm.I_VOICE, Calls=self._calls(modem))
        self._signal(modem, mm.I_VOICE, "CallAdded", "(o)", path)
        return path

    def _live(self, modem=None):
        return [c for c in self._calls(modem) if self.props[c][mm.I_CALL]["State"] != mm.CALL_TERMINATED]

    # ---------------------------------------------------------- методы ModemManager

    def m_GetManagedObjects(self, path):
        return "a{oa{sa{sv}}}", {p: self._managed(p) for p in self.props if mm.I_MODEM in self.props[p]}

    def _radio(self, modem, on):
        if not on:
            for c in self._live(modem):
                self._call_state(c, mm.CALL_TERMINATED, mm.REASON_TERMINATED)
            self._set(modem, mm.I_MODEM, PowerState=POWER_LOW, SignalQuality=(0, False), AccessTechnologies=0)
            self._set(modem, mm.I_3GPP, RegistrationState=0)
            return
        self._set(modem, mm.I_MODEM, PowerState=POWER_ON, State=7)       # searching → registered
        GLib.timeout_add(600, lambda: (modem in self.props and (
            self._set(modem, mm.I_MODEM, State=8, SignalQuality=(72, True), AccessTechnologies=mm.LTE),
            self._set(modem, mm.I_3GPP, RegistrationState=1)), False)[-1])

    def m_Enable(self, path, on):
        self._set(path, mm.I_MODEM, State=8 if on else 3)
        self._radio(path, on)

    def m_SetPowerState(self, path, state):
        if state not in (POWER_LOW, POWER_ON):
            raise ValueError("unsupported power state")
        self._radio(path, state == POWER_ON)

    def m_SetCurrentModes(self, path, modes):
        if tuple(modes) not in [tuple(m) for m in SUPPORTED]:
            raise ValueError("unsupported modes")
        self._set(path, mm.I_MODEM, CurrentModes=tuple(modes))

    def m_SetPrimarySimSlot(self, path, slot):
        if not SINGLE:
            raise RuntimeError("SimSlots are not used in dual-modem mode")
        if slot not in (1, 2):
            raise ValueError("invalid SIM slot")
        if slot == self.primary:
            return
        self._drop_modem(1)
        self.primary = slot
        GLib.timeout_add(int(RESTART_S * 1000), lambda: (self._make_modem(1), False)[1])

    def m_Setup(self, path, rate):
        self._set(path, mm.I_SIGNAL, Rate=rate,
                  Lte={"rsrp": GLib.Variant("d", -95.0), "rsrq": GLib.Variant("d", -11.0),
                       "snr": GLib.Variant("d", 12.5), "rssi": GLib.Variant("d", -67.0)} if rate else {})

    def m_SendPin(self, path, pin):
        modem = next((m for m in self.modems.values() if self.props[m][mm.I_MODEM]["Sim"] == path), None)
        if pin != "1234":
            retries = self.props[modem][mm.I_MODEM]["UnlockRetries"].get(LOCK_PIN, 3) - 1 if modem else 0
            if modem:
                self._set(modem, mm.I_MODEM, UnlockRetries={LOCK_PIN: retries})
            raise ValueError("Incorrect PIN")
        if modem:
            self._set(modem, mm.I_MODEM, UnlockRequired=LOCK_NONE, State=8)

    def m_SendPuk(self, path, puk, pin):
        self.m_SendPin(path, "1234")

    def m_ListCalls(self, path):
        return "ao", self._calls(path)

    def m_CreateCall(self, path, props):
        number = props.get("number")
        if not number:
            raise ValueError("number is required")
        return "o", self._add_call(path, number, mm.DIR_OUTGOING, mm.CALL_UNKNOWN)

    def m_DeleteCall(self, path, call):
        if self.owner.get(call) != path:
            raise ValueError("no such call on this modem")
        self._delete_call(call)

    def m_HangupAll(self, path):
        for c in self._live(path):
            self._call_state(c, mm.CALL_TERMINATED, mm.REASON_TERMINATED)

    def m_Start(self, path):
        self._call_state(path, mm.CALL_DIALING, mm.REASON_OUTGOING_STARTED)
        GLib.timeout_add(700, lambda: path in self.props and self._call_state(
            path, mm.CALL_RINGING_OUT, mm.REASON_OUTGOING_STARTED) and False)
        GLib.timeout_add(ANSWER_AFTER_S * 1000, self._remote_answer, path)

    def _remote_answer(self, path):
        if path in self.props and self.props[path][mm.I_CALL]["State"] in (mm.CALL_DIALING, mm.CALL_RINGING_OUT):
            self._call_state(path, mm.CALL_ACTIVE, mm.REASON_ACCEPTED)
        return False

    def m_Accept(self, path):
        # одна радиочасть: ответить можно, только когда на другой SIM нет разговора (DSDS)
        modem = self._modem_of(path)
        if any(self._live(m) for m in self.modems.values() if m != modem):
            raise RuntimeError("the other SIM is in a call")
        self._call_state(path, mm.CALL_ACTIVE, mm.REASON_ACCEPTED)

    def m_Hangup(self, path):
        self._call_state(path, mm.CALL_TERMINATED, mm.REASON_TERMINATED)

    def m_SendDtmf(self, path, tones):
        print("DTMF:", tones, flush=True)

    def m_List(self, path):
        return "ao", self._sms_list(path)

    def m_Create(self, path, props):
        return "o", self._sms(path, props.get("number", ""), props.get("text", ""), mm.SMS_STORED, mm.PDU_SUBMIT)

    def m_Delete(self, path, sms):
        if sms in self.props and self.owner.get(sms) == path:
            self._drop(sms)
            self._set(path, mm.I_MESSAGING, Messages=self._sms_list(path))
            self._signal(path, mm.I_MESSAGING, "Deleted", "(o)", sms)

    def m_Send(self, path):
        modem = self._modem_of(path)
        if self._slot_of(modem) in self.fail_send:
            raise RuntimeError("MIPC tunnel: send failed")
        self._set(path, mm.I_SMS, State=mm.SMS_SENDING)
        GLib.timeout_add(500, lambda: path in self.props and self._set(path, mm.I_SMS, State=mm.SMS_SENT) and False)

    def m_Store(self, path, storage):
        self._set(path, mm.I_SMS, State=mm.SMS_STORED)

    def m_Initiate(self, path, command):
        return "s", f"SIM {self._slot_of(path)}: баланс 100.00 р. (заглушка, запрос {command})"

    def m_Cancel(self, path):
        pass

    def _sms(self, modem, number, text, state, pdu):
        path = self._new("SMS", mm.I_SMS, {"State": state, "PduType": pdu, "Number": number, "Text": text,
                                            "Timestamp": _now()}, modem)
        self._set(modem, mm.I_MESSAGING, Messages=self._sms_list(modem))
        self._signal(modem, mm.I_MESSAGING, "Added", "(ob)", path, pdu == mm.PDU_DELIVER)
        return path

    # ---------------------------------------------------------- управление заглушкой

    def _modem_for(self, slot):
        modem = self.modems.get(slot or 1) if not SINGLE else self.modems.get(1)
        if modem is None:
            raise RuntimeError(f"no modem for SIM {slot}")
        return modem

    def m_IncomingCall(self, path, number):
        self.m_IncomingCallOn(path, 1, number)

    def m_IncomingCallOn(self, path, slot, number):
        modem = self._modem_for(slot)
        if self.dsds and any(self._live(m) for m in self.modems.values() if m != modem):
            # политика плагина: отклонён сам, DE видит сразу terminated + refused-or-busy
            self._add_call(modem, number, mm.DIR_INCOMING, mm.CALL_TERMINATED, mm.REASON_REFUSED_OR_BUSY)
            return
        self._add_call(modem, number, mm.DIR_INCOMING, mm.CALL_RINGING_IN, mm.REASON_INCOMING_NEW)

    def m_IncomingSms(self, path, number, text):
        self.m_IncomingSmsOn(path, 1, number, text)

    def m_IncomingSmsOn(self, path, slot, number, text):
        modem = self._modem_for(slot)
        if os.environ.get("TITAN_STUB_MULTIPART"):
            sms = self._sms(modem, "", "", mm.SMS_RECEIVING, mm.PDU_DELIVER)
            GLib.timeout_add(100, lambda: (self._set(sms, mm.I_SMS, State=mm.SMS_RECEIVED,
                                                  Number=number, Text=text, Timestamp=_now()), False)[1])
        else:
            self._sms(modem, number, text, mm.SMS_RECEIVED, mm.PDU_DELIVER)

    def m_RemoteAnswer(self, path):
        for c in self._live():
            self._remote_answer(c)

    def m_RemoteHangup(self, path):
        for c in self._live():
            self._call_state(c, mm.CALL_TERMINATED, mm.REASON_TERMINATED)

    def m_RemoteBusy(self, path):
        for c in self._live():
            self._call_state(c, mm.CALL_TERMINATED, mm.REASON_REFUSED_OR_BUSY)

    def m_SetSignal(self, path, percent):
        self.m_SetSignalOn(path, 1, percent)

    def m_SetSignalOn(self, path, slot, percent):
        self._set(self._modem_for(slot), mm.I_MODEM, SignalQuality=(min(100, int(percent)), True))

    def m_RestartModem(self, path, slot):
        slot = slot or 1
        self._drop_modem(slot)
        GLib.timeout_add(int(RESTART_S * 1000), lambda: (self._make_modem(slot), False)[1])

    def m_SetDsdsPolicy(self, path, on):
        self.dsds = bool(on)

    def m_FailSend(self, path, slot, on):
        (self.fail_send.add if on else self.fail_send.discard)(slot)

    def m_LockSim(self, path, slot):
        self._set(self._modem_for(slot), mm.I_MODEM, UnlockRequired=LOCK_PIN, State=2,
                  UnlockRetries={LOCK_PIN: 3})

    def m_Calls(self, path):
        """(слот, номер, состояние, причина) всех звонков — для проверок."""
        out = []
        for c in self._calls():
            p = self.props[c][mm.I_CALL]
            out.append((self._slot_of(self.owner.get(c)), p["Number"], p["State"], p["StateReason"]))
        return "a(usii)", out


def _control(method, *args, sig=""):
    bus = Gio.bus_get_sync(mm.bus_type(), None)
    bus.call_sync(mm.SERVICE, CONTROL_PATH, CONTROL_IFACE, method, GLib.Variant(f"({sig})", args) if sig else None,
                  None, Gio.DBusCallFlags.NONE, 3000, None)


def _slot(args):
    """Необязательный номер SIM первым аргументом: «call 2 +7999…»."""
    if args and args[0] in ("1", "2"):
        return int(args[0]), args[1:]
    return 1, args


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if argv:
        cmd, rest = argv[0], argv[1:]
        if cmd == "call":
            slot, rest = _slot(rest)
            _control("IncomingCallOn", slot, rest[0], sig="us")
        elif cmd == "sms":
            slot, rest = _slot(rest)
            _control("IncomingSmsOn", slot, rest[0], " ".join(rest[1:]), sig="uss")
        elif cmd in ("answer", "hangup", "busy"):
            _control({"answer": "RemoteAnswer", "hangup": "RemoteHangup", "busy": "RemoteBusy"}[cmd])
        elif cmd == "signal":
            slot, rest = _slot(rest) if len(rest) > 1 else (1, rest)
            _control("SetSignalOn", slot, int(rest[0]), sig="uu")
        elif cmd == "restart":
            _control("RestartModem", int(rest[0]) if rest else 1, sig="u")
        elif cmd == "dsds":
            _control("SetDsdsPolicy", (rest or ["on"])[0] == "on", sig="b")
        else:
            print(__doc__)
            return 2
        return 0
    loop = GLib.MainLoop()

    def acquired(conn, name):
        print("заглушка модема:", name, "на", "сессионной" if mm.bus_type() == Gio.BusType.SESSION else "системной",
              "шине,", "один модем" if SINGLE else "два модема (SIM 1, SIM 2)", flush=True)

    holder = {}

    def bus_ready(conn, name):
        holder["stub"] = Stub(conn)
    Gio.bus_own_name(mm.bus_type(), mm.SERVICE, Gio.BusNameOwnerFlags.NONE, bus_ready, acquired,
                     lambda *a: (print("имя занято — уже работает ModemManager?", flush=True), loop.quit()))
    loop.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
