# Field / Signal

A Linux shell for the Unihertz Titan 2 (the square-screen keyboard phone): C++20 + Qt 6 Quick/QML on
niri, GPU signal effects, compact typography, keyboard-first navigation. On the phone it is the session
itself — home, recents, shade, panel, lock screen with fingerprint, calls and messages over
ModemManager, the Titan 2 keyboard and its touch surface ([phone session](session/device.md)). On a
desktop the launcher runs a nested niri session for development.

<p>
  <img src="docs/screenshots/programs.jpg" width="32%" alt="Programs">
  <img src="docs/screenshots/system.jpg" width="32%" alt="System">
  <img src="docs/screenshots/settings.jpg" width="32%" alt="Settings">
</p>

## Run

```sh
./scripts/run                     # build + DE session, 1440 × 1440 output / scale 2
./scripts/run --size 720          # smaller development window / scale 1
./scripts/run --demo              # also open foot, KWrite and GNOME Text Editor
./scripts/run --standalone --size 720  # UI-only preview: apps open on the host
```

The raw `build/field-signal` binary remains a standalone UI preview unless explicitly connected
with `--compositor niri`. Use **scripts/run** for the integrated DE. Apps previously opened on
the host are not moved into the new session.

Build dependencies: CMake, Ninja, C++20, Qt >= 6.8 Core/Gui/Quick/QuickControls2/Concurrent/
Network/DBus/QuickDialogs2/ShaderTools/Test, gio-unix-2.0, GTK 3, gtk-layer-shell >= 0.10,
wayland-client and wayland-scanner. Optional: KF6 BluezQt (`bluez-qt`; without it the shell has no
Bluetooth), libpipewire-0.3 (the camera mark), Qt RemoteObjects (Settings as its own
program), polkit-qt6-1, LayerShellQt, libudev. Session dependencies: niri (tested 26.04), dbus-run-session,
dbus-update-activation-environment, setsid, Bash and a parent Wayland desktop. `--demo` additionally
requires foot, kwrite and gnome-text-editor. Automatic square host-window sizing supports Hyprland
(with jq); other hosts may require manually resizing the nested niri window.

The device panel is **1440 × 1440 physical pixels**. A 1440 session uses compositor scale 2,
720 logical units; the 720 preview uses scale 1. The shell's independent design grids remain
720 / 576 / 480, with separately configurable text size. In standalone mode, `--size` sets Qt
window coordinates and `--logical-size` sets the design grid. The supplied Oxanium font is
OFL-licensed; see `assets/fonts/OFL.txt`. Cyrillic headings use DejaVu Sans.

[Session architecture, controls and validation](session/README.md).
On the phone the shell runs as the niri session itself, with the Titan 2 keyboard engine and
its own lock screen: [phone session](session/device.md).

## Working features

- **Looks**: whole themes picked by name. Everyday (the default of a fresh profile), Sunlight,
  Night, Terminal, Field, Overdrive and Large & clear, plus a person's own looks. Each look has
  four axes: form (5 styles), light (6 palettes, one light and one high-contrast), character
  (intensity) and words (plain or field vocabulary).
- **Every look is one's own**: its own names for any caption, its caption style (case,
  decoration, spacing), accent, wallpaper treated in its palette and boot splash. A change to a
  built-in look is kept beside it and can be reset. Looks travel as one `.fstheme` file.
- **Adaptive looks**: Sunlight in bright light (the light sensor), Night after sunset (calculated
  on the device). **Effects as information**: a low battery fades the accent, charging scans the
  battery readout, a weak signal hisses, a starred contact's call pulses.
  [Looks in detail](session/looks.md).
- **First start**: a welcome guide covers language, look, Wi-Fi, the SIM's PIN, screen lock and
  the device's own keys and gestures (from its device profile). It can be run again from
  Settings → Account & session.
- **Shade**: new tiles for the torch, auto-rotation, the hotspot, location, power saver and
  screen recording. Optional brightness and volume sliders. Notifications are grouped by
  application, answered inline, and survive a restart of the shell. Quiet hours switch do not
  disturb by themselves.
- **Settings**: Accessibility (text up to 200 %, larger targets, ✓ marks, high contrast, less
  motion, the Orca screen reader), Updates (PackageKit and Flatpak, else the software center or
  the command), Backup (one `.fsbackup` file with settings, looks, notes, contacts and the Titan
  components' settings), and the charge limit and a 48-hour battery chart in Battery & power.
- **Home search** finds contacts, notes, files at home and settings, and converts units
  (`5 km in mi`, `10 кг в фунтах`, `72 f`).
- **Any device**: device profiles (`devices/*.json`) hold the keys, the keyboard and the
  display. The automatic design grid follows the output's width (portrait phones, tablets,
  monitors). The shell has its own polkit agent dialog, and the panel hosts a system tray
  (StatusNotifierItem). The session starts a keyring, portals and an on-screen keyboard where
  there is no physical one. Windows move to a second screen from the task menu.
