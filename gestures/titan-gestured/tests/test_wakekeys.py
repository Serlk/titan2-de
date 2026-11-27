"""Погашенный экран будят только выбранные клавиши; остальные никуда не идут (wakekeys.py)."""
import os
import tempfile
import unittest
from unittest import mock

from evdev import ecodes as E

from titan_gestured import daemon, wakekeys


class TestConfig(unittest.TestCase):
    def test_modes(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "power.toml")
            self.assertEqual(wakekeys.load(path), "alt")          # нет файла
            for text, mode in (('screen_off_s = 30\nwake_keys = "any"\n', "any"),
                               ('wake_keys = "power"\n', "power"),
                               ('wake_keys = "dance"\n', "alt"),
                               ('wake_keys = [\n', "alt")):
                with open(path, "w") as f:
                    f.write(text)
                self.assertEqual(wakekeys.load(path), mode, text)

    def test_which_keys_wake(self):
        self.assertTrue(wakekeys.wakes("alt", E.KEY_RIGHTALT, "ALT"))
        self.assertTrue(wakekeys.wakes("alt", E.KEY_LEFTALT))
        self.assertFalse(wakekeys.wakes("alt", E.KEY_Q, "Q"))
        self.assertTrue(wakekeys.wakes("any", E.KEY_Q, "Q"))
        self.assertFalse(wakekeys.wakes("power", E.KEY_RIGHTALT, "ALT"))


class FakeLink:
    def __init__(self):
        self.sent = []

    def send(self, msg):
        self.sent.append(msg)


def dark_daemon(mode="alt"):
    """Daemon без устройств: только то, что трогают клавиши на тёмном экране."""
    d = daemon.Daemon.__new__(daemon.Daemon)
    d.titan = True
    d.screen_on = False
    d.mouse_on = False
    d.power_menu_open = False
    d.wake_mode = mode
    d.dark_swallow = set()
    d._passthrough_sent = None
    d.link = FakeLink()
    d.woke = 0

    def wake():
        d.woke += 1
        d.screen_on = True
        d._sync_passthrough()
    d.screen_wake = wake
    d.emit = mock.Mock()
    d.tap = mock.Mock()
    return d


class TestDarkKeys(unittest.TestCase):
    def setUp(self):
        self.env = mock.patch.dict(os.environ, {"FIELD_SIGNAL_CONTROL": ""})   # без оболочки
        self.env.start()

    def tearDown(self):
        self.env.stop()

    def press(self, d, code, name):
        d._key(code, 1, name)
        d._key(code, 0, name)

    def test_letters_do_nothing_alt_wakes(self):
        d = dark_daemon("alt")
        d._sync_passthrough()
        self.assertEqual(d.link.sent, [{"cmd": "passthrough", "on": True}])   # всё — сюда
        self.press(d, E.KEY_Q, "Q")
        self.assertEqual(d.woke, 0)
        d.emit.assert_not_called()
        d._key(E.KEY_RIGHTALT, 1, "ALT")
        self.assertEqual(d.woke, 1)
        # Alt ещё зажат: печать клавиатуре не возвращаем, пока его не отпустят
        self.assertEqual(d.link.sent[-1], {"cmd": "passthrough", "on": True})
        d._key(E.KEY_RIGHTALT, 0, "ALT")
        d.emit.assert_not_called()                                  # ни нажатие, ни отпускание Alt
        self.assertEqual(d.link.sent[-1], {"cmd": "passthrough", "on": False})

    def test_any_key_wakes_without_typing(self):
        d = dark_daemon("any")
        self.press(d, E.KEY_Q, "Q")
        self.assertEqual(d.woke, 1)
        d.emit.assert_not_called()
        d.tap.assert_not_called()

    def test_power_only(self):
        d = dark_daemon("power")
        self.press(d, E.KEY_RIGHTALT, "ALT")
        self.press(d, E.KEY_Q, "Q")
        self.assertEqual(d.woke, 0)
        d.emit.assert_not_called()

    def test_repeat_of_a_held_key_does_not_wake(self):
        d = dark_daemon("any")
        d._key(E.KEY_Q, 1, "Q")
        d._key(E.KEY_Q, 2, "Q")
        d._key(E.KEY_Q, 2, "Q")
        self.assertEqual(d.woke, 1)


if __name__ == "__main__":
    unittest.main()
