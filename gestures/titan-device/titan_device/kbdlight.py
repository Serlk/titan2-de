"""Подсветка клавиатуры Titan 2 (/sys/class/leds/*kbd_backlight*).

KeyLight (ниже) — политика, как на Android: владелец узла в сессии — titan-gestured.
Функции off/on/toggle — прежний простой путь (гасить вместе с экраном) для Titan DE.

off() запоминает яркость в $XDG_RUNTIME_DIR/titan-kbdlight и ставит 0, on() возвращает
её. Файл общий: экран может погасить один процесс (кнопка питания — titan-gestured),
а включить другой (бездействие — titan-lock). Нет подсветки или прав — тихо ничего
(запись разрешена группе input правилом brightnessctl/udev).
"""

import glob
import os
import time
from collections import deque

from . import conf

LEDS = "/sys/class/leds"


def _led(root=LEDS):
    found = sorted(glob.glob(os.path.join(root, "*kbd_backlight*")))
    return found[0] if found else None


def _saved_path():
    return os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "titan-kbdlight")


def _read(path):
    try:
        with open(path) as f:
            return int(f.read().strip() or 0)
    except (OSError, ValueError):
        return None


def _write(path, value):
    try:
        with open(path, "w") as f:
            f.write(str(value))
        return True
    except OSError:
        return False


def off(root=LEDS):
    led = _led(root)
    if not led:
        return False
    now = _read(os.path.join(led, "brightness"))
    if now:                                   # уже 0 — не затирать сохранённое
        _write(_saved_path(), now)
    return _write(os.path.join(led, "brightness"), 0)


def on(root=LEDS):
    led = _led(root)
    if not led:
        return False
    saved = _read(_saved_path())
    if saved is None:
        return False                          # гасили не мы — не трогаем
    try:
        os.unlink(_saved_path())
    except OSError:
        pass
    return _write(os.path.join(led, "brightness"), saved)


def toggle(root=LEDS):
    """Кнопка корпуса: выключить подсветку клавиатуры или вернуть прежнюю (или полную) яркость."""
    led = _led(root)
    if not led:
        return False
    now = _read(os.path.join(led, "brightness")) or 0
    if now:
        return off(root)
    if _read(_saved_path()) is not None:
        return on(root)
    return _write(os.path.join(led, "brightness"), _read(os.path.join(led, "max_brightness")) or 1)


# ---------------------------------------------------------------- политика (KEYBOARD-BACKLIGHT-spec)
#
# Один владелец узла — titan-gestured (он видит все нажатия и тачпад): горит после нажатия клавиши
# или длинного свайпа по тачпаду, гаснет через тайм-аут и сразу с экраном, через 500 мс после
# включения экрана возвращается; яркость ручная или по датчику света (lux / 10). Настройки —
# ~/.config/titan/kbdlight.toml, их пишут «Настройки» оболочки, плитка шторки и кнопка корпуса.

CONFIG = "kbdlight"
DEFAULTS = {"level": 50, "auto": False, "timeout": 5, "swipe": True, "last_timeout": 5}
TIMEOUTS = (0, 3, 5, 10, 15, 30, -1)   # 0 — всегда выкл, −1 — пока горит экран
MIN_ON = 8                             # самый тусклый «вкл» (как на Android: ниже почти не видно)
RESTORE_MS = 500                       # экран включился — подсветка через полсекунды
SWIPE_SHARE = 810 / 1440               # длинный горизонтальный свайп: больше 56 % ширины
AUTO_WINDOW_S = 1.5                    # сглаживание датчика
AUTO_STEP = 5                          # гистерезис: менять уровень, только если разница не меньше


def settings():
    """Настройки из kbdlight.toml, неверные значения — по умолчанию."""
    raw = conf.load(CONFIG)
    out = dict(DEFAULTS)
    lvl = raw.get("level")
    if isinstance(lvl, int) and not isinstance(lvl, bool):
        out["level"] = max(MIN_ON, min(100, lvl))
    for key in ("auto", "swipe"):
        if isinstance(raw.get(key), bool):
            out[key] = raw[key]
    for key in ("timeout", "last_timeout"):
        if raw.get(key) in TIMEOUTS and not isinstance(raw.get(key), bool):
            out[key] = raw[key]
    if out["last_timeout"] == 0:
        out["last_timeout"] = DEFAULTS["last_timeout"]
    return out


def auto_level(lux):
    """Уровень по освещённости, %: как Android (lux / 10), но не ниже MIN_ON."""
    return max(MIN_ON, min(100, round(max(0.0, lux) / 10)))


