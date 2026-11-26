"""Стык titan-gestured с Field / Signal: навигация и питание — командами field-signal-ctl."""
import os
import unittest
from unittest import mock

from titan_gestured import fieldsignal


class FieldSignalTest(unittest.TestCase):
    def setUp(self):
        self.env = mock.patch.dict(os.environ, {"FIELD_SIGNAL_CONTROL": "/run/x/control.sock",
                                                "FIELD_SIGNAL_CTL": "/opt/fs/bin/field-signal-ctl",
                                                "FIELD_SIGNAL_LOCK": "/opt/fs/bin/field-signal-lock"})
        self.env.start()

    def tearDown(self):
        self.env.stop()

    def test_enabled_only_in_the_session(self):
        self.assertTrue(fieldsignal.enabled())
        with mock.patch.dict(os.environ, {"FIELD_SIGNAL_CONTROL": ""}):
            self.assertFalse(fieldsignal.enabled())

    def test_navigation_is_shell_commands(self):
        with mock.patch("subprocess.Popen") as popen:
            for action, args in (("home", ["home"]), ("next", ["next"]), ("prev", ["previous"]),
                                 ("overview", ["tasks"]), ("back", ["back"]), ("search", ["search"])):
                self.assertTrue(fieldsignal.nav(action))
                self.assertEqual(popen.call_args[0][0], ["/opt/fs/bin/field-signal-ctl", *args])
            self.assertFalse(fieldsignal.nav("dance"))

    def test_power_falls_back_when_the_shell_is_silent(self):
        with mock.patch("subprocess.run") as run:
            run.return_value.returncode = 0
            self.assertTrue(fieldsignal.ctl_sync("power", "short"))
            self.assertEqual(run.call_args[0][0], ["/opt/fs/bin/field-signal-ctl", "power", "short"])
            run.return_value.returncode = 1              # no shell on the socket
            self.assertFalse(fieldsignal.ctl_sync("power", "short"))
            run.side_effect = OSError
            self.assertFalse(fieldsignal.ctl_sync("power", "short"))

    def test_lock_and_home(self):
        self.assertEqual(fieldsignal.lock_command(), ["/opt/fs/bin/field-signal-lock", "--daemonize"])
        self.assertTrue(fieldsignal.is_shell("org.fieldsignal.Shell"))
        self.assertFalse(fieldsignal.is_shell("foot"))
        self.assertTrue(all(len(item) == 2 for item in fieldsignal.HOME_RADIAL))


if __name__ == "__main__":
    unittest.main()
