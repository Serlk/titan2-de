# Native application session

`./scripts/run` builds Field / Signal and starts niri as a nested Wayland compositor.
The shell, terminal and native application windows share the nested display. The host sees one
niri window. This is the development equivalent of running the shell over a phone compositor;
applications are not embedded into QML or launched into the host display.

```sh
./scripts/run                        # 1440 × 1440, scale 2, 720 logical units
./scripts/run --size 720             # smaller window, scale 1, 720 logical units
./scripts/run --demo                 # pre-open foot + KWrite + GNOME Text Editor
./scripts/run --standalone --size 720 # UI-only mode, host applications
```

A parent Wayland session, niri, dbus-run-session, dbus-update-activation-environment and setsid
are required. On Hyprland, jq enables automatic sizing of this run's specific host window.
Both current Lua dispatchers and older string dispatchers are supported. Only the newly created
niri window is floated/resized; no host config or window rules are written. Other compositors
may require resizing the nested window manually. The standalone binary remains an explicit
UI development tool; apps already opened outside the session are not moved into it.

## Controls

- F1: Home; F2: Field / Signal task overview; F3: settings, including while an app has focus.
- Ctrl+Tab / Ctrl+Shift+Tab: next/previous internal task or native window.
- Ctrl+1…6: favorite applications; in the favorite editor these select a slot instead.
- Ctrl+Shift+P: favorite editor.
- Enter/tap on a window card: focus that exact native window. Hold/Menu: normal close request.
- Ctrl+Alt+Shift+Esc: niri's exit confirmation. Closing the outer window ends the development session.

The original phone keyboard engine, Plektra appearance, physical input devices and touch-zone
mapping are untouched. These are development bindings in the nested compositor, not new host bindings.
The private control endpoint honors the shell's modal dialogs, so launch/cycle commands do not
fire behind an open help or task menu.

## System panel and settings

`field-signal-panel` is a separate GTK 3 / gtk-layer-shell client on the nested display.
It requests the overlay layer, top/left/right anchors and an exclusive zone. Home, Tasks,
Settings, Field controls and notification history therefore remain reachable above native
applications; the panel requests no keyboard focus. Maximized applications use the remaining
area, while fullscreen applications can draw below the overlay. The panel receives theme,
language, time, battery and notification updates through a persistent `watch-panel` connection.
Disconnecting it restores the shell's own header; the panel retries the connection with backoff.
The session supervises the panel process and restarts it after a crash. Buttons adapt to
the output width, with a battery-only Field controls button on narrow outputs. When a
dialog is pending, panel navigation brings that dialog back into view without dismissing
it. [Panel implementation and verification](panel.md).

The settings pages use NetworkManager, ModemManager, BlueZ, PulseAudio-compatible audio,
power profiles, timedate1 and logind where available. They can affect the host's real devices
even inside this nested session. [Detailed support and validation](settings.md).

## Integration

The C++ adapter subscribes to niri's [IPC event stream](https://niri-wm.github.io/niri/niri_ipc/enum.Request.html#variant.EventStream)
using Qt LocalSocket. The initial snapshot is followed by open/change/close/focus/urgency events;
there is no repeated process-spawning window poll. Commands use separate asynchronous sockets,
with deadlines, and always include a validated window ID. The shell's own window is excluded.

Native task IDs include a connection generation. Disconnect clears external tasks, reconnect
restores a new snapshot, and stale cards cannot close a new window that reuses a numeric ID.
A close request does not remove the card until `WindowClosed`: the application may reject closing
or show an unsaved-document dialog. Window title updates do not reset the task-list model.

Cards display **last-view snapshots**, labeled LAST VIEW / ПОСЛЕДНИЙ ВИД, plus real window metadata.
On return from a focused application to the shell (F1/F2/F3, favorites, or an internal task),
a one-shot wlr-screencopy request captures the dedicated session output before moving focus.
This is appropriate for this single-output, maximized-app development session: the snapshot
includes any visible application dialogs. It does not capture hidden windows independently.
An unvisited window has an explicit placeholder; a snapshot is refreshed on the next return.
Rapid switches during the first 350 ms of focus skip capture to avoid storing a transition.

Capture has a 180 ms deadline, then navigation proceeds even if no frame arrives. Changed focus,
new navigation or disconnect cancels the pending capture. Frames are normalized for buffer
inversion and output transform, scaled to at most 720 × 720, and kept in a six-entry memory cache
(under 12 MiB of cached pixels, excluding transient capture buffers and Qt textures). Closing a
window or losing its connection generation clears its entry. There is no timer-based background
capture, screenshot file, clipboard write or subprocess per frame. No host output is selected:
the adapter is explicitly enabled only for the nested session's private Wayland display and
refuses capture if it sees more than one output.

These are **snapshots, not live previews**. The tested niri 26.04 Winit backend returns no GBM
device for PipeWire window capture ([backend source](https://github.com/niri-wm/niri/blob/v26.04/src/backend/mod.rs),
[capture setup](https://github.com/niri-wm/niri/blob/v26.04/src/screencasting/mod.rs)). A native
phone session or a compositor with window-capture support can replace this capture adapter later.
Only native Wayland applications are covered here; Xwayland-satellite is not installed on the host.

The small `field-signal-ctl` binary sends JSON to a private Unix socket (path in
`FIELD_SIGNAL_CONTROL`). It supports home/tasks/settings/favorites, next/previous, favorite N,
launch APP_ID, focus TASK_ID, close TASK_ID, controls, notifications, panel ACTION, and status.
`panel ACTION` accepts home/tasks/settings/controls/notifications and can return to a modal
dialog. Ordinary launch/navigation commands remain blocked by modal dialogs.
Replies acknowledge command acceptance;
actual window effects arrive asynchronously through the compositor event stream.

## Development boundaries

Each run has its own mode-0700 runtime directory and D-Bus session. Persistent shell/app settings
are under `build/session-data/{config,data,cache}`; `FIELD_SIGNAL_DATA_ROOT` can override this for tests.
Logs and socket locations are recorded in `build/session-<timestamp>-<pid>/`, whose path is saved
in `build/session-latest.path`. Startup uses no `niri --session` or systemd environment import.
Only the private D-Bus activation environment is updated. This separates development configuration
and service instances, **not filesystem or system-bus access**; it is not a security sandbox.

The nested launcher uses `vblank_mode=0` to avoid a host-driver wait observed when the nested window
is obscured. This is a nested development workaround, not a phone performance setting. Effects
and animation remain enabled. Host portal integration is disabled for Qt preview clients and
GIO uses local VFS; portal/screencast/accessibility service integration is not validated here.

## Validation

```sh
cmake --build build -j4
ctest --test-dir build --output-on-failure
python3 tests/nested_session.py       # requires wl-copy/wl-paste; opens its own session and test apps
```

CTest also checks all eight output transforms, buffer Y inversion, row padding, frame ownership, malformed buffer dimensions, cache eviction and stale image requests. CTest covers fragmented event delivery, metadata changes, focus and close with exact IDs,
rejected closes, disconnect/reconnect, numeric ID reuse, malformed input, private control commands,
 plus the existing UI/navigation/persistence tests. The real integration test launches a terminal
through a favorite and Qt/GTK applications through the shell catalog, verifies focus with niri,
returns to the shell, closes a real application, checks stale-target rejection and task cycling,
checks three last-view snapshots without changing a clipboard sentinel, and checks the 1440 square output at scale 2. Test profiles are separate from the interactive session.

Live previews, hardware keyboard/touch-zone routing, a native phone session, session services,
suspend/resume and phone power measurements remain subsequent work.
