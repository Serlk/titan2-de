# Persistent system panel

The session starts `field-signal-panel` as its own process (it outlives a shell crash;
`panel-supervise` restarts it). It is drawn with the shell's QML components — PanelBar.qml,
PanelNotice.qml, PanelEdge.qml, with Theme, PanelFrame, Glitch and Decode — on LayerShellQt
surfaces, so it follows the palettes, the intensity modes and the motion setting like the shell.
For those components the process provides a `Shell` made from the streamed state (theme, style,
language, textScale, motion, intensity, texture, labels). The bar takes the overlay layer, anchors
to the top/left/right edges and reserves its height (exclusive zone = its height). Without
LayerShellQt (a development build) the windows are plain ones. GTK is no longer part of the panel.
Its keyboard mode is `None`; typing continues in the focused application until a
navigation action deliberately presents the shell.

## Controls and appearance

By default, from left to right: clock, "now playing", then mobile signal (technology and
four bars), the notification bell with unread badge and battery/Field controls, in one compact
row. The panel carries status only: navigation is the ◁ □ keys, edge swipes and the home dock.
Connection/dialog feedback and new notifications appear in a banner below the panel.

**Settings → Top panel** (or a long press on the panel outside its buttons) configures it,
following cacode's status bar: every item is placed left, right or hidden, ↑ orders it within
its side; the height is compact (32 logical px targets, default) or normal (44); the clock can
show the date; edge swipes can be turned off. "Now playing" (MPRIS) is an item too, shown only
while a player has a track. The
shell keeps this in its settings (`panel/left`, `panel/right`, `panel/height`, `panel/date`)
and sends it with the panel state (`layout`); unknown or repeated items are dropped on load.

The panel follows the shell's theme colors and text-size preference. Touch targets
(32 or 44 logical pixels by the height setting) grow with the design density, up to 1.5×. The layout uses
the actual output width; below 600 logical pixels the Field controls button shows only
the battery value to leave space for navigation. Icons scale with the buttons. The
notification badge is hidden when there are no unread messages and caps its display at
`99+`.

The shell hides its own header while a panel subscription is attached. A connection
loss restores that header. The panel subscribes after GTK maps the window, disables
its buttons until state arrives and retries failed connections with a bounded backoff.
A three-second handshake deadline handles a server that connects but sends no state.
Command replies are checked; rejection or timeout produces brief inline feedback.

If a help window, settings form or other modal dialog is open, any panel navigation
button brings the shell and that existing dialog back into view. It does not discard
input or execute the pending action. Ordinary global launch/cycle commands stay blocked.

## Session lifecycle

`scripts/panel-supervise` waits for the panel process and restarts it two seconds after
an exit. It does not poll a healthy process. Session shutdown stops and reaps the child,
including during the restart delay. `panel.pid` in the session log directory contains
the current panel PID; `panel.log` includes restart messages and Qt diagnostics.

The present integration target is one output.

Maximized/tiled windows should occupy the space below the exclusive zone. True fullscreen
windows draw beneath the overlay, so their top edge can be covered by the panel. This is
the current policy for keeping phone navigation reachable; it is not a guarantee that
fullscreen application controls avoid that area.

## Validation — 2026-11-14

The Release build and `prototype` / `panel-supervisor` test suites pass. The UI tests
exercise all panel navigation actions, return to pending dialogs, invalid-action
rejection, multiple panel subscriptions and fallback-header visibility. The supervisor
test simulates normal process failure and SIGKILL, verifies restart, and checks that
session shutdown leaves no panel child.

After removing the environment's socket restrictions, all five CTest suites pass,
including compositor stream subscription, theme/language/modal updates, disconnect
and panel-command checks. Real nested Wayland integration also passes with Kitty,
Dolphin (Qt) and Loupe (GTK). Captures confirm panel geometry at 1440 × 1440 / scale 2
and overlay presence in fullscreen. Pointer/touch activation and narrow-output
geometry still need manual checks.

Run the session interactively:

```sh
./scripts/run --demo
```

For the integration checks, from an unrestricted Wayland terminal:

```sh
ctest --test-dir build -R 'prototype|panel-supervisor|compositor' --output-on-failure
python3 tests/nested_session.py
```

The default integration applications are foot, KWrite and GNOME Text Editor. To
use the installed alternatives from this verification:

```sh
python3 tests/nested_session.py --terminal kitty.desktop kitty \
  --qt-app org.kde.dolphin.desktop org.kde.dolphin \
  --gtk-app org.gnome.Loupe.desktop org.gnome.Loupe
```

Each application option takes its desktop filename and Wayland app ID. The test
sets favorite 1 only in its isolated profile and reports missing desktop files
before starting the session.

The real-session script checks the layer and keyboard mode, space reserved for a native
terminal, fallback/reattachment after killing the panel, preserved application focus,
fullscreen layer presence and panel navigation commands from native applications.
It writes `panel-terminal.png`, `panel-fullscreen.png` and `panel-result.json` alongside
the session's existing integration artifacts. Captures wait for fullscreen/resize
animations to settle; pointer/touch activation remains a manual check.

The IPC assertions follow the upstream niri 26.04
[LayerSurface and WindowLayout definitions](https://github.com/niri-wm/niri/blob/v26.04/niri-ipc/src/lib.rs).
