"""Режим звонка: звук / вибрация / без звука — ключ ringer в ~/.config/titan/notifications.toml.

Кнопками громкости, как в Android: громкость вниз до нуля → вибрация → без звука;
вверх из «без звука» → вибрация → звук на первой ступени. Читают titan-notifyd
(звук и вибрация уведомлений), titan-shell (значок в строке статуса, плитка «Звук»).
"""

from . import conf

MODES = ["sound", "vibrate", "silent"]
STEP = 5                 # шаг громкости кнопкой, %


def get():
    m = conf.get("notifications", "ringer", "sound")
    return m if m in MODES else "sound"


def set(mode):
    if mode in MODES:
        conf.set_key("notifications", "ringer", mode)


def cycle(mode):
    """Плитка шторки: звук → вибрация → без звука → звук."""
    return MODES[(MODES.index(mode) + 1) % len(MODES)] if mode in MODES else "sound"


def volume_step(volume, mode, up, step=STEP):
    """Кнопка громкости: (новая громкость %, новый режим)."""
    if up:
        if mode == "silent":
            return 0, "vibrate"
        if mode == "vibrate":
            return step, "sound"
        return min(100, volume + step), "sound"
    if mode == "silent":
        return 0, "silent"
    if mode == "vibrate":
        return 0, "silent"
    if volume - step <= 0:
        return 0, "vibrate"
    return volume - step, "sound"