- Searchable system settings in the shell's style: Wi-Fi/Ethernet, mobile data and SIM slots,
  VPN, Bluetooth, notifications, audio, display, appearance, power, language/time,
  default applications, storage and session actions. Controls use available system services;
  unsupported hardware is shown explicitly. [Capabilities, dependencies and validation](session/settings.md).
- A separate GTK layer-shell panel provides Home, Tasks, Settings, Field controls and
  notifications above native applications in the nested session. It reserves the top edge
  for tiled/maximized clients and does not take keyboard focus. The shell hides its duplicate
  header while the panel is connected. Rendering, reserved space, fullscreen presence and
  crash recovery have been checked in a real nested Wayland session. The panel adapts to output width,
  shows a notification badge, returns to pending dialogs and restarts after a crash.
  [Panel behavior and validation](session/panel.md).
- Display mode, scale and rotation changes require confirmation within 15 seconds; Escape
  or timeout requests restoration of the previous value. This uses temporary niri output settings.
- Touch-sized navigation and a Field controls panel, opened with the power / DECK button
  or F4 while the shell is focused. Everyday disables texture and motion; Signal enables
  both. Individual effect switches and text size remain available, and preferences persist.
  Closing the panel restores the previous input focus without leaving the current task.
- Favorites use a 3 × 2 grid at 480/576 and a single row at 720; vertical keyboard navigation
  follows the compact grid. Tapping search opens the catalog; the clear button keeps typing
  focus.
- Home with stable internal tasks; start typing to search native tools and installed desktop apps.
- Six persistent favorite slots, assignable to native tools or desktop apps. Hold a favorite or
  press Ctrl+Shift+P to edit; choose a slot, search and press Enter. Existing favorites swap slots.
  Names follow the shell language when the application provides a translation.
- Ctrl+1…6 launches favorites; Ctrl+Tab / Ctrl+Shift+Tab is the quick switch (Alt+Tab: the
  program used before, further back within a moment). Esc in the recents returns to the task that opened them.
- The recents: a grid of cards (last view, most recent first), arrow keys, Enter/tap to open,
  swipe sideways or D to close, "Close all", a hold/context menu.
- Editable local field notes with debounced atomic saves, including flush on exit/task change.
- Real directory browser with asynchronous listings. Files open in the session's default application (on the host in UI-only preview).
- Real desktop application catalog and launching through GIO, without hand-parsing Exec commands.
- The niri adapter streams real window open/change/close/focus events. Overview shows native
  window titles and app IDs alongside Notes, Files and System. Enter/tap focuses the exact window;
  close sends a normal application close request and waits for the compositor event.
- Native windows occupy the nested session's display; they are not reparented into QML. Cards
  show a cached last-view snapshot after returning from an application to the shell. Snapshots
  stay in memory; they are not live streams. Standalone preview retains host launching.
- Hardline, Raster and Relay styles; amber, phosphor and red palettes; independent text size.
- In the dense 720-unit layout, Home also shows a scrollable installed-application list.
- English default, Russian switch; catalogs with English fallback. Host app descriptions can
  retain the host locale, while their names use the requested locale when available.
- GPU CRT raster/grain/sweep, short signal transitions, phosphor focus glow, animated task overview.
- Reference-aligned section tabs, broken rules, edge hatching and etched borders; distinct dark
  selection with light text in Relay.
- Actual host/battery data. Missing battery falls back to AC; no fake network/CPU telemetry.

## Controls

| Input | Action |
| --- | --- |
| F1 / top home icon | Home |
| F2 / top tasks icon | Overview |
| F3 / top settings icon | Settings |
| F4 / power · DECK button | Field controls (F4 while the shell is focused) |
| Ctrl+K | Application search |
| Ctrl+1…6 | Launch favorite; select a slot while editing favorites |
| Hold favorite / Ctrl+Shift+P / Settings → Configure favorites | Edit favorites |
| Ctrl+Tab / Ctrl+Shift+Tab | Next / previous task or native window, wrapping and skipping closed tasks |
| Up/Down, Enter | Select/open on Home, search and Files |
| Left/Right, Enter | Select/open in Overview |
| Hold task / Menu / Shift+F10 | Context menu for selected Home task or overview card; edit a selected favorite |
| Esc | Close popup, clear Home/search query, leave overview for its originating task, or return Home |
| F10 | Help |

