"""Field / Signal: где titan-gestured встречается с этой оболочкой, а не с titan-shell.

Распознаватель, режим мыши, профили программ и кнопки корпуса — те же, что в Titan DE.
Меняется только стык:

- главный экран — окно оболочки (org.fieldsignal.Shell), а не пустой рабочий стол niri;
  для профилей это по-прежнему «org.titan.Home»;
- навигация («домой», соседняя программа, обзор, поиск, назад в оболочке) и кнопка питания —
  команды field-signal-ctl: экраном, блокировкой и меню питания владеет оболочка;
- блокировка — field-signal-lock;
- состояние для экрана (подсказки клавиш, режим мыши, HUD, радиальное меню, peek) идёт в тот же
  сокет titan-shell.sock — его слушает Field / Signal.

Включается, когда задан FIELD_SIGNAL_CONTROL (сессия device-session).
"""

import os
import shutil
import subprocess

SHELL_APP_ID = "org.fieldsignal.Shell"
HOME_APP_ID = "org.titan.Home"


def enabled():
    return bool(os.environ.get("FIELD_SIGNAL_CONTROL"))


def _ctl_program():
    return os.environ.get("FIELD_SIGNAL_CTL") or shutil.which("field-signal-ctl") or "field-signal-ctl"


def ctl(*args):
    """field-signal-ctl КОМАНДА [АРГУМЕНТ] — без ожидания ответа."""
    try:
        subprocess.Popen([_ctl_program(), *args], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                         start_new_session=True)
        return True
    except OSError:
        return False


def ctl_sync(*args, timeout=2.0):
    """field-signal-ctl с ответом: True — оболочка приняла команду. Для кнопки питания:
    не ответила — gestured делает всё сам, как в Titan (экран не должен остаться тёмным)."""
    try:
        return subprocess.run([_ctl_program(), *args], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                              timeout=timeout).returncode == 0
    except (OSError, subprocess.SubprocessError):
        return False


# системная навигация → команды оболочки
NAV = {"home": ("home",), "next": ("next",), "prev": ("previous",), "overview": ("tasks",),
       "back": ("back",), "search": ("search",)}


def nav(action):
    cmd = NAV.get(action)
    return ctl(*cmd) if cmd else False


def is_shell(app_id):
    return app_id == SHELL_APP_ID


def lock_command():
    program = os.environ.get("FIELD_SIGNAL_LOCK") or shutil.which("field-signal-lock")
    return [program, "--daemonize"] if program else None


# главный экран этой оболочки: радиальное меню — её разделы, а не программы GNOME
HOME_RADIAL = [("Терминал", "spawn:foot"), ("Файлы", "fs:launch files"), ("Заметки", "fs:launch notes"),
               ("Задачи", "fs:tasks"), ("Настройки", "fs:settings")]
