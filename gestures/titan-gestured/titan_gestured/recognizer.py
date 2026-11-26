"""Распознаватель грамматики ввода (прототип будущего демона gestured).

Без зависимостей от pygame: на вход подаются сырые события сенсора и клавиш
с временем в секундах, на выходе получаются жесты (Gesture). Тот же код
работает с симулятором, с записанными трассами и в тестах.

Входные события:
    touch_down(x, y, t) / touch_move(x, y, t) / touch_up(t)
    key_down(key, t) / key_up(key, t)
    tick(t) — вызывать каждый кадр (таймеры удержания)

Жесты (Gesture.kind):
    hover            x, y      палец на поверхности, жест ещё не начат
    touch_end
    key_tap          key, provisional   нажатие (provisional — символ уже
                                        напечатан при key_down в текстовом поле)
    key_retract      key       отменить provisional-символ (начался drag)
    key_hold / key_hold_end    key
    swipe_start      axis ('x'|'y')
    step             dx, dy    дискретный шаг (±1 на шаг клавиши), ось зафиксирована
    pan              dx, dy    непрерывное смещение, мм
    wheel            d         ±1 за каждые 30° кругового движения (по часовой +)
    swipe_end
    scrub_start / scrub / scrub_end    row ('top'|'bottom'), pos 0..1
    edge             side ('left'|'right'|'bottom'|'top')
    edge_hold        side      палец замер после свайпа с края
    edge_end         side
    flick            x         быстрый свайп вверх (Plektra: выбор пункта полосы под пальцем)
    drag_start       key       «нажал и повёл»
    drag_step        key, dx, dy
    drag_wheel       key, d
    drag_vec         key, dx, dy   смещение от точки нажатия, мм (для радиального меню)
    drag_end         key

Схема 2 (по умолчанию): один палец — движение (шаги, бросок), два и больше — системные
жесты (Gesture.fingers), клавиши — только клавиши. Сочетания «клавиша + ведение», свайпы
с краёв сенсора, скраббер и колесо остались как опции (chords, edges, scrub, wheel) —
для симулятора и старой схемы.

«Нажал и повёл» (chords) бывает двух видов: клавиша зажата, пока палец ведёт, или (на Titan 2,
где зажатую клавишу вести неудобно) «удержал → отпустил → повёл»: клавишу держат не
меньше HOLD_S, отпускают, не отрывая палец от сенсора, и ведут — до отрыва пальца.
"""

import math
from dataclasses import dataclass, field

from titan_device import layout

# Пороги (мм / секунды). Стартовые значения, подбирать по трассам.
# Клавиатура широкая и низкая (≈70×28 мм): по вертикали пальцу доступно
# ~20 мм, поэтому вертикальные пороги и шаг меньше горизонтальных.
PITCH_X_MM = layout.WIDTH_MM / 10   # шаг по горизонтали — ширина клавиши (10 в ряду)
PITCH_Y_MM = 4.0 * layout.HEIGHT_MM / 28   # шаг по вертикали
SWIPE_X_MM = 9.0           # старт свайпа вне текстового поля
SWIPE_Y_MM = 5.0
TEXT_SWIPE_K = 1.35        # в текстовом поле пороги выше
AXIS_SWITCH = 1.5          # поворот на столько шагов поперёк — смена оси свайпа
SCRUB_MM = 4.0             # старт скраббера в верхнем/нижнем ряду
EDGE_MM = 7.0              # длина свайпа с края (левый/правый)
EDGE_Y_MM = 4.5            # верхний/нижний край
DRAG_MM = 3.5              # старт «нажал и повёл»
AFTER_KEY_S = 0.18         # после нажатия касания не считаются жестом
UNSUPPRESS_S = AFTER_KEY_S  # после этого оставшийся палец снова может начать жест (с текущей точки)
# в текстовом поле — намного дольше: в паузах между словами палец ведёт по клавишам к следующему
# месту, и это не курсор (подобрано по записи набора на телефоне: шаги курсора возникали
# через 0,7–1,8 с после клавиши); настраивается — gestures.toml typing_guard_ms
TEXT_AFTER_KEY_S = 2.0
HOLD_S = 0.45              # удержание клавиши
LATCH_S = 1.5              # «удержал → отпустил → повёл»: столько ждём начала движения
EDGE_HOLD_S = 0.35         # пауза после свайпа с края
WHEEL_DEG = 30.0           # шаг колеса
CIRCLE_DEG = 150.0         # сколько нужно «накрутить», чтобы включилось колесо
CURVE_DEG = 30.0           # с такого накопленного поворота движение считается дугой
STRAIGHT_DEG = 3.0         # отрезок с меньшим поворотом — прямой, накопленный угол гаснет
CURVE_DECAY = 0.7
FLICK_MM = 8.0             # свайп вверх не короче…
FLICK_S = 0.35             # …и не дольше — это «бросок», а не прокрутка
SEG_MM = 1.2               # минимальный отрезок для оценки направления


