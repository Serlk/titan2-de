# Где система Titan 2 нестандартна — для системной стороны

Цель: человек может взять другое окружение (Phosh, Plasma Mobile, GNOME, KDE) или вернуться к Field / Signal, и всё работает: настройки, блокировка, звонки, сон. Для этого DE должна опираться на стандартные интерфейсы. Ниже то, что сейчас нестандартно на системной стороне, и что для этого сделать. Версия от 01.12.2026. Ответы и спецификации — в `~/for-DE/`.

## Что DE уже берёт со стандартных интерфейсов

- **Блокировка:** ext-session-lock (Wayland); PIN — пароль учётной записи через PAM; вход по отпечатку — `pam_fprintd` (запись и блокировка датчика пока своими методами, см. §3).
- **Устройства и службы:** NetworkManager, BlueZ, ModemManager, GeoClue, PipeWire (камеры, звук), MPRIS, уведомления freedesktop, StatusNotifierItem, `.desktop`-файлы, polkit.
- **Прокси:** `org.gnome.system.proxy`.
- **Вид экрана блокировки:**
  - формат часов — `org.gnome.desktop.interface` `clock-format`;
  - дата и день недели — `clock-show-date`, `clock-show-weekday`;
  - уведомления на экране блокировки — `org.gnome.desktop.notifications` `show-in-lock-screen`;
  - своя картинка фона — `org.gnome.desktop.screensaver` `picture-uri`.

## Что нестандартно

### 1. Нет logind (elogind)

Без него:
- нет `loginctl lock-session` и сигнала `Session.Lock` — программы и другие DE не могут попросить заблокировать экран;
- нет питания через login1 (`Suspend`, `Reboot`, `PowerOff` с polkit) — сейчас DE перезагружает и выключает через `doas`;
- сеанс niri не «активный» для polkit — `allow_active` не работает, поэтому пришлось писать правила polkit по группе `input`;
- нет блокировок сна `Inhibit` — сейчас это своя аренда `t2-powerd` (`/run/t2-powerd.sock`, `inhibit bt-scan …`).

**Нужно:**
- поставить elogind и регистрировать сеанс niri как сеанс пользователя на seat0;
- дать `Inhibit("sleep", …)` вместо сокета `t2-powerd`, или `t2-powerd` должен уважать блокировки logind;
- после этого DE перейдёт на login1, а обходы через `doas`, правила по группе `input` и сокет аренды можно будет убрать.

### 2. Настройки в `~/.config/titan/*.toml` вместо стандартных ключей

| Сейчас (файл → ключ) | Стандарт (как в GNOME, Phosh) |
|---|---|
| `lock.toml` → `method` (блокировать ли) | `org.gnome.desktop.screensaver` → `lock-enabled` |
| `power.toml` → блокировка через N секунд | `org.gnome.desktop.screensaver` → `lock-delay` |
| `lock.toml` → `privacy` (текст уведомлений на экране блокировки) | `org.gnome.desktop.notifications.application` → `details-in-lock-screen` (у каждой программы) |
| `lock.toml` → `show_media` | стандартного ключа нет: можно оставить своим |
| `power.toml` → `screen_off_s` (гашение экрана) | `org.gnome.desktop.session` → `idle-delay` |
| `display.toml` → автояркость | `org.gnome.settings-daemon.plugins.power` → `ambient-enabled` |
| `notifications.toml` → баннеры, звук | `org.gnome.desktop.notifications` → `show-banners`, `org.gnome.desktop.sound` → `event-sounds` |
| `phone.toml` → мобильные данные | состояние профиля NetworkManager (`autoconnect`) |

**Нужно:** компоненты Titan (titan-lock, titan-settings, notifyd, powerd) читают стандартные ключи. Тогда DE пишет только их. На время перехода DE может писать и туда, и сюда — скажите, когда начинать.

### 3. Отпечаток: своя служба поверх закрытой части

Датчик работает через закрытую часть (HAL и TEE производителя, Gatekeeper), поэтому служба отпечатков остаётся своей — это данность. Ниже, как она выглядит в идеале: снаружи неотличима от fprintd, а всё закрытое спрятано внутри. Как будет по факту — решим отдельно, по возможностям закрытой части.

