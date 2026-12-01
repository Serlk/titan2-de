# Phone session (Titan 2)

On the phone Field / Signal runs in the user's own niri session (`t2-niri`), next to the
shell that was there; `field-signal-switch` chooses between them.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/opt/field-signal
cmake --build build && ctest --test-dir build && cmake --install build
install -m 0644 /opt/field-signal/share/field-signal/pam.d/field-signal-lock /etc/pam.d/   # password protection
/opt/field-signal/bin/field-signal-switch field-signal    # restarts the session; `previous` returns
/opt/field-signal/bin/field-signal-switch status
```

Extra build dependencies on Alpine: `gtk+3.0-dev gtk-layer-shell-dev` (panel),
`gtk4.0-dev gtk4-layer-shell-dev openssl-dev linux-pam-dev` (lock screen; without them the lock
is not built and Settings fall back to swaylock).

## What runs

`share/field-signal/device.kdl` is included at the end of `~/.config/niri/config.kdl` in place of
the other shell's include (that line is kept, commented out; the original file is saved as
`config.kdl.before-field-signal`). It sets the 1440 × 1440 panel to scale 2 (the 720 design grid),
binds the Titan keys and starts `libexec/field-signal/device-session`, which:

1. locks the screen (`field-signal-lock`), as the phone always did at session start;
2. runs the shell, its panel and the keyboard engine, restarting any of them that exits
   (pause 1 … 30 s). Logs: `$XDG_RUNTIME_DIR/field-signal/*.log`.

| Key | Action |
| --- | --- |
| ◁ (KEY_BACK) | in an application: back inside it (titan-gestured sends the program's back key: Esc, Alt+←; without titan-gestured, back to the shell); in the shell: Escape (dialog, section, search, conversation); hides the call screen |
| □ (KEY_APPSELECT) | press: the recents (again: back to the program); hold: home |
| Power, press | lock and switch the screen off |
| Power, hold (0.5 s) | power menu: lock, screen off, restart, power off (3 s countdown, cancel) |
| Edge swipe | from a side: back; from the bottom: home; up and hold: the recents; along the bottom: the quick switch (Settings → Gestures & shade) |

The bottom edge strip keeps to the screen's edge (exclusive zone -1: it never rides up onto a program's
buttons above another bottom surface). While titan-keyboard's bar of suggestions is up (`kbd.bar` on
titan-shell.sock, `keyboardBar` in the panel's state), the strip is hidden: the bar's items stay whole and
in place, and a swipe up that starts on the bar goes home (up and hold: tasks) through `field-signal-ctl`.

The keyboard backlight follows docs/KEYBOARD-BACKLIGHT-spec.md, as on Android:
- **The writer.** Its only writer is titan-gestured (`titan_device.kbdlight.KeyLight`), which sees every key (through titan-keyboard) and the touchpad.
- **When it lights.** Any key, or a long horizontal swipe on the keys, lights it at the chosen level. The default level is 50 %; the lowest "on" is 8 %, and the automatic mode sets it to lux / 10, smoothed over 1.5 s with a 5 % step.
- **When it goes dark.** After the timeout (default 5 s; "always off" and "with the screen" are options), and at once when the screen goes off. It comes back 500 ms after the screen turns on.
- **Settings.** They live in `~/.config/titan/kbdlight.toml` (level, auto, timeout, swipe, last_timeout). Settings → Keyboard → Key light, the shade's tile and the side key all edit this file.
- **Messages from the shell.** Over titan-shell.sock the shell sends `{"event": "screen", "on": …}` (also to a client that just connected), `{"event": "kbdlight"}` after an edit, and `{"event": "light", "lux": …}` while the automatic mode is on. The lux comes from the screen's own ClaimLight, one per session.
- **Fallback.** titan-gestured also reloads the file once a second and still watches DRM for the screen state.

The application list follows the system (src/appwatch.cpp): the XDG `applications` directories (with
subdirectories and Flatpak's exports) are watched, and an installed or removed program or a new
shortcut reloads the list in the background — no restart, no "loading" flash.

`field-signal-ctl power` tells a hold from a press by the key state (EVIOCGKEY, read-only, no grab):
niri bindings only see the press. Restart and power off use `doas -n /sbin/reboot|poweroff`
(the phone has no logind; the doas rules allow the wheel group exactly these).

## Desktop services and other devices

`device-session` starts what ordinary applications expect, each only when it is installed and
not already running:

- **a keyring** (Secret Service): `gnome-keyring-daemon --components=secrets`;
- **an authentication agent**: the shell's own dialog (built with polkit-qt6; a
  `libexec/field-signal/polkit-agent-builtin` marker tells the script). Otherwise, or when the
  session cannot be registered, the system's agent: polkit-gnome, polkit-kde, lxqt or mate;
- **portals**: `XDG_CURRENT_DESKTOP=FieldSignal:niri` and `share/xdg-desktop-portal/fieldsignal-portals.conf`.
  GTK provides dialogs and settings, the GNOME backend screen capture, gnome-keyring secrets;
- **an on-screen keyboard** (squeekboard or wvkbd), only when there is no keyboard engine and
  no physical keyboard. `field-signal-ctl has-keyboard` decides from the input devices and the
  device profile. On the Titan 2 it never starts;
- **the screen reader** (Orca), when Settings → Accessibility switched it on.

The panel hosts the **system tray** (StatusNotifierItem), and is its watcher when nobody else
is. A tap activates an item; holding it shows the item's menu (dbusmenu) in the shell.

**Device profiles** (`devices/*.json`, also `$XDG_DATA_DIRS/field-signal/devices`) hold what
is specific to a device: its keys (◁ □, the deck button), whether it has a physical keyboard
and the Titan PIN letters, and the square display. A profile is matched by the model name;
`FIELD_SIGNAL_DEVICE` forces one, and `field-signal-ctl device` prints the detected one. The
welcome guide shows the keys and gestures of the profile. A device that is not square starts
with the automatic design grid. A second screen (USB-C, a dock) takes a window from the task
menu, "Move to the other screen".

## Shade and motion

A swipe down on the panel (or the bell) drops the **shade**: a layer-shell overlay window of the
shell itself (KDE's LayerShellQt; without it the bell opens the notifications page). As on
Android it has two stages:

- first pull: time, date, network and battery; a row of six quick tiles (icons); what is
  playing (MPRIS); the notifications;
- expanded (pull the shade further down, or the chevron): every tile with labels and state.

Tiles: Wi-Fi, Bluetooth, mobile data, airplane (all radios), do not disturb, ringer mode
(sound → vibrate → silent), torch (the LED class through logind's SetBrightness), rotation
(auto, from iio-sensor-proxy's accelerometer, or locked), hotspot (the profile made in
Settings → Network), location (GeoClue2: the weather and the sunset follow the phone), power
saver (power-profiles-daemon), screen recording (wf-recorder, into Videos), mode, night,
automatic brightness, keyboard light, screenshot, lock, power menu, Settings.
Under the tiles there are brightness and volume strips, drawn like the volume keys' readout.
They are set with a tap or a drag, and each one is switched off on its own: in the shade while
editing the tiles, or in Settings → Gestures & shade. The edge swipes are switched in the same
section.
Notifications group by application. A message can be answered in place (inline reply), and
the history survives a restart of the shell. Tap toggles. Editing as on Android: hold any tile (or the pencil) — − / + take tiles
out and put them back, dragging a tile onto another moves it there, "Done" ends it (the set is
kept in the shell settings). Notifications: tap runs the default action (or unfolds the body
and buttons), swipe sideways dismisses, "Clear history" clears them.

Brightness is automatic and volume is on the keys; the sliders are there for those who reach for
them first and can be switched off.

It follows the finger. Swipe down unfolds it (on a long notification list: pull down from the
top of the list). Swipe up: on the expanded shade (a fixed panel with the two latest
notifications) a short swipe folds it, a long one puts it away; on the folded shade a long
list scrolls first, and pulling past its end puts the shade away. A swipe up or a tap on the dimmed area below, and ◁, close it too.

Transitions are signal acquisition rather than fades (shaders/glitch.frag): a hot scan beam
sweeps down and the picture resolves behind it through an ordered dither while torn bands,
split RGB, accent blocks and scanlines settle. Pages, home channels, search results and popups
come in that way. The shade drops in under the beam, its tiles lock in one after another,
labels and the clock decode out of noise, meters fill segment by segment, a runner travels its
bottom edge; it closes like a CRT switching off (collapse to a hot line, then a point) or, when
swiped, tears away. Behind it the screen is dimmed with scanlines and a rolling band
(shaders/veil.frag). Shaders stay within GLSL ES 1.00 (the phone renders through GLES 2).
Appearance → motion off makes all of it instant.

## Modes (intensity)

Appearance → Mode, or the shade tiles "Mode" (cycles) and "Night ops":

- **Calm** — no glitches: transitions fade, labels do not decode, the shade slides away; a
  softer accent and line, the texture at a third. For every day.
- **Standard** — an effects budget: the full tear is for events (the shade, the HUD of keys and
  gestures, a call, the power menu); pages, channels and popups get the beam with a faint tear.
- **Overdrive** — every effect, harder.
- **Night ops** — dim red on black (its own palette, exported to the panel, lock screen and
  GTK apps like any other), quiet transitions, the texture barely there, do not disturb on;
  leaving it gives do not disturb back as it was.

Motion off in Appearance still makes everything instant, whatever the mode.

## The command line (home search)

Typing on home searches the programs — and reads the text as a command (src/commands.cpp): the
actions come first in the results, marked with an accent bar; ↵ or a tap runs one.

| Typed | Does |
|---|---|
| `2+2*3`, `200+15%`, `15% от 2400` | a calculator; ↵ copies the result |
| `таймер 5м`, `timer 1:30`, `t 10` | starts the timer (Clock) |
| `будильник 7:30`, `alarm 730`, `разбуди в 6.15` | a one-time alarm |
| `wifi off`, `блютуз`, `данные вкл` | radios (the name alone switches) |
| `полёт`, `не беспокоить`, `вибро`, `без звука` | airplane, do not disturb, the ringer |
| `calm`, `overdrive`, `night ops` | the mode |
| `lock`, `скриншот` | lock, a screenshot |
| `позвонить мама`, `call +7…` | a call (each number of the matching contacts) |
| `смс саша привет` | the conversation, the text in the reply line |
| `настройки яркость` | Settings, searched |

Settings have their own search too: typing on the sections list finds single settings
(автояркость, PIN, night ops, часовой пояс …); ↵ opens the first.

## Clock: alarms, timer, stopwatch

The Clock page (in the programs, the search, or a tap on the next alarm on home): alarms (N or
"+" adds one; the time is typed — 730, 7:30; days, a label, vibration), a countdown timer
(presets or typed: 5, 1:30, 1:05:00) and a stopwatch with laps.

Alarms are Titan's: `~/.config/titan/alarms.toml` (settings and `[[alarm]]` entries, the same
format both ways) and the service state in `$XDG_STATE_HOME/titan/alarms.json`. The shell rings
them (src/clock.cpp): the screen on and held (no dimming or idle lock while it rings), a rising
tone (`pw-play`, ramp_s; the output raised to min_volume and given back), the motor, the alarm
screen over any app; locked, the lock screen shows the card with SNOOZE / DISMISS. The power and
volume keys snooze it (titan-gestured reads `$XDG_RUNTIME_DIR/titan-alarm-ringing` and calls
`field-signal-ctl alarm snooze`). Unanswered for ring_min minutes it goes quiet and leaves a
"missed alarm" notification; a one-time alarm switches itself off after ringing. An alarm missed
while the shell was down rings late if within late_min. `field-signal-ctl alarm test` rings now.

The phone does not suspend yet (s2idle exists, nothing enters it), so a timer in the shell is
enough. Waking from suspend will need the RTC owner (t2-powerd, `alarm set titan-clock EPOCH`)
once sleep is enabled; the next alarm is in `$XDG_RUNTIME_DIR/titan-alarm-next` for it.

## A ringing call

The power key or a volume key while a call rings silences it (ringtone and vibration); the call
keeps ringing on the screen. The shell marks `$XDG_RUNTIME_DIR/titan-ringing` while it rings, as
Titan's phone service did, and titan-gestured silences it with `field-signal-ctl call silence`.

## Volume, brightness, signal

- Volume keys (XF86AudioRaiseVolume/LowerVolume in device.kdl, also on the lock screen):
  `field-signal-ctl volume up|down` → the default output ±5 % (wpctl, at most 100 %), shown in
  a strip under the panel (Osd.qml: a layer-shell overlay that takes no input). If the shell
  is down, plain wpctl.
- Automatic brightness (src/autolight.cpp, a port of Titan's autolight.py, same
  `display.toml` keys `auto_brightness` and `auto_brightness_offset`): iio-sensor-proxy's light
  level → a curve over log(lux) plus the user's offset; hysteresis (+10 % held 1 s, −20 % held
  4 s) and a smooth ramp written straight to sysfs. The sensor is released while the screen is
  off or dimmed. Only the slider moved by a person (Settings → Display, the shade) shifts the
  curve, within ±25 %; a change from anywhere else (the dimming, the lock) is taken as it is and
  ramped back, and an offset stuck at its limit is reset to 0 (docs/AUTOBRIGHTNESS-for-DE.md). Switch:
  the shade tile or Settings → Display.
- Signal of both SIMs in the panel: `1▂▄▆█4G⇅ 2▂▄R4G`. Since 16.11.2026 the mtk-ccci plugin
  shows each SIM as its own ModemManager modem, so each indicator is that modem's own
  `SignalQuality` and technology: grey when not recent or its radio is off, R in roaming,
  PIN / ✕ / SOS / … for locked, no SIM, emergency only, searching; ⇅ only beside SIM 1 while its
  NetworkManager data connection is up (⇅! — wanted but not connected for 30 s); ✈ airplane mode.

## The recents and the quick switch

The recents (up and hold from the bottom edge, F2, two fingers up on the keys) are a grid of
cards, two across, the most recently used first: windows, and the shell's sections once opened
(none are there from the start). A card shows the program's last view — captured (screencopy,
kept at 720 px, eight at most) when it is left for the shell or by the quick switch — or what a
section holds. Tap opens, a swipe sideways closes (a window may refuse: a save dialog, the card
comes back), hold opens the menu, "Close all" below. Keys: arrows, ↵, Delete / D, ☰.

Android programs (Android Translation Layer) have no title bar of their own: ◁ and the side edge
swipe reach them as Esc, which ATL turns into Android Back when the program does not take it
itself; hold ◁ (titan-gestured) or the card's swipe closes them. An ATL dialog is a window of its own
(app_id `android-translation-layer`, the program's pid): it is part of the program's card, not a
card of its own. KEY_BACK is not sent: niri's ◁ bind would take it back to the shell.

□ is told apart by niri's key repeat: a bind gets no release, so the press acts at once (the
recents), and repeats close together after the repeat delay (600 ms) are a hold (home).

The quick switch is Alt+Tab: along the bottom edge to the right, two fingers to the right on the
keys, or Ctrl+Tab, goes to the program used before; another step within 1.4 s goes further back,
to the left comes back toward the newest. The order holds still while switching (the OSD shows it
as a row, the one switched to lit); when the steps stop, the program chosen becomes the most
recent. The ends hold: there is no wrapping round.

## Programs: one window or many

As on Android, a tap on a program that already has a window brings that window back (the most
recently used one) instead of starting it again: a single-instance program asked a second time over
D-Bus could not raise its own window on Wayland without an activation token, and nothing happened.
Terminals (`Categories=TerminalEmulator`) open a new window on every tap; `SingleMainWindow=true`
keeps a program to one. Holding a program in **Programs** or in the search opens its menu: back to
the window / open, a new window (once), **Many windows** (the per-program choice, kept in the
shell's settings as `windows/<desktop-id>`), close the window(s). After a launch, if the shell is
still in front, it raises the program's new window itself (1.5 s), or its old one (4 s).

## Bluetooth, program audio, the panel's marks

Bluetooth goes through KF6 BluezQt (`bluez-qt`, as in Plasma Mobile; optional at build time —
without it Settings shows Bluetooth unavailable). On the phone the shell is BlueZ's default pairing agent (registered again when bluetoothd
restarts; never in a desktop's nested session). A device paired from the shell is trusted at
once, so headphones that connect by themselves get their audio profiles without a question; a
paired, untrusted device asking for a profile gets a notification (allow, always = trusted,
refuse). A Bluetooth output that appears becomes the default output. While searching, the shell
holds t2-powerd's `bt-scan` sleep lease (`/run/t2-powerd.sock`).

**Settings → Sound → Application audio**: each playing (or earlier bound) program has an output —
as the system, or one device. A bound program stays there when the default output changes, and
goes back when its device returns (`pactl move-sink-input`; rules in the shell's settings).

The panel shows ᛒ while a device is connected, a small battery for each that reports one (with
headphones beside an audio device), a camera mark while a camera is in use — a PipeWire camera node running (events; the programs
from its links) or a sensor powered (`runtime_status` of the profile's `camera.sensors`, read
every 1.5 s with the screen on; WirePlumber keeps every `/dev/video*` open, so "open" means nothing) —
and a location mark while the GNSS receiver is on (the device's GNSS service, `org.titan2.Gnss1`:
`ReceiverState` by its signals; without it the profile's `location.gnssSocket` clients in
`/proc/net/unix`, or GeoClue's `InUse`).

**Settings → Location**: the shell's own use of the position (weather, sunset); the receiver's
state, time to first fix and listeners; the satellites by system and on a sky map; the A-GPS
files, the last update, "update now" and "over mobile data"; the clock; for developers the chip,
engine and hot/warm/cold starts. Nothing here switches the receiver on.

## Calls and notifications

During a call (not while it rings in, not on the speaker) the proximity sensor is claimed from
iio-sensor-proxy; at the ear the backlight goes off and a black layer takes every touch and key.
A call ringing in holds the screen on like an alarm. A tap on a notification raises its program's
window (by `desktop-entry`, StartupWMClass or name; niri gives no program focus without an
activation token) and sends only the default action; with neither, the program is started. A
missed call's notification opens the call log; calling back is its button. Low battery: a
notification at 15 % (power saver button) and a critical one at 5 %, gone when charging. The power
menu's Screenshot captures what was on screen before the menu.

## Hotspot

Settings → Hotspot (and the shade's tile, the panel's mark): NetworkManager over D-Bus, a profile
of its own (access point, ipv4 shared, WPA2), the user's (connection.permissions). The VPN mode
brings the chosen NetworkManager VPN up first and starts the hotspot only once it is up; the
hotspot stops when the VPN drops. NetworkManager must allow the session user wifi.share.* and
network-control: system/49-field-signal-hotspot.rules into /etc/polkit-1/rules.d.

## Charging and Wi-Fi

A charger plugged in is heard from udev (power_supply events): the screen wakes and the OSD shows
the charge splash for 2.8 s — the cells fill up to the level, the one charging breathes, "Fast
charging" when the charger says so, the time to full from the fuel gauge. The lock screen shows
"⚡ CHARGING · N%" under the date. The panel shows Wi-Fi left of the SIMs while connected: three
arcs by the signal, "!" when NetworkManager sees no internet through it; the shade's Wi-Fi tile
shows the network's name.

## Keyboard

The Titan 2 keyboard engine ([titan2-keyboard](https://github.com/Serlk/titan2-keyboard)) stays its
own component: `device-session` runs it from `PREFIX/lib/titan-keyboard` (a source tree,
`FIELD_SIGNAL_KEYBOARD` overrides) or the installed `titan-keyboard` package. It owns the physical
keyboard and types through input-method-v2; ◁ and □ reach niri as ordinary keys.

- Its bars, sym page and clipboard panel take the shell's palette and font through the control
  socket (`watch-appearance`), with square corners; a theme change applies at once.
- **Settings → Keyboard** edits the engine's `~/.config/titan/keyboard/config.toml` in place
  (layouts and their order, suggestions, autocorrection, capitalization, learning, long press,
  clipboard history; other keys and comments are kept). The engine reloads the file itself.
  With the engine present, **Date, language & input** points there instead of niri's xkb layouts.

## Idle and power

`Power` (src/power.cpp) asks the compositor for idle notifications (ext-idle-notify-v1; windows
holding an idle inhibitor, such as video, keep the screen on) and follows Titan's settings files:
`~/.config/titan/power.toml` `screen_off_s` (0 never) and `lock.toml` `lock_after_s` (0 with the
screen, -1 never). 10 s before the screen goes off it dims to 30 % (brightnessctl, restored on any
input); then niri switches the monitors off; then the lock screen. Settings → Battery & power sets
both timeouts and the lock protection (none, PIN, password); the PIN goes to
`field-signal-lock --set-pin` on stdin and is stored as Titan's scrypt hash, never by the shell.

niri switches a dark screen on at any input, so a key pressed in a pocket would light it and type
into the open program. While the screen is dark, titan-gestured takes every key of titan-keyboard
(`passthrough`) and passes none on; only the keys chosen in **Settings → Battery & power → Wake the
screen with** wake it: Alt (default), any key (not typed), or the power button only.
`power.toml` `wake_keys = "alt" | "any" | "power"`. This holds while Titan input holds the keyboard
(F8); without it niri gets the raw keyboard.

## Notifications

The shell's notification server follows `~/.config/titan/notifications.toml` (shared with
titan-notifyd): `dnd` (critical notifications still come through), `banners`, `sound`,
`sound_volume`, `ringer` = sound | vibrate | silent. A new notification drops in below the panel
for 6 s (a tap opens the history); sound is `pw-play` of the freedesktop message sound, vibration
the force-feedback motor (`regulator-haptic` on Titan 2, `~/.config/titan/haptics.toml`). Only the
phone session makes sound or vibrates.

## Phone and messages

`src/phone/` is the ModemManager client, after `docs/modemmanager-frontend.md` (the contract with
the Titan 2 stack, kept at the repository root as `modemmanager-frontend.md`). The call log and
the SMS archive are titan-phone's own files (`$XDG_DATA_HOME/titan/calls.sqlite`,
`messages.sqlite`, same schema plus `slot`, `iccid` and the calls' `busy`) and its vCard address
book (`$XDG_DATA_HOME/contacts`), so both shells share history and contacts. The modem is used only
in the phone session (`FIELD_SIGNAL_SESSION=device`, or `FIELD_SIGNAL_PHONE=1` deliberately).

**Two SIMs = two modems.** `phone::Modems` follows the ModemManager name and ObjectManager and
binds each modem to a `phone::Line` by `Modem.Device` only — `mtk-ccci` is SIM 1,
`mtk-ccci-sim2` SIM 2 (never by path, order, operator or port). The SIM 1 and SIM 2 cards always
exist; a modem appearing, restarting or vanishing rebinds only its own line (a new path, a new
generation: late replies of the old object are dropped). Another device gets a card of its own,
named by its model. Single-modem fallback (one `mtk-ccci` modem with `SimSlots`): the other slot's
card is "not active" and can be activated with `SetPrimarySimSlot` after a warning.

- **Operator names**: the user's name for the SIM, else `Sim.OperatorName` → `OperatorName` →
  `OperatorCode`, a bare MCC-MNC through the shell's table (25001 МТС, 25002 МегаФон, 25020 t2,
  25099 Билайн, …). Name and color per slot in `~/.config/titan/phone.toml` (`sim1_name`,
  `sim1_color`, `sim1_iccid`); another ICCID in the slot resets them and notifies "New SIM".
- **Phone** (a built-in task, first favorite): dial pad (Titan letters type digits), both SIMs'
  state, call log with the SIM of each call and "line busy", contacts. The call button says which
  SIM it will use; hold it to choose. The SIM: the only registered one; else `call_sim`
  (`ask` | `1` | `2`), else the contact's last SIM (`remember_sim`), else a dialog with each SIM's
  name, color and signal (an unregistered SIM can't be picked). An emergency number goes from any
  SIM that can, without the dialog.
- **Messages**: threads with the SIM of each message, a conversation, reply. The reply SIM chip
  defaults to the SIM the other person last wrote to (else `sms_sim`); tap cycles, hold lists. A
  counter shows characters left and parts (GSM-7 160/153, UCS-2 70/67). A failed SMS stays
  "not sent · tap to retry", never resent by itself. Received SMS: a notification with the SIM,
  archived with slot and ICCID, then deleted from the modem (`~/.config/titan/messages.toml`:
  `delete_from_modem`, `notify`, `preview`); one read again after a restart is not archived twice
  (number + time + text).
- **Call screen**: the SIM of the call, large ("Incoming on SIM 2 · МегаФон"); answer/decline,
  speaker, keypad (DTMF errors shown), hang up. One radio (DSDS): while a call is on one SIM no
  call starts on the other. A call ringing on the other SIM meanwhile (plugin without the busy
  policy) is a second-line banner — decline, or end this call and answer (`endAndAccept`: hang up,
  wait for `terminated`, `Accept`; "could not answer" otherwise). With the policy, a call refused by
  the plugin (`CallAdded` already `terminated` + `refused-or-busy`) never rings: a quiet notice on
  the call screen, a missed call "line busy" in the log, a "Missed on SIM 2 (you were on SIM 1)"
  notification after the conversation with call back from SIM 2 / SMS. Every finished call is
  logged, then `Voice.DeleteCall`.
- The ringtone follows the ringer mode, per SIM (`phone.toml`: `ringtone`, `ringtone_sim2`, else
  the freedesktop one; vibrate: the motor); an incoming call switches the screen on.
- **Settings → Mobile**: mobile data is SIM 1's NetworkManager GSM profile, chosen by uuid
  (`gsm.sim-id` = SIM 1's ICCID), switched with `nmcli connection up/down` — never the WWAN radio
  (it would disable the modems and their calls) and never `Simple.Connect`; "Retry" once per tap.
  Airplane mode: `SetPowerState(LOW)` on both modems (+ Wi-Fi, Bluetooth), each SIM's previous
  state restored afterwards. Per SIM card: its radio (`SetPowerState`), name and color, network
  mode (`SetCurrentModes`, kept and applied once per modem object), PIN/PUK with attempts left,
  "Network info" (`Signal.Setup(10)` only while open: rsrp/rsrq/sinr), "SIM info" (ICCID/IMSI on
  request), USSD; APN only for SIM 1. Calls / SMS SIM and remembering a contact's SIM.
- **While locked** the lock screen shows the call with its SIM (the shell's `watch-call` stream)
  with answer/decline or speaker/hang up; unlocking is not needed to take a call.

`tests/modem_test.cpp` checks the client against the fake ModemManager in
`tests/fixtures/mmstub` on a private bus, in the Titan 2 dual-modem layout: two lines by
`Device`, the operator code table, independent signals and radios, calls and SMS on each SIM,
the SIM choice, the plugin's busy policy and the second-line answer, network modes, airplane mode,
PIN, one modem restarting and ModemManager restarting, single-modem fallback and SMS parts.
The stub runs by hand too: `TITAN_MM_BUS=session python3 -m titan_phone.mmstub`, then
`… mmstub call 2 +7999…`, `sms 2 +7999… text`, `signal 2 40`, `restart 2`, `dsds on`.

## Other applications and media

The palette goes to other applications as titan-theme does it (src/apptheme.cpp): GTK 3/4 and
libadwaita named colors in titan-theme's managed block of `gtk.css` (one block, owned by whichever
shell applied last), `settings.ini`, the GNOME dark color scheme, KDE's `kdeglobals` and the
qt6ct/qt5ct palette. Only in the shell's own session, never a development desktop.

"Now playing" (MPRIS, src/media.cpp) is a panel item: the track with ▶/⏸, a tap plays or pauses.

## Lock screen

`field-signal-lock` uses ext-session-lock (gtk4-layer-shell's session lock): the compositor keeps
the session hidden until unlock, also if the lock process dies. As every other desktop's lock
screen it keeps and checks no secret itself ([LOCK-AUTH-spec.md](../LOCK-AUTH-spec.md)):

- `~/.config/titan/lock.toml` keeps only the method: `"none"` (swipe up, Enter or the button),
  `"pin"` (the account password made of digits; Titan letters W E R / S D F / X C V / Q type
  1–9, 0) or `"password"` (the same password, the full keyboard);
- the PIN or password is checked by PAM (service `titan-lock`, else `field-signal-lock`, else
  `login`) in a helper process (`field-signal-lock --pam-helper auth SERVICE`, the secret on
  stdin, wiped after the call); pauses after failures are PAM's (pam_faillock, whole minutes):
  when PAM refuses before asking, the field rests for the pause and PAM's text shows, translated;
- the fingerprint is a second PAM conversation (`titan-lock-fingerprint`, pam_fprintd) in its
  own helper, running all the time the lock shows, with the panel off too (spec §9: a touch wakes
  the phone): a match unlocks, then lights the panel (`niri msg action power-on-monitors`) and
  pulses the motor once (30 ms); a miss pulses twice (40, 60, 40 ms) and leaves a dark panel
  dark; hints show only on a lit panel. A finished conversation starts again at once (2 s only
  when it keeps ending at once); an unavailable sensor right after a PIN (its driver restarts)
  is retried before the mark hides. fprintd's messages are translated. On the Titan 2 the
  screen-off unlock needs t2-fpd in `-X hold` (`T2_FPD_ARGS="-X hold"` in /etc/conf.d/t2-fpd):
  with the default `report` the sensor reports no touch while the panel is off (spec §9.5 test,
  26.11.2026: with `hold`, a match with the panel off unlocked and lit the phone; the battery
  cost of `hold` is not measured yet). The motor is the
  "regulator-haptic" input device (haptics.toml, category "fingerprint");
  Without the PAM file the fingerprint mark does not show. The Titan 2 sensor's lockout
  (`io.github.Serlk.Titan2.Fprint.Lockout`) gives the exact text: "again in N s" or "enter the
  PIN";
- an old scrypt PIN (`pin_hash` in lock.toml) is not used any more: until the PIN is set again
  in Settings, the lock asks for the account password.

**Settings → Lock & fingerprint** sets the method. "PIN" switches the lock on with the PIN the
account already has (confirmed by PAM `titan-lock`, then `--set-method pin`). "Set a new PIN"
runs the setuid `/usr/bin/passwd` on a pseudo-terminal, as GNOME Settings does (an unprivileged
`pam_chauthtok` cannot write /etc/shadow — titan2-fp's README.pam): its prompts are answered
(the current one, the new one twice), its words shown; its PAM stack (pam_unix, pam_t2fp) makes
the sensor's PIN follow. `--set-method pin` also takes the old hash fields out of lock.toml.
Switching the lock off or to the password asks the current one first (PAM `titan-lock`). Fingerprints are fprintd's (`ListEnrolledFingers`,
`Claim`, `EnrollStart` / `EnrollStatus`, `DeleteEnrolledFinger`, `Release`); on Titan 2 the PIN
opens the enrollment first (`EnrollUnlock`, then `EnrollLock`). The enrollment is drawn as a
print whose ridges fill stage by stage in the look's colors (FingerprintArt.qml).
The PAM files (`titan-lock`, `titan-lock-fingerprint`, `passwd`) and the sensor's services are
the system's (spec §6); without them the settings say what is missing.

`--daemonize` returns once the screen is locked (Settings → Session → Lock, the power key,
idle). A second instance exits at once.

## Settings, a program of its own

Settings is `field-signal-settings` (its own window and place in the recents): the shell's own
settings pages over the running shell's objects (Qt Remote Objects; `FIELD_SIGNAL_REMOTE`, a
socket beside the control socket, this user only). Every way into Settings — the shade's tiles,
"settings brightness" on home, the panel, notifications, the grid — goes through
`Shell::openSettings(target)`: an open window comes forward at the target. Back at the list
closes it. Without Qt Remote Objects Settings stays a page of the shell.

**Network** covers what nm-applet, GNOME and Plasma do: connectivity and the captive-portal
sign-in (also as a notification), networking and the connectivity check, Wi-Fi with saved
networks connecting at a tap, 802.1X (PEAP, TTLS, TLS, PWD), hidden and Enhanced Open networks,
wired links, a profile in full (live details, its password, autoconnect and priority, metered,
MAC address, DNS over TLS, VPN with it, all users, band/BSSID, MTU, 802.1X, IPv4/IPv6 with
routes, "only for resources on this network") applied to a live link at once, VPN files and
WireGuard by hand, and the proxy (GNOME's settings, and the environment of programs the shell
starts). Secrets never go on a command line.
