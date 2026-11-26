"""Громкость вниз + питание — снимок экрана (hwkeys.ScreenshotChord), как в Android."""
import sys
import types
import unittest

try:
    import evdev  # noqa: F401
except ImportError:                                    # машина разработки: ecodes хватает заглушки
    ecodes = types.SimpleNamespace(KEY_POWER=116, KEY_VOLUMEUP=115, KEY_VOLUMEDOWN=114)
    sys.modules["evdev"] = types.SimpleNamespace(ecodes=ecodes)
    sys.modules["evdev.ecodes"] = ecodes

from titan_gestured.hwkeys import ScreenshotChord


class ChordTest(unittest.TestCase):
    def test_volume_alone_steps_after_the_wait(self):
        c = ScreenshotChord()
        c.volume_down(1, 0.0)
        c.tick(0.1)
        self.assertEqual(c.drain(), [])                # ждёт питание
        c.tick(0.16)
        self.assertEqual(c.drain(), [("volume_down",)])
        c.volume_down(2, 0.5)                          # автоповтор — шаги как раньше
        self.assertEqual(c.drain(), [("volume_down",)])
        c.volume_down(0, 0.6)
        self.assertEqual(c.drain(), [])

    def test_quick_tap_still_steps(self):
        c = ScreenshotChord()
        c.volume_down(1, 0.0)
        c.volume_down(0, 0.05)                         # отпустили до срока
        self.assertEqual(c.drain(), [("volume_down",)])

    def test_volume_then_power(self):
        c = ScreenshotChord()
        c.volume_down(1, 0.0)
        self.assertTrue(c.power(1, 0.08))              # питание поглощено
        self.assertEqual(c.drain(), [("shot",)])
        c.tick(0.5)
        self.assertEqual(c.drain(), [])                # громкость не шагнула
        self.assertTrue(c.power(0, 0.6))               # и отпускание — никому
        c.volume_down(0, 0.7)
        self.assertEqual(c.drain(), [])

    def test_power_then_volume(self):
        c = ScreenshotChord()
        self.assertFalse(c.power(1, 0.0))              # пока — обычное нажатие питания
        c.volume_down(1, 0.2)
        self.assertEqual(c.drain(), [("power_cancel",), ("shot",)])
        c.volume_down(0, 0.4)
        self.assertTrue(c.power(0, 0.5))               # короткое питание не сработает
        self.assertEqual(c.drain(), [])

    def test_late_power_is_power(self):
        c = ScreenshotChord()
        c.volume_down(1, 0.0)
        c.tick(0.2)
        self.assertEqual(c.drain(), [("volume_down",)])
        self.assertFalse(c.power(1, 0.3))              # не одновременно — просто питание
        self.assertEqual(c.drain(), [])


if __name__ == "__main__":
    unittest.main()