@dataclass
class Gesture:
    kind: str
    key: str = None
    x: float = 0.0
    y: float = 0.0
    dx: float = 0.0
    dy: float = 0.0
    d: int = 0
    axis: str = None
    row: str = None
    pos: float = 0.0
    side: str = None
    provisional: bool = False
    straight: bool = True      # для step: шаг сделан прямым движением, а не на дуге
    fingers: int = 1           # для step/swipe_start/flick: сколько пальцев на сенсоре

    def __str__(self):
        parts = [self.kind]
        for name in ("key", "axis", "row", "side"):
            v = getattr(self, name)
            if v:
                parts.append(f"{v}")
        if self.kind in ("step", "drag_step"):
            parts.append(f"{self.dx:+.0f},{self.dy:+.0f}")
        if self.kind in ("wheel", "drag_wheel"):
            parts.append(f"{self.d:+d}")
        if self.kind in ("scrub", "scrub_start", "scrub_end"):
            parts.append(f"{self.pos:.2f}")
        if self.provisional:
            parts.append("(prov)")
        return " ".join(parts)


class _Circle:
    """Детектор кругового движения по повороту направления движения."""

    def __init__(self):
        self.reset()

    def reset(self):
        self.anchor = None
        self.heading = None
        self.accum = 0.0
        self.active = False
        self.tick_accum = 0.0

    @property
    def curving(self):
        return self.active or abs(self.accum) >= CURVE_DEG

    def feed(self, xmm, ymm):
        """Возвращает число шагов колеса (со знаком), когда колесо активно."""
        if self.anchor is None:
            self.anchor = (xmm, ymm)
            return 0
        ax, ay = self.anchor
        dx, dy = xmm - ax, ymm - ay
        if math.hypot(dx, dy) < SEG_MM:
            return 0
        self.anchor = (xmm, ymm)
        h = math.degrees(math.atan2(dy, dx))
        if self.heading is None:
            self.heading = h
            return 0
        delta = (h - self.heading + 180) % 360 - 180
        self.heading = h
        if abs(delta) > 100:
            # резкий разворот — это «туда-обратно», а не круг
            self.accum = 0.0
            self.active = False
            self.tick_accum = 0.0
            return 0
        if self.accum and (delta > 0) != (self.accum > 0) and abs(delta) > 8:
            self.accum = 0.0
        if not self.active and abs(delta) < STRAIGHT_DEG:
            # прямой участок: угол буквы Г гаснет, а непрерывный круг — нет
            self.accum *= CURVE_DECAY
        self.accum += delta
        if not self.active:
            if abs(self.accum) >= CIRCLE_DEG:
                self.active = True
                self.tick_accum = 0.0
            return 0
        self.tick_accum += delta
        ticks = int(self.tick_accum / WHEEL_DEG)
        self.tick_accum -= ticks * WHEEL_DEG
        return ticks


@dataclass
class _Held:
    key: str
    t0: float
    origin: tuple = None        # точка касания в момент нажатия, мм
    dragging: bool = False
    held: bool = False
    provisional: bool = False
    last_step: tuple = (0.0, 0.0)
    axis: str = None
    circle: _Circle = field(default_factory=_Circle)


