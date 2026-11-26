"""Профили программ: как грамматика Titan превращается в клавиши конкретного приложения.

Комбинации — строки вида "ctrl+shift+t", "alt+left", "enter". Программа без
профиля ведёт себя как с обычной клавиатурой (буквы печатаются), плюс
работают жесты: свайп ↕ — стрелки, край — назад, лента и глаголы.
"""

import re

DEFAULT = {
    "name": "программа",
    "text": None,             # True — всегда текст; None — решает AT-SPI
    "letters": "raw",         # raw — буквы печатаются; dict — словарь действий
    "back": "escape",
    "tabs": ("ctrl+pagedown", "ctrl+pageup"),
    "dx_arrows": False,       # ↔ — стрелки (сетки), а не вкладки
    "soft1": ("Открыть", "enter"),
    "radial": [("Копировать", "ctrl+c"), ("Вставить", "ctrl+v"), ("Вырезать", "ctrl+x"),
               ("Отменить", "ctrl+z")],
    "hint": "↕ выбор · ↵ · ⌫ назад",
}

PROFILES = [
    (r"^org\.titan\.Home$", {
        "name": "главный экран",
        "back": "escape",             # закрыть поиск или режим правки плиток
        "hold": {"ENTER": "ctrl+e", "MENU": "ctrl+e"},   # долгое ↵ / ☰ — режим правки плиток
        "tabs": None,
        "dx_arrows": True,
        "soft1": ("Открыть", "enter"),
        "radial": [("Терминал", "spawn:foot"), ("Файлы", "spawn:nautilus"),
                   ("Редактор", "spawn:gnome-text-editor"), ("Обзор", "niri:toggle-overview")],
        "hint": "свайп · ↵ · печатай — поиск",
    }),
    (r"^(firefox|org\.mozilla\.firefox|chromium|google-chrome)$", {
        "name": "браузер",
        "letters": {"N": ("новая вкладка", "ctrl+t"), "S": ("адрес / поиск", "ctrl+l"),
                    "D": ("закрыть вкладку", "ctrl+w"), "R": ("обновить", "f5"),
                    "T": ("наверх", "home"), "B": ("вниз", "end"), "F": ("найти", "ctrl+f")},
        "back": "alt+left",
        "soft1": ("Адрес", "ctrl+l"),
        "radial": [("Новая вкладка", "ctrl+t"), ("Вперёд", "alt+right"), ("Закрыть вкладку", "ctrl+w"),
                   ("Назад", "alt+left"), ("Обновить", "f5"), ("Найти", "ctrl+f")],
        "hint": "↕ листать · ↔ вкладки · ⌫ назад",
    }),
    (r"^org\.gnome\.Nautilus$", {
        "name": "файлы",
        "letters": {"N": ("новая папка", "ctrl+shift+n"), "S": ("поиск", "ctrl+f"),
                    "D": ("в корзину", "delete"), "E": ("переименовать", "f2"),
                    "T": ("наверх", "home"), "B": ("вниз", "end")},
        "back": "alt+left",
        "radial": [("Новая папка", "ctrl+shift+n"), ("Вставить", "ctrl+v"), ("Копировать", "ctrl+c"),
                   ("Наверх по пути", "alt+up"), ("Новая вкладка", "ctrl+t"), ("Скрытые", "ctrl+h")],
        "hint": "↕ выбор · ↵ · ⌫ назад",
    }),
    (r"^(foot|footclient|Alacritty|kitty)$", {
        "name": "терминал",
        "enter": "ввод",
        "text": True,
        "back": "escape",             # ◁ = Esc: для vim «назад» и есть выход из режима
        "tabs": None,
        "soft1": ("Вставить", "ctrl+shift+v"),
        "radial": [("Копировать", "ctrl+shift+c"), ("Вставить", "ctrl+shift+v"),
                   ("Новый терминал", "spawn:foot"), ("Прервать", "ctrl+c")],
        "hint": "fn = Ctrl · ◁ = Esc · держи ␣ = Tab",
    }),
    (r"^org\.gnome\.TextEditor$", {
        "name": "редактор",
        "enter": "строка",
        "letters": {"N": ("новый", "ctrl+n"), "S": ("найти", "ctrl+f"), "T": ("наверх", "ctrl+home"),
                    "B": ("вниз", "ctrl+end")},
        "back": "escape",
        "soft1": ("Сохранить", "ctrl+s"),
        "radial": [("Копировать", "ctrl+c"), ("Вставить", "ctrl+v"), ("Вырезать", "ctrl+x"),
                   ("Выделить всё", "ctrl+a"), ("Отменить", "ctrl+z"), ("Новый", "ctrl+n")],
        "hint": "вбок — курсор · 2 пальца — выделить",
    }),
    (r"^org\.titan\.Phone$", {
        "name": "телефон",
        "back": "escape",             # очистить набор
        "tabs": None,
        "hint": "печатай имя или номер · ↵ позвонить · ← → разделы",
    }),
    (r"^org\.titan\.Settings$", {
        "name": "настройки",
        "back": "alt+left",           # AdwNavigationView, как у настроек клавиатуры
        "tabs": None,
        "hint": "печатай — поиск · ↵ открыть · ◁ назад",
    }),
    (r"^org\.titan\.Messages$", {
        "name": "сообщения",
        "back": "escape",             # из переписки — к списку (Esc в программе)
        "tabs": None,
        "hint": "печатай — поиск · N — новое · ↵ отправить · ◁ назад",
    }),
    (r"^org\.titan\.KeyboardSettings$", {
        "name": "настройки клавиатуры",
        "back": "alt+left",           # AdwNavigationView: назад со вложенной страницы
        "tabs": None,
        "hint": "↕ выбор · ↵ вкл/открыть · ◁ назад",
    }),
    (r"^mpv$", {
        "name": "плеер",
        "enter": "OK",
        "text": False,
        "letters": "raw",
        "back": "escape",
        "tabs": None,
        "dx_arrows": True,
        "soft1": ("Пауза", "space"),
        "radial": [("Пауза", "space"), ("Вперёд 1 мин", "up"), ("Полный экран", "f"), ("Назад 1 мин", "down")],
        "hint": "↔ перемотка · ◧ пауза",
    }),
]


def profile_for(app_id):
    app_id = app_id or ""
    for pat, prof in PROFILES:
        if re.match(pat, app_id):
            return {**DEFAULT, **prof}
    return {**DEFAULT, "name": app_id or "программа"}


class _SpeedDial:
    """Быстрый вызов: долгое нажатие буквы на главном экране → (подпись, команда).

    Источник — home.toml ([speed_dial], пишут «Настройки» → «Главный экран»);
    файл перечитывается, когда меняется. Нет файла или titan-home — запасной набор.
    """

    FALLBACK = {"F": ("файлы", "nautilus"), "T": ("терминал", "foot"),
                "E": ("редактор", "gnome-text-editor")}

    def __init__(self):
        self._mtime = self._data = None

    def _get(self):
        try:
            from titan_home import config
        except ImportError:
            return self.FALLBACK
        m = config.mtime()
        if self._data is None or m != self._mtime:
            self._mtime = m
            self._data = {k: (label, cmd) for k, (label, cmd, _id) in config.load()["speed_dial"].items()}
        return self._data

    def __contains__(self, key):
        return key in self._get()

    def __getitem__(self, key):
        return self._get()[key]

    def items(self):
        return self._get().items()


SPEED_DIAL = _SpeedDial()
