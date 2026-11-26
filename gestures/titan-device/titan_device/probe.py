"""Зонд устройств ввода Titan 2: что за устройства и какие события они дают.

Нужен только python3 и py3-evdev, запускать на устройстве от пользователя
с доступом к /dev/input (группа input) или от root:

    python3 probe.py list
    python3 probe.py record titan-probe.jsonl

record пишет сырые события всех устройств, пока не нажмёшь Ctrl+C.
Файл — по строке JSON на событие: время, устройство, тип, код, значение.
"""

import json
import select
import sys
import time

import evdev
from evdev import ecodes as E

STEPS = [
    "Клавиатура: нажми по очереди ⇧ sym ◁ □ (пятая клавиша) alt, потом все буквы рядами, ⌫ ↵ пробел.",
    "Удержание: подержи ◁ и □ по 2 секунды.",
    "Сенсор: проведи пальцем, не нажимая, по каждому ряду слева направо — сверху вниз, все 4 ряда.",
    "Сенсор: коснись по очереди четырёх углов клавиатуры и задержись в каждом на секунду.",
    "Сенсор при нажатии: нажми W и, не отпуская, веди палец вправо; то же с V вверх.",
    "Сенсор: нарисуй пальцем круг по центру клавиатуры, два оборота.",
    "Если умеет мультитач: проведи двумя пальцами вместе слева направо.",
    "Тачскрин: проведи пальцем по экрану сверху вниз и тапни в каждый угол.",
    "Боковые кнопки: питание, громкость, остальные — по разу.",
]


def code_name(etype, code):
    names = E.bytype.get(etype, {}).get(code, code)
    return names[0] if isinstance(names, (list, tuple)) else names


def describe(dev):
    caps = dev.capabilities(absinfo=True)
    out = {"path": dev.path, "name": dev.name, "phys": dev.phys,
           "id": {"bus": dev.info.bustype, "vendor": dev.info.vendor, "product": dev.info.product}}
    keys = caps.get(E.EV_KEY, [])
    out["keys"] = [code_name(E.EV_KEY, k) for k in keys][:200]
    out["key_count"] = len(keys)
    out["abs"] = {}
    for code, info in caps.get(E.EV_ABS, []):
        out["abs"][code_name(E.EV_ABS, code)] = {"min": info.min, "max": info.max, "res": info.resolution,
                                                 "fuzz": info.fuzz}
    out["rel"] = [code_name(E.EV_REL, c) for c in caps.get(E.EV_REL, [])]
    out["ff"] = [code_name(E.EV_FF, c) for c in caps.get(E.EV_FF, [])]
    out["props"] = [str(p) for p in dev.input_props(verbose=True)]
    return out


def devices():
    out = []
    for path in evdev.list_devices():
        try:
            out.append(evdev.InputDevice(path))
        except OSError as e:
            print(f"{path}: нет доступа ({e})", file=sys.stderr)
    return out


def cmd_list():
    devs = devices()
    if not devs:
        sys.exit("устройств нет или нет доступа к /dev/input")
    for d in devs:
        info = describe(d)
        mt = "мультитач" if "ABS_MT_SLOT" in info["abs"] else ""
        abs_axes = ", ".join(f"{k}[{v['min']}..{v['max']}]" for k, v in info["abs"].items()
                             if k in ("ABS_X", "ABS_Y", "ABS_MT_POSITION_X", "ABS_MT_POSITION_Y", "ABS_MT_SLOT"))
        print(f"{d.path}  {d.name!r}  клавиш: {info['key_count']}  {abs_axes}  {mt}  "
              f"{'вибро: ' + ','.join(info['ff']) if info['ff'] else ''}")
    print(json.dumps([describe(d) for d in devs], ensure_ascii=False))


def cmd_record(path):
    devs = devices()
    by_fd = {d.fd: d for d in devs}
    t0 = time.monotonic()
    with open(path, "w") as f:
        f.write(json.dumps({"devices": [describe(d) for d in devs]}, ensure_ascii=False) + "\n")
        print("Запись. Делай по шагам, между шагами — пауза пару секунд. Ctrl+C — закончить.\n")
        for i, s in enumerate(STEPS, 1):
            print(f"  {i}. {s}")
        print()
        n = 0
        try:
            while True:
                r, _, _ = select.select(list(by_fd), [], [], 1.0)
                for fd in r:
                    d = by_fd[fd]
                    try:
                        events = list(d.read())
                    except (BlockingIOError, OSError):
                        continue
                    for ev in events:
                        if ev.type == E.EV_SYN and ev.code != E.SYN_REPORT:
                            continue
                        f.write(json.dumps({"t": round(time.monotonic() - t0, 4), "dev": d.name, "type": ev.type,
                                            "code": code_name(ev.type, ev.code), "value": ev.value},
                                           ensure_ascii=False) + "\n")
                        n += 1
                print(f"\r  событий: {n}", end="", flush=True)
        except KeyboardInterrupt:
            print(f"\nсохранено: {path} ({n} событий)")


def main():
    if len(sys.argv) >= 2 and sys.argv[1] == "list":
        cmd_list()
    elif len(sys.argv) >= 3 and sys.argv[1] == "record":
        cmd_record(sys.argv[2])
    else:
        print(__doc__)
        sys.exit(1)


if __name__ == "__main__":
    main()
