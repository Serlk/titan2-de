import unittest

from titan_device import workspaces as W


def ws(wid, idx, focused=False, name=None, output="DSI-1"):
    return {"id": wid, "idx": idx, "name": name, "is_focused": focused, "output": output}


def win(wid, ws_id):
    return {"id": wid, "workspace_id": ws_id, "app_id": "foot"}


# стол 1 — пустой сверху, 2 — «apps», 3 — пустой снизу
SPACES = [ws(1, 1), ws(2, 2, name="apps"), ws(3, 3)]


def focus(n):
    return [dict(w, is_focused=w["id"] == n) for w in SPACES]


class TestWorkspaces(unittest.TestCase):
    def test_is_home(self):
        self.assertTrue(W.is_home(focus(1), [win(10, 2)]))
        self.assertFalse(W.is_home(focus(2), [win(10, 2)]))
        self.assertTrue(W.is_home(focus(3), [win(10, 2)]))

    def test_home_is_top_empty(self):
        self.assertEqual(W.home_workspace(focus(2), [win(10, 2)])["id"], 1)

    def test_home_other_output_ignored(self):
        spaces = [ws(1, 1, output="HDMI"), ws(2, 1, True, "apps"), ws(3, 2)]
        self.assertEqual(W.home_workspace(spaces, [win(10, 2)])["id"], 3)

    def test_nav_home(self):
        self.assertEqual(W.nav_actions("home", focus(2), [win(10, 2)]), [["focus-workspace", "1"]])
        self.assertIsNone(W.nav_actions("home", focus(1), [win(10, 2)]))

    def test_nav_next_from_home(self):
        self.assertEqual(W.nav_actions("next", focus(1), [win(10, 2)]), [["focus-workspace", "apps"]])
        self.assertIsNone(W.nav_actions("prev", focus(1), [win(10, 2)]))

    def test_nav_in_apps(self):
        self.assertEqual(W.nav_actions("next", focus(2), [win(10, 2)]), [["focus-column-right"]])
        self.assertEqual(W.nav_actions("prev", focus(2), [win(10, 2)]), [["focus-column-left"]])

    def test_apps_fallback_unnamed(self):
        spaces = [ws(1, 1, True), ws(2, 2), ws(3, 3)]
        self.assertEqual(W.apps_workspace(spaces, [win(10, 2)])["id"], 2)


if __name__ == "__main__":
    unittest.main()
