# System settings and persistent panel

The settings hub has nineteen searchable categories. Open it with F3 or the settings
button in the system panel. Escape closes a form, returns to the category list, then
returns Home. Dialogs block shell launch/navigation shortcuts while open. The interface
uses the existing Hardline, Raster and Relay themes, English/Russian catalogs and
480/576/720 design grids.

## Implemented controls

| Category | Controls and service |
| --- | --- |
| Network | NetworkManager / `nmcli`: Wi-Fi radio, scan, hidden networks, WPA/WPA2/WPA3 and open networks, hotspot, Ethernet connections, saved profiles, autoconnect, IPv4 address/gateway/DNS and IPv6 enablement. Enterprise networks use an installed `nm-connection-editor`. |
| Mobile | One card per SIM (= per ModemManager modem): radio on/off, name and color, network mode, PIN/PUK, network and SIM details, USSD. SIM for calls / SMS. Mobile data = SIM 1's NetworkManager profile; airplane mode; APN for SIM 1. |
| VPN | Import WireGuard/OpenVPN files through NetworkManager, connect/disconnect saved profiles, enter credentials and remove profiles. OpenVPN needs the corresponding NetworkManager plugin. |
| Bluetooth | BlueZ adapter power, discovery, discoverability, pairing prompts, connection, trust and removal. Discovery stops after 30 seconds. |
| Notifications | Session notification service, history (kept across restarts of the shell, 100 entries), actions, inline reply, unread state, do not disturb with quiet hours and per-application muting. |
| Audio | `pactl`: output/input volume and mute, default devices, ports and application playback mute. Works with a PulseAudio-compatible server, including PipeWire's PulseAudio service. |
| Display | Available sysfs backlights through `brightnessctl`; niri output mode, scale and rotation with a 15-second confirmation countdown. |
| Appearance | Looks (whole themes), and per look: names, words, captions, wallpaper, accent, boot splash; fine tuning of form, light, character, language, design grid (720 / 576 / 480 / auto) and text size; automatic looks by light and sunset ([looks](looks.md)). |
| Gestures & shade | Edge swipes, each edge on its own: back from the sides, home and recent apps from the bottom; the shade's brightness and volume strips (also switched in the shade while editing its tiles). |
| Accessibility | Text size up to 200 %, "Large & clear", less motion, larger touch targets, ✓ marks on what is on, high contrast, Orca. |
| Updates | PackageKit (list, install with polkit) and Flatpak; otherwise the software center or the distribution's command. |
| Backup | One `.fsbackup` file: the shell's settings, looks with wallpapers, notes, contacts, `~/.config/titan`. Restore, then restart the shell. |
| Power | Battery information from sysfs, a 48-hour battery chart, the charge limit (`charge_control_end_threshold`; `system/70-field-signal-battery.rules` lets the session set it) and power profiles. |
| Language and time | timedate1 timezone/NTP controls, existing niri keyboard-layout selection and a link to shell language. |
| Default applications | GIO defaults for browser, mail, directories, text, PDF, images, video and audio. Nested session settings stay in its XDG configuration. |
| Storage | Mounted-volume usage and opening a location in Files. |
| Session | Available lock/logout/suspend/reboot/shutdown actions with confirmation. Lock needs `swaylock`; system power actions use logind permissions. |

Mobile follows the Titan 2 layout of `modemmanager-frontend.md`: each SIM is its own
ModemManager modem, read live by the phone layer (session/device.md, "Phone and messages"). Mobile
data is SIM 1's NetworkManager profile only; the call and SMS SIM, each SIM's radio, name, color,
network mode and PIN live on this page. A single modem with SIM slots (the plugin's fallback)
must switch slots first, which interrupts service.

Missing services/tools and invalid inputs produce explicit states or errors. Changes run
asynchronously. Passwords for existing connection activation go through standard input,
not process arguments; new network profiles go through NetworkManager D-Bus. A form's
values are cleared when it closes. The host's authorization policy still applies.

Display changes are temporary compositor changes, not edits to the niri configuration.
Keep accepts the result; Escape or timeout sends the previous value back to niri.
Other device mutations are blocked while confirmation is pending. Rollback requires the
shell and compositor to remain running; failed compositor commands are reported.

## Persistent panel

`scripts/session-start` starts the shell and `field-signal-panel`. The GTK layer-shell
surface requests the overlay layer and reserves the top edge for ordinary app windows.
It shows the clock, battery/Field controls, unread count and Home/Tasks/Settings buttons.
It consumes shell state over a private streaming socket without taking keyboard focus.
The QML header is hidden while that connection is attached and returns on disconnect.
Standalone UI preview keeps its own header.

The panel process is supervised and restarts after a crash. Its layout follows the actual
output width; notification counts use a badge, and pending shell dialogs can always be
reached through its navigation buttons. [Panel details and tests](panel.md).

The nested session shares real host network, Bluetooth and power services. Its private
D-Bus session and XDG directories do not virtualize those devices. Read the in-app scope
notice before changing the development computer's network or power state.

## Validation — 2026-11-14

The Release build and all five CTest suites pass. With host services accessible, a
page-switching regression was found and fixed: Bluetooth delegates could briefly
receive network device rows before the Loader replaced the previous page. Device
lists now bind to their own service section, and the fixture test exercises
network → Bluetooth → network navigation.

Build and isolated checks:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
```

Device tests cover escaped network fields, audio parsing, one/two-modem SIM topology,
password delivery, failed mobile-profile switching, missing tools, invalid targets,
display keep/reject/timeout/failure paths and notification lifecycle. UI tests open every
settings section, exercise forms and modal navigation, cancel deletion, reject invalid
Wi-Fi input and revert a display trial with Escape. Compact checks use Russian at 120%
text size; form action buttons are checked at 480, 576 and 720.

The initial restricted run could not create Unix sockets. A subsequent unrestricted
run passed the compositor suite and real Wayland integration with Kitty, Dolphin and
Loupe; see [the application selection command](panel.md). To repeat with the default
foot, KWrite and GNOME Text Editor applications installed:

```sh
ctest --test-dir build -R compositor --output-on-failure
python3 tests/nested_session.py
```

The integration script checks panel layer/keyboard mode and its presence while each native
application is focused, alongside the existing launch/focus/snapshot/close checks.
Panel geometry and fullscreen presence have been inspected at 1440 × 1440 / scale 2.
Pointer/touch activation, narrow-output geometry, hardware actions, Bluetooth pairing,
two-SIM modem operation and authorization prompts still need real-session/device validation.


