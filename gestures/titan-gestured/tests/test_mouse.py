import os
import tempfile
import unittest

from titan_device import layout
from titan_gestured import mouse
from titan_gestured.mouse import COUNTS_PER_MM, Mouse


def slide(m, slot, x0, y0, x1, y1, t0=1.0, n=20, dt=0.01, up=True):
    t = t0
    m.touch_down(slot, x0, y0, t)
    for i in range(1, n + 1):
        t += dt
        m.touch_move(slot, x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, t)
    if up:
        m.touch_up(slot, t + dt)
    return m.drain()


def total(out, kind, i):
    return sum(a[i] for a in out if a[0] == kind)


class TestMouse(unittest.TestCase):
    def test_right_half_moves_pointer(self):
        out = slide(Mouse(), 0, 0.6, 0.5, 0.8, 0.5)
        dx = total(out, "move", 1)
        self.assertAlmostEqual(dx, 0.2 * layout.WIDTH_MM * COUNTS_PER_MM, delta=2)
        self.assertEqual(total(out, "move", 2), 0)
        self.assertFalse([a for a in out if a[0] in ("wheel", "button")])

    def test_left_half_scrolls_naturally(self):
        out = slide(Mouse(), 0, 0.2, 0.3, 0.2, 0.7)     # палец вниз — содержимое вниз, колесо вверх
        self.assertGreater(total(out, "wheel", 1), 0)
        self.assertEqual(total(out, "wheel", 2), 0)
        self.assertFalse([a for a in out if a[0] == "move"])

    def test_left_half_horizontal_scroll(self):
        out = slide(Mouse(), 0, 0.1, 0.5, 0.4, 0.5)
        self.assertLess(total(out, "wheel", 2), 0)
        self.assertEqual(total(out, "wheel", 1), 0)

    def test_tap_clicks(self):
        m = Mouse()
        m.touch_down(0, 0.7, 0.5, 1.0)
        m.touch_up(0, 1.1)
        self.assertEqual(m.drain(), [("button", "left", 1), ("button", "left", 0)])

    def test_key_press_is_not_tap(self):
        m = Mouse()
        m.touch_down(0, 0.7, 0.5, 1.0)
        self.assertFalse(m.key("K", 1))           # буква — программам
        m.touch_up(0, 1.1)
        self.assertEqual(m.drain(), [])

    def test_drag_with_button_key(self):
        m = Mouse()
        self.assertTrue(m.key("F", 1))
        m.touch_down(1, 0.2, 0.6, 1.0)             # большой палец левой — на F
        out = slide(m, 0, 0.6, 0.3, 0.9, 0.6, t0=1.0)
        m.touch_move(1, 0.2, 0.9, 1.3)             # дрожь на клавише не прокручивает
        self.assertTrue(m.key("F", 0))
        out += m.drain()
        kinds = [a[0] for a in out]
        self.assertEqual(out[0], ("button", "left", 1))
        self.assertEqual(out[-1], ("button", "left", 0))
        self.assertIn("move", kinds)
        self.assertNotIn("wheel", kinds)

    def test_second_pointer_finger_ignored(self):
        m = Mouse()
        m.touch_down(0, 0.6, 0.5, 1.0)
        out = slide(m, 1, 0.7, 0.2, 0.9, 0.8, up=False)
        self.assertFalse([a for a in out if a[0] == "move"])

    def test_combos_and_exit(self):
        m = Mouse()
        for k in "CVXZA":
            self.assertTrue(m.key(k, 1))
            self.assertTrue(m.key(k, 0))
        self.assertTrue(m.key("BACK", 1))
        self.assertEqual([a[1] if a[0] == "combo" else a[0] for a in m.drain()],
                         ["copy", "paste", "cut", "undo", "all", "exit"])

    def test_release_all(self):
        m = Mouse()
        m.key("G", 1)
        m.drain()
        m.release_all()
        self.assertEqual(m.drain(), [("button", "right", 0)])

    def test_left_handed_mirrors(self):
        m = Mouse(hand="left")
        out = slide(m, 0, 0.2, 0.5, 0.4, 0.5)
        self.assertGreater(total(out, "move", 1), 0)
        self.assertTrue(m.key("J", 1))
        self.assertFalse(m.key("F", 1))


class TestConfig(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.tmp.name, "gestures.toml")

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, text):
        with open(self.path, "w") as f:
            f.write(text)
        return mouse.load_config(self.path)

    def test_missing_file_defaults(self):
        self.assertEqual(mouse.load_config(self.path), mouse.DEFAULTS)

    def test_values_and_validation(self):
        cfg = self.write('hand = "left"\npointer_speed = 2\nscroll_speed = 99\nnatural_scroll = "yes"\n'
                         'tap_click = false\nhold_ms = 10\n')
        self.assertEqual(cfg["hand"], "left")
        self.assertEqual(cfg["pointer_speed"], 2)
        self.assertEqual(cfg["scroll_speed"], 5.0)          # обрезано до предела
        self.assertIs(cfg["natural_scroll"], True)          # не bool — по умолчанию
        self.assertIs(cfg["tap_click"], False)
        self.assertEqual(cfg["hold_ms"], 150)

    def test_broken_toml(self):
        self.assertEqual(self.write("hand = = left"), mouse.DEFAULTS)

    def test_pointer_speed(self):
        m = Mouse.from_config(dict(mouse.DEFAULTS, pointer_speed=2.0))
        out = slide(m, 0, 0.6, 0.5, 0.8, 0.5)
        self.assertAlmostEqual(total(out, "move", 1), 0.2 * layout.WIDTH_MM * COUNTS_PER_MM * 2, delta=3)

    def test_reverse_scroll(self):
        m = Mouse.from_config(dict(mouse.DEFAULTS, natural_scroll=False))
        self.assertLess(total(slide(m, 0, 0.2, 0.3, 0.2, 0.7), "wheel", 1), 0)

    def test_tap_click_off(self):
        m = Mouse.from_config(dict(mouse.DEFAULTS, tap_click=False))
        m.touch_down(0, 0.7, 0.5, 1.0)
        m.touch_up(0, 1.1)
        self.assertEqual(m.drain(), [])

    def test_hand_change_waits_for_buttons(self):
        m = Mouse()
        m.key("F", 1)
        m.configure(dict(mouse.DEFAULTS, hand="left"))
        self.assertEqual(m.hand, "right")
        m.key("F", 0)
        m.configure(dict(mouse.DEFAULTS, hand="left"))
        self.assertEqual(m.hand, "left")


if __name__ == "__main__":
    unittest.main()
