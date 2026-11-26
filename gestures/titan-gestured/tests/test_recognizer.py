import math
import unittest

from titan_device import layout
from titan_gestured.recognizer import Recognizer


def kinds(gs):
    return [g.kind for g in gs if g.kind not in ("hover", "pan", "drag_vec")]


def line(r, x0, y0, x1, y1, t0=1.0, n=30, dt=0.01, down=True, up=True):
    t = t0
    if down:
        r.touch_down(x0, y0, t)
    for i in range(1, n + 1):
        t += dt
        r.touch_move(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, t)
    if up:
        t += dt
        r.touch_up(t)
    return t


# старая схема: сочетания, края сенсора, скраббер и колесо
V1 = dict(chords=True, edges=True, scrub=True, wheel=True)

class TestRecognizer(unittest.TestCase):
    def setUp(self):
        self.r = Recognizer(**V1)

    def test_tap(self):
        self.r.key_down("R", 1.0)
        self.r.key_up("R", 1.08)
        self.assertEqual(kinds(self.r.drain()), ["key_tap"])

    def test_hold(self):
        self.r.key_down("N", 1.0)
        self.r.tick(1.5)
        self.r.key_up("N", 2.0)
        self.assertEqual(kinds(self.r.drain()), ["key_hold", "key_hold_end"])

    def test_text_mode_types_on_down(self):
        self.r.set_text_mode(True)
        self.r.key_down("A", 1.0)
        self.r.key_up("A", 1.05)
        gs = self.r.drain()
        self.assertEqual(kinds(gs), ["key_tap"])
        self.assertTrue(gs[0].provisional)

    def test_swipe_steps_right(self):
        # 3 шага клавиши вправо по средней зоне
        line(self.r, 0.3, 0.4, 0.3 + 3.2 * 7 / 70, 0.4)
        k = kinds(self.r.drain())
        self.assertEqual(k[0], "swipe_start")
        self.assertEqual(k.count("step"), 3)
        self.assertEqual(k[-2:], ["swipe_end", "touch_end"])

    def test_turn_mid_swipe_changes_axis(self):
        # вправо на 2 клавиши, потом вниз — без отрыва пальца
        r = self.r
        t = line(r, 0.2, 0.45, 0.4, 0.45, up=False)
        line(r, 0.4, 0.45, 0.4, 0.95, t0=t, down=False)
        steps = [(g.dx, g.dy) for g in r.drain() if g.kind == "step"]
        self.assertTrue(any(dx > 0 for dx, dy in steps), steps)
        self.assertTrue(any(dy > 0 for dx, dy in steps), steps)

    def test_slight_drift_keeps_axis(self):
        # длинный горизонтальный свайп с небольшим наклоном — только горизонтальные шаги
        line(self.r, 0.1, 0.4, 0.9, 0.55, n=60)
        steps = [(g.dx, g.dy) for g in self.r.drain() if g.kind == "step"]
        self.assertTrue(steps)
        self.assertTrue(all(dy == 0 for dx, dy in steps), steps)

    def test_flick_up_reports_start_x(self):
        line(self.r, 0.7, 0.9, 0.71, 0.3, n=10, dt=0.01)          # быстро вверх
        flicks = [g for g in self.r.drain() if g.kind == "flick"]
        self.assertEqual(len(flicks), 1)
        self.assertAlmostEqual(flicks[0].x, 0.7, places=2)

    def test_slow_swipe_up_is_not_flick(self):
        line(self.r, 0.7, 0.9, 0.7, 0.3, n=60, dt=0.01)           # 0,6 с — прокрутка
        self.assertNotIn("flick", kinds(self.r.drain()))

    def test_small_move_is_not_swipe(self):
        line(self.r, 0.4, 0.4, 0.45, 0.42)
        self.assertEqual(kinds(self.r.drain()), ["touch_end"])

    def test_suppressed_right_after_key_in_text(self):
        self.r.set_text_mode(True)
        self.r.key_down("E", 1.0)
        self.r.key_up("E", 1.05)
        self.r.drain()
        line(self.r, 0.3, 0.4, 0.5, 0.4, t0=1.1)
        self.assertNotIn("swipe_start", kinds(self.r.drain()))

    def test_finger_that_typed_never_moves_cursor(self):
        # палец не отрывается между буквами: нажал, замер дольше паузы, поехал к следующей
        r = self.r
        r.set_text_mode(True)
        r.touch_down(0.3, 0.5, 1.0)
        r.key_down("S", 1.02)
        r.key_up("S", 1.08)
        r.drain()
        line(r, 0.3, 0.5, 0.7, 0.5, t0=2.0, down=False)
        self.assertNotIn("swipe_start", kinds(r.drain()))

    def test_fresh_touch_after_pause_still_swipes(self):
        r = self.r
        r.set_text_mode(True)
        r.key_down("S", 1.0)
        r.key_up("S", 1.05)
        r.drain()
        line(r, 0.2, 0.5, 0.8, 0.5, t0=3.5)                 # пауза дольше TEXT_AFTER_KEY_S
        self.assertIn("swipe_start", kinds(r.drain()))

    def test_slide_between_words_is_not_cursor(self):
        # запись с телефона: в паузе между словами (≈1 с) палец ведёт к следующей клавише
        r = self.r
        r.set_text_mode(True)
        r.key_down("S", 1.0)
        r.key_up("S", 1.05)
        r.drain()
        line(r, 0.2, 0.5, 0.8, 0.5, t0=2.0)
        self.assertNotIn("swipe_start", kinds(r.drain()))

    def test_quick_swipe_after_key_outside_text(self):
        self.r.key_down("SOFT2", 1.0)
        self.r.key_up("SOFT2", 1.05)
        self.r.drain()
        line(self.r, 0.5, 0.3, 0.5, 0.75, t0=1.1)
        self.assertIn("swipe_start", kinds(self.r.drain()))

    def test_press_and_drag(self):
        # палец на W, нажатие, ведение вправо на 2 клавиши
        w = layout.KEY_BY_NAME["W"]
        self.r.touch_down(w.cx, w.cy, 1.0)
        self.r.key_down("W", 1.02)
        line(self.r, w.cx, w.cy, w.cx + 0.22, w.cy, t0=1.05, down=False, up=False)
        self.r.key_up("W", 1.5)
        self.r.touch_up(1.55)
        k = kinds(self.r.drain())
        self.assertEqual(k[0], "drag_start")
        self.assertEqual(k.count("drag_step"), 2)
        self.assertIn("drag_end", k)
        self.assertNotIn("key_tap", k)

    def test_hold_release_then_drag(self):
        # Titan 2: удержал W, отпустил, не отрывая палец, повёл вправо на 2 клавиши
        w = layout.KEY_BY_NAME["W"]
        r = self.r
        r.touch_down(w.cx, w.cy, 1.0)
        r.key_down("W", 1.02)
        r.tick(1.5)
        r.key_up("W", 1.6)
        line(r, w.cx, w.cy, w.cx + 0.22, w.cy, t0=1.7, down=False, up=False)
        r.touch_up(2.2)
        k = kinds(r.drain())
        self.assertIn("key_hold", k)
        self.assertEqual(k.count("drag_step"), 2)
        self.assertEqual(k.index("drag_start") > k.index("key_hold_end"), True)
        self.assertIn("drag_end", k)
        self.assertNotIn("key_tap", k)

    def test_short_tap_then_move_is_not_drag(self):
        w = layout.KEY_BY_NAME["W"]
        r = self.r
        r.touch_down(w.cx, w.cy, 1.0)
        r.key_down("W", 1.02)
        r.key_up("W", 1.1)
        line(r, w.cx, w.cy, w.cx + 0.22, w.cy, t0=1.2, down=False)
        self.assertNotIn("drag_start", kinds(r.drain()))

    def test_menu_press_and_drag_on_function_row(self):
        # функциональный ряд сенсорный: ☰ нажал и повёл вниз — drag с направлением
        m = layout.KEY_BY_NAME["MENU"]
        self.assertEqual(m.row, 0)
        self.r.touch_down(m.cx, m.cy, 1.0)
        self.r.key_down("MENU", 1.02)
        line(self.r, m.cx, m.cy, m.cx, m.cy + 0.4, t0=1.05, down=False, up=False)
        gs = self.r.drain()
        self.assertEqual(kinds(gs)[0], "drag_start")
        vec = [g for g in gs if g.kind == "drag_vec"][-1]
        self.assertGreater(vec.dy, 8)

    def test_press_and_drag_in_text_retracts_char(self):
        self.r.set_text_mode(True)
        v = layout.KEY_BY_NAME["V"]
        self.r.touch_down(v.cx, v.cy, 1.0)
        self.r.key_down("V", 1.02)
        line(self.r, v.cx, v.cy, v.cx, v.cy - 0.6, t0=1.05, down=False, up=False)
        self.r.key_up("V", 1.5)
        k = kinds(self.r.drain())
        self.assertEqual(k[:3], ["key_tap", "key_retract", "drag_start"])

    def test_circle_gives_wheel(self):
        r = self.r
        cx, cy, rx, ry = 0.5, 0.5, 0.12, 0.3
        t = 1.0
        r.touch_down(cx + rx, cy, t)
        for i in range(1, 120):
            t += 0.01
            a = i / 60 * 2 * math.pi   # два оборота
            r.touch_move(cx + rx * math.cos(a), cy + ry * math.sin(a), t)
        r.touch_up(t + 0.01)
        gs = r.drain()
        wheel = [g.d for g in gs if g.kind == "wheel"]
        self.assertTrue(len(wheel) >= 5, wheel)
        self.assertTrue(all(d > 0 for d in wheel))

    def test_circle_start_steps_are_not_straight(self):
        # начало круга не должно давать «прямых» горизонтальных шагов (вкладки)
        r = self.r
        cx, cy, rx, ry = 0.5, 0.5, 0.12, 0.3
        t = 1.0
        r.touch_down(cx, cy + ry, t)
        for i in range(1, 120):
            t += 0.01
            a = math.pi / 2 + i / 60 * 2 * math.pi
            r.touch_move(cx + rx * math.cos(a), cy + ry * math.sin(a), t)
        r.touch_up(t + 0.01)
        straight_dx = [g for g in r.drain() if g.kind == "step" and g.dx and g.straight]
        self.assertEqual(straight_dx, [])

    def test_back_and_forth_is_not_circle(self):
        r = self.r
        t = 1.0
        r.touch_down(0.5, 0.3, t)
        for rep in range(3):
            for y in (0.7, 0.3):
                t = line(r, 0.5, 0.3 if y == 0.7 else 0.7, 0.5, y, t0=t, n=15, down=False, up=False)
        r.touch_up(t)
        self.assertNotIn("wheel", kinds(r.drain()))

    def test_edge_left(self):
        line(self.r, 0.01, 0.5, 0.25, 0.5)
        k = kinds(self.r.drain())
        self.assertEqual(k[0], "edge")
        self.assertIn("edge_end", k)

    def test_edge_bottom_hold(self):
        r = self.r
        t = line(r, 0.5, 0.98, 0.5, 0.6, up=False)
        r.tick(t + 0.5)
        k = kinds(r.drain())
        self.assertEqual(k[:2], ["edge", "edge_hold"])

    def test_scrub_bottom_row(self):
        line(self.r, 0.3, 0.85, 0.7, 0.86)
        gs = self.r.drain()
        k = kinds(gs)
        self.assertEqual(k[0], "scrub_start")
        end = [g for g in gs if g.kind == "scrub_end"][0]
        self.assertEqual(end.row, "bottom")
        self.assertAlmostEqual(end.pos, 0.7, places=2)

    def test_disabled_ignores_everything(self):
        self.r.set_enabled(False)
        self.r.key_down("R", 1.0)
        self.r.key_up("R", 1.1)
        line(self.r, 0.3, 0.4, 0.8, 0.4)
        self.assertEqual(self.r.drain(), [])


