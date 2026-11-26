import os
import tempfile
import unittest

from titan_device import buttons


class TestPress(unittest.TestCase):
    def test_short_immediate_without_double(self):
        p = buttons.Press()
        p.press(0.0)
        self.assertEqual(p.release(0.1), "short")

    def test_long_fires_while_held(self):
        p = buttons.Press()
        p.press(0.0)
        self.assertIsNone(p.tick(0.3))
        self.assertEqual(p.tick(0.61), "long")
        self.assertIsNone(p.release(1.0))

    def test_double(self):
        p = buttons.Press()
        p.double_enabled = True
        p.press(0.0)
        self.assertIsNone(p.release(0.1))
        self.assertEqual(p.press(0.25), "double")
        self.assertIsNone(p.release(0.3))
        self.assertIsNone(p.tick(1.0))

    def test_short_after_double_window(self):
        p = buttons.Press()
        p.double_enabled = True
        p.press(0.0)
        p.release(0.1)
        self.assertIsNone(p.tick(0.3))
        self.assertEqual(p.tick(0.41), "short")


class TestConfig(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        os.environ["XDG_CONFIG_HOME"] = self.tmp.name
        os.makedirs(os.path.join(self.tmp.name, "titan"))

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, text):
        with open(os.path.join(self.tmp.name, "titan", "buttons.toml"), "w") as f:
            f.write(text)

    def test_defaults(self):
        cfg = buttons.load()
        self.assertEqual(cfg["upper"]["short"], "search")
        self.assertEqual(buttons.button_for(249, cfg), "upper")
        self.assertEqual(buttons.button_for(250, cfg), "lower")

    def test_values_and_validation(self):
        self.write('[upper]\nshort = "command"\nshort_command = "~/x.sh"\nlong = "bogus"\n'
                   '[codes]\nupper = 300\n')
        cfg = buttons.load()
        self.assertEqual((cfg["upper"]["short"], cfg["upper"]["short_command"]), ("command", "~/x.sh"))
        self.assertEqual(cfg["upper"]["long"], "mouse")               # неизвестное — по умолчанию
        self.assertEqual(buttons.button_for(300, cfg), "upper")


if __name__ == "__main__":
    unittest.main()