In DE mode, F1/F2/F3, Ctrl+Tab, Ctrl+Shift+P and Ctrl+1…6 are bound inside the nested compositor,
so they also work while a native application is focused. They do not modify host bindings.
Ctrl+Alt+Shift+Esc opens niri's session exit confirmation. In UI-only mode, shortcuts remain local
to the shell window. The shell itself does no evdev capture, uinput or IME work; on the phone
the separate keyboard engine does, and the shell only follows and configures it ([phone session](session/device.md)).
The top icons provide a direct-touch alternative while the shell is visible.
Keyboard input language remains independent of shell language. Navigation/launch shortcuts are
suspended while a modal help/context popup is open; holding a favorite launch chord does not
repeatedly spawn applications. The favorites editor also has touchable slot buttons and a restore
button for the current slot.

## Storage and themes

The development session keeps settings/data/cache under `build/session-data/`, independently of
the host. Each run uses its own runtime directory and session D-Bus. This separates development
services/configuration; it is not a security sandbox. In UI-only preview, Qt settings live under
the user's XDG config location (`FieldSignal/Prototype.conf`).
Notes live at the Qt app-data location (`FieldSignal/Prototype/field-notes.txt`).
Tests isolate their config/data in temporary directories. Favorite slots are stored as six IDs in
settings: native tool IDs or `desktop:<desktop-file-id>`. Desktop IDs follow GIO/XDG lookup,
including user overrides. Unavailable favorites retain their slot and show an error on launch;
they can be replaced in the editor. The application catalog loads at startup and on language change.

Looks (whole themes) are described in [session/looks.md](session/looks.md); palettes are shared in
`themes/palettes.json`, styles keep their geometry in `themes/<style>.json`.
`themes/*.json` contains versioned semantic color tokens for every style and palette.
A user override at `$XDG_CONFIG_HOME/FieldSignal/Prototype/themes/<style>.json` can override
known colors; omitted fields inherit defaults. Set `version: 1`, then `palettes` with the
desired palette/color keys, as in the bundled files. Restart to reload user overrides.
The three frame styles are implemented in C++; adding new geometric styles is currently a code change.
`translations/en.json` and `ru.json` contain shell copy. Additional locale catalogs and a language
picker extension can be added later; the prototype intentionally exposes only English/Russian.

## Performance architecture

C++ owns state, settings, desktop launching, asynchronous app/file discovery and local persistence.
QML describes retained scene-graph UI. Icons use Qt Quick Shapes; small frame decorations are
cached painted textures invalidated by geometry/style changes. The CRT effect is a precompiled
GPU fragment shader, and focus glow uses Qt Quick Effects. Effects animate while the window is
visible; minimized/hidden windows pause the ambient shader. Clock/power updates run once a minute.
No browser engine, Python service or recurrent subprocess polling in the running prototype.

Effects are enabled by default. Texture and animation switches are user preferences, not a
substitute for measuring performance. Shader-heavy animation has a real GPU/power cost even
with an efficient native stack; host measurements do not predict phone battery life.

## Build and validation

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/field-signal --measure-idle 10
./build/field-signal --page tasks --screenshot /tmp/tasks.png --exit-after 2400
```

`--measure-idle` reports CPU seconds and frame swaps over the requested interval after startup.
With ambient effects enabled, continuous frame swaps are intentional. Memory is sampled from
`/proc/self/status` and `/proc/self/smaps_rollup`; RSS includes shared library pages, PSS apportions
shared memory. Compare preferences in an
isolated XDG config if desired. Other options: `--theme`, `--palette`, `--language`, `--size`, `--page`,
`--effects on|off`, `--animations on|off`. `--page favorites` opens the slot editor. The name `--theme` avoids Qt's reserved `--style` argument.

See [measured desktop results](PERFORMANCE.md).

Rendering reference: [Qt Quick scene graph](https://doc.qt.io/qt-6/qtquick-visualcanvas-scenegraph.html).

## Next integration boundary

Validate device settings and the persistent panel on real hardware and add live window previews.
The phone session ([session/device.md](session/device.md)) runs the shell, panel, keyboard engine
and lock screen, with idle/power, notification banners and sound, calls and messages. The nested session is the development integration target. Preserve the existing keyboard engine and UI
as their own component. Native frame pacing, GPU cost, suspend/resume, touch calibration, battery
behavior and application compatibility must be tested on the phone before session replacement.

## License

GPL-3.0-or-later (`LICENSE`). Files marked `SPDX-License-Identifier: GPL-2.0-or-later` stay under
that licence (compatible). The Oxanium font is under the SIL Open Font License (`assets/fonts/OFL.txt`);
the Wayland protocol files in `protocols/` keep their own notices.
