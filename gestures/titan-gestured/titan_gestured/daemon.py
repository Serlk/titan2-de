"""Живой gestured: клавиатура и тачпад ноутбука → грамматика Titan → программы в niri.

    newgrp input   # или после перелогина
    NIRI_SOCKET=... python3 -m titan_gestured.daemon

F8 — включить/выключить Titan-ввод (захват клавиатуры и тачпада).
F12 — «питание»: экран гаснет, ввод не работает.
Распознаватель — titan_gestured/recognizer.py, тот же, что в симуляторе.
"""

import json
import math
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time

import evdev
import gi
from evdev import UInput, ecodes as E

gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, Gio, GLib  # noqa: E402

from titan_device import buttons, kbdlight, layout  # noqa: E402
from titan_device import workspaces as wsp  # noqa: E402
from titan_device import haptics  # noqa: E402
from titan_device import panel  # noqa: E402
from . import recognizer  # noqa: E402
from .recognizer import Recognizer  # noqa: E402
from . import mouse  # noqa: E402
from . import hwkeys  # noqa: E402
from .i18n import _  # noqa: E402
from titan_device import ringer  # noqa: E402
from .rotation import rotate  # noqa: E402

from .profiles import SPEED_DIAL, profile_for  # noqa: E402
from . import fieldsignal  # noqa: E402
from . import wakekeys  # noqa: E402

SHELL_SOCK = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "titan-shell.sock")
KEYBOARD_SOCK = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "titan-keyboard.sock")
# клавиши, которые в поле ввода обрабатывает titan-keyboard (его ENGINE_KEYS)
ENGINE_KEYS = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ") | {"SPACE", "SHIFT", "ALT", "SYM", "FN"}

# evdev → клавиши Titan
TITAN_KEYS = {getattr(E, f"KEY_{c}"): c for c in "ABCDEFGHIJKLMNOPQRSTUVWXYZ"}
TITAN_KEYS.update({
    E.KEY_ENTER: "ENTER", E.KEY_BACKSPACE: "BKSP", E.KEY_SPACE: "SPACE",
    E.KEY_LEFTSHIFT: "SHIFT", E.KEY_RIGHTSHIFT: "SHIFT", E.KEY_LEFTALT: "ALT",
    # функциональный ряд Titan: ◁ □ ☰ на F1 F2 F3 ноутбука
    E.KEY_F1: "BACK", E.KEY_F2: "HOME", E.KEY_F3: "MENU", E.KEY_GRAVE: "SYM",
})
TITAN_TO_CODE = {v: k for k, v in TITAN_KEYS.items() if k not in (E.KEY_RIGHTSHIFT, E.KEY_F1, E.KEY_F2, E.KEY_F3)}
TITAN_TO_CODE["SHIFT"] = E.KEY_LEFTSHIFT
CTRL = {E.KEY_LEFTCTRL, E.KEY_RIGHTCTRL}
# в текстовом режиме эти клавиши идут напрямую (автоповтор, без задержки)
TEXT_RAW = {"BKSP", "ENTER"}

NAMES = {
    "ctrl": E.KEY_LEFTCTRL, "shift": E.KEY_LEFTSHIFT, "alt": E.KEY_LEFTALT, "super": E.KEY_LEFTMETA,
    "enter": E.KEY_ENTER, "escape": E.KEY_ESC, "esc": E.KEY_ESC, "tab": E.KEY_TAB, "space": E.KEY_SPACE,
    "backspace": E.KEY_BACKSPACE, "delete": E.KEY_DELETE, "home": E.KEY_HOME, "end": E.KEY_END,
    "pageup": E.KEY_PAGEUP, "pagedown": E.KEY_PAGEDOWN, "left": E.KEY_LEFT, "right": E.KEY_RIGHT,
    "up": E.KEY_UP, "down": E.KEY_DOWN, "grave": E.KEY_GRAVE,
}
for i in range(1, 13):
    NAMES[f"f{i}"] = getattr(E, f"KEY_F{i}")
for c in "abcdefghijklmnopqrstuvwxyz0123456789":
    NAMES[c] = getattr(E, f"KEY_{c.upper()}")

# комбинации, после которых фокус точно в поле ввода (до ↵ / Esc / смены окна)
FOCUS_TEXT = {"ctrl+l", "ctrl+f", "f2", "ctrl+t", "ctrl+n", "ctrl+shift+n"}

SECTORS4 = [270, 0, 90, 180]


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


def combo_codes(combo):
    return [NAMES[p] for p in combo.lower().split("+")]


def run(cmd):
    try:
        subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except OSError as e:
        log("не запустить", cmd, e)


def out_of(cmd):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, timeout=1).stdout
    except (OSError, subprocess.SubprocessError):
        return ""


class Niri:
    """Состояние окон и рабочих столов niri по event-stream."""

    def __init__(self, on_change):
        self.windows = {}
        self.workspaces = {}
        self.focused = None
        self.overview = False
        self.on_change = on_change
        threading.Thread(target=self._loop, daemon=True).start()

    def _loop(self):
        while True:
            try:
                p = subprocess.Popen(["niri", "msg", "--json", "event-stream"], stdout=subprocess.PIPE, text=True)
                for line in p.stdout:
                    try:
                        ev = json.loads(line)
                    except ValueError:
                        continue
                    GLib.idle_add(self._apply, ev)
            except OSError as e:
                log("niri event-stream:", e)
            time.sleep(1)

    def _apply(self, ev):
        if "WindowsChanged" in ev:
            self.windows = {w["id"]: w for w in ev["WindowsChanged"]["windows"]}
            for w in self.windows.values():
                if w.get("is_focused"):
                    self.focused = w["id"]
        elif "WindowOpenedOrChanged" in ev:
            w = ev["WindowOpenedOrChanged"]["window"]
            self.windows[w["id"]] = w
            if w.get("is_focused"):
                self.focused = w["id"]
        elif "WindowClosed" in ev:
            self.windows.pop(ev["WindowClosed"]["id"], None)
        elif "WindowFocusChanged" in ev:
            self.focused = ev["WindowFocusChanged"]["id"]
        elif "OverviewOpenedOrClosed" in ev:
            self.overview = ev["OverviewOpenedOrClosed"]["is_open"]
        elif "WorkspacesChanged" in ev:
            self.workspaces = {w["id"]: w for w in ev["WorkspacesChanged"]["workspaces"]}
        elif "WorkspaceActivated" in ev:
            a = ev["WorkspaceActivated"]
            target = self.workspaces.get(a["id"])
            if target is not None:
                for w in self.workspaces.values():
                    if w.get("output") == target.get("output"):
                        w["is_active"] = w["id"] == a["id"]
                    if a.get("focused"):
                        w["is_focused"] = w["id"] == a["id"]
        elif "WorkspaceActiveWindowChanged" in ev:
            a = ev["WorkspaceActiveWindowChanged"]
            if a["workspace_id"] in self.workspaces:
                self.workspaces[a["workspace_id"]]["active_window_id"] = a["active_window_id"]
        elif "WindowLayoutsChanged" in ev:
            for wid, lay in ev["WindowLayoutsChanged"]["changes"]:
                if wid in self.windows:
                    self.windows[wid]["layout"] = lay
        else:
            return False
        self.on_change()
        return False

    def home(self):
        """Виден главный экран (слой titan-home): на рабочем столе в фокусе нет окон.
        В Field / Signal главный экран — окно самой оболочки."""
        if fieldsignal.enabled():
            w = self.windows.get(self.focused)
            return w is None or fieldsignal.is_shell(w.get("app_id"))
        return wsp.is_home(list(self.workspaces.values()), list(self.windows.values()))

    def app_id(self):
        if self.home():
            return wsp.HOME_APP_ID          # главный экран — не окно, но профиль у него свой
        w = self.windows.get(self.focused)
        return w.get("app_id") if w else None

    def nav(self, action):
        """Системная навигация с учётом главного экрана; False — делать нечего."""
        if fieldsignal.enabled():
            return fieldsignal.nav(action)       # оболочка знает, где «дом» и чья очередь
        todo = wsp.nav_actions(action, list(self.workspaces.values()), list(self.windows.values()))
        for a in todo or []:
            self.action(*a)
        return bool(todo)

    def pid(self):
        w = self.windows.get(self.focused)
        return w.get("pid") if w else None

    def columns(self):
        """Окна текущего рабочего стола по порядку колонок."""
        cur = wsp.focused(list(self.workspaces.values()))
        ws = cur["id"] if cur else None
        if ws is None and self.focused in self.windows:
            ws = self.windows[self.focused].get("workspace_id")
        out = []
        for w in self.windows.values():
            if ws is not None and w.get("workspace_id") != ws:
                continue
            pos = (w.get("layout") or {}).get("pos_in_scrolling_layout") or [999, 0]
            out.append((pos[0], pos[1], w))
        out.sort(key=lambda t: (t[0], t[1]))
        return [w for _, _, w in out]

    def action(self, *args):
        if fieldsignal.enabled() and args and args[0] == "toggle-overview":
            fieldsignal.nav("overview")          # обзор — задачи оболочки
            return
        run(["niri", "msg", "action", *args])


class Focus:
    """AT-SPI: в поле ли ввода фокус — отдельно для каждого процесса.

    На шине AT-SPI все программы сессии, в том числе вне Titan, поэтому
    состояние хранится по pid и читается для окна, которое в фокусе в niri.
    """

    def __init__(self, on_change):
        self.by_pid = {}          # pid → (editable, role)
        self.on_change = on_change
        Atspi.init()
        try:
            self.listener = Atspi.EventListener.new(self._event)
            self.listener.register("object:state-changed:focused")
        except GLib.Error as e:
            log("AT-SPI недоступен:", e)

    def _event(self, ev):
        if not ev.detail1:
            return
        try:
            acc = ev.source
            pid = acc.get_process_id()
            states = acc.get_state_set()
            self.by_pid[pid] = (states.contains(Atspi.StateType.EDITABLE), acc.get_role_name())
        except GLib.Error:
            return
        self.on_change()

    def get(self, pid):
        return self.by_pid.get(pid, (None, None))


IDLE_TICK_STOP_S = 3.0
SCREEN_SYNC_GRACE_S = 2.0      # после своего вкл/выкл dpms ещё старый — не сверяем
RINGING = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "titan-ringing")   # пишет titan-phone
PHONE = ("org.titan.PhoneService", "/org/titan/PhoneService")


