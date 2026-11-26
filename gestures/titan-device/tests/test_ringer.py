import os
import tempfile
import unittest

from titan_device import ringer


class TestRinger(unittest.TestCase):
    def test_down_to_vibrate_then_silent(self):
        v, m = 10, "sound"
        v, m = ringer.volume_step(v, m, up=False)
        self.assertEqual((v, m), (5, "sound"))
        v, m = ringer.volume_step(v, m, up=False)
        self.assertEqual((v, m), (0, "vibrate"))
        v, m = ringer.volume_step(v, m, up=False)
        self.assertEqual((v, m), (0, "silent"))
        self.assertEqual(ringer.volume_step(v, m, up=False), (0, "silent"))

    def test_up_back(self):
        self.assertEqual(ringer.volume_step(0, "silent", up=True), (0, "vibrate"))
        self.assertEqual(ringer.volume_step(0, "vibrate", up=True), (ringer.STEP, "sound"))
        self.assertEqual(ringer.volume_step(98, "sound", up=True), (100, "sound"))

    def test_cycle(self):
        self.assertEqual([ringer.cycle(m) for m in ringer.MODES], ["vibrate", "silent", "sound"])

    def test_file_keeps_other_keys(self):
        with tempfile.TemporaryDirectory() as d:
            os.environ["XDG_CONFIG_HOME"] = d
            os.makedirs(os.path.join(d, "titan"))
            with open(os.path.join(d, "titan", "notifications.toml"), "w") as f:
                f.write("dnd = true\n")
            self.assertEqual(ringer.get(), "sound")
            ringer.set("vibrate")
            self.assertEqual(ringer.get(), "vibrate")
            from titan_device import conf
            self.assertIs(conf.get("notifications", "dnd"), True)


if __name__ == "__main__":
    unittest.main()