if __name__ == "__main__":
    unittest.main()


class TestSchemeTwo(unittest.TestCase):
    """Схема 2: один палец — движение, два — система, клавиши — только клавиши."""

    def setUp(self):
        self.r = Recognizer()

    def test_key_plus_move_is_not_drag(self):
        w = layout.KEY_BY_NAME["W"]
        r = self.r
        r.touch_down(w.cx, w.cy, 1.0)
        r.key_down("W", 1.02)
        line(r, w.cx, w.cy, w.cx + 0.3, w.cy, t0=1.05, down=False, up=False)
        r.key_up("W", 1.5)
        r.touch_up(1.55)
        k = kinds(r.drain())
        self.assertNotIn("drag_start", k)
        self.assertNotIn("key_retract", k)
        self.assertNotIn("step", k)

    def test_edge_of_sensor_is_plain_swipe(self):
        line(self.r, 0.02, 0.5, 0.4, 0.5)
        k = kinds(self.r.drain())
        self.assertNotIn("edge", k)
        self.assertIn("step", k)

    def test_two_finger_swipe_steps(self):
        r = self.r
        r.touch_down(0.3, 0.5, 1.0)
        r.set_fingers(2, 1.0)
        line(r, 0.3, 0.5, 0.62, 0.5, t0=1.02, down=False)
        g = [x for x in r.drain() if x.kind == "step"]
        self.assertTrue(g)
        self.assertTrue(all(x.fingers == 2 and x.dx > 0 for x in g))

    def test_second_finger_while_typing_lifts_suppression(self):
        r = self.r
        r.set_text_mode(True)
        r.key_down("A", 1.0)
        r.key_up("A", 1.05)
        r.touch_down(0.3, 0.5, 1.08)          # сразу после буквы — подавлено
        r.set_fingers(2, 1.09)
        line(r, 0.3, 0.5, 0.3, 0.05, t0=1.1, down=False)
        g = [x for x in r.drain() if x.kind == "step"]
        self.assertTrue(g and all(x.fingers == 2 and x.dy < 0 for x in g))
