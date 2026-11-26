"""Прогон записанной трассы через распознаватель.

    python3 -m titan_gestured.replay traces/trace-....jsonl [--text]

Трасса — JSONL сырых событий: {"t": сек, "e": "touch_down", "x":..,"y":..}
и т.д. Удобно для подбора порогов: поменял константу в recognizer.py,
прогнал те же трассы, сравнил вывод.
"""

import json
import sys

from .recognizer import Recognizer


def feed(r, ev):
    e, t = ev["e"], ev["t"]
    if e == "touch_down":
        r.touch_down(ev["x"], ev["y"], t)
    elif e == "touch_move":
        r.touch_move(ev["x"], ev["y"], t)
    elif e == "touch_up":
        r.touch_up(t)
    elif e == "key_down":
        r.key_down(ev["key"], t)
    elif e == "key_up":
        r.key_up(ev["key"], t)
    elif e == "text_mode":
        r.set_text_mode(ev["on"])


def replay(path, text_mode=False):
    r = Recognizer()
    r.set_text_mode(text_mode)
    out = []
    last_t = None
    with open(path) as f:
        for line in f:
            ev = json.loads(line)
            t = ev["t"]
            if last_t is not None:
                # таймеры удержания: тики каждые 10 мс между событиями
                tt = last_t + 0.01
                while tt < t:
                    r.tick(tt)
                    tt += 0.01
            feed(r, ev)
            r.tick(t)
            last_t = t
            out += [(t, g) for g in r.drain()]
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if not args:
        print(__doc__)
        sys.exit(1)
    for t, g in replay(args[0], "--text" in sys.argv):
        if g.kind not in ("hover", "pan", "drag_vec"):
            print(f"{t:8.3f}  {g}")


if __name__ == "__main__":
    main()


def replay_raw(path, recognizer=None):
    """Сырая запись с телефона (trace-*.jsonl, titan-gestured по SIGUSR1) → распознанные жесты.

    Сенсор — по ABS_X/ABS_Y и BTN_TOUCH, клавиши — как их видел gestured; текстовый режим —
    из начала записи. Возвращает список Gesture.
    """
    ev = [json.loads(line) for line in open(path)]
    st = ev[0]
    rx, ry = st["rx"], st["ry"]
    r = recognizer or Recognizer()
    r.set_text_mode(st.get("text", False))
    x = y = None
    touching = moved = False
    out = []
    for e in ev:
        t = e["t"]
        if e["e"] == "key" and e.get("key") and e.get("v") in (0, 1):
            (r.key_down if e["v"] == 1 else r.key_up)(e["key"], t)
        elif e["e"] == "pad":
            ty, c, v = e["ty"], e["c"], e["v"]
            if ty == 3 and c == 0:
                x, moved = (v - rx[0]) / (rx[1] - rx[0]), True
            elif ty == 3 and c == 1:
                y, moved = (v - ry[0]) / (ry[1] - ry[0]), True
            elif ty == 1 and c == 330:
                if v and not touching and x is not None:
                    touching = True
                    r.touch_down(x, y, t)
                elif not v and touching:
                    touching = False
                    r.touch_up(t)
            elif ty == 0 and touching and moved:
                moved = False
                r.touch_move(min(0.999, max(0.0, x)), min(0.999, max(0.0, y)), t)
        r.tick(t)
        out += r.drain()
    return out
