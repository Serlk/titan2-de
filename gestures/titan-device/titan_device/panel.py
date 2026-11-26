"""Включена ли панель: dpms подключённого DRM-коннектора (/sys/class/drm/card*-*/dpms).

Экран гасят и включают несколько процессов, и все — через niri (кнопка питания — titan-gestured,
бездействие — titan-lock idle, входящий звонок — titan-phone), а niri об этом событий не шлёт.
Общий источник правды — dpms коннектора: ядро обновляет его, когда композитор меняет ACTIVE
у CRTC (drm_atomic_helper_update_legacy_modeset_state).

Watch верит «On» только после того, как хоть раз (в любом процессе сеанса) видел «Off»: если
композитор гасит экран, не выключая CRTC, dpms всегда «On», и верить ему нельзя. Отметка —
файл $XDG_RUNTIME_DIR/titan-dpms-ok. «Off» — верен всегда.
"""

import glob
import os

SYSFS = "/sys/class/drm"


def state(root=SYSFS):
    """True — панель включена, False — погашена, None — не узнать (нет DRM, стенд)."""
    for path in sorted(glob.glob(os.path.join(root, "card*-*", "dpms"))):
        try:
            with open(os.path.join(os.path.dirname(path), "status")) as f:
                if f.read().strip() != "connected":
                    continue
            with open(path) as f:
                return f.read().strip() == "On"
        except OSError:
            continue
    return None


def _trust_path():
    return os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "titan-dpms-ok")


class Watch:
    def __init__(self, root=SYSFS):
        self.root = root
        self.trusted = os.path.exists(_trust_path())

    def state(self):
        """Как state(), но «On» — только если dpms уже показывал «Off» (иначе None)."""
        s = state(self.root)
        if s is False and not self.trusted:
            self.trusted = True
            try:
                open(_trust_path(), "w").close()
            except OSError:
                pass
        if s is True and not self.trusted:
            self.trusted = os.path.exists(_trust_path())     # мог увидеть другой процесс
            if not self.trusted:
                return None
        return s
