"""Программируемые кнопки корпуса Titan 2 (две слева): что делать на короткое, двойное
и долгое нажатие. Настройки — ~/.config/titan/buttons.toml, пишет раздел «Кнопки корпуса»
в «Настройках», выполняет titan-gestured.

    [upper]                      # верхняя слева (mtk-pmic-keys, код 249)
    short = "search"
    double = "none"
    long = "command"
    long_command = "~/bin/vpn-toggle.sh"
    [lower]                      # нижняя слева (gpio-keys, код 250)
    short = "app"
    short_app = "foot.desktop"

Действие — одно из ACTIONS; "app" берёт <нажатие>_app (id .desktop), "command" —
<нажатие>_command (строка для sh -c, ~ раскрывается). Коды кнопок — [codes], если
на другом устройстве они иные.
"""

from . import conf

BUTTONS = ("upper", "lower")
PRESSES = ("short", "double", "long")
CODES = {"upper": 249, "lower": 250}
LONG_S = 0.6
DOUBLE_S = 0.3

# id действия → подпись (переводит раздел настроек; здесь — для журнала)
ACTIONS = [
    ("none", "Nothing"),
    ("search", "Search and commands"),
    ("clipboard", "Clipboard history"),
    ("mouse", "Mouse mode"),
    ("screenshot", "Screenshot"),
    ("dnd", "Do not disturb"),
    ("ringer", "Sound / vibrate / silent"),
    ("kbdlight", "Keyboard backlight"),
    ("nightlight", "Night light"),
    ("lock", "Lock screen"),
    ("screen_off", "Screen off"),
    ("home", "Home screen"),
    ("back", "Back"),
    ("overview", "Overview"),
    ("app", "Open an app…"),
    ("command", "Run a command…"),
]
ACTION_IDS = [a for a, _ in ACTIONS]

DEFAULTS = {
    "upper": {"short": "search", "double": "none", "long": "mouse"},
    "lower": {"short": "screenshot", "double": "none", "long": "dnd"},
}


def load():
    """{кнопка: {нажатие: действие, нажатие_app: …, нажатие_command: …}} с проверкой значений."""
    data = conf.load("buttons")
    out = {}
    for b in BUTTONS:
        raw = data.get(b) if isinstance(data.get(b), dict) else {}
        cfg = dict(DEFAULTS[b])
        for p in PRESSES:
            if raw.get(p) in ACTION_IDS:
                cfg[p] = raw[p]
            for extra in ("app", "command"):
                v = raw.get(f"{p}_{extra}")
                if isinstance(v, str):
                    cfg[f"{p}_{extra}"] = v
        out[b] = cfg
    codes = data.get("codes") if isinstance(data.get("codes"), dict) else {}
    out["codes"] = {b: codes[b] if isinstance(codes.get(b), int) else CODES[b] for b in BUTTONS}
    return out


def button_for(code, cfg):
    return next((b for b, c in cfg["codes"].items() if c == code), None)


class Press:
    """Короткое / двойное / долгое нажатие одной кнопки.

    double_enabled=False — короткое срабатывает сразу при отпускании (без ожидания второго).
    События: press(t), release(t) и tick(t) раз в ~10 мс; каждое возвращает "short" |
    "double" | "long" | None.
    """

    def __init__(self):
        self.down_at = None
        self.long_fired = False
        self.pending_short = None        # время отпускания, ждём второе нажатие
        self.double_enabled = False

    def press(self, t):
        if self.pending_short is not None and t - self.pending_short <= DOUBLE_S:
            self.pending_short = None
            self.down_at = None
            self.long_fired = True       # второе нажатие — это двойное, его отпускание ничего не даёт
            return "double"
        self.down_at, self.long_fired = t, False
        return None

    def release(self, t):
        if self.down_at is None:
            self.long_fired = False
            return None
        fired, self.down_at = self.long_fired, None
        self.long_fired = False
        if fired:
            return None
        if self.double_enabled:
            self.pending_short = t
            return None
        return "short"

    def tick(self, t):
        if self.down_at is not None and not self.long_fired and t - self.down_at >= LONG_S:
            self.long_fired = True
            return "long"
        if self.pending_short is not None and t - self.pending_short > DOUBLE_S:
            self.pending_short = None
            return "short"
        return None
