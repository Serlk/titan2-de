import os
import tempfile
import unittest

from titan_device import panel


class TestPanel(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.run_dir = os.path.join(self.tmp.name, "run")
        os.makedirs(self.run_dir)
        os.environ["XDG_RUNTIME_DIR"] = self.run_dir
        self.sys = os.path.join(self.tmp.name, "drm")
        self.conn("card0-Writeback-1", "disconnected", "Off")
        self.conn("card0-DSI-1", "connected", "On")

    def tearDown(self):
        self.tmp.cleanup()

    def conn(self, name, status, dpms):
        d = os.path.join(self.sys, name)
        os.makedirs(d, exist_ok=True)
        for k, v in (("status", status), ("dpms", dpms)):
            with open(os.path.join(d, k), "w") as f:
                f.write(v + "\n")

    def test_state_connected_only(self):
        self.assertTrue(panel.state(self.sys))
        self.conn("card0-DSI-1", "connected", "Off")
        self.assertFalse(panel.state(self.sys))
        self.assertIsNone(panel.state(os.path.join(self.tmp.name, "none")))

    def test_on_trusted_after_off(self):
        w = panel.Watch(self.sys)
        self.assertIsNone(w.state())                 # «On» без «Off» — не верим
        self.conn("card0-DSI-1", "connected", "Off")
        self.assertFalse(w.state())
        self.conn("card0-DSI-1", "connected", "On")
        self.assertTrue(w.state())
        self.assertTrue(panel.Watch(self.sys).state())   # отметка общая для процессов


if __name__ == "__main__":
    unittest.main()
