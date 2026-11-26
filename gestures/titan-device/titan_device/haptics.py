"""Вибрация: короткие отклики жестов и нажатий, уведомления, звонок.

    from titan_device import haptics
    haptics.buzz("tick")      # шаг жеста, системный жест (домой, обзор, назад, окно)
    haptics.buzz("press")     # долгое нажатие сработало
    haptics.buzz("notify")    # уведомление (titan-notifyd в режиме звонка «вибрация»)
    haptics.buzz("ring")      # звонок: повторяется, пока не haptics.stop()
    haptics.buzz("error")     # отказ, неверный PIN
    haptics.stop()            # прервать текущий шаблон (в том числе ring)
    haptics.available()       # описание найденного вибромотора или None

buzz() не блокирует: шаблон играет фоновый поток, вызывать можно из главного
цикла GTK сколько угодно часто. Нет вибромотора, нет прав (устройство ввода —
группа input) или вибрация выключена — тихо ничего, без исключений.

Вибромотор ищем в порядке:
  1. устройство evdev с force-feedback FF_RUMBLE / FF_PERIODIC — так mainline
     показывает моторы (regulator-haptic, gpio-vibrator, pwm-vibrator, ff-memless);
  2. /sys/class/leds/vibrator — старый «transient trigger» (duration + activate);
  3. /sys/class/timed_output/vibrator/enable — Android-ядра.

Настройки — $XDG_CONFIG_HOME/titan/haptics.toml (раздел «Звук → Вибрация»):
    enabled = true               общий выключатель
    strength = "medium"          low | medium | high
    gestures = true              tick — жесты сенсора и тачскрина
    keys = true                  press, error — долгие нажатия, отказы
    notifications = true         notify
    calls = true                 ring
Файл перечитывается при изменении (проверка mtime не чаще раза в 0,5 с).
"""

import glob
import os
import threading
import time
import tomllib

# шаблон — [(вибрация мс, пауза мс), …]; ring повторяется до stop()
PATTERNS = {
    "tick": [(12, 0)],
    "press": [(28, 0)],
    "notify": [(70, 90), (70, 0)],
    "ring": [(500, 700)],
    "error": [(40, 60), (40, 60), (40, 0)],
}
REPEAT = {"ring"}
CATEGORY = {"tick": "gestures", "press": "keys", "error": "keys", "notify": "notifications", "ring": "calls"}
STRENGTH = {"low": 0.45, "medium": 0.75, "high": 1.0}
DEFAULTS = {"enabled": True, "strength": "medium", "gestures": True, "keys": True,
            "notifications": True, "calls": True}
RECHECK_S = 0.5


def config_path():
    base = os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config")
    return os.path.join(base, "titan", "haptics.toml")


class _Config:
    """Настройки с кешем: stat не чаще RECHECK_S, разбор — только при смене mtime."""

    def __init__(self):
        self.data, self.mtime, self.checked = dict(DEFAULTS), None, 0.0

    def get(self):
        now = time.monotonic()
        if now - self.checked >= RECHECK_S:
            self.checked = now
            try:
                mtime = os.stat(config_path()).st_mtime
            except OSError:
                mtime = None
            if mtime != self.mtime:
                self.mtime = mtime
                self.data = load_config()
        return self.data


def load_config(path=None):
    out = dict(DEFAULTS)
    try:
        with open(path or config_path(), "rb") as f:
            raw = tomllib.load(f)
    except (OSError, tomllib.TOMLDecodeError):
        return out
    for k, v in DEFAULTS.items():
        if isinstance(v, bool) and isinstance(raw.get(k), bool):
            out[k] = raw[k]
    if raw.get("strength") in STRENGTH:
        out["strength"] = raw["strength"]
    return out


def allowed(pattern, cfg):
    """Играть ли шаблон при этих настройках."""
    return pattern in PATTERNS and cfg["enabled"] and cfg.get(CATEGORY[pattern], True)


# ---------------------------------------------------------------- бэкенды

