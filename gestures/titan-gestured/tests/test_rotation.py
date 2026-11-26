import unittest

from titan_device import layout
from titan_gestured.rotation import rotate


def mm(a, b):
    return ((b[0] - a[0]) * layout.WIDTH_MM, (b[1] - a[1]) * layout.HEIGHT_MM)


class TestRotation(unittest.TestCase):
    def test_normal_untouched(self):
        self.assertEqual(rotate(0.3, 0.7, "normal"), (0.3, 0.7))
        self.assertEqual(rotate(0.3, 0.7, "flipped"), (0.3, 0.7))

    def test_center_fixed(self):
        for t in ("90", "180", "270"):
            x, y = rotate(0.5, 0.5, t)
            self.assertAlmostEqual(x, 0.5)
            self.assertAlmostEqual(y, 0.5)

    def test_quarter_turn_keeps_millimetres(self):
        # свайп вверх на 10 мм после поворота — такой же длины, но вдоль другой оси
        a = (0.5, 0.5)
        b = (0.5, 0.5 - 10 / layout.HEIGHT_MM)
        dx, dy = mm(rotate(*a, "90"), rotate(*b, "90"))
        self.assertAlmostEqual(abs(dx), 10, places=6)
        self.assertAlmostEqual(dy, 0, places=6)

    def test_half_turn_reverses(self):
        a, b = (0.4, 0.5), (0.6, 0.5)
        dx, dy = mm(rotate(*a, "180"), rotate(*b, "180"))
        self.assertAlmostEqual(dx, -0.2 * layout.WIDTH_MM, places=6)
        self.assertAlmostEqual(dy, 0, places=6)

    def test_90_and_270_opposite(self):
        a, b = (0.5, 0.5), (0.7, 0.5)
        d90 = mm(rotate(*a, "90"), rotate(*b, "90"))
        d270 = mm(rotate(*a, "270"), rotate(*b, "270"))
        self.assertAlmostEqual(d90[1], -d270[1], places=6)


if __name__ == "__main__":
    unittest.main()