class Recognizer:
    def __init__(self, chords=False, edges=False, scrub=False, wheel=False):
        self.chords, self.edges, self.scrub_on, self.wheel_on = chords, edges, scrub, wheel
        self.fingers = 1
        self.text_mode = False
        self.enabled = True
        self.out = []
        self._reset_touch()
        self.held = {}
        self.latched = None        # _Held после «удержал → отпустил»: ведение без зажатой клавиши
        self.last_key_t = -10.0

    # ---------- служебное ----------

    def _reset_touch(self):
        self.touch = None          # (x, y) нормализованные
        self.t_origin = None       # мм
        self.t_start = 0.0
        self.state = "idle"
        self.start_zone = None
        self.suppressed = False
        self.typed_in_touch = False      # во время этого касания нажимали клавишу
        self.axis = None
        self.last = None
        self.step_origin = None
        self.circle = _Circle()
        self.edge_side = None
        self.edge_still_t = 0.0
        self.edge_hold_sent = False
        self.fingers = 1

    def _emit(self, kind, **kw):
        if kind in ("step", "swipe_start", "flick", "swipe_end"):
            kw.setdefault("fingers", self.fingers)
        self.out.append(Gesture(kind, **kw))

    def set_fingers(self, n, t=0.0):
        """Число пальцев на сенсоре (BTN_TOOL_DOUBLETAP и т.п.). Второй палец начинает
        жест заново с текущей точки: набор двумя пальцами не бывает, подавление снимается."""
        if not self.enabled or n <= self.fingers:
            if n < self.fingers and n >= 1 and self.touch is not None:
                pass   # пальцы уходят по одному — жест считаем по максимуму до отрыва
            return
        self.fingers = n
        if self.touch is None:
            return
        if self.state == "swipe":
            self._emit("swipe_end")
        self.state = "idle"
        self.suppressed = False
        self.typed_in_touch = False      # второй палец — намеренный жест, не набор
        self.t_origin = self.last or self.t_origin
        self.step_origin = None
        self.axis = None
        self.circle = _Circle()

    def drain(self):
        out, self.out = self.out, []
        return out

    def set_text_mode(self, on):
        self.text_mode = bool(on)

    def set_enabled(self, on):
        """Экран выключен — ввод полностью игнорируется."""
        self.enabled = bool(on)
        if not on:
            self._reset_touch()
            self.held.clear()

    @staticmethod
    def _mm(x, y):
        return layout.to_mm(x, y)

    def _drag_key(self):
        if not self.chords:
            return None
        for h in self.held.values():
            return h
        return self.latched

    # ---------- клавиши ----------

    def key_down(self, key, t):
        if not self.enabled or key in self.held:
            return
        self._unlatch()
        self.last_key_t = t
        if self.touch is not None:
            self.typed_in_touch = True
        h = _Held(key, t)
        if self.touch is not None:
            h.origin = self._mm(*self.touch)
            # касание переходит к drag-кандидату, свайп отменяется
            if self.state == "swipe":
                self._emit("swipe_end")
            self.state = "keyheld"
        if self.text_mode and key in layout.CHAR_KEYS:
            h.provisional = True
            self._emit("key_tap", key=key, provisional=True)
        self.held[key] = h

    def note_key(self, t):
        """Нажатие обработано вне распознавателя (набор текста): только для подавления касаний."""
        if self.enabled:
            self.last_key_t = t
            if self.touch is not None:
                self.typed_in_touch = True

    def key_up(self, key, t):
        if not self.enabled:
            return
        h = self.held.pop(key, None)
        if h is None:
            return
        self.last_key_t = t
        if self.chords and not h.dragging and self.touch is not None and t - h.t0 >= HOLD_S:
            # удержал и отпустил, палец на сенсоре — дальше ведение этой клавишей
            if h.held:
                self._emit("key_hold_end", key=key)
            h.origin = self._mm(*self.touch)
            h.t0 = t
            self.latched = h
            self.state = "keyheld"
            return
        if h.dragging:
            self._emit("drag_end", key=key)
        elif h.held:
            self._emit("key_hold_end", key=key)
        elif not h.provisional:
            self._emit("key_tap", key=key)
        if self.touch is not None and not self.held:
            # палец остался на поверхности — новый жест только с новой точки
            self.t_origin = self._mm(*self.touch)
            self.state = "idle"
            self.suppressed = True

    # ---------- касания ----------

    def touch_down(self, x, y, t):
        if not self.enabled:
            return
        self._reset_touch()
        self.touch = (x, y)
        self.t_origin = self._mm(x, y)
        self.last = self.t_origin
        self.t_start = t
        # при наборе текста касание сразу после нажатия — это следующая буква, а не жест
        self.suppressed = self.text_mode and (t - self.last_key_t) < TEXT_AFTER_KEY_S
        if x < layout.EDGE_X:
            self.start_zone = "left"
        elif x > 1 - layout.EDGE_X:
            self.start_zone = "right"
        elif y > layout.EDGE_Y_BOTTOM:
            self.start_zone = "bottom"
        elif y < layout.EDGE_Y_TOP:
            self.start_zone = "top"
        else:
            self.start_zone = None
        if not self.edges:
            self.start_zone = None
        h = self._drag_key()
        if h is not None:
            h.origin = self.t_origin
            self.state = "keyheld"
        self._emit("hover", x=x, y=y)

    def touch_move(self, x, y, t):
        if not self.enabled or self.touch is None:
            return
        self.touch = (x, y)
        p = self._mm(x, y)
        h = self._drag_key()
        if h is not None and h.origin is not None:
            self._drag_move(h, p)
            self.last = p
            return
        ox, oy = self.t_origin
        dx, dy = p[0] - ox, p[1] - oy
        dist = math.hypot(dx, dy)

        if self.state == "idle":
            if self.suppressed:
                if self.text_mode and self.typed_in_touch:
                    pass       # этим касанием уже печатали — до отрыва пальца это набор, не курсор
                elif t - self.last_key_t > (TEXT_AFTER_KEY_S if self.text_mode else UNSUPPRESS_S):
                    # палец остался после нажатия и снова поехал — жест с этой точки
                    self.suppressed = False
                    self.t_origin = p
                self._emit("hover", x=x, y=y)
            elif self._try_edge(dx, dy, t):
                pass
            elif self._edge_pending(dx, dy):
                self._emit("hover", x=x, y=y)
            elif self._try_scrub(x, y, dx, dy):
                pass
            elif _beyond(dx, dy, TEXT_SWIPE_K if self.text_mode and self.fingers == 1 else 1.0):
                self.state = "swipe"
                self.axis = "x" if abs(dx) / SWIPE_X_MM >= abs(dy) / SWIPE_Y_MM else "y"
                self.step_origin = self.t_origin
                self.swipe_from = (self.t_origin, t, self.t_origin[0] / layout.WIDTH_MM)
                self._emit("swipe_start", axis=self.axis)
                self._swipe_move(p)
            else:
                self._emit("hover", x=x, y=y)
        elif self.state == "swipe":
            self._swipe_move(p)
        elif self.state == "scrub":
            self._emit("scrub", row=self.scrub_row, pos=_clamp(x))
        elif self.state == "edge":
            lx, ly = self.last
            self._emit("pan", dx=p[0] - lx, dy=p[1] - ly)
            if math.hypot(p[0] - lx, p[1] - ly) > 0.6:
                self.edge_still_t = t
        self.last = p

    def touch_up(self, t):
        if not self.enabled or self.touch is None:
            return
        if self.state == "swipe":
            (sx, sy), st, x0 = self.swipe_from
            lx, ly = self.last
            dx, dy = lx - sx, ly - sy
            if dy <= -FLICK_MM and abs(dx) < abs(dy) / 3 and t - st <= FLICK_S and not self.circle.active:
                self._emit("flick", x=_clamp(x0))
            self._emit("swipe_end")
        elif self.state == "scrub":
            self._emit("scrub_end", row=self.scrub_row, pos=_clamp(self.touch[0]))
        elif self.state == "edge":
            self._emit("edge_end", side=self.edge_side)
        if self.latched is not None:
            self._unlatch()           # палец оторван — ведение без клавиши закончено
        h = self._drag_key()
        if h is not None:
            h.origin = None
        self._reset_touch()
        self._emit("touch_end")

    def tick(self, t):
        if not self.enabled:
            return
        if self.latched is not None and not self.latched.dragging and t - self.latched.t0 >= LATCH_S:
            self.latched = None        # отпустил и не повёл — ничего не было
        for h in self.held.values():
            if not h.dragging and not h.held and not h.provisional and t - h.t0 >= HOLD_S:
                h.held = True
                self._emit("key_hold", key=h.key)
        if self.state == "edge" and not self.edge_hold_sent and t - self.edge_still_t >= EDGE_HOLD_S:
            self.edge_hold_sent = True
            self._emit("edge_hold", side=self.edge_side)

    # ---------- распознавание ----------

    def _edge_parts(self, dx, dy):
        z = self.start_zone
        inward = {"left": dx, "right": -dx, "bottom": -dy, "top": dy}[z]
        across = abs(dy) if z in ("left", "right") else abs(dx)
        need = EDGE_MM if z in ("left", "right") else EDGE_Y_MM
        return inward, across, need

    def _edge_pending(self, dx, dy):
        """Палец с края идёт внутрь, но порог ещё не пройден — свайп не начинаем."""
        if self.start_zone is None:
            return False
        inward, across, _ = self._edge_parts(dx, dy)
        return inward > 0 and inward > across * 1.2

    def _try_edge(self, dx, dy, t):
        z = self.start_zone
        if z is None:
            return False
        inward, across, need = self._edge_parts(dx, dy)
        if inward >= need and inward > across * 1.2:
            self.state = "edge"
            self.edge_side = z
            self.edge_still_t = t
            self._emit("edge", side=z)
            return True
        return False

    def _try_scrub(self, x, y, dx, dy):
        if not self.scrub_on:
            return False
        row = layout.row_at(self.touch_start_y()) if self.touch else None
        if row not in (layout.ZONE_TOP, layout.ZONE_BOTTOM):
            return False
        if abs(dx) >= SCRUB_MM and abs(dx) > abs(dy) * 2:
            self.state = "scrub"
            self.scrub_row = "top" if row == layout.ZONE_TOP else "bottom"
            self._emit("scrub_start", row=self.scrub_row, pos=_clamp(x))
            return True
        return False

    def touch_start_y(self):
        return self.t_origin[1] / layout.HEIGHT_MM

    def _swipe_move(self, p):
        lx, ly = self.last
        self._emit("pan", dx=p[0] - lx, dy=p[1] - ly)
        ticks = self.circle.feed(*p)
        if self.circle.active and self.wheel_on:
            if ticks:
                self._emit("wheel", d=ticks)
            self.step_origin = p
            return
        sx, sy = self.step_origin
        # мягкая ось: уверенный поворот в перпендикулярную сторону меняет ось на лету.
        # Поперечное смещение считается от последнего шага, поэтому плавный дрейф
        # при длинном свайпе ось не переключает.
        nx, ny = (p[0] - sx) / PITCH_X_MM, (p[1] - sy) / PITCH_Y_MM
        curving = self.circle.curving and self.wheel_on
        if curving:
            pass   # на дуге ось не меняем: это, скорее всего, начало колеса
        elif self.axis == "x" and abs(ny) >= AXIS_SWITCH and abs(ny) > abs(nx):
            self.axis = "y"
            sx = p[0]
            self._emit("swipe_start", axis="y")
        elif self.axis == "y" and abs(nx) >= AXIS_SWITCH and abs(nx) > abs(ny):
            self.axis = "x"
            sy = p[1]
            self._emit("swipe_start", axis="x")
        along = (p[0] - sx) if self.axis == "x" else (p[1] - sy)
        pitch = PITCH_X_MM if self.axis == "x" else PITCH_Y_MM
        n = int(along / pitch)
        if n:
            if self.axis == "x":
                self._emit("step", dx=n, dy=0, straight=not curving)
                self.step_origin = (sx + n * pitch, p[1])
            else:
                self._emit("step", dx=0, dy=n, straight=not curving)
                self.step_origin = (p[0], sy + n * pitch)
        else:
            self.step_origin = (sx, sy)

    def _unlatch(self):
        h, self.latched = self.latched, None
        if h is not None and h.dragging:
            self._emit("drag_end", key=h.key)
        return h

    def _drag_move(self, h, p):
        ox, oy = h.origin
        dx, dy = p[0] - ox, p[1] - oy
        if not h.dragging:
            if math.hypot(dx, dy) < DRAG_MM:
                return
            h.dragging = True
            h.axis = "x" if abs(dx) >= abs(dy) else "y"
            h.last_step = h.origin
            if h.provisional:
                self._emit("key_retract", key=h.key)
            self._emit("drag_start", key=h.key)
        self._emit("drag_vec", key=h.key, dx=dx, dy=dy)
        ticks = h.circle.feed(*p)
        if h.circle.active:
            if ticks:
                self._emit("drag_wheel", key=h.key, d=ticks)
            h.last_step = p
            return
        sx, sy = h.last_step
        mx, my = p[0] - sx, p[1] - sy
        # шаг по доминирующей оси от последнего шага, ось не фиксируется:
        # у глагола могут быть разные действия по разным направлениям
        if abs(mx) >= PITCH_X_MM and abs(mx) / PITCH_X_MM >= abs(my) / PITCH_Y_MM:
            n = int(mx / PITCH_X_MM)
            self._emit("drag_step", key=h.key, dx=n, dy=0)
            h.last_step = (sx + n * PITCH_X_MM, p[1])
        elif abs(my) >= PITCH_Y_MM:
            n = int(my / PITCH_Y_MM)
            self._emit("drag_step", key=h.key, dx=0, dy=n)
            h.last_step = (p[0], sy + n * PITCH_Y_MM)


def _beyond(dx, dy, k):
    """Смещение вышло за эллипс порогов старта свайпа."""
    return (dx / (SWIPE_X_MM * k)) ** 2 + (dy / (SWIPE_Y_MM * k)) ** 2 >= 1


def _clamp(v):
    return max(0.0, min(1.0, v))