class _FF:
    """evdev force-feedback: эффект загружается на время одного импульса и сразу стирается."""

    def __init__(self, path, name):
        self.path, self.name = path, name
        self.dev = None
        self.periodic = False

    def describe(self):
        return f"{self.name} ({self.path}, force-feedback)"

    def _open(self):
        if self.dev is None:
            import evdev
            self.dev = evdev.InputDevice(self.path)    # не grab: другим устройство не закрываем
            ff = self.dev.capabilities().get(evdev.ecodes.EV_FF, [])
            self.periodic = evdev.ecodes.FF_RUMBLE not in ff
        return self.dev

    def pulse(self, ms, k):
        from evdev import ecodes as E, ff
        try:
            dev = self._open()
            mag = max(1, min(0xFFFF, int(0xFFFF * k)))
            if self.periodic:
                kind = ff.EffectType(ff_periodic_effect=ff.Periodic(
                    waveform=E.FF_SINE, period=10, magnitude=mag // 2, offset=0, phase=0,
                    envelope=ff.Envelope(0, 0, 0, 0)))
                etype = E.FF_PERIODIC
            else:
                kind = ff.EffectType(ff_rumble_effect=ff.Rumble(strong_magnitude=mag, weak_magnitude=mag // 2))
                etype = E.FF_RUMBLE
            effect = ff.Effect(etype, -1, 0, ff.Trigger(0, 0), ff.Replay(int(ms), 0), kind)
            eid = dev.upload_effect(effect)
            dev.write(E.EV_FF, eid, 1)
            time.sleep(ms / 1000)
            dev.erase_effect(eid)
            return True
        except Exception:      # устройство пропало, нет прав на запись, драйвер отказал
            self.dev = None
            return False


class _Sysfs:
    """leds/vibrator (transient trigger) или timed_output: длительность в мс, силы нет — сила = длительность."""

    def __init__(self, kind, base):
        self.kind, self.base = kind, base

    def describe(self):
        return f"{self.base} ({self.kind})"

    def _write(self, name, value):
        with open(os.path.join(self.base, name), "w") as f:
            f.write(str(value))

    def pulse(self, ms, k):
        ms = max(5, int(ms * (0.6 + 0.4 * k)))
        try:
            if self.kind == "leds":
                self._write("duration", ms)
                self._write("activate", 1)
            else:
                self._write("enable", ms)
            time.sleep(ms / 1000)
            return True
        except OSError:
            return False


def find_backend(input_paths=None, sys_root="/sys/class"):
    """Первый найденный вибромотор или None. input_paths — для тестов (иначе evdev.list_devices())."""
    try:
        import evdev
        from evdev import ecodes as E
        paths = evdev.list_devices() if input_paths is None else input_paths
        for p in paths:
            try:
                d = evdev.InputDevice(p)
            except OSError:
                continue
            try:
                if d.name.startswith("titan-"):
                    continue
                ff = d.capabilities().get(E.EV_FF, [])
                if E.FF_RUMBLE in ff or E.FF_PERIODIC in ff:
                    return _FF(p, d.name)
            finally:
                d.close()
    except ImportError:
        pass
    leds = os.path.join(sys_root, "leds", "vibrator")
    if os.path.isfile(os.path.join(leds, "activate")) and os.path.isfile(os.path.join(leds, "duration")):
        return _Sysfs("leds", leds)
    for base in glob.glob(os.path.join(sys_root, "timed_output", "vibrator*")):
        if os.path.isfile(os.path.join(base, "enable")):
            return _Sysfs("timed_output", base)
    return None


# ---------------------------------------------------------------- проигрыватель

class Player:
    """Один фоновый поток: новый шаблон прерывает текущий (в том числе звонок)."""

    def __init__(self, backend=None, config=None):
        self._backend = backend
        self._found = backend is not None
        self.config = config or _Config()
        self.lock = threading.Lock()
        self.wake = threading.Condition(self.lock)
        self.pending = None
        self.generation = 0
        self.thread = None

    def backend(self):
        if not self._found:
            self._found = True
            self._backend = find_backend()
        return self._backend

    def buzz(self, pattern, force=False):
        cfg = self.config.get()
        if not force and not allowed(pattern, cfg):
            return False
        if pattern not in PATTERNS or self.backend() is None:
            return False
        with self.lock:
            self.generation += 1
            self.pending = (pattern, STRENGTH[cfg["strength"]], self.generation)
            if self.thread is None:
                self.thread = threading.Thread(target=self._run, daemon=True)
                self.thread.start()
            self.wake.notify()
        return True

    def stop(self):
        with self.lock:
            self.generation += 1
            self.pending = None
            self.wake.notify()

    def _run(self):
        while True:
            with self.lock:
                while self.pending is None:
                    self.wake.wait()
                pattern, k, gen = self.pending
                self.pending = None
            self._play(pattern, k, gen)

    def _current(self, gen):
        with self.lock:
            return gen == self.generation

    def _play(self, pattern, k, gen):
        steps = PATTERNS[pattern]
        while True:
            for on, off in steps:
                if not self._current(gen):
                    return
                if not self._backend.pulse(on, k):
                    return
                end = time.monotonic() + off / 1000
                while off and time.monotonic() < end:
                    if not self._current(gen):
                        return
                    time.sleep(min(0.05, max(0.0, end - time.monotonic())))
            if pattern not in REPEAT:
                return


_player = Player()


def buzz(pattern, force=False):
    """Сыграть шаблон, если вибрация включена (force — для кнопки «Проверить»). True — принято."""
    try:
        return _player.buzz(pattern, force)
    except Exception:          # вибрация никогда не роняет вызывающий процесс
        return False


def stop():
    try:
        _player.stop()
    except Exception:
        pass


def available():
    """Описание найденного вибромотора или None."""
    try:
        b = _player.backend()
    except Exception:
        return None
    return b.describe() if b else None