def phone_ringing():
    """Звонит входящий (мелодия или вибрация идёт) — titan-phone держит файл-отметку."""
    return os.path.exists(RINGING)


ALARM_RINGING = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "titan-alarm-ringing")  # titan-clock
CLOCK = ("org.titan.ClockService", "/org/titan/ClockService")


def alarm_ringing():
    """Звонит будильник — titan-clock держит файл-отметку."""
    return os.path.exists(ALARM_RINGING)


class Shell:
    """Связь с оболочкой: туда — состояние и команды, оттуда — события (peek, уведомления)."""

    def __init__(self, on_event):
        self.sock = None
        self.state = {}
        self.on_event = on_event
        self.buf = b""

    def _write(self, obj):
        msg = (json.dumps(obj, ensure_ascii=False) + "\n").encode()
        for _ in range(2):
            try:
                if self.sock is None:
                    self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                    self.sock.connect(SHELL_SOCK)
                    self.sock.setblocking(False)
                    GLib.io_add_watch(self.sock.fileno(), GLib.IO_IN | GLib.IO_HUP, self._readable, self.sock)
                    if obj is not self.state:
                        self.sock.sendall((json.dumps(self.state, ensure_ascii=False) + "\n").encode())
                self.sock.sendall(msg)
                return
            except OSError:
                self.sock = None
        # оболочки ещё нет (стартовали раньше неё) — пробовать раз в секунду, а не ждать события
        if not getattr(self, "_retrying", False):
            self._retrying = True
            GLib.timeout_add_seconds(1, self._retry)

    def _retry(self):
        if self.sock is None:
            self._write(self.state)
        self._retrying = self.sock is None
        return self._retrying

    def _readable(self, fd, cond, sock):
        if sock is not self.sock:
            return False
        try:
            data = sock.recv(65536)
        except BlockingIOError:
            return True
        except OSError:
            data = b""
        if not data:
            # оболочку перезапустили — подключиться снова, как только она поднимется,
            # и сразу отдать ей текущее состояние (не ждать следующего события)
            self.sock = None
            self.buf = b""
            GLib.timeout_add_seconds(1, self._reconnect)
            return False
        self.buf += data
        *lines, self.buf = self.buf.split(b"\n")
        for line in lines:
            try:
                self.on_event(json.loads(line))
            except ValueError:
                pass
        return True

    def _reconnect(self):
        if self.sock is None:
            self._write(self.state)
        return self.sock is None          # не вышло — попробуем через секунду

    def send(self, **upd):
        # без изменений не слать: каждое сообщение — полная перерисовка оболочки
        if self.sock is not None and all(k in self.state and self.state[k] == v for k, v in upd.items()):
            return
        self.state.update(upd)
        self._write(self.state)

    def cmd(self, name, **kw):
        self._write({"cmd": name, **kw})


class KeyboardLink:
    """Подписка на поток событий titan-keyboard. Нет модуля — None при создании.

    Если titan-keyboard перезапустили, подключаемся снова раз в секунду; on_lost и
    on_back — чтобы демон выключил Titan-ввод на время и вернул клавиатуре своё
    состояние (программа в фокусе, режим мыши).
    """

    def __init__(self, on_event, on_lost=None, on_back=None):
        self.on_event, self.on_lost, self.on_back = on_event, on_lost, on_back
        self.sock = None
        self._open()

    def _open(self):
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            sock.connect(KEYBOARD_SOCK)
        except OSError:
            sock.close()
            raise
        sock.setblocking(False)
        self.sock, self.buf = sock, b""
        GLib.io_add_watch(sock.fileno(), GLib.IO_IN | GLib.IO_HUP, self._readable)

    def _reconnect(self):
        try:
            self._open()
        except OSError:
            return True                   # ещё не поднялась — через секунду снова
        log("titan-keyboard снова на связи")
        if self.on_back:
            self.on_back()
        return False

    def send(self, obj):
        if self.sock is None:
            return
        try:
            self.sock.sendall((json.dumps(obj) + "\n").encode())
        except OSError:
            pass

    @classmethod
    def connect(cls, on_event, on_lost=None, on_back=None):
        try:
            return cls(on_event, on_lost, on_back)
        except OSError:
            return None

    def _readable(self, fd, cond):
        try:
            data = self.sock.recv(65536)
        except BlockingIOError:
            return True
        except OSError:
            data = b""
        if not data:
            log("titan-keyboard отключился")
            self.sock.close()
            self.sock = None
            if self.on_lost:
                self.on_lost()
            GLib.timeout_add_seconds(1, self._reconnect)
            return False
        self.buf += data
        *lines, self.buf = self.buf.split(b"\n")
        for line in lines:
            try:
                self.on_event(json.loads(line))
            except ValueError:
                pass
        return True


def is_pad(d, c):
    """Сенсор клавиатуры Titan 2 (Synaptics s1403) или тачпад ноутбука: мультитач-указатель,
    не сенсорный экран (у экрана INPUT_PROP_DIRECT) и не наши виртуальные устройства."""
    if d.name.startswith("titan-"):
        return False
    props = d.input_props()
    mt = E.ABS_MT_POSITION_X in [a for a, _ in c.get(E.EV_ABS, [])]
    return "touchpad" in d.name.lower() or (mt and E.INPUT_PROP_POINTER in props
                                            and E.INPUT_PROP_DIRECT not in props)


