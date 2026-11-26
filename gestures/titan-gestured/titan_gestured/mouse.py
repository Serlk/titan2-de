"""Режим мыши: сенсорный слой клавиатуры — тачпад, работает в любой программе.

Включается сочетанием ◁ + □ (нажать вместе), выключается им же или ◁.
Для правши (hand="right"):

    правая половина сенсора   ведение — указатель, короткий тап — клик
    левая половина сенсора    ведение — прокрутка (вверх-вниз и вбок)
    F, ␣                      левая кнопка (держать — тащить, выделять)
    G                         правая кнопка
    D                         средняя кнопка
    Z X C V A                 отменить, вырезать, копировать, вставить, выделить всё
    ◁                         выйти из режима

Остальные клавиши (буквы, ⌫, ↵, ⇧, fn = Ctrl, alt) идут программам как есть;
с зажатым fn/alt/⇧ и Z X C V A — настоящие сочетания (fn + C в терминале — прерывание).
В терминале C и V — Ctrl+Shift+C/V. □ — домой (по отпусканию).
Для левши половины и кнопки зеркальны: J, ␣ — левая, H — правая, K — средняя.

Чистая логика без evdev: на вход касания по слотам мультитача (координаты
сенсора 0..1) и клавиши Titan, на выход — действия, которые выполняет демон:

    ("move", dx, dy)      смещение указателя, отсчёты REL_X/REL_Y
    ("wheel", v, h)       прокрутка в единицах hi-res (120 = один щелчок колеса)
    ("button", b, 1|0)    b — "left" | "right" | "middle"
    ("combo", name)       "copy" | "cut" | "paste" | "undo" | "all"
    ("exit",)
"""

import os
import tomllib

from titan_device import layout

COUNTS_PER_MM = 14.0     # указатель: отсчётов на мм пути пальца, дальше — ускорение libinput
SCROLL_MM = 3.0          # путь пальца на один щелчок колеса
SCROLL_START_MM = 1.2    # меньше — дрожь пальца при нажатии клавиши, не прокрутка
TAP_S = 0.22             # тап-клик: короче этого…
TAP_MM = 1.2             # …и почти без движения

BUTTONS = {
    "right": {"F": "left", "SPACE": "left", "G": "right", "D": "middle"},
    "left": {"J": "left", "SPACE": "left", "H": "right", "K": "middle"},
}
COMBOS = {"Z": "undo", "X": "cut", "C": "copy", "V": "paste", "A": "all"}

# подписи для подсказки «что делают клавиши» (whichkey оболочки)
LABELS = {"left": "клик", "right": "правая", "middle": "средняя",
          "undo": "отменить", "cut": "вырезать", "copy": "копир.", "paste": "встав.", "all": "всё"}


def labels(hand="right"):
    out = {k: LABELS[b] for k, b in BUTTONS[hand].items()}
    out.update({k: LABELS[c] for k, c in COMBOS.items()})
    out["BACK"] = "выход"
    return out


# ~/.config/titan/gestures.toml (пишет titan-settings, раздел «Сенсор и жесты»)
DEFAULTS = {
    "hand": "right",          # right | left — какая половина сенсора ведёт указатель
    "pointer_speed": 1.0,     # множитель COUNTS_PER_MM
    "scroll_speed": 1.0,      # множитель скорости прокрутки (делит SCROLL_MM)
    "natural_scroll": True,   # содержимое едет за пальцем
    "tap_click": True,        # короткий тап по половине указателя — клик
    "hold_ms": 450,           # порог удержания клавиши (распознаватель, HOLD_S)
    "typing_guard_ms": 2000,  # в текстовом поле после клавиши столько новое касание не двигает курсор
}
LIMITS = {"pointer_speed": (0.2, 5.0), "scroll_speed": (0.2, 5.0), "hold_ms": (150, 1500),
          "typing_guard_ms": (300, 5000)}


def config_path():
    base = os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config")
    return os.path.join(base, "titan", "gestures.toml")


def load_config(path=None):
    """Настройки жестов поверх значений по умолчанию; кривые значения — по умолчанию."""
    cfg = dict(DEFAULTS)
    try:
        with open(path or config_path(), "rb") as f:
            data = tomllib.load(f)
    except (OSError, tomllib.TOMLDecodeError):
        return cfg
    for k, default in DEFAULTS.items():
        v = data.get(k, default)
        if isinstance(default, bool):
            ok = isinstance(v, bool)
        elif isinstance(default, (int, float)):
            ok = isinstance(v, (int, float)) and not isinstance(v, bool)
            if ok and k in LIMITS:
                lo, hi = LIMITS[k]
                v = min(hi, max(lo, v))
        else:
            ok = v in ("right", "left")
        cfg[k] = v if ok else default
    return cfg