**Как сейчас (что DE вызывает сверх стандарта):**
- запись открывается своим методом `io.github.Serlk.Titan2.Fprint.EnrollUnlock(pin, ttl)` перед `EnrollStart` — DE сама спрашивает PIN и передаёт его службе;
- о блокировке датчика (слишком много попыток) говорит свой сигнал `io.github.Serlk.Titan2.Fprint.Lockout(kind, seconds)`;
- после того как PIN снял блокировку, драйвер датчика перезапускается на 1–2 секунды и `pam_fprintd` в это время отвечает «недоступно» — DE пережидает это сама.

Настройки GNOME и KDE ничего этого не знают: записать отпечаток они не смогут, а о блокировке датчика не скажут.

**Как в идеале:**

1. **Снаружи — только API fprintd.** Служба называется `net.reactivated.Fprint` и отвечает так же: `Manager.GetDefaultDevice`, `Device.Claim` / `Release`, `ListEnrolledFingers`, `EnrollStart` / `EnrollStop` с сигналом `EnrollStatus`, `VerifyStart` / `VerifyStop` с `VerifyStatus`, `DeleteEnrolledFinger(s2)`, свойства `num-enroll-stages`, `scan-type`, `finger-present`. Любая программа записи (GNOME Settings, KDE, `fprintd-enroll`) работает как с обычным датчиком.

2. **Доступ — через polkit, как у fprintd:**
   - `net.reactivated.fprint.device.verify` — разрешено активному сеансу без вопросов;
   - `net.reactivated.fprint.device.enroll` — `auth_self_keep`: polkit спрашивает пароль учётной записи (то есть PIN) через агент polkit того окружения, где человек сейчас.

3. **PIN для Gatekeeper берётся из того же ввода, а не из своего метода.** Стек PAM `polkit-1` (и `login`, `titan-lock`) включает модуль системы, условно `pam_titan_gatekeeper.so`. После того как `pam_unix` принял пароль, модуль сверяет тот же PIN с Gatekeeper и оставляет полученный токен (HAT) службе отпечатков на короткое время: только для этого пользователя, одноразово, на 30–60 секунд. Служба берёт его при `EnrollStart`. Если токена нет или он истёк, `EnrollStart` отвечает стандартной ошибкой `net.reactivated.Fprint.Error.PermissionDenied`, и программа снова идёт через polkit. Итог: человек вводит PIN один раз, в стандартном окне агента polkit; DE и чужие настройки PIN не видят и никуда не передают.

4. **Смена PIN тоже стандартная.** `passwd`, а также «Сменить пароль» в GNOME и KDE (через PAM `chauthtok`) проходят через модуль системы в секции `password` того же стека. Модуль переписывает PIN в Gatekeeper (старый PIN → новый). Тогда PIN учётной записи и PIN Gatekeeper не расходятся, в какой бы DE его ни сменили.

5. **Блокировка датчика — внутри стандартных ответов:**
   - во время блокировки `VerifyStart` отвечает ошибкой, а `VerifyStatus` — `verify-unknown-error` или `verify-disconnected` с понятным текстом в журнале; `pam_fprintd` тогда сразу завершается с `PAM_AUTHINFO_UNAVAIL`, и экран блокировки любой DE просто предлагает PIN;
   - снимает блокировку успешный вход по PIN через тот же модуль PAM: `pam_titan_gatekeeper` получает HAT и сбрасывает счётчик датчика;
   - перезапуск драйвера после сброса служба прячет у себя: держит `Claim` или `VerifyStart` до готовности датчика, а не отвечает «недоступно».
   Сигнал `Lockout` (с типом и временем) можно оставить как необязательное дополнение: DE Field / Signal покажет по нему «ещё 30 с», а чужие DE обойдутся без него.

6. **Хранение отпечатков** — как у fprintd: у каждого пользователя свои, `ListEnrolledFingers(username)` отвечает без доступа к закрытой части. Удаление учётной записи (`userdel`) или `DeleteEnrolledFingers2` чистит и шаблоны в TEE.

