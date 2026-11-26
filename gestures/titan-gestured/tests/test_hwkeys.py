import os
import unittest

from evdev import ecodes as E

from titan_gestured import hwkeys


class TestPowerKey(unittest.TestCase):
    def test_short(self):
        p = hwkeys.PowerKey()
        p.press(1.0)
        self.assertIsNone(p.tick(1.2))
        self.assertEqual(p.release(1.3), "short")

    def test_long_fires_while_held_once(self):
        p = hwkeys.PowerKey()
        p.press(1.0)
        self.assertEqual(p.tick(1.0 + hwkeys.LONG_S), "long")
        self.assertIsNone(p.tick(2.5))
        self.assertIsNone(p.release(3.0))          # меню уже открыто — отпускание ничего не делает

    def test_release_without_press(self):
        self.assertIsNone(hwkeys.PowerKey().release(1.0))


class TestDevice(unittest.TestCase):
    def test_gpio_only(self):
        caps = {E.EV_KEY: [E.KEY_POWER, E.KEY_VOLUMEUP]}
        self.assertTrue(hwkeys.is_hwkeys("gpio-keys", caps))
        self.assertTrue(hwkeys.is_hwkeys("soc:gpio_keys", caps))
        self.assertTrue(hwkeys.is_hwkeys("mtk-pmic-keys", {E.EV_KEY: [E.KEY_POWER, 249]}))
        # клавиатура и кнопка питания ноутбука — не трогаем
        self.assertFalse(hwkeys.is_hwkeys("AT Translated Set 2 keyboard", caps))
        self.assertFalse(hwkeys.is_hwkeys("Power Button", caps))
        self.assertFalse(hwkeys.is_hwkeys("gpio-keys", {E.EV_KEY: [E.KEY_A]}))

    def test_dry_on_bench(self):
        old = os.environ.get("TITAN_NESTED")
        os.environ["TITAN_NESTED"] = "1"
        try:
            self.assertTrue(hwkeys.dry())
        finally:
            if old is None:
                del os.environ["TITAN_NESTED"]
            else:
                os.environ["TITAN_NESTED"] = old

    def test_commands(self):
        self.assertEqual(hwkeys.system_command("poweroff"), ["doas", "-n", "/sbin/poweroff"])  # путь — как в правиле doas
        self.assertIsNone(hwkeys.system_command("format"))


if __name__ == "__main__":
    unittest.main()