class _Touch:
    def __init__(self, role, x, y, t):
        self.role = role            # "pointer" | "scroll"
        self.x, self.y, self.t0 = x, y, t
        self.path = 0.0             # пройдено, мм
        self.keyed = False          # во время касания нажимали клавишу — это не тап
        self.axis = None            # прокрутка: "v" | "h" после порога
        self.rest = [0.0, 0.0]      # дробные остатки


class Mouse:
    def __init__(self, hand="right", pointer_speed=1.0, scroll_speed=1.0, natural_scroll=True, tap_click=True):
        self.hand = hand
        self.configure(dict(DEFAULTS, hand=hand, pointer_speed=pointer_speed, scroll_speed=scroll_speed,
                            natural_scroll=natural_scroll, tap_click=tap_click))
        self.touches = {}
        self.pointer = None         # слот, который ведёт указатель (первый на своей половине)
        self.down = {}              # клавиша → кнопка, которую она держит
        self.out = []

    @classmethod
    def from_config(cls, cfg):
        m = cls()
        m.configure(cfg)
        return m

    def configure(self, cfg):
        """Применить настройки на ходу (файл поменяли, пока режим включён)."""
        if cfg["hand"] != getattr(self, "hand", None) and getattr(self, "down", None):
            return                               # не менять руку, пока держат кнопку
        self.hand = cfg["hand"]
        self.counts_per_mm = COUNTS_PER_MM * cfg["pointer_speed"]
        self.scroll_mm = SCROLL_MM / cfg["scroll_speed"]
        self.natural = cfg["natural_scroll"]
        self.tap_click = cfg["tap_click"]

    def _pointer_side(self, x):
        return x >= 0.5 if self.hand == "right" else x < 0.5

    # ------------------------------------------------------------ касания

    def touch_down(self, slot, x, y, t):
        role = "pointer" if self._pointer_side(x) else "scroll"
        self.touches[slot] = _Touch(role, x, y, t)
        if role == "pointer" and self.pointer is None:
            self.pointer = slot

    def touch_move(self, slot, x, y, t):
        tc = self.touches.get(slot)
        if tc is None:
            self.touch_down(slot, x, y, t)
            return
        dx, dy = layout.to_mm(x - tc.x, y - tc.y)
        tc.x, tc.y = x, y
        tc.path += (dx * dx + dy * dy) ** 0.5
        if tc.role == "pointer":
            if slot == self.pointer:
                self._move(tc, dx, dy)
        elif not any(b for b in self.down.values()):
            self._scroll(tc, dx, dy)     # с зажатой кнопкой — палец на клавише, не прокрутка

    def touch_up(self, slot, t):
        tc = self.touches.pop(slot, None)
        if tc is None:
            return
        if slot == self.pointer:
            self.pointer = next((s for s, o in self.touches.items() if o.role == "pointer"), None)
            if self.tap_click and tc.role == "pointer" and not tc.keyed and t - tc.t0 < TAP_S \
                    and tc.path < TAP_MM:
                self.out += [("button", "left", 1), ("button", "left", 0)]

    def _move(self, tc, dx, dy):
        fx = dx * self.counts_per_mm + tc.rest[0]
        fy = dy * self.counts_per_mm + tc.rest[1]
        ix, iy = int(fx), int(fy)
        tc.rest = [fx - ix, fy - iy]
        if ix or iy:
            self.out.append(("move", ix, iy))

    def _scroll(self, tc, dx, dy):
        if tc.axis is None:
            if tc.path < SCROLL_START_MM:
                return
            tc.axis = "v" if abs(dy) >= abs(dx) else "h"
        # «естественная» прокрутка, как на сенсорном экране: содержимое едет за пальцем
        sign = 1 if self.natural else -1
        if tc.axis == "v":
            f = sign * dy / self.scroll_mm * 120 + tc.rest[1]
            v = int(f)
            tc.rest[1] = f - v
            if v:
                self.out.append(("wheel", v, 0))
        else:
            f = -sign * dx / self.scroll_mm * 120 + tc.rest[0]
            h = int(f)
            tc.rest[0] = f - h
            if h:
                self.out.append(("wheel", 0, h))

    # ------------------------------------------------------------ клавиши

    def key(self, name, value):
        """True — клавиша обработана режимом; False — отдать программам как есть."""
        if value:
            for tc in self.touches.values():
                tc.keyed = True
        button = BUTTONS[self.hand].get(name)
        if button:
            if value == 1 and name not in self.down:
                self.down[name] = button
                self.out.append(("button", button, 1))
            elif value == 0 and name in self.down:
                self.out.append(("button", self.down.pop(name), 0))
            return True
        if name in COMBOS:
            if value == 1:
                self.out.append(("combo", COMBOS[name]))
            return True
        if name == "BACK":
            if value == 1:
                self.out.append(("exit",))
            return True
        return False

    def release_all(self):
        """Выход из режима: отпустить кнопки, забыть касания."""
        for button in self.down.values():
            self.out.append(("button", button, 0))
        self.down.clear()
        self.touches.clear()
        self.pointer = None

    def drain(self):
        out, self.out = self.out, []
        return out
