"""Главный экран и рабочие столы niri.

Главный экран — не окно, а поверхность layer-shell (titan-home, слой BOTTOM): её
видно на пустом рабочем столе. Программы открываются на именованном столе «apps»
(правило open-on-workspace в titan.kdl), а «домой» — переход на пустой стол
(layout { empty-workspace-above-first } держит такой сверху).

Чистые функции над JSON niri (`niri msg --json workspaces` / `windows`):
пользуются titan-gestured и запасной путь titan-shell.
"""

HOME_APP_ID = "org.titan.Home"   # «виртуальная программа» для профилей, когда виден главный экран
APPS = "apps"                    # имя рабочего стола программ


def focused(workspaces):
    return next((w for w in workspaces if w.get("is_focused")), None)


def occupied(windows):
    """id рабочих столов, на которых есть окна."""
    return {w.get("workspace_id") for w in windows}


def is_home(workspaces, windows):
    """Виден главный экран: на рабочем столе в фокусе нет окон."""
    ws = focused(workspaces)
    return ws is not None and ws.get("id") not in occupied(windows)


def home_workspace(workspaces, windows):
    """Пустой стол на выходе стола в фокусе, предпочтительно верхний (меньший idx)."""
    ws = focused(workspaces)
    output = ws.get("output") if ws else None
    busy = occupied(windows)
    empty = [w for w in workspaces if w.get("id") not in busy and (output is None or w.get("output") == output)]
    return min(empty, key=lambda w: w.get("idx", 0)) if empty else None


def apps_workspace(workspaces, windows):
    """Стол программ: именованный «apps», иначе первый с окнами."""
    named = next((w for w in workspaces if w.get("name") == APPS), None)
    if named:
        return named
    busy = occupied(windows)
    with_windows = [w for w in workspaces if w.get("id") in busy]
    return min(with_windows, key=lambda w: w.get("idx", 0)) if with_windows else None


def ref(ws):
    """Аргумент для `niri msg action focus-workspace`: имя, если есть, иначе индекс."""
    return ws.get("name") or str(ws.get("idx"))


def nav_actions(action, workspaces, windows):
    """Действия niri (аргументы `niri msg action`) для системной навигации.

    home — на пустой стол; next/prev — соседняя колонка, а с главного экрана next —
    к программам; overview — обзор. None — нечего делать (например, prev с главного).
    """
    home = is_home(workspaces, windows)
    if action == "home":
        if home:
            return None
        target = home_workspace(workspaces, windows)
        return [["focus-workspace", ref(target)]] if target else [["focus-workspace-up"]]
    if action == "overview":
        return [["toggle-overview"]]
    if action == "next":
        if home:
            target = apps_workspace(workspaces, windows)
            return [["focus-workspace", ref(target)]] if target else None
        return [["focus-column-right"]]
    if action == "prev":
        return None if home else [["focus-column-left"]]
    return None
