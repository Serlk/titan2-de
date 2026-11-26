"""Чтение и точечная запись ~/.config/titan/<имя>.toml для демонов без titan-settings.

Те же файлы пишет «Настройки» (titan-settings); здесь — для titan-gestured и других
пакетов, которым надо поменять один ключ (режим звонка), сохранив остальное.
"""

import os
import tomllib


def path(name):
    base = os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config")
    return os.path.join(base, "titan", name + ".toml")


def load(name):
    try:
        with open(path(name), "rb") as f:
            return tomllib.load(f)
    except (OSError, tomllib.TOMLDecodeError):
        return {}


def get(name, key, default=None):
    return load(name).get(key, default)


def _value(v):
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, (int, float)):
        return repr(v)
    if isinstance(v, str):
        return '"' + v.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'
    if isinstance(v, (list, tuple)):
        return "[" + ", ".join(_value(x) for x in v) + "]"
    raise TypeError(repr(v))


def _key(k):
    return k if k.replace("_", "").replace("-", "").isalnum() and k.isascii() else _value(k)


def dumps(data):
    lines = [f"{_key(k)} = {_value(v)}" for k, v in data.items() if not isinstance(v, dict)]
    for k, table in data.items():
        if isinstance(table, dict):
            lines += ["", f"[{_key(k)}]"] + [f"{_key(tk)} = {_value(tv)}" for tk, tv in table.items()]
    return "\n".join(lines) + "\n"


def set_key(name, key, value):
    data = load(name)
    data[key] = value
    p = path(name)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    tmp = p + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(dumps(data))
    os.replace(tmp, p)


def mtime(name):
    try:
        return os.path.getmtime(path(name))
    except OSError:
        return None
