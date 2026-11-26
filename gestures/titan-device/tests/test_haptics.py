import os
import tempfile
import threading
import time
import unittest

from titan_device import haptics


class FakeMotor:
    def __init__(self):
        self.pulses = []
        self.done = threading.Event()

    def describe(self):
        return "fake"

    def pulse(self, ms, k):
        self.pulses.append((ms, k))
        self.done.set()
        return True


class StaticConfig:
    def __init__(self, **kw):
        self.data = dict(haptics.DEFAULTS, **kw)

    def get(self):
        return self.data


def wait_for(pred, timeout=2.0):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if pred():
            return True
        time.sleep(0.01)
    return False


class TestConfig(unittest.TestCase):
    def test_defaults_and_validation(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "haptics.toml")
            self.assertEqual(haptics.load_config(p), haptics.DEFAULTS)
            with open(p, "w") as f:
                f.write('enabled = true\nstrength = "huge"\ngestures = "no"\ncalls = false\n')
            cfg = haptics.load_config(p)
            self.assertEqual(cfg["strength"], "medium")      # неизвестная сила — по умолчанию
            self.assertIs(cfg["gestures"], True)              # не bool — по умолчанию
            self.assertIs(cfg["calls"], False)

    def test_allowed(self):
        cfg = dict(haptics.DEFAULTS, gestures=False)
        self.assertFalse(haptics.allowed("tick", cfg))
        self.assertTrue(haptics.allowed("press", cfg))
        self.assertFalse(haptics.allowed("press", dict(cfg, enabled=False)))
        self.assertFalse(haptics.allowed("nope", cfg))


class TestPlayer(unittest.TestCase):
    def test_tick_plays_with_strength(self):
        m = FakeMotor()
        p = haptics.Player(m, StaticConfig(strength="high"))
        self.assertTrue(p.buzz("tick"))
        self.assertTrue(m.done.wait(1))
        self.assertEqual(m.pulses[0], (12, 1.0))

    def test_disabled_category_and_force(self):
        m = FakeMotor()
        p = haptics.Player(m, StaticConfig(enabled=False))
        self.assertFalse(p.buzz("notify"))
        self.assertTrue(p.buzz("notify", force=True))      # кнопка «Проверить»
        self.assertTrue(wait_for(lambda: len(m.pulses) == 2))

    def test_ring_repeats_until_stop(self):
        m = FakeMotor()
        p = haptics.Player(m, StaticConfig())
        haptics.PATTERNS["ring_fast"] = [(1, 5)]
        haptics.REPEAT.add("ring_fast")
        haptics.CATEGORY["ring_fast"] = "calls"
        try:
            p.buzz("ring_fast")
            self.assertTrue(wait_for(lambda: len(m.pulses) >= 3))
            p.stop()
            time.sleep(0.05)
            n = len(m.pulses)
            time.sleep(0.1)
            self.assertEqual(len(m.pulses), n)
        finally:
            del haptics.PATTERNS["ring_fast"], haptics.CATEGORY["ring_fast"]
            haptics.REPEAT.discard("ring_fast")

    def test_no_motor(self):
        p = haptics.Player(None, StaticConfig())
        p._found = True
        self.assertFalse(p.buzz("tick"))


class TestFind(unittest.TestCase):
    def test_sysfs_leds(self):
        with tempfile.TemporaryDirectory() as root:
            d = os.path.join(root, "leds", "vibrator")
            os.makedirs(d)
            for n in ("activate", "duration", "state"):
                open(os.path.join(d, n), "w").close()
            b = haptics.find_backend(input_paths=[], sys_root=root)
            self.assertIsNotNone(b)
            self.assertTrue(b.pulse(20, 1.0))
            with open(os.path.join(d, "duration")) as f:
                self.assertEqual(f.read(), "20")
            with open(os.path.join(d, "activate")) as f:
                self.assertEqual(f.read(), "1")

    def test_timed_output(self):
        with tempfile.TemporaryDirectory() as root:
            d = os.path.join(root, "timed_output", "vibrator")
            os.makedirs(d)
            open(os.path.join(d, "enable"), "w").close()
            b = haptics.find_backend(input_paths=[], sys_root=root)
            self.assertTrue(b.pulse(30, 0.45))
            with open(os.path.join(d, "enable")) as f:
                self.assertEqual(int(f.read()), int(30 * (0.6 + 0.4 * 0.45)))

    def test_nothing(self):
        with tempfile.TemporaryDirectory() as root:
            self.assertIsNone(haptics.find_backend(input_paths=[], sys_root=root))


if __name__ == "__main__":
    unittest.main()
