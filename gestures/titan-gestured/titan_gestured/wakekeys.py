"""Какие клавиши клавиатуры будят погашенный экран (power.toml, ключ wake_keys).

niri включает погашенный экран на любой ввод: буква, нажатая в кармане, будила телефон и
печаталась в открытую программу. Пока экран тёмный, titan-gestured забирает все клавиши себе
(у titan-keyboard — команда passthrough) и будит экран только тем, что выбрано в настройках:
  alt   — только Alt (по умолчанию);
  any   — любая клавиша (сама клавиша не печатается);
  power — клавиатура экран не будит, только кнопка питания.
Настройку пишет оболочка (Настройки → Питание и экран); кривое значение — alt.
"""

import os
import tomllib

from evdev import ecodes as E

MODES = ("alt", "any", "power")
DEFAULT = "alt"
ALT_CODES = {E.KEY_LEFTALT, E.KEY_RIGHTALT}


def config_path():
    base = os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config")
    return os.path.join(base, "titan", "power.toml")


def mtime(path=None):
    try:
        return os.stat(path or config_path()).st_mtime
    except OSError:
        return None


def load(path=None):
    try:
        with open(path or config_path(), "rb") as f:
            value = tomllib.load(f).get("wake_keys", DEFAULT)
    except (OSError, tomllib.TOMLDecodeError):
        return DEFAULT
    return value if value in MODES else DEFAULT


def wakes(mode, code, name=None):
    """Будит ли нажатие (value 1) клавиши code / name погашенный экран."""
    if mode == "any":
        return True
    if mode == "alt":
        return name == "ALT" or code in ALT_CODES
    return False
