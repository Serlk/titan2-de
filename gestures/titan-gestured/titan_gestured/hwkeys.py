"""Боковые кнопки Titan 2: питание (mtk-pmic-keys) и громкость (gpio-keys).

Питание: короткое нажатие — погасить экран и заблокировать (при погашенном —
включить), долгое (≥ LONG_S) — меню питания оболочки. Громкость — шаг громкости
и режимы звонка (titan_device.ringer).

Устройства ищем по имени: gpio-keys / gpio_keys (громкость) и *-pmic-keys (питание на
PMIC MediaTek — на Titan 2 кнопка питания там, а не в gpio-keys). На ноутбуке-стенде
кнопки питания и громкости есть у его собственной клавиатуры («Power Button» ACPI),
захватывать её нельзя (Titan-ввод на ноутбуке — только по F8).
TITAN_HWKEYS=/dev/input/eventN[,/dev/input/eventM] — указать устройства явно.

Выключение и перезагрузка — `doas -n /sbin/poweroff|reboot` (OpenRC, без logind); правило
doas — packages/titan-session/doas/titan.conf. На стенде (TITAN_NESTED, TITAN_POWER_DRY)
команды только пишутся в журнал.
"""

import os
import shutil

from evdev import ecodes as E

LONG_S = 0.6
KEYS = (E.KEY_POWER, E.KEY_VOLUMEUP, E.KEY_VOLUMEDOWN)


def is_hwkeys(name, caps):
    """Кнопки корпуса телефона, а не клавиатура ноутбука."""
    n = name.lower()
    return any(s in n for s in ("gpio-keys", "gpio_keys", "pmic-keys", "pmic_keys")) \
        and any(k in caps.get(E.EV_KEY, []) for k in KEYS)


class PowerKey:
    """Короткое / долгое нажатие питания; долгое срабатывает, не дожидаясь отпускания."""

    def __init__(self):
        self.down_at = None
        self.fired = False

    def press(self, t):
        self.down_at, self.fired = t, False

    def tick(self, t):
        if self.down_at is not None and not self.fired and t - self.down_at >= LONG_S:
            self.fired = True
            return "long"
        return None

    def release(self, t):
        if self.down_at is None:
            return None
        long_ = self.fired or t - self.down_at >= LONG_S
        fired, self.down_at = self.fired, None
        if fired:
            return None                  # меню уже открыто на удержании
        return "long" if long_ else "short"


class ScreenshotChord:
    """Громкость вниз + питание вместе — снимок экрана, как в Android.

    Громкость вниз ждёт CHORD_S: пришло питание — это снимок (шаг громкости не делается);
    не пришло — обычный шаг. Питание, нажатое первым, подхватывает громкость вниз, пока его
    короткое/долгое ещё не сработало. Отпускания клавиш сочетания — никому.
    Чистая логика: на вход нажатия, на выход действия ("shot",) / ("volume_down",) / ("power_cancel",).
    """

    CHORD_S = 0.15

    def __init__(self):
        self.vol_down_at = None      # громкость вниз нажата и ждёт
        self.vol_held = False
        self.power_held = False
        self.chorded = False         # в этом нажатии уже был снимок
        self.out = []

    def volume_down(self, value, t):
        if value == 1:
            self.vol_held = True
            if self.power_held and not self.chorded:
                self.chorded = True
                self.out += [("power_cancel",), ("shot",)]
                return
            self.vol_down_at = t
        elif value == 0:
            self.vol_held = False
            if self.vol_down_at is not None:          # отпустили раньше срока — обычный шаг
                self.vol_down_at = None
                if not self.chorded:
                    self.out.append(("volume_down",))
            if not self.power_held:
                self.chorded = False
        elif value == 2 and not self.chorded and self.vol_down_at is None:
            self.out.append(("volume_down",))         # автоповтор — как раньше

    def power(self, value, t):
        """True — питание поглощено сочетанием (ни короткого, ни долгого)."""
        if value == 1:
            self.power_held = True
            if self.vol_down_at is not None and not self.chorded:
                self.vol_down_at = None
                self.chorded = True
                self.out.append(("shot",))
                return True
            return False
        self.power_held = False
        swallowed = self.chorded
        if not self.vol_held:
            self.chorded = False
        return swallowed

    def tick(self, t):
        if self.vol_down_at is not None and t - self.vol_down_at >= self.CHORD_S:
            self.vol_down_at = None
            if not self.chorded:
                self.out.append(("volume_down",))

    def drain(self):
        out, self.out = self.out, []
        return out


def dry():
    return os.environ.get("TITAN_NESTED") == "1" or bool(os.environ.get("TITAN_POWER_DRY"))


def system_command(action):
    """poweroff / reboot → команда; None — неизвестное действие."""
    return {"poweroff": ["doas", "-n", "/sbin/poweroff"], "reboot": ["doas", "-n", "/sbin/reboot"]}.get(action)


def lock_command():
    """Экран блокировки titan-lock, если он установлен (иначе только гасим экран)."""
    if shutil.which("titan-lock"):
        return ["titan-lock", "lock"]
    try:
        import importlib.util
        if importlib.util.find_spec("titan_lock"):
            return ["python3", "-m", "titan_lock", "lock"]
    except (ImportError, ValueError):
        pass
    return None