class Daemon:
    def __init__(self):
        # подсветка клавиатуры: здесь её единственный владелец (KEYBOARD-BACKLIGHT-spec)
        # (на стенде — ноутбуке — его подсветку не трогаем)
        self.keylight = kbdlight.KeyLight(GLib.timeout_add, GLib.source_remove, log=log,
                                          root=kbdlight.LEDS if not hwkeys.dry() else "/nonexistent")
        self.kl_mtime = kbdlight.conf.mtime(kbdlight.CONFIG)
        self.kl_touch = False        # касание тачпада: X в начале и сейчас — для свайпа подсветки
        self.kl_x0 = self.kl_x = None
        # клавиатурой владеет titan-keyboard; без него читаем её сами
        self.kbd_field = False
        self.kbd_bar = 0             # пунктов в полосе клавиатуры
        self.kbd_typed = set()       # клавиши, чьи символы уже вставила клавиатура
        self.up_held = 0             # шаги вверх, отложенные до конца свайпа (вдруг это бросок)
        self.multi_done = False      # действие двумя пальцами в этом свайпе уже сделано
        self.slots = {}              # мультитач: слот → tracking id
        self.slot = 0
        self.trace = None            # запись касаний (SIGUSR1), см. toggle_trace
        self.clipboard_open = False   # панель буфера titan-keyboard открыта
        self.link = KeyboardLink.connect(self._keyboard_event, self._keyboard_lost, self._keyboard_back)
        self.kbd = None
        if not self.link:
            self.kbd = self._find(lambda d, c: E.KEY_A in c.get(E.EV_KEY, []) and "touchpad" not in d.name.lower()
                                  and E.ABS_X not in [a for a, _ in c.get(E.EV_ABS, [])])
            if not self.kbd:
                sys.exit("клавиатура не найдена или нет доступа (группа input)")
        self.pad = self._find(is_pad)
        log("клавиатура:", "titan-keyboard" if self.link else self.kbd.name,
            "| тачпад:", self.pad.name if self.pad else "нет")
        keys = [c for c in range(1, 249)]
        self.ui = UInput({E.EV_KEY: keys}, name="titan-gestured-kbd")
        self.mouse = UInput({E.EV_KEY: [E.BTN_LEFT, E.BTN_RIGHT, E.BTN_MIDDLE],
                             E.EV_REL: [E.REL_X, E.REL_Y, E.REL_WHEEL, E.REL_HWHEEL,
                                        E.REL_WHEEL_HI_RES, E.REL_HWHEEL_HI_RES]},
                            name="titan-gestured-pointer")
        # режим мыши (◁ + □): сенсор клавиатуры — тачпад, см. mouse.py
        self.mouse_on = False
        # ~/.config/titan/gestures.toml: рука, скорости, тап-клик, порог удержания (titan-settings)
        self.gcfg_mtime = None
        self.gcfg = mouse.DEFAULTS
        # погашенный экран будят только выбранные клавиши (power.toml wake_keys, см. wakekeys.py)
        self.wake_mtime = wakekeys.mtime()
        self.wake_mode = wakekeys.load()
        self.dark_swallow = set()    # клавиши, нажатые на тёмном экране: их отпускания — никому
        self._passthrough_sent = None
        self._gestures_config()
        self.mousepad = mouse.Mouse.from_config(self.gcfg)
        self.mt = {}                 # слот → [x, y] в единицах сенсора
        self.mt_dirty = set()
        self.mt_up = set()
        self.wheel_acc = [0, 0]
        self.chord_swallow = set()   # отпускания клавиш сочетания ◁ + □ — никому
        self.mouse_raw = {}          # клавиши, ушедшие программам в режиме мыши: код → отправленный код
        self.mouse_home = False
        self.transform = "normal"    # поворот экрана (кнопка ⟳ оболочки): оси сенсора — вместе с ним
        self.rotate_offer = False    # оболочка показывает ⟳ — □ поворачивает, а не «домой»
        self.rec = Recognizer()
        self.t0 = time.monotonic()
        self.peek_open = False
        self.notif_count = 0
        self.shell = Shell(self._shell_event)
        # оболочка может отдавать сюда свайп «назад» ({"event": "back"}): клавиши шлёт только gestured
        self.shell.send(appBack=True)
        self.niri = Niri(self.refresh)
        self.focus = Focus(self.refresh)
        self.titan = False
        self.screen_on = True
        self.ctrl = 0
        self.raw_down = set()
        self.text_override = False
        self.radial = None
        self.scrub = None
        self.volume = self._read_volume()
        self.brightness = self._read_brightness()
        self.pad_touch = False
        self.pad_xy = (0, 0)
        self.pad_key = None
        self.pad_moved = False
        self.last_app = None
        self.debug_next = None
        self.sel_armed = False       # тап ⇧ в тексте: следующий свайп выделяет
        if self.pad:
            ax, ay = self.pad.absinfo(E.ABS_X), self.pad.absinfo(E.ABS_Y)
            self.pad_rx, self.pad_ry = (ax.min, ax.max), (ay.min, ay.max)
            abs_codes = [a for a, _ in self.pad.capabilities().get(E.EV_ABS, [])]
            if E.ABS_MT_POSITION_X in abs_codes:
                ax, ay = self.pad.absinfo(E.ABS_MT_POSITION_X), self.pad.absinfo(E.ABS_MT_POSITION_Y)
            self.mt_rx, self.mt_ry = (ax.min, ax.max), (ay.min, ay.max)
        if self.kbd:
            GLib.io_add_watch(self.kbd.fd, GLib.IO_IN, self._kbd_events)
        if self.pad:
            GLib.io_add_watch(self.pad.fd, GLib.IO_IN, self._pad_events)
        # боковые кнопки (gpio-keys): питание и громкость работают всегда, и без Titan-ввода
        self.power = hwkeys.PowerKey()
        self.chord = hwkeys.ScreenshotChord()      # громкость вниз + питание — снимок экрана
        # программируемые кнопки слева (buttons.toml): короткое / двойное / долгое
        self.btn_cfg = buttons.load()
        self.btn = {b: buttons.Press() for b in buttons.BUTTONS}
        self.power_menu_open = False
        self.hws = self._open_hwkeys()
        for d in self.hws:
            GLib.io_add_watch(d.fd, GLib.IO_IN, self._hw_events, d)
        # 10 мс тик нужен только пока идёт ввод (удержания, края, долгие нажатия — все пороги ≤ 2 с):
        # без ввода он будил CPU 100 раз в секунду. Обработчики ввода запускают его снова (_kick).
        self._tick_src = None
        self._last_input = time.monotonic()
        self._kick()
        GLib.timeout_add_seconds(1, self._gestures_config)
        # экран включают и гасят и без нас (звонок, бездействие): раз в секунду сверяемся с DRM
        self.panel = panel.Watch()
        self._screen_set_at = 0.0
        GLib.timeout_add_seconds(1, lambda: (self._screen_sync(), True)[1])
        self.keylight.start()
        self.refresh()

    @staticmethod
    def _find(pred):
        for path in evdev.list_devices():
            try:
                d = evdev.InputDevice(path)
            except OSError:
                continue
            if d.name.startswith("titan-"):
                continue
            if pred(d, d.capabilities()):
                return d
            d.close()
        return None

    def now(self):
        return time.monotonic() - self.t0

    # ------------------------------------------------------------ режимы

    def set_titan(self, on):
        if on == self.titan:
            return
        if not on:
            self.set_mouse(False)
        try:
            for d in (self.kbd, self.pad):
                if d:
                    d.grab() if on else d.ungrab()
        except OSError as e:
            log("захват:", e)
            return
        self.titan = on
        if not on:
            for code in list(self.raw_down):
                self.emit(code, 0)
            self.raw_down.clear()
            self.rec = Recognizer()
            self.radial = self.scrub = None
            self.shell.send(whichkey=None, touch=None, held=[], hud=None)
        log("Titan-ввод", "ВКЛ" if on else "выкл")
        self.toast("тачпад = 4 ряда Titan · ◁ □ ☰ ещё на F1 F2 F3" if on else "Titan-ввод выключен · F8")
        self.refresh()

    def profile(self):
        p = profile_for(self.niri.app_id())
        if fieldsignal.enabled() and self.niri.home():
            p = {**p, "radial": fieldsignal.HOME_RADIAL, "hold": {}}
        return p

    def text_mode(self):
        p = self.profile()
        if self.link:
            # titan-keyboard точно знает, открыто ли поле ввода (input-method-v2)
            return self.kbd_field or p["text"] is True
        if self.text_override:
            return True
        if p["text"] is not None:
            return p["text"]
        editable, _ = self.focus.get(self.niri.pid())
        if editable is not None:
            return editable
        return p["letters"] == "raw"

    def refresh(self):
        app = self.niri.app_id()
        if app != self.last_app:
            self.last_app = app
            self.text_override = False
            if self.link:
                self.link.send({"cmd": "app", "id": app or ""})   # клавиатуре — для режима терминала
        p = self.profile()
        txt = self.text_mode()
        cols = self.niri.columns()
        idx = next((i for i, w in enumerate(cols) if w["id"] == self.niri.focused), -1)
        if self.mouse_on:
            hint = "мышь · ◁ — выход"
        elif self.peek_open:
            hint = "свайп · ↵ открыть · ⌫ убрать"
        elif self.niri.overview:
            hint = "свайп · ↵ открыть · D закрыть"
        elif self.radial:
            hint = "веди к пункту · ↵" if not self.radial["sticky"] else "свайп — пункт · ↵"
        elif txt and p["text"] is not True:
            hint = "печатай · свайп — курсор"
        else:
            hint = p["hint"]
        soft = ["Открыть", "Закрыть"] if self.niri.overview else [p.get("enter", "Открыть"), "Ещё"]
        self.shell.send(titan=self.titan, off=not self.screen_on, soft=soft, mouse=self.mouse_on,
                        hint=hint, dots=[len(cols), idx], text=txt, app=p["name"],
                        radial=self.radial and {"items": [l for l, _ in self.radial["items"]],
                                                "sel": self.radial["sel"]},
                        scrub=self.scrub and {"items": [w.get("title") or w.get("app_id") or "?" for w in self.scrub["cols"]],
                                              "idx": self.scrub["idx"]})

    def _shell_event(self, ev):
        if ev.get("event") == "peek":
            self.peek_open = ev["open"]
            self.peek_acc = 0.0
            self.refresh()
        elif ev.get("event") == "notifs":
            self.notif_count = ev["count"]
        elif ev.get("event") == "nav":
            self.nav(ev.get("action"))
        elif ev.get("event") == "back":
            self.back(from_shell=True)
        elif ev.get("event") == "rotation":
            self.transform = ev.get("transform") or "normal"
            log("поворот осей сенсора:", self.transform)
        elif ev.get("event") == "power_menu":
            self.power_menu_open = bool(ev.get("open"))
            # в поле ввода буквы иначе заберёт клавиатура — пусть все клавиши идут сюда
            self._sync_passthrough()
        elif ev.get("event") == "rotate_offer":
            self.rotate_offer = bool(ev.get("on"))
        elif ev.get("event") == "screen":
            # оболочка погасила или включила экран (бездействие, кнопка, звонок) — сразу, без опроса DRM
            self.keylight.screen(bool(ev.get("on")))
            self._screen_was(bool(ev.get("on")))
        elif ev.get("event") == "light":
            self.keylight.lux(ev.get("lux") or 0)
        elif ev.get("event") == "kbdlight":
            self.keylight.reload()          # настройки подсветки поменялись

    def toast(self, text):
        self.shell.send(toast=[text, time.time()])

    def mode(self, text):
        self.shell.send(mode=[text, time.time()])

    def hud(self, kind, value):
        self.shell.send(hud=[kind, value, time.time()])

    # ------------------------------------------------------------ вывод

    def emit(self, code, value):
        self.ui.write(E.EV_KEY, code, value)
        self.ui.syn()

    def tap(self, *codes):
        if self.debug_next:
            log("  →", self.debug_next, "клавиши:", " ".join(E.KEY[c] if isinstance(E.KEY[c], str) else E.KEY[c][0]
                                                           for c in codes))
            self.debug_next = None
        for c in codes:
            self.ui.write(E.EV_KEY, c, 1)
        for c in reversed(codes):
            self.ui.write(E.EV_KEY, c, 0)
        self.ui.syn()

    def open_search(self):
        """Поиск и команды (titan-search): уже запущен скрытым — покажется сразу."""
        if fieldsignal.enabled():
            fieldsignal.nav("search")            # строка поиска главного экрана
            self.mode("поиск")
            return
        argv = ["titan-search"] if shutil.which("titan-search") else \
            ["env", "LD_PRELOAD=/usr/lib/libgtk4-layer-shell.so", sys.executable, "-m", "titan_search"]
        try:
            subprocess.Popen(argv, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        except OSError as e:
            log("поиск не запустился:", e)
        self.mode("поиск")

    def do(self, action):
        """Выполнить действие профиля: комбинацию клавиш, spawn: или niri:."""
        if not action:
            return
        if action.startswith("fs:"):
            fieldsignal.ctl(*action[3:].split())
        elif action.startswith("spawn:"):
            self.niri.action("spawn", "--", *action[6:].split())
        elif action.startswith("niri:"):
            self.niri.action(*action[5:].split())
        else:
            self.tap(*combo_codes(action))
            if action in FOCUS_TEXT:
                self.text_override = True
                self.refresh()

    def back(self, from_shell=False):
        """◁: назад в программе в фокусе (клавиша её профиля: Esc, Alt+←; в Android-программах ATL
        Esc без обработчика — это Back). from_shell — ◁ корпуса или свайп от края: их ловит
        оболочка и передаёт сюда, клавиши шлёт только gestured. KEY_BACK слать нельзя: его забрала
        бы привязка niri к XF86Back и вернула бы в оболочку."""
        self.text_override = False
        if self.clipboard_open:
            self.tap(E.KEY_ESC)              # открыта панель буфера titan-keyboard — ◁ закрывает её
            return
        if fieldsignal.enabled() and self.niri.home():
            if not from_shell:               # оболочка уже решила, что фокус у программы: не гонять по кругу
                fieldsignal.nav("back")
                self.mode("назад")
            return
        b = self.profile()["back"]
        if b:
            self.do(b)
            self.mode("назад")

    def go_home(self):
        self.niri.nav("home")            # пустой рабочий стол — там главный экран
        self.mode("домой")

    # ------------------------------------------------------------ клавиатура

    def _kbd_events(self, fd, cond):
        self._kick()
        if not self.screen_on:
            self._screen_sync()
        try:
            for ev in self.kbd.read():
                if ev.type == E.EV_KEY:
                    if ev.value == 1:
                        self.keylight.key()
                    self._key(ev.code, ev.value)
        except BlockingIOError:
            pass
        except OSError as e:
            log("клавиатура потеряна:", e)
            self.set_titan(False)
            return False
        except Exception:
            self.set_titan(False)
            raise
        self._drain()
        return True

    def _keyboard_lost(self):
        # клавиатура отпустила устройство; Titan-ввод она включит снова сама (событие titan)
        self.kbd_field = False
        self.set_titan(False)

    def _keyboard_back(self):
        self.link.send({"cmd": "app", "id": self.niri.app_id() or ""})
        self._passthrough_sent = None        # клавиатура перезапустилась: режим — заново
        self._sync_passthrough()
        if self.mouse_on:
            self.set_mouse(False)          # режим мыши — заново по ◁ + □
        self.refresh()

    # ------------------------------------------------------------ запись касаний

    def toggle_trace(self):
        """SIGUSR1: начать/закончить запись сырых событий сенсора и клавиш в
        $XDG_RUNTIME_DIR/titan-live/trace-ВРЕМЯ.jsonl (для разбора и подбора порогов)."""
        if self.trace:
            self.trace.close()
            log("запись касаний закончена")
            self.trace = None
        else:
            d = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "titan-live")
            os.makedirs(d, exist_ok=True)
            path = os.path.join(d, time.strftime("trace-%Y%m%d-%H%M%S.jsonl"))
            self.trace = open(path, "w", buffering=1)
            self._trace(e="start", text=self.text_mode(), app=self.niri.app_id() or "",
                        rx=list(self.pad_rx) if self.pad else None, ry=list(self.pad_ry) if self.pad else None)
            log("запись касаний:", path)
            self.mode("запись касаний")
        return True

    def _trace(self, **obj):
        if self.trace:
            obj["t"] = round(time.monotonic() - self.t0, 4)
            self.trace.write(json.dumps(obj, ensure_ascii=False) + "\n")

    def _keyboard_event(self, ev):
        kind = ev.get("ev")
        if kind == "key" and ev.get("v") == 1 and ev.get("key") != "POWER":
            self.keylight.key()             # любая клавиша QWERTY зажигает подсветку
        if kind == "key" and self.trace:
            self._trace(e="key", key=ev.get("key"), v=ev.get("v"), consumed=bool(ev.get("consumed")),
                        field=self.kbd_field)
        if kind == "titan":
            self.set_titan(ev["on"])
        elif kind == "field":
            self.kbd_field = ev["active"]
            self.refresh()
        elif kind == "bar":
            self.kbd_bar = ev["n"]
        elif kind == "clipboard":
            self.clipboard_open = ev["open"]
        elif kind == "key" and self.titan:
            if ev.get("key") == "POWER":
                self._key(E.KEY_F12, 1)
            elif ev.get("consumed") and ev.get("key") in ENGINE_KEYS:
                # букву напечатала клавиатура; распознаватель следит, не «нажал и повёл» ли это —
                # тогда клавиатура отзовёт букву (key_retract), а дальше работает жест
                # символ можно отозвать и после отпускания («удержал → отпустил → повёл»),
                # пока не нажата следующая клавиша
                if ev["v"]:
                    self.kbd_typed = {ev["key"]}
                self._rec_key(ev["key"], ev["v"])
            elif ev.get("consumed"):
                # ⌫, ↵, сочетания: жестом не обрабатываем, но знаем о нажатии
                self.rec.note_key(self.now())
            else:
                self._key(ev["code"], ev["v"], ev.get("key"))
            self._drain()

    def _key(self, code, value, name=None):
        if code == E.KEY_F8:
            if value == 1:
                self.set_titan(not self.titan)
            return
        if not self.titan:
            return
        if code == E.KEY_F12:
            if value == 1:
                self.power_short()       # на ноутбуке F12 — кнопка питания
            return
        name = name or TITAN_KEYS.get(code)
        if not self.screen_on or code in self.dark_swallow:
            self._dark_key(code, value, name)
            return
        if self.power_menu_open:
            # открыто меню питания: P R L S, ↵, ◁ — ему; остальное не уходит программам
            if value == 1 and name:
                self.shell.cmd("power_menu_key", key=name)
            return
        if self._mouse_chord(name, value):
            return
        if self.mouse_on:
            self._mouse_key(code, name, value)
            return
        if name == "FN":
            # пятая клавиша верхнего ряда — fn (DT: KEY_PROG4); в раскладке жестов это «меню» ☰
            # (радиальное меню), а в режиме мыши она по-прежнему Ctrl
            name = "MENU"
        if value == 2:
            # автоповтор: только для клавиш, которые идут напрямую
            if code in self.raw_down:
                self.emit(code, 2)
            return
        txt = self.text_mode()
        if code in CTRL:
            self.ctrl = max(0, self.ctrl + (1 if value else -1))
        if value == 0:
            # отпускание идёт туда же, куда ушло нажатие
            raw = code in self.raw_down or name is None or name not in self.rec.held and name != "SHIFT"
        else:
            raw = name is None or code in CTRL or bool(self.ctrl) or (txt and name in TEXT_RAW)
        if name == "SHIFT":
            # Shift — и модификатор для набора и выделения, и глагол «нажал и повёл»
            self.emit(E.KEY_LEFTSHIFT, value)
            self._rec_key(name, value)
            return
        if raw:
            if value:
                self.raw_down.add(code)
                if code == E.KEY_ENTER or code == E.KEY_ESC:
                    self.text_override = False
            else:
                self.raw_down.discard(code)
            self.emit(code, value)
            return
        self._rec_key(name, value)

    def _rec_key(self, name, value):
        self.rec.set_text_mode(self.text_mode())
        if value:
            self.rec.key_down(name, self.now())
        else:
            self.rec.key_up(name, self.now())
        if self.pad_touch:
            self.shell.send(held=sorted(self.rec.held))

    # ------------------------------------------------------------ тачпад

    def _pad_events(self, fd, cond):
        self._kick()
        if not self.screen_on:
            self._screen_sync()          # экран могли включить без нас — жесты сразу, не через секунду
        try:
            for ev in self.pad.read():
                if self.trace and ev.type in (E.EV_ABS, E.EV_KEY, E.EV_SYN):
                    self._trace(e="pad", ty=ev.type, c=ev.code, v=ev.value)
                self._keylight_pad(ev)
                if not self.titan or not self.screen_on:
                    continue
                if ev.type == E.EV_ABS and ev.code == E.ABS_MT_SLOT:
                    self.slot = ev.value
                elif ev.type == E.EV_ABS and ev.code == E.ABS_MT_TRACKING_ID:
                    # сколько пальцев на сенсоре: два и больше — системные жесты
                    if ev.value < 0:
                        self.slots.pop(self.slot, None)
                        self.mt.pop(self.slot, None)
                        self.mt_up.add(self.slot)
                    else:
                        self.slots[self.slot] = ev.value
                elif ev.type == E.EV_ABS and ev.code in (E.ABS_MT_POSITION_X, E.ABS_MT_POSITION_Y):
                    xy = self.mt.setdefault(self.slot, [None, None])
                    xy[0 if ev.code == E.ABS_MT_POSITION_X else 1] = ev.value
                    self.mt_dirty.add(self.slot)
                elif ev.type == E.EV_ABS and ev.code in (E.ABS_X, E.ABS_Y):
                    x, y = self.pad_xy
                    self.pad_xy = (ev.value, y) if ev.code == E.ABS_X else (x, ev.value)
                    self.pad_moved = True
                elif ev.type == E.EV_KEY and ev.code == E.BTN_TOUCH:
                    if ev.value and not self.pad_touch:
                        self.pad_touch = True
                        if not self.mouse_on:
                            self.rec.touch_down(*self._norm(), self.now())
                            self._send_touch(force=True)
                    elif not ev.value and self.pad_touch:
                        self.pad_touch = False
                        self.slots.clear()
                        if not self.mouse_on:
                            self.rec.touch_up(self.now())
                            self.shell.send(touch=None)
                elif ev.type == E.EV_KEY and ev.code == E.BTN_LEFT:
                    if self.mouse_on:
                        # клик тачпада ноутбука в режиме мыши — левая кнопка
                        self.mouse.write(E.EV_KEY, E.BTN_LEFT, ev.value)
                        self.mouse.syn()
                    # клик тачпада — нажатие клавиши под пальцем, включая функциональный ряд
                    elif ev.value:
                        k = layout.key_at(*self._norm(physical=True))
                        if k:
                            self.pad_key = k.name
                            if k.name == "SHIFT":
                                self.emit(E.KEY_LEFTSHIFT, 1)
                            self._rec_key(k.name, 1)
                    elif self.pad_key:
                        if self.pad_key == "SHIFT":
                            self.emit(E.KEY_LEFTSHIFT, 0)
                        self._rec_key(self.pad_key, 0)
                        self.pad_key = None
                elif ev.type == E.EV_SYN and self.mouse_on:
                    self._mouse_slots()
                elif ev.type == E.EV_SYN and self.pad_touch and len(self.slots) > self.rec.fingers:
                    self.rec.set_fingers(len(self.slots), self.now())
                if ev.type == E.EV_SYN and self.pad_moved and self.pad_touch and not self.mouse_on:
                    self.pad_moved = False
                    self.rec.touch_move(*self._norm(), self.now())
                    self._send_touch()
                if ev.type == E.EV_SYN:
                    self.mt_dirty.clear()
                    self.mt_up.clear()
        except BlockingIOError:
            pass
        except OSError as e:
            log("тачпад потерян:", e)
            return False
        self._drain()
        return True

    def _keylight_pad(self, ev):
        """Длинный горизонтальный свайп по тачпаду зажигает подсветку (как нажатие клавиши):
        X при касании против X при отпускании, промежуточное движение не важно."""
        if ev.type == E.EV_ABS and ev.code == E.ABS_X:
            self.kl_x = ev.value
            if self.kl_touch and self.kl_x0 is None:
                self.kl_x0 = ev.value
        elif ev.type == E.EV_KEY and ev.code == E.BTN_TOUCH:
            if ev.value and not self.kl_touch:
                self.kl_touch, self.kl_x0 = True, None
            elif not ev.value and self.kl_touch:
                self.kl_touch = False
                if self.kl_x0 is not None and self.kl_x is not None:
                    self.keylight.swipe(self.kl_x - self.kl_x0, self.pad_rx[1] - self.pad_rx[0])
        elif ev.type == E.EV_SYN and self.kl_touch and self.kl_x0 is None:
            self.kl_x0 = self.kl_x          # X пришёл раньше касания в том же кадре

    def _send_touch(self, force=False):
        now = time.monotonic()
        if force or now - getattr(self, "_touch_sent", 0) > 1 / 30:
            self._touch_sent = now
            x, y = self._norm()
            self.shell.send(touch=[round(x, 3), round(y, 3)], held=sorted(self.rec.held))

    def _norm(self, physical=False):
        """Точка на сенсоре в долях; physical=False — с учётом поворота экрана (для жестов)."""
        x, y = self.pad_xy
        nx = (x - self.pad_rx[0]) / max(1, self.pad_rx[1] - self.pad_rx[0])
        ny = (y - self.pad_ry[0]) / max(1, self.pad_ry[1] - self.pad_ry[0])
        nx, ny = min(0.999, max(0.0, nx)), min(0.999, max(0.0, ny))
        return (nx, ny) if physical else rotate(nx, ny, self.transform)

    # ------------------------------------------------------------ режим мыши

    def _mt_norm(self, xy):
        nx = (xy[0] - self.mt_rx[0]) / max(1, self.mt_rx[1] - self.mt_rx[0])
        ny = (xy[1] - self.mt_ry[0]) / max(1, self.mt_ry[1] - self.mt_ry[0])
        return rotate(min(0.999, max(0.0, nx)), min(0.999, max(0.0, ny)), self.transform)

    def _mouse_slots(self):
        """Кадр мультитача (EV_SYN) → касания режима мыши по слотам."""
        t = self.now()
        for slot in self.mt_up:
            self.mousepad.touch_up(slot, t)
        for slot in self.mt_dirty:
            xy = self.mt.get(slot)
            if xy and None not in xy:
                self.mousepad.touch_move(slot, *self._mt_norm(xy), t)   # новый слот — касание
        self._mouse_out()

    def _gestures_config(self):
        """Перечитать gestures.toml, если файл поменялся (опрос раз в секунду); и kbdlight.toml."""
        kl = kbdlight.conf.mtime(kbdlight.CONFIG)
        if kl != self.kl_mtime:
            self.kl_mtime = kl
            self.keylight.reload()
        try:
            mtime = os.stat(mouse.config_path()).st_mtime
        except OSError:
            mtime = None
        if mtime != self.gcfg_mtime:
            self.gcfg_mtime = mtime
            self.gcfg = mouse.load_config()
            recognizer.HOLD_S = self.gcfg["hold_ms"] / 1000
            recognizer.TEXT_AFTER_KEY_S = self.gcfg["typing_guard_ms"] / 1000
            if getattr(self, "mousepad", None):
                self.mousepad.configure(self.gcfg)
            log("настройки жестов:", self.gcfg)
        wm = wakekeys.mtime()
        if wm != self.wake_mtime:
            self.wake_mtime = wm
            self.wake_mode = wakekeys.load()
            log("экран будят:", self.wake_mode)
        return True

    def _sync_passthrough(self):
        """Все клавиши titan-keyboard — сюда: в режиме мыши, в меню питания и пока экран тёмный
        (иначе буква уйдёт программе и niri включит экран на любое нажатие)."""
        if not self.link:
            return
        on = bool(self.mouse_on or self.power_menu_open or not self.screen_on or self.dark_swallow)
        if on != self._passthrough_sent:
            self._passthrough_sent = on
            self.link.send({"cmd": "passthrough", "on": on})

    def _dark_key(self, code, value, name):
        """Клавиша на погашенном экране: никому не идёт; будит его, только если так настроено."""
        if value == 0:
            self.dark_swallow.discard(code)
            if self.screen_on and not self.dark_swallow:
                self._sync_passthrough()     # отпущена клавиша, что разбудила: печать — снова клавиатуре
            return
        if value != 1 or code in self.dark_swallow:
            return
        self.dark_swallow.add(code)
        if not self.screen_on and wakekeys.wakes(self.wake_mode, code, name):
            log("клавиша", name or code, "будит экран")
            if fieldsignal.enabled():
                fieldsignal.ctl_sync("power", "wake")
            self.screen_wake()

    def set_mouse(self, on):
        self._kick()
        if on == self.mouse_on:
            return
        self.mouse_on = on
        haptics.buzz("tick")
        self.rec = Recognizer()          # ни недоделанных жестов, ни удержаний ◁ □
        if on:
            self.mousepad = mouse.Mouse.from_config(self.gcfg)
            self.wheel_acc = [0, 0]
            self.mouse_home = False
            self.shell.send(touch=None, held=[],
                            whichkey={"labels": mouse.labels(self.mousepad.hand), "until": time.time() + 4})
            self.mode("мышь")
        else:
            self.mousepad.release_all()
            self._mouse_out()
            for sent in self.mouse_raw.values():
                self.emit(sent, 0)
            self.mouse_raw.clear()
            self.shell.send(whichkey=None)
            self.mode("мышь выкл")
            if self.pad_touch:
                self.rec.touch_down(*self._norm(), self.now())   # палец ещё на сенсоре
        log("режим мыши", "вкл" if on else "выкл")
        self._sync_passthrough()
        self.refresh()

    def _mouse_chord(self, name, value):
        """◁ + □ вместе — включить или выключить режим мыши. True — клавиша поглощена."""
        if name in self.chord_swallow:
            if value == 0:
                self.chord_swallow.discard(name)
            return True
        if value != 1 or name not in ("BACK", "HOME"):
            return False
        other = "HOME" if name == "BACK" else "BACK"
        if other in self.rec.held or (self.mouse_on and other == "HOME" and self.mouse_home):
            self.chord_swallow = {"BACK", "HOME"}
            self.set_mouse(not self.mouse_on)
            return True
        return False

    def _mouse_key(self, code, name, value):
        if value == 0 and code in self.raw_down:
            # нажата до режима мыши — отпускаем туда же
            self.raw_down.discard(code)
            self.emit(code, 0)
            return
        if name == "HOME":
            # □ — домой по отпусканию, если это не начало сочетания ◁ + □
            if value == 1:
                self.mouse_home = True
            elif value == 0 and self.mouse_home:
                self.mouse_home = False
                if self.rotate_offer:
                    self.shell.cmd("rotate_accept")
                else:
                    self.nav("home")
            return
        if name == "BACK" and value == 1:
            self.chord_swallow.add("BACK")       # отпускание ◁ после выхода — никому
        mods = {E.KEY_LEFTCTRL, E.KEY_LEFTALT, E.KEY_RIGHTALT, E.KEY_LEFTSHIFT, E.KEY_LEFTMETA}
        held_mod = any(c in mods for c in self.mouse_raw.values())
        if name in mouse.COMBOS and (held_mod or code in self.mouse_raw):
            pass                                  # fn/alt/⇧ + буква — настоящее сочетание программе
        elif name and self.mousepad.key(name, value):
            self._mouse_out()
            return
        if value == 0:
            sent = self.mouse_raw.pop(code, None)
            if sent:
                self.emit(sent, 0)
            return
        if value == 2:
            if code in self.mouse_raw:
                self.emit(self.mouse_raw[code], 2)
            return
        # остальное — программам как есть; fn — Ctrl для любых сочетаний
        sent = E.KEY_LEFTCTRL if name == "FN" else TITAN_TO_CODE.get(name, code) if name else code
        if name == "MENU":
            return
        self.mouse_raw[code] = sent
        self.emit(sent, 1)

    def _mouse_out(self):
        terminal = self.profile()["name"] == "терминал"
        combos = {"copy": "ctrl+shift+c" if terminal else "ctrl+c",
                  "paste": "ctrl+shift+v" if terminal else "ctrl+v",
                  "cut": "ctrl+x", "undo": "ctrl+z", "all": "ctrl+a"}
        buttons = {"left": E.BTN_LEFT, "right": E.BTN_RIGHT, "middle": E.BTN_MIDDLE}
        for a in self.mousepad.drain():
            if a[0] == "move":
                self.mouse.write(E.EV_REL, E.REL_X, a[1])
                self.mouse.write(E.EV_REL, E.REL_Y, a[2])
            elif a[0] == "wheel":
                for i, (hires, notch) in enumerate(((E.REL_WHEEL_HI_RES, E.REL_WHEEL),
                                                     (E.REL_HWHEEL_HI_RES, E.REL_HWHEEL))):
                    v = a[1 + i]
                    if not v:
                        continue
                    self.mouse.write(E.EV_REL, hires, v)
                    self.wheel_acc[i] += v
                    n = int(self.wheel_acc[i] / 120)
                    if n:
                        self.wheel_acc[i] -= n * 120
                        self.mouse.write(E.EV_REL, notch, n)
            elif a[0] == "button":
                self.mouse.write(E.EV_KEY, buttons[a[1]], a[2])
            elif a[0] == "combo":
                self.do(combos[a[1]])
                self.mode({"copy": "скопировано", "cut": "вырезано", "paste": "вставлено",
                           "undo": "отменено", "all": "выделено всё"}[a[1]])
                continue
            elif a[0] == "exit":
                self.set_mouse(False)
                continue
            self.mouse.syn()

    # ------------------------------------------------------------ жесты

    def _kick(self):
        self._last_input = time.monotonic()
        if self._tick_src is None:
            self._tick_src = GLib.timeout_add(10, self._tick)

    def _tick(self):
        if time.monotonic() - self._last_input > IDLE_TICK_STOP_S:
            self._tick_src = None
            return False
        self.chord.tick(time.monotonic())
        self._chord_out()
        if self.power.tick(time.monotonic()) == "long":
            self.power_long()
        for b, pr in self.btn.items():
            fired = pr.tick(time.monotonic())
            if fired:
                self._button_action(b, fired)
        if self.titan and self.screen_on:
            self.rec.set_text_mode(self.text_mode())
            self.rec.tick(self.now())
            self._drain()
        return True

    def _drain(self):
        for g in self.rec.drain():
            try:
                self._gesture(g)
            except Exception as e:  # жест не должен ронять демон с захваченной клавиатурой
                log("ошибка жеста", g, repr(e))

    def _gesture(self, g):
        k = g.kind
        if k == "flick" and self.link and self.kbd_bar and self.text_mode():
            # жест Plektra: бросок вверх выбирает пункт полосы клавиатуры под пальцем
            self.up_held = 0
            self.link.send({"cmd": "pick_x", "x": g.x})
            self.mode("выбор из полосы")
            return
        if k == "swipe_end" and self.up_held:
            self.scroll(-self.up_held)
            self.up_held = 0
        if k in ("swipe_start", "touch_end"):
            self.multi_done = False      # жест двумя пальцами — одно действие на свайп
        if k == "touch_end" and self.sel_armed:
            self.sel_armed = False
        if k == "pan" and self.peek_open:
            self._peek(g)
            return
        if k in ("hover", "touch_end", "swipe_start", "swipe_end", "pan"):
            return
        if k == "step" and g.fingers >= 2 and not self.niri.overview:
            return self._multi(g)
        if k not in ("drag_vec",):
            log("жест:", g)
            if self.trace:
                self._trace(e="gesture", g=str(g), text=self.text_mode())
        p = self.profile()
        txt = self.text_mode()
        if k in ("wheel", "step"):
            role = self.focus.get(self.niri.pid())[1]
            self.debug_next = f"{k} app={self.niri.app_id()} текст={txt} ({'override' if self.text_override else role})"

        if self.radial and self._radial(g):
            return
        if self.peek_open and self._peek(g):
            return
        if self.niri.overview and self._overview(g):
            return

        if self.link and g.key in self.kbd_typed or (self.link and k in ("key_tap", "key_hold", "key_hold_end")
                                                     and self.kbd_field and g.key in ENGINE_KEYS):
            # набор ведёт titan-keyboard: печать, долгое нажатие и модификаторы — его;
            # здесь нужен только «нажал и повёл»
            if k in ("key_retract", "drag_start") and g.key in self.kbd_typed:
                # отзыв один раз: key_retract бывает только в текстовом режиме, drag_start — всегда
                self.kbd_typed.discard(g.key)
                self.link.send({"cmd": "retract", "key": g.key})
            if k in ("key_retract", "key_tap", "key_hold", "key_hold_end"):
                return
        if k == "key_tap" and g.provisional:
            code = TITAN_TO_CODE.get(g.key)
            if code:
                self.tap(code)
            return
        if k == "key_retract":
            self.tap(E.KEY_BACKSPACE)
            return
        if k == "key_tap":
            return self._tap(g.key, p, txt)
        if k == "key_hold":
            return self._hold(g.key, p, txt)
        if k == "key_hold_end":
            self.shell.send(whichkey=None)
            if p["letters"] == "raw" and len(g.key) == 1 and not txt and g.key not in SPEED_DIAL:
                self.tap(TITAN_TO_CODE[g.key])
            return

        if k == "edge":
            if g.side in ("left", "right"):
                self.back()
            elif g.side == "bottom":
                self.go_home()
            else:
                self.shell.cmd("peek_open", by="edge")
            return
        if k == "edge_hold" and g.side == "bottom":
            self.niri.action("toggle-overview")
            self.mode("обзор")
            return

        if k.startswith("scrub"):
            return self._scrub(g)
        if k.startswith("drag"):
            return self._drag(g, p, txt)

        if k == "step" and self.sel_armed and txt:
            dx, dy = int(g.dx), int(g.dy)
            arrows = [E.KEY_DOWN if dy > 0 else E.KEY_UP] * abs(dy) + [E.KEY_RIGHT if dx > 0 else E.KEY_LEFT] * abs(dx)
            self.ui.write(E.EV_KEY, E.KEY_LEFTSHIFT, 1)
            self.tap(*arrows)
            self.emit(E.KEY_LEFTSHIFT, 0)
            return
        if k == "step" and g.dy < 0 and self.link and self.kbd_bar and txt and not self.sel_armed:
            self.up_held += -int(g.dy)       # отложить: если свайп окажется броском — это выбор
            return
        if k == "step":
            dx, dy = int(g.dx), int(g.dy)
            if dy and txt:
                self.scroll(dy)            # в тексте вверх-вниз — прокрутка, как на KEYone/Key2
            elif dy:
                self.tap(*([E.KEY_DOWN if dy > 0 else E.KEY_UP] * abs(dy)))
            if dx:
                if txt or p["dx_arrows"] or not p["tabs"]:
                    self.tap(*([E.KEY_RIGHT if dx > 0 else E.KEY_LEFT] * abs(dx)))
                elif g.straight:
                    # вкладки листаются только прямым свайпом: дуга — это начало колеса
                    self.do(p["tabs"][0] if dx > 0 else p["tabs"][1])
            return
        if k == "wheel":
            self.mode("колесо")
            if txt:
                self.tap(*([E.KEY_RIGHT if g.d > 0 else E.KEY_LEFT] * abs(g.d)))
            else:
                self.tap(*([E.KEY_DOWN if g.d > 0 else E.KEY_UP] * abs(g.d)))

    def scroll(self, n):
        """Прокрутка содержимого вслед за пальцем: палец вверх (n < 0) — страница вверх, то есть
        показывается то, что ниже."""
        self.mouse.write(E.EV_REL, E.REL_WHEEL, int(n))
        self.mouse.syn()

    def _multi(self, g):
        """Два пальца и больше: в тексте — выделение, иначе одно системное действие за свайп."""
        dx, dy = int(g.dx), int(g.dy)
        if self.text_mode():
            arrows = [E.KEY_DOWN if dy > 0 else E.KEY_UP] * abs(dy) + [E.KEY_RIGHT if dx > 0 else E.KEY_LEFT] * abs(dx)
            self.ui.write(E.EV_KEY, E.KEY_LEFTSHIFT, 1)
            self.tap(*arrows)
            self.emit(E.KEY_LEFTSHIFT, 0)
            self.mode("выделение")
            return
        if self.multi_done:
            return
        self.multi_done = True
        self.nav("next" if dx > 0 else "prev" if dx < 0 else "overview" if dy < 0 else "home")

    def nav(self, action):
        """Системная навигация: из жестов двумя пальцами и с экрана (titan-shell)."""
        if action in ("back", "home", "overview", "next", "prev", "close"):
            haptics.buzz("tick")            # отклик системного жеста (если вибрация включена)
        if action == "back":
            self.back()
        elif action == "home":
            self.go_home()
        elif action == "overview":
            self.niri.action("toggle-overview")
            self.mode("обзор")
        elif action in ("next", "prev"):
            # с главного экрана «дальше» — к программам (стол «apps»), «назад» — некуда
            if self.niri.nav(action):
                self.mode("окно →" if action == "next" else "← окно")
        elif action in ("poweroff", "reboot"):
            self.system_power(action)
        elif action == "lock":
            self.lock()
        elif action == "screen_off":
            self.screen_off(lock=False)
        elif action == "titan":
            self.set_titan(not self.titan)      # переключатель в шторке (стенд)
        elif action == "mouse":
            self.set_mouse(not self.mouse_on)   # плитка «Мышь» в шторке
        elif action == "close":
            self.niri.action("close-window")
            self.mode("закрыто")

    def _tap(self, key, p, txt):
        if key == "ALT":
            self._whichkey(p, ttl=True)
            return
        if key == "BACK":
            self.back()
            return
        if key == "HOME":
            if self.rotate_offer:
                self.shell.cmd("rotate_accept")     # видна ⟳ — □ поворачивает экран
                return
            self.go_home()
            return
        if key == "MENU":
            self._open_radial(p, sticky=True)
            return
        if key == "SHIFT":
            if txt:
                self.sel_armed = True
                self.mode("⇧ · свайп выделяет")
            return
        if key == "ENTER":
            self.text_override = False
            self.tap(E.KEY_ENTER)
            return
        if key == "BKSP":
            self.back()
            return
        if key == "SPACE":
            self.tap(E.KEY_SPACE)
            return
        if key == "SYM":
            self.tap(E.KEY_GRAVE)
            return
        if len(key) == 1:
            letters = p["letters"]
            if isinstance(letters, dict) and key in letters:
                label, action = letters[key]
                self.mode(label)
                self.do(action)
            elif key == "M" and isinstance(letters, dict):
                run(["playerctl", "play-pause"])
                self.mode("медиа: пауза/игра")
            else:
                self.tap(TITAN_TO_CODE[key])

    def _hold(self, key, p, txt):
        haptics.buzz("press")               # удержание сработало
        hold = (p.get("hold") or {}).get(key)
        if hold and not txt:
            self.do(hold)           # своё действие удержания из профиля программы
            return
        if key == "HOME":
            self.open_search()      # долгое □ — поиск и команды (обзор — на тачскрине и 2 пальцами вверх)
            return
        if key == "BACK":
            self.nav("close")       # долгое ◁ — закрыть программу
            return
        if key == "N" and not txt:
            self.shell.cmd("peek_open", by="key")
            self.peek_by_key = True
            return
        if self.niri.app_id() == "org.titan.Home" and key in SPEED_DIAL and not txt:
            label, cmd = SPEED_DIAL[key]
            self.niri.action("spawn", "--", cmd)
            self.mode("быстрый вызов: " + label)
            return
        if key == "SHIFT" and txt:
            return
        if key == "SYM" and self.link:
            self.link.send({"cmd": "clipboard"})   # удержание sym — панель буфера (в поле её открывает сама клавиатура)
            return
        self._whichkey(p)

    def _whichkey(self, p, ttl=False):
        labels = {"ENTER": p.get("enter", "Открыть"), "MENU": "меню", "BACK": "назад · держи — закрыть",
                  "HOME": "домой · держи — поиск",
                  "BKSP": "назад", "ALT": "карта",
                  "SYM": "держи — буфер"}
        if isinstance(p["letters"], dict):
            for k, (label, _) in p["letters"].items():
                labels[k] = label
        if self.niri.app_id() == "org.titan.Home":
            for k, (label, _) in SPEED_DIAL.items():
                labels[k] = label
        self.shell.send(whichkey={"labels": labels, "until": time.time() + 3 if ttl else None})

    def _scrub(self, g):
        if g.row == "top":
            if g.kind == "scrub_start":
                self.toast("Ползунок позиции — следующий этап")
            return
        if g.kind == "scrub_start":
            cols = self.niri.columns()
            if not cols:
                return
            self.scrub = {"cols": cols, "idx": 0}
        if not self.scrub:
            return
        n = len(self.scrub["cols"])
        self.scrub["idx"] = min(n - 1, int(g.pos * n))
        if g.kind == "scrub_end":
            w = self.scrub["cols"][self.scrub["idx"]]
            self.scrub = None
            self.niri.action("focus-window", "--id", str(w["id"]))
        self.refresh()

    def _drag(self, g, p, txt):
        key, k = g.key, g.kind
        if k == "drag_start":
            self.shell.send(whichkey=None)
            verb = {"W": "окна", "V": "громкость", "B": "яркость", "M": "медиа", "SHIFT": "выделение",
                    "SPACE": "указатель", "MENU": "меню"}.get(key, "нет действия")
            self.mode(f"{layout.KEY_BY_NAME[key].label} · {verb}")
            if key == "MENU":
                self._open_radial(p, sticky=False)
            elif key == "SPACE":
                self.ptr_last = (0.0, 0.0)
            return
        if k == "drag_end":
            if key == "SPACE":
                self.mouse.write(E.EV_KEY, E.BTN_LEFT, 1)
                self.mouse.syn()
                self.mouse.write(E.EV_KEY, E.BTN_LEFT, 0)
                self.mouse.syn()
            return
        if k == "drag_vec":
            if key == "SPACE":
                lx, ly = self.ptr_last
                gain = 1440 / layout.WIDTH_MM * 1.2
                self.mouse.write(E.EV_REL, E.REL_X, int((g.dx - lx) * gain))
                self.mouse.write(E.EV_REL, E.REL_Y, int((g.dy - ly) * gain))
                self.mouse.syn()
                self.ptr_last = (g.dx, g.dy)
            return
        step = k == "drag_step"
        d = int(g.d) if k == "drag_wheel" else 0
        if key == "W" and step:
            if g.dx:
                self.niri.nav("next" if g.dx > 0 else "prev")
            elif g.dy < 0:
                self.niri.action("toggle-overview")
            elif g.dy > 0:
                self.go_home()
        elif key == "V" and (step or d):
            delta = d * 2 if d else int(g.dx - g.dy) * 5
            if delta:
                self.volume = max(0, min(100, self.volume + delta))
                run(["wpctl", "set-volume", "-l", "1.0", "@DEFAULT_AUDIO_SINK@", f"{self.volume}%"])
                self.hud("Громкость", self.volume)
        elif key == "B" and (step or d):
            delta = d * 2 if d else int(g.dx - g.dy) * 5
            if delta:
                self.brightness = max(5, min(100, self.brightness + delta))
                run(["brightnessctl", "-q", "set", f"{self.brightness}%"])
                self.hud("Яркость", self.brightness)
        elif key == "M" and step and g.dx:
            run(["playerctl", "next" if g.dx > 0 else "previous"])
            self.mode("трек " + ("→" if g.dx > 0 else "←"))
        elif key == "SHIFT" and step:
            if g.dy:
                self.tap(*([E.KEY_DOWN if g.dy > 0 else E.KEY_UP] * abs(int(g.dy))))
            if g.dx:
                self.tap(*([E.KEY_RIGHT if g.dx > 0 else E.KEY_LEFT] * abs(int(g.dx))))
        elif key == "SHIFT" and d:
            self.tap(*([E.KEY_RIGHT if d > 0 else E.KEY_LEFT] * abs(d)))

    # ------------------------------------------------------------ peek уведомлений

    def _peek(self, g):
        """Пока открыт peek: свайп выбирает, ↵ открывает, ⌫ убирает, ☰ очищает, ◁ закрывает."""
        k = g.kind
        if k == "step" and (g.dy or g.dx):
            self.shell.cmd("peek_move", d=int(g.dy), dx=int(g.dx))      # вбок — по плиткам
            return True
        if k == "wheel":
            self.shell.cmd("peek_move", d=g.d)
            return True
        if k == "pan":
            # палец после свайпа с края продолжает вести — выбор по ходу
            self.peek_acc = getattr(self, "peek_acc", 0.0) + g.dy
            while abs(self.peek_acc) >= 4:
                step = 1 if self.peek_acc > 0 else -1
                self.peek_acc -= 4 * step
                self.shell.cmd("peek_move", d=step)
            return True
        if k == "key_hold_end" and g.key == "N" and getattr(self, "peek_by_key", False):
            self.peek_by_key = False
            self.shell.cmd("peek_close")
            return True
        if k == "key_tap":
            key = g.key
            if key == "ENTER":
                self.shell.cmd("peek_activate")
            elif key in ("BKSP", "D"):
                self.shell.cmd("peek_dismiss")
            elif key == "MENU":
                self.shell.cmd("peek_clear")
            elif key in ("BACK", "HOME", "N"):
                self.shell.cmd("peek_close")
            return True
        if k == "edge":
            self.shell.cmd("peek_close")
            return True
        return k in ("step", "swipe_start", "swipe_end", "edge_end", "edge_hold", "key_hold", "drag_start",
                     "drag_step", "drag_vec", "drag_end", "drag_wheel", "scrub_start", "scrub", "scrub_end")

    # ------------------------------------------------------------ обзор

    def _overview(self, g):
        """В обзоре niri: свайп выбирает окно, ↵ открывает, D закрывает, назад — выйти."""
        k = g.kind
        if k == "step":
            if g.dx:
                self.niri.action("focus-column-right" if g.dx > 0 else "focus-column-left")
            if g.dy:
                self.niri.action("focus-window-or-workspace-down" if g.dy > 0 else "focus-window-or-workspace-up")
            return True
        if k == "wheel":
            self.niri.action("focus-column-right" if g.d > 0 else "focus-column-left")
            return True
        if k == "key_tap" and g.key == "ENTER":
            self.niri.action("toggle-overview")
            return True
        if k == "key_tap" and g.key in ("D", "MENU"):
            self.niri.action("close-window")
            self.mode("закрыто")
            return True
        if (k == "key_tap" and g.key in ("BKSP", "BACK", "HOME")) or (k == "edge" and g.side in ("left", "right", "bottom")):
            self.niri.action("toggle-overview")
            return True
        return k in ("key_tap", "provisional")

    # ------------------------------------------------------------ радиальное меню

    def _open_radial(self, p, sticky):
        # основное действие программы (бывший софткей) — первым пунктом
        items = ([p["soft1"]] if p["soft1"] and p["soft1"][1] != "enter" else []) + p["radial"]
        items = items[:7]
        if self.niri.app_id() != "org.titan.Home":
            items = items + [("Закрыть", "niri:close-window")]
        if not items:
            return
        self.radial = {"items": items, "sel": 0 if sticky else None, "sticky": sticky}
        self.refresh()

    def _slots(self, n):
        return SECTORS4[:n] if n <= 4 else [(270 + i * 360 / n) % 360 for i in range(n)]

    def _radial(self, g):
        r = self.radial
        n = len(r["items"])
        slots = self._slots(n)

        def pick(dx, dy):
            ang = math.degrees(math.atan2(dy, dx)) % 360
            return min(range(n), key=lambda i: abs((ang - slots[i] + 180) % 360 - 180))

        if g.kind == "drag_vec" and g.key == "MENU":
            r["sel"] = pick(g.dx, g.dy) if math.hypot(g.dx, g.dy) > 4 else None
            self.refresh()
            return True
        if g.kind == "drag_end" and g.key == "MENU":
            self._radial_exec()
            return True
        if r["sticky"]:
            if g.kind == "step":
                r["sel"] = pick(g.dx, g.dy)
                self.refresh()
                return True
            if g.kind == "wheel":
                r["sel"] = (r["sel"] + g.d) % n
                self.refresh()
                return True
            if g.kind == "key_tap":
                if g.key in ("ENTER", "MENU"):
                    self._radial_exec()
                else:
                    self.radial = None
                    self.refresh()
                return True
            if g.kind == "edge":
                self.radial = None
                self.refresh()
                return True
        return g.kind in ("pan", "swipe_start", "swipe_end", "hover")

    def _radial_exec(self):
        r, self.radial = self.radial, None
        if r["sel"] is not None:
            label, action = r["items"][r["sel"]]
            self.mode(label)
            self.do(action)
        self.refresh()

    # ------------------------------------------------------------ системное

    # ------------------------------------------------------------ кнопки корпуса

    def _open_hwkeys(self):
        """Все устройства кнопок корпуса: громкость (gpio-keys) и питание (pmic-keys) — разные."""
        paths = [p for p in os.environ.get("TITAN_HWKEYS", "").split(",") if p]
        found = []
        for path in (paths or evdev.list_devices()):
            try:
                d = evdev.InputDevice(path)
            except OSError as e:
                log("кнопки корпуса:", e)
                continue
            if not paths and (d.name.startswith("titan-") or not hwkeys.is_hwkeys(d.name, d.capabilities())):
                d.close()
                continue
            try:
                d.grab()                 # только кнопки корпуса: иначе питание поймает и niri
            except OSError as e:
                log("кнопки корпуса без захвата:", e)
            found.append(d)
        log("кнопки корпуса:", ", ".join(d.name for d in found) or "нет")
        return found

    def _hw_events(self, fd, cond, dev):
        self._kick()
        try:
            for ev in dev.read():
                if ev.type != E.EV_KEY:
                    continue
                now = time.monotonic()
                if ev.code == E.KEY_POWER and ev.value in (0, 1):
                    if self.chord.power(ev.value, now):
                        if ev.value == 1:
                            pass                     # снимок: короткое и долгое не нужны
                        else:
                            self.power.release(now)  # забыть нажатие, ничего не делать
                    elif ev.value == 1:
                        self.power.press(now)
                    elif self.power.release(now) == "short":
                        self.power_short()
                    self._chord_out()
                elif ev.code == E.KEY_VOLUMEDOWN:
                    self.chord.volume_down(ev.value, now)
                    self._chord_out()
                elif ev.code == E.KEY_VOLUMEUP and ev.value in (1, 2):
                    self.volume_key(True)
                elif ev.value in (0, 1) and self._button_key(ev.code, ev.value):
                    pass
                elif ev.value == 1:
                    log("кнопка корпуса без действия:", dev.name, E.KEY.get(ev.code, ev.code))
        except BlockingIOError:
            pass
        except OSError as e:
            log("кнопки корпуса потеряны:", e)
            return False
        return True

    def _chord_out(self):
        for a in self.chord.drain():
            if a[0] == "volume_down":
                self.volume_key(False)
            elif a[0] == "power_cancel":
                self.power.down_at = None    # питание нажали первым: его долгое уже не нужно
            elif a[0] == "shot":
                self.screenshot()

    def screenshot(self):
        """Снимок экрана, как в Android: громкость вниз + питание. Файл — по screenshot-path niri
        (~/Pictures/Screenshots), он же в буфере обмена."""
        if not self.screen_on:
            return
        log("снимок экрана (громкость вниз + питание)")
        self.niri.action("screenshot-screen")
        haptics.buzz("tick")
        # подпись — когда кадр уже снят, чтобы её не было на снимке
        GLib.timeout_add(400, lambda: (self.mode(_("Screenshot saved")), False)[1])

    # ------------------------------------------------------------ программируемые кнопки

    def _button_key(self, code, value):
        """Кнопка из buttons.toml? Тогда нажатие обработано (True)."""
        if value == 1:
            self.btn_cfg = buttons.load()          # настройки — сразу, без перезапуска
        b = buttons.button_for(code, self.btn_cfg)
        if b is None:
            return False
        pr = self.btn[b]
        pr.double_enabled = self.btn_cfg[b]["double"] != "none"
        fired = pr.press(time.monotonic()) if value else pr.release(time.monotonic())
        if fired:
            self._button_action(b, fired)
        return True

    def _button_action(self, button, press):
        cfg = self.btn_cfg[button]
        action = cfg.get(press, "none")
        log("кнопка", button, press, "→", action)
        if action == "none":
            return
        haptics.buzz("press" if press == "long" else "tick")
        if not self.screen_on and action not in ("screen_off", "lock"):
            self.screen_wake()
        if action == "search":
            self.open_search()
        elif action == "clipboard" and self.link:
            self.link.send({"cmd": "clipboard"})
        elif action == "mouse":
            self.set_mouse(not self.mouse_on)
        elif action == "screenshot":
            self.niri.action("screenshot-screen")
            self.mode("снимок экрана")
        elif action == "dnd":
            from titan_device import conf
            on = not conf.get("notifications", "dnd", False)
            conf.set_key("notifications", "dnd", on)
            self.mode("не беспокоить: вкл" if on else "не беспокоить: выкл")
        elif action == "ringer":
            mode = ringer.cycle(ringer.get())
            ringer.set(mode)
            self.mode({"sound": "звук", "vibrate": "вибрация", "silent": "без звука"}[mode])
        elif action == "kbdlight":
            self.mode("подсветка клавиатуры: вкл" if self.keylight.toggle() else "подсветка клавиатуры: выкл")
        elif action == "nightlight":
            self._spawn([sys.executable, "-m", "titan_nightlight", "toggle"])
        elif action == "lock":
            self.lock()
        elif action == "screen_off":
            self.screen_off(lock=False)
        elif action in ("home", "back", "overview"):
            self.nav(action)
        elif action == "app":
            app = cfg.get(f"{press}_app", "")
            if app:
                launcher = shutil.which("gtk4-launch") or shutil.which("gtk-launch")
                self._spawn([launcher, app] if launcher else
                            ["sh", "-c", f"exec $(grep -m1 '^Exec=' /usr/share/applications/{app} | "
                                         "cut -d= -f2- | sed 's/ %[A-Za-z]//g')"])
        elif action == "command":
            cmd = cfg.get(f"{press}_command", "").strip()
            if cmd:
                self._spawn(["sh", "-c", os.path.expanduser(cmd) if cmd.startswith("~") else cmd])

    def _spawn(self, argv):
        try:
            subprocess.Popen(argv, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True,
                             cwd=os.path.expanduser("~"))
        except OSError as e:
            log("кнопка: не запустилось", argv, e)
            self.toast(f"не запустилось: {e}")

    def power_short(self):
        # экран гасит и titan-lock по бездействию (через niri, мимо нас): если панель в DRM уже
        # погашена, нажатие включает её — иначе первое нажатие после таймаута экрана «гасило»
        # погашенный экран и ничего не происходило. Обратному (dpms «On») не верим: включённый
        # без нас экран просто включится ещё раз, второе нажатие погасит.
        if phone_ringing():
            self.silence_ringer()        # как в Android: первое нажатие — без звука; второе — как обычно
            return
        if alarm_ringing():
            self.snooze_alarm()          # как в Android: питание во время будильника — «отложить»
            return
        if fieldsignal.enabled():
            # панель тёмная (DRM) — разбудить, что бы ни думала оболочка; иначе — погасить и
            # заблокировать, это решает она. Оболочка не ответила — всё делаем сами, как в Titan
            dark = not hwkeys.dry() and self.panel.state() is False
            if fieldsignal.ctl_sync("power", "wake" if dark else "short"):
                if dark:
                    self.screen_wake()       # свои жесты и клавиши — сразу, не через секунду
                return
        on = self.screen_on
        if on and not hwkeys.dry() and self.panel.state() is False:
            log("кнопка питания: экран уже погашен — включаю")
            on = False
        if on:
            self.screen_off(lock=True)
        else:
            self.screen_wake()

    def power_long(self):
        self.set_mouse(False)            # клавиши нужны меню
        if fieldsignal.enabled() and fieldsignal.ctl_sync("power", "long"):
            return
        if not self.screen_on:
            self.screen_wake()
        self.shell.cmd("power_menu")

    def silence_ringer(self):
        """Заглушить мелодию входящего (действие silence службы titan-phone); звонок не сбрасывается."""
        log("звонок: без звука")
        if fieldsignal.enabled():
            fieldsignal.ctl("call", "silence")   # мелодию играет телефония оболочки
            return
        try:
            bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
            t0 = time.monotonic()

            def done(b, res):
                try:
                    b.call_finish(res)
                    log("звонок: служба телефона заглушила за %d мс" % ((time.monotonic() - t0) * 1000))
                except GLib.Error as e:
                    log("звонок: заглушить не вышло:", e.message)
            bus.call(PHONE[0], PHONE[1], "org.gtk.Actions", "Activate",
                     GLib.Variant("(sava{sv})", ("silence", [], {})), None,
                     Gio.DBusCallFlags.NO_AUTO_START, 10000, None, done)
        except GLib.Error as e:
            log("звонок: заглушить не вышло:", e.message)

    def snooze_alarm(self):
        """Отложить звонящий будильник (действие snooze службы titan-clock)."""
        log("будильник: отложить")
        if fieldsignal.enabled():
            fieldsignal.ctl("alarm", "snooze")   # будильник звонит в оболочке
            return
        try:
            bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)

            def done(b, res):
                try:
                    b.call_finish(res)
                except GLib.Error as e:
                    log("будильник: отложить не вышло:", e.message)
            bus.call(CLOCK[0], CLOCK[1], "org.gtk.Actions", "Activate",
                     GLib.Variant("(sava{sv})", ("snooze", [], {})), None,
                     Gio.DBusCallFlags.NO_AUTO_START, 10000, None, done)
        except GLib.Error as e:
            log("будильник: отложить не вышло:", e.message)

    def _screen_sync(self):
        """Состояние экрана по DRM, если его поменял не gestured (звонок включил, titan-lock погасил)."""
        if hwkeys.dry() or time.monotonic() - self._screen_set_at < SCREEN_SYNC_GRACE_S:
            return
        real = self.panel.state()
        if real is not None:
            self._screen_was(real)

    def _screen_was(self, on):
        """Экран включили или погасили без нас (оболочка, звонок, titan-lock)."""
        if on and not self.screen_on:
            log("экран включили без нас — жесты и клавиши снова работают")
            self.screen_on = True
            self.keylight.screen(True)
            self.rec.set_enabled(True)
            self._kick()
            self._sync_passthrough()
            self.refresh()
        elif not on and self.screen_on:
            log("экран погасили без нас")
            self.screen_on = False
            self.keylight.screen(False)
            self.set_mouse(False)
            self.rec.set_enabled(False)
            self._sync_passthrough()
            self.refresh()

    def screen_off(self, lock=True):
        self._screen_set_at = time.monotonic()
        self.screen_on = False
        self.set_mouse(False)
        self.rec.set_enabled(False)
        self._sync_passthrough()
        self.refresh()
        if lock:
            self.lock()
        if hwkeys.dry():
            log("стенд: экран «погашен» (power-off-monitors не вызываю)")
        else:
            self.niri.action("power-off-monitors")
        self.keylight.screen(False)          # и подсветку клавиатуры

    def screen_wake(self):
        self._screen_set_at = time.monotonic()
        self._kick()
        self.screen_on = True
        self.rec.set_enabled(True)
        self._sync_passthrough()
        self.refresh()
        if not hwkeys.dry():
            self.niri.action("power-on-monitors")
        self.keylight.screen(True)

    def lock(self):
        cmd = fieldsignal.lock_command() if fieldsignal.enabled() else hwkeys.lock_command()
        if cmd:
            run(cmd)
        else:
            log("titan-lock не установлен — только гашу экран")

    def system_power(self, action):
        cmd = hwkeys.system_command(action)
        if hwkeys.dry():
            log("стенд:", " ".join(cmd), "— не выполняю")
            self.toast(_("Test bench: {command} skipped").format(command=" ".join(cmd)))
            return

        def work():
            try:
                p = subprocess.run(cmd, capture_output=True, text=True, timeout=10)
                ok, err = p.returncode == 0, (p.stderr or "").strip()
            except (OSError, subprocess.SubprocessError) as e:
                ok, err = False, str(e)
            if not ok:
                log(" ".join(cmd), "не вышло:", err)
                GLib.idle_add(self.toast, _("No permission to power off: add the doas rule from titan-session"))
        threading.Thread(target=work, daemon=True).start()

    def volume_key(self, up):
        if phone_ringing():
            self.silence_ringer()        # громкость во время мелодии — без звука, громкость не трогаем
            return
        if alarm_ringing():
            self.snooze_alarm()          # громкость во время будильника — «отложить», как в Android
            return
        mode = ringer.get()
        vol, new = ringer.volume_step(self.volume, mode, up)
        if vol != self.volume:
            self.volume = vol
            run(["wpctl", "set-volume", "-l", "1.0", "@DEFAULT_AUDIO_SINK@", f"{vol}%"])
        if new != mode:
            ringer.set(new)
            self.mode({"sound": _("Sound on"), "vibrate": _("Vibrate"), "silent": _("Silent")}[new])
            if new == "vibrate":
                try:
                    from titan_device import haptics
                    haptics.buzz("press")
                except Exception:
                    pass
        self.hud(_("Volume"), vol)

    @staticmethod
    def _read_volume():
        m = re.search(r"Volume:\s*([\d.]+)", out_of(["wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"]))
        return int(float(m.group(1)) * 100) if m else 50

    @staticmethod
    def _read_brightness():
        parts = out_of(["brightnessctl", "-m"]).strip().split(",")
        try:
            return int(parts[3].rstrip("%"))
        except (IndexError, ValueError):
            return 80

    def shutdown(self, *a):
        self.set_titan(False)
        for d in self.hws:
            try:
                d.ungrab()
            except OSError:
                pass
        loop.quit()


loop = None


def main():
    global loop
    d = Daemon()
    loop = GLib.MainLoop()
    for s in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        GLib.unix_signal_add(GLib.PRIORITY_HIGH, s, lambda *a: (d.shutdown(), False)[1])
    GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, d.toggle_trace)
    log("готов · F8 — включить Titan-ввод")
    try:
        loop.run()
    finally:
        d.set_titan(False)


if __name__ == "__main__":
    main()