**Что DE сделает, когда служба будет такой:**
- уберёт `EnrollUnlock` и свой вопрос PIN перед записью: окно PIN покажет агент polkit DE (`src/polkitagent.h`, уже есть);
- блокировку датчика будет понимать по стандартным ответам, а `Lockout` — только если он есть;
- уберёт ожидание перезапуска драйвера в экране блокировки.

**По факту:** что из пунктов 2–5 позволит закрытая часть (можно ли получить HAT из PAM, в каком процессе живёт Gatekeeper, сбрасывается ли счётчик через HAT) — смотрим вместе. Если какой-то пункт невозможен, DE оставит свой путь только для него, а остальное перейдёт на стандартный.

### 4. Звук звонка: `org.titan2.CallAudio1` и `t2-speechd`

Спецификация пришла (`~/for-DE/BT-CALLS-for-DE.md`, 01.12). Свой сервис `org.titan2.CallAudio1` — маршруты, выключение микрофона, громкость разговора, `RouteChanged` — DE берёт как есть: по нему экран звонка получит Bluetooth, выключение микрофона и громкость разговора. Пока сервиса на шине нет, DE работает по §3.5 спецификации.

Но другие DE (Phosh, GNOME Calls, Plasma Dialer) этого интерфейса не знают. У них звук звонка идёт так:
- **callaudiod** (`org.mobian_project.CallAudio`, сессионная шина): `SelectMode(u)` (0 — обычный, 1 — звонок), `EnableSpeaker(b)`, `MuteMic(b)`, свойства `AudioMode`, `SpeakerState`, `MicState`;
- **Bluetooth и проводная гарнитура** выбираются обычным выбором звука (WirePlumber, устройство по умолчанию или профиль карты): своего метода для них у callaudiod нет.

**Как в идеале:**
1. Тот же сервис отдаёт ещё и интерфейс callaudiod: `EnableSpeaker` → `SetRoute("speaker"/"earpiece")`, `MuteMic` → `SetMicMuted`, `SelectMode` → начало и конец звонка (или ничего, если звонок виден по ModemManager). Тогда в Phosh и Plasma Mobile работают громкая связь и выключение микрофона.
2. Маршрут `bluetooth` выбирается и стандартным путём. Если человек в любом выборе звука сделал hands-free-устройство выходом по умолчанию или включил у его карты профиль `headset-head-unit*`, сервис ведёт голос туда, как по `SetRoute("bt:…")`. Тогда «звук в наушники» в чужой DE работает и в звонке.
3. В обратную сторону: при маршруте `bluetooth` выходом по умолчанию становится узел гарнитуры, при `earpiece`/`speaker` — встроенная карта. Чужие регуляторы громкости меняют то, что слышно (§3.5 спецификации описывает, что сейчас это не так).

**По факту** — как решит системная сторона. DE пишет код против `org.titan2.CallAudio1` в любом случае.

### 5. В сеансе niri не выполняется XDG autostart

Из-за этого не запускались `mpris-proxy` (название трека в машине по Bluetooth) и всё, что программы кладут в `/etc/xdg/autostart`. Сейчас DE запускает `mpris-proxy` сама.

**Нужно:** `t2-niri-session` запускает XDG autostart (например, `dex -a -e niri`, или systemd/openrc user-сервисы с генератором autostart). DE не запустит второй `mpris-proxy`, если он уже работает.

### 6. `blueman-applet` в `t2-niri-session`

Агентом Bluetooth по умолчанию теперь работает DE. Запущенный blueman спорит с ним, кто главный.

**Нужно:** убрать `blueman-applet` из сеанса. Другие DE его тоже не запускают.

## Что остаётся своим и это нормально

- GNSS `org.titan2.Gnss1` — дополнение к GeoClue: GeoClue остаётся стандартным путём.
- Клавиатура Titan (`titan-keyboard`) — это слой ввода, вне настроек DE.
- Настройки самой DE (`~/.config/FieldSignal/Prototype.conf`: оформления, панель, жесты, режим ввода PIN) — как у любой DE её собственные.
