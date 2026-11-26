import os
import unittest

from titan_gestured.replay import replay_raw

TRACES = os.path.join(os.path.dirname(__file__), "traces")


class TestRecordedTraces(unittest.TestCase):
    def test_fast_typing_in_terminal_does_not_move_cursor(self):
        # запись с Titan 2: минута быстрого набора в Alacritty, курсор прыгал (8 шагов)
        gestures = replay_raw(os.path.join(TRACES, "typing-alacritty.jsonl"))
        kinds = [g.kind for g in gestures]
        self.assertEqual(kinds.count("step"), 0)
        self.assertGreater(kinds.count("key_tap"), 50)       # набор при этом весь на месте


if __name__ == "__main__":
    unittest.main()
