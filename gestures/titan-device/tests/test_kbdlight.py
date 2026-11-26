import os
import tempfile
import unittest

from titan_device import kbdlight


class TestKbdlight(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.led = os.path.join(self.tmp.name, "white:kbd_backlight")
        os.makedirs(self.led)
        self.set(70)
        os.environ["XDG_RUNTIME_DIR"] = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def set(self, v):
        with open(os.path.join(self.led, "brightness"), "w") as f:
            f.write(str(v))

    def get(self):
        with open(os.path.join(self.led, "brightness")) as f:
            return int(f.read())

    def test_off_on_restores(self):
        self.assertTrue(kbdlight.off(self.tmp.name))
        self.assertEqual(self.get(), 0)
        kbdlight.off(self.tmp.name)                 # второй раз — сохранённое не затирается
        self.assertTrue(kbdlight.on(self.tmp.name))
        self.assertEqual(self.get(), 70)

    def test_on_without_off_does_nothing(self):
        self.assertFalse(kbdlight.on(self.tmp.name))
        self.assertEqual(self.get(), 70)

    def test_no_led(self):
        self.assertFalse(kbdlight.off(os.path.join(self.tmp.name, "none")))


class Clock:
    """Таймеры и время для KeyLight без GLib: run(ms) — прошло ms."""

    def __init__(self):
        self.t = 0.0
        self.timers = {}
        self.next_id = 1

    def now(self):
        return self.t

    def after(self, ms, fn):
        i = self.next_id
        self.next_id += 1
        self.timers[i] = (self.t + ms / 1000, fn)
        return i

    def cancel(self, i):
        del self.timers[i]          # снять уже сработавший или чужой — ошибка, как у GLib

    def run(self, ms):
        end = self.t + ms / 1000
        while True:
            due = [(at, i) for i, (at, _) in self.timers.items() if at <= end]
            if not due:
                break
            at, i = min(due)
            self.t = at
            _, fn = self.timers.pop(i)
            fn()
        self.t = end


class TestKeyLight(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.led = os.path.join(self.tmp.name, "leds", "white:kbd_backlight")
        os.makedirs(self.led)
        for name, v in (("brightness", 100), ("max_brightness", 100)):
            with open(os.path.join(self.led, name), "w") as f:
                f.write(str(v))
        self.env = {k: os.environ.get(k) for k in ("XDG_CONFIG_HOME", "XDG_RUNTIME_DIR")}
        os.environ["XDG_CONFIG_HOME"] = os.path.join(self.tmp.name, "config")
        os.environ["XDG_RUNTIME_DIR"] = self.tmp.name
        self.clock = Clock()

    def tearDown(self):
        for k, v in self.env.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
        self.tmp.cleanup()

    def light(self):
        kl = kbdlight.KeyLight(self.clock.after, self.clock.cancel, root=os.path.dirname(self.led), now=self.clock.now)
        kl.start()
        return kl

    def get(self):
        with open(os.path.join(self.led, "brightness")) as f:
            return int(f.read())

    def configure(self, **kw):
        for k, v in kw.items():
            kbdlight.conf.set_key(kbdlight.CONFIG, k, v)

    def test_defaults_light_then_time_out(self):
        kl = self.light()
        self.assertEqual(self.get(), 50)                 # по умолчанию 50 %
        self.clock.run(4900)
        self.assertEqual(self.get(), 50)
        self.clock.run(200)                              # 5 с без нажатий
        self.assertEqual(self.get(), 0)
        kl.key()
        self.assertEqual(self.get(), 50)
        self.clock.run(3000)
        kl.key()                                         # тайм-аут — от последнего нажатия
        self.clock.run(4000)
        self.assertEqual(self.get(), 50)
        self.clock.run(1100)
        self.assertEqual(self.get(), 0)

    def test_screen_off_at_once_back_after_half_a_second(self):
        kl = self.light()
        kl.screen(False)
        self.assertEqual(self.get(), 0)
        kl.key()                                         # экран погашен: нажатие не зажигает
        self.assertEqual(self.get(), 0)
        kl.screen(True)
        self.clock.run(400)
        self.assertEqual(self.get(), 0)
        self.clock.run(150)
        self.assertEqual(self.get(), 50)
        self.clock.run(5000)                             # тайм-аут — от возврата
        self.assertEqual(self.get(), 0)
        kl.screen(False)
        kl.screen(True)
        kl.screen(False)                                 # погас до возврата: не загорается
        self.clock.run(1000)
        self.assertEqual(self.get(), 0)

    def test_never_and_with_the_screen(self):
        self.configure(timeout=0)
        kl = self.light()
        self.assertEqual(self.get(), 0)
        kl.key()
        self.assertEqual(self.get(), 0)
        self.configure(timeout=-1)
        kl.reload()                                      # «как экран»: горит, пока экран включён
        self.assertEqual(self.get(), 50)
        self.clock.run(600000)
        self.assertEqual(self.get(), 50)
        kl.screen(False)
        self.assertEqual(self.get(), 0)

    def test_minimum_and_bad_values(self):
        self.configure(level=3, timeout=7, auto="yes")
        self.assertEqual(kbdlight.settings(), {**kbdlight.DEFAULTS, "level": 8})
        self.light()
        self.assertEqual(self.get(), 8)

    def test_scaled_to_max_brightness(self):
        with open(os.path.join(self.led, "max_brightness"), "w") as f:
            f.write("255")
        self.light()
        self.assertEqual(self.get(), 128)

    def test_auto_follows_light_smoothly(self):
        self.configure(auto=True)
        kl = self.light()
        self.assertEqual(kbdlight.auto_level(0), 8)
        self.assertEqual(kbdlight.auto_level(500), 50)
        self.assertEqual(kbdlight.auto_level(5000), 100)
        kl.lux(0)
        self.assertEqual(self.get(), 8)                  # темно — самый тусклый
        self.clock.run(2000)
        kl.key()
        self.clock.t += 2
        kl.lux(500)
        self.assertEqual(self.get(), 50)
        self.clock.t += 0.2
        kl.lux(530)                                      # +3 % — меньше шага: не дрожит
        self.assertEqual(self.get(), 50)
        self.clock.t += 0.2
        kl.lux(1100)                                     # сглаживание: среднее за 1,5 с
        self.assertEqual(self.get(), round((500 + 530 + 1100) / 3 / 10))
        self.clock.t += 2
        kl.lux(1100)                                     # старые показания вышли из окна
        self.assertEqual(self.get(), 100)

    def test_swipe_counts_only_when_long(self):
        kl = self.light()
        self.clock.run(6000)
        kl.swipe(700, 1440)
        self.assertEqual(self.get(), 0)
        kl.swipe(-900, 1440)
        self.assertEqual(self.get(), 50)
        self.configure(swipe=False)
        kl.reload()
        self.clock.run(6000)
        kl.swipe(1200, 1440)
        self.assertEqual(self.get(), 0)

    def test_toggle_keeps_the_last_timeout(self):
        self.configure(timeout=10)
        kl = self.light()
        self.assertFalse(kl.toggle())
        self.assertEqual(self.get(), 0)
        self.assertEqual(kbdlight.settings()["timeout"], 0)
        self.assertTrue(kl.toggle())
        self.assertEqual(kbdlight.settings()["timeout"], 10)
        self.assertEqual(self.get(), 50)

    def test_writes_only_changes(self):
        kl = self.light()
        os.chmod(os.path.join(self.led, "brightness"), 0o444)
        kl.key()                                         # то же значение — в узел не пишет
        self.assertEqual(self.get(), 50)

    def test_no_led(self):
        kl = kbdlight.KeyLight(self.clock.after, self.clock.cancel, root=os.path.join(self.tmp.name, "none"))
        self.assertFalse(kl.available)
        kl.start()
        kl.key()


if __name__ == "__main__":
    unittest.main()