class KeyLight:
    """after(ms, fn) → id и cancel(id) — таймеры (GLib.timeout_add / source_remove); fn
    возвращает False. Пишет в узел только при изменении значения."""

    def __init__(self, after, cancel, root=LEDS, now=time.monotonic, log=lambda *a: None):
        self.after, self.cancel, self.now, self.log = after, cancel, now, log
        self.led = _led(root)
        self.max = (_read(os.path.join(self.led, "max_brightness")) or 100) if self.led else 0
        self.cfg = settings()
        self.screen_on = True
        self.lit = False
        self.written = None
        self.auto_now = None           # уровень по датчику, %
        self.samples = deque()         # (время, lux)
        self._timer = None             # тайм-аут
        self._restore = None           # возврат после включения экрана

    @property
    def available(self):
        return bool(self.led)

    # ---------------------------------------------------------- узел

    def value(self):
        """Значение для узла сейчас: ручной уровень или по датчику, не ниже минимума «вкл»."""
        pct = self.auto_now if self.cfg["auto"] and self.auto_now is not None else self.cfg["level"]
        v = round(pct * self.max / 100)
        return max(v, max(1, round(MIN_ON * self.max / 100)))

    def _write(self, v):
        if not self.led or v == self.written:
            return
        if _write(os.path.join(self.led, "brightness"), v):
            self.written = v

    def _show(self):
        self.lit = True
        self._write(self.value())

    def _hide(self):
        self.lit = False
        self._write(0)

    # ---------------------------------------------------------- таймеры

    def _stop(self, name):
        handle = getattr(self, name)
        if handle is not None:
            self.cancel(handle)
            setattr(self, name, None)

    def _arm(self):
        self._stop("_timer")
        if self.cfg["timeout"] > 0:
            self._timer = self.after(self.cfg["timeout"] * 1000, self._expired)

    def _expired(self):
        self._timer = None
        self._hide()
        return False

    def _restored(self):
        self._restore = None
        if self.screen_on and self.cfg["timeout"] != 0:
            self._show()
            self._arm()
        return False

    # ---------------------------------------------------------- события

    def start(self):
        """Сразу после запуска: экран включён — гореть и отсчитывать тайм-аут."""
        if self.screen_on and self.cfg["timeout"] != 0:
            self._show()
            self._arm()
        else:
            self._hide()

    def key(self):
        """Нажатие клавиши (или длинный свайп): при включённом экране зажечь и перезапустить тайм-аут."""
        if not self.screen_on or self.cfg["timeout"] == 0:
            return
        self._stop("_restore")
        self._show()
        self._arm()

    def swipe(self, dx, span):
        """Касание тачпада закончилось: dx — сдвиг по X от касания, span — ширина тачпада."""
        if self.cfg["swipe"] and span > 0 and abs(dx) > span * SWIPE_SHARE:
            self.key()

    def screen(self, on):
        if on == self.screen_on:
            return
        self.screen_on = on
        self._stop("_timer")
        self._stop("_restore")
        if not on:
            self._hide()                  # сразу: при погашенном экране такты ШИМ выключены
        elif self.cfg["timeout"] != 0:
            self._restore = self.after(RESTORE_MS, self._restored)

    def lux(self, value):
        """Показание датчика света (оболочка передаёт его, пока включён авто-режим)."""
        t = self.now()
        self.samples.append((t, float(value)))
        while self.samples and t - self.samples[0][0] > AUTO_WINDOW_S:
            self.samples.popleft()
        new = auto_level(sum(v for _, v in self.samples) / len(self.samples))
        if self.auto_now is None or abs(new - self.auto_now) >= AUTO_STEP \
                or (new != self.auto_now and new in (MIN_ON, 100)):
            self.auto_now = new
            if self.lit and self.cfg["auto"]:
                self._show()

    def reload(self):
        """Настройки поменялись: применить сразу."""
        old, self.cfg = self.cfg, settings()
        if old == self.cfg:
            return
        if self.cfg["timeout"] == 0 or not self.screen_on:
            self._stop("_timer")
            self._hide()
        else:
            # человек трогает настройки: подсветка загорается — новую яркость видно сразу
            self._stop("_restore")
            self._show()
            self._arm()

    def toggle(self):
        """Плитка в шторке и кнопка корпуса: «всегда выкл» ↔ последний ненулевой тайм-аут."""
        t = self.cfg["timeout"]
        if t != 0:
            conf.set_key(CONFIG, "last_timeout", t)
            conf.set_key(CONFIG, "timeout", 0)
        else:
            conf.set_key(CONFIG, "timeout", self.cfg["last_timeout"])
        self.reload()
        return self.cfg["timeout"] != 0
