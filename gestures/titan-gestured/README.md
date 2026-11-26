# titan-gestured

Распознаватель грамматики ввода (`recognizer.py`, без зависимостей) и демон: evdev
клавиатуры и сенсора → жесты → клавиши через uinput и действия niri через IPC.
Профили программ — `profiles.py`. Прогон трассы: `python3 -m titan_gestured.replay файл.jsonl`.
Тесты: `scripts/test` из корня репозитория.
