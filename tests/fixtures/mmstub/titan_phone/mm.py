"""Константы и разбор ModemManager D-Bus API — то подмножество, которым пользуется Titan.

Звонилка, сообщения и строка статуса говорят с модемом только через этот API
(org.freedesktop.ModemManager1): так они работают и с настоящим ModemManager, и с
заглушкой (mmstub), и с модемным демоном Titan 2, если он отдаёт тот же API (или мост).

Шина: настоящий ModemManager — системная; заглушка на стенде — сессионная
(TITAN_MM_BUS=session). Пути и интерфейсы — как в документации ModemManager 1.x.
"""

import os

SERVICE = "org.freedesktop.ModemManager1"
ROOT = "/org/freedesktop/ModemManager1"
I_MODEM = "org.freedesktop.ModemManager1.Modem"
I_3GPP = "org.freedesktop.ModemManager1.Modem.Modem3gpp"
I_USSD = "org.freedesktop.ModemManager1.Modem.Modem3gpp.Ussd"
I_VOICE = "org.freedesktop.ModemManager1.Modem.Voice"
I_MESSAGING = "org.freedesktop.ModemManager1.Modem.Messaging"
I_CALL = "org.freedesktop.ModemManager1.Call"
I_SMS = "org.freedesktop.ModemManager1.Sms"
I_SIM = "org.freedesktop.ModemManager1.Sim"
I_SIGNAL = "org.freedesktop.ModemManager1.Modem.Signal"

# Use the enums shipped with libmm-glib on the target. The fallback keeps the simulator
# usable on development hosts without ModemManager's introspection package.
try:
    import gi
    gi.require_version("ModemManager", "1.0")
    from gi.repository import ModemManager as _MM
except (ImportError, ValueError):
    _MM = None


def _enum(group, name, fallback):
    return int(getattr(getattr(_MM, group, None), name, fallback))


_MODEM_NAMES = ("failed", "unknown", "initializing", "locked", "disabled", "disabling", "enabling",
                "enabled", "searching", "registered", "disconnecting", "connecting", "connected")
MODEM_STATE = {_enum("ModemState", name.upper(), i - 1): name for i, name in enumerate(_MODEM_NAMES)}
_CALL_NAMES = ("unknown", "dialing", "ringing-out", "ringing-in", "active", "held", "waiting", "terminated")
CALL_STATE = {_enum("CallState", name.upper().replace("-", "_"), i): name for i, name in enumerate(_CALL_NAMES)}
(CALL_UNKNOWN, CALL_DIALING, CALL_RINGING_OUT, CALL_RINGING_IN, CALL_ACTIVE, CALL_HELD,
 CALL_WAITING, CALL_TERMINATED) = tuple(CALL_STATE)
DIR_INCOMING = _enum("CallDirection", "INCOMING", 1)
DIR_OUTGOING = _enum("CallDirection", "OUTGOING", 2)
(REASON_UNKNOWN, REASON_OUTGOING_STARTED, REASON_INCOMING_NEW, REASON_ACCEPTED,
 REASON_TERMINATED, REASON_REFUSED_OR_BUSY) = tuple(
    _enum("CallStateReason", name, i) for i, name in enumerate(
        ("UNKNOWN", "OUTGOING_STARTED", "INCOMING_NEW", "ACCEPTED", "TERMINATED", "REFUSED_OR_BUSY")))
SMS_UNKNOWN, SMS_STORED, SMS_RECEIVING, SMS_RECEIVED, SMS_SENDING, SMS_SENT = tuple(
    _enum("SmsState", name, i) for i, name in enumerate(
        ("UNKNOWN", "STORED", "RECEIVING", "RECEIVED", "SENDING", "SENT")))
PDU_DELIVER = _enum("SmsPduType", "DELIVER", 1)
PDU_SUBMIT = _enum("SmsPduType", "SUBMIT", 2)
LTE = _enum("ModemAccessTechnology", "LTE", 1 << 14)
ACCESS_TECH = [(_enum("ModemAccessTechnology", name, bit), label) for name, bit, label in (
    ("5GNR", 1 << 15, "5G"), ("LTE", 1 << 14, "4G"), ("LTE_CAT_M", 1 << 16, "4G"),
    ("LTE_NB_IOT", 1 << 17, "4G"), ("HSPA_PLUS", 1 << 9, "H+"), ("HSPA", 1 << 8, "3G"),
    ("HSUPA", 1 << 7, "3G"), ("HSDPA", 1 << 6, "3G"), ("UMTS", 1 << 5, "3G"),
    ("EDGE", 1 << 4, "E"), ("GPRS", 1 << 3, "2G"), ("GSM", 1 << 2, "2G"), ("GSM_COMPACT", 1 << 1, "2G"))]


def bus_type():
    """Gio.BusType для ModemManager: системная, на стенде — сессионная (заглушка)."""
    from gi.repository import Gio
    return Gio.BusType.SESSION if os.environ.get("TITAN_MM_BUS") == "session" else Gio.BusType.SYSTEM


def tech_label(mask):
    for bit, label in ACCESS_TECH:
        if mask & bit:
            return label
    return ""


def normalize_number(number, country_code="7"):
    """Номер для сравнения: только цифры и ведущий +; российские 8XXXXXXXXXX → +7XXXXXXXXXX.

    Нужен, чтобы «8 (999) 123-45-67», «+7 999 1234567» и «79991234567» были одним контактом.
    """
    s = "".join(ch for ch in number if ch.isdigit() or ch == "+")
    if not s:
        return ""
    plus = s.startswith("+")
    digits = s.lstrip("+").replace("+", "")
    if not plus and country_code == "7" and len(digits) == 11 and digits[0] in "78":
        return "+7" + digits[1:]
    if not plus and len(digits) == 10 and country_code:
        return f"+{country_code}{digits}"
    return ("+" if plus else "") + digits


def same_number(a, b, country_code="7"):
    na, nb = normalize_number(a, country_code), normalize_number(b, country_code)
    if not na or not nb:
        return False
    if na == nb:
        return True
    # короткие и местные: совпадение по последним 10 цифрам
    da, db = na.lstrip("+"), nb.lstrip("+")
    return len(da) >= 10 and len(db) >= 10 and da[-10:] == db[-10:]
