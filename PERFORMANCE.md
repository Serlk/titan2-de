# Desktop measurements — prototype 0.1

Measured on the development computer: Arch Linux x86_64, Qt 6.12.0, OpenGL,
Hyprland/Wayland, a 120 Hz display. Release build. Fixed 1440 × 1440 host window,
720 × 720 logical layout, Hardline/Phosphor, Home screen. Each sample follows
2.5 seconds of startup settling and lasts approximately 10 seconds.

| Mode | Frame swaps/s | CPU (% of one core) | RSS (MiB) | PSS (MiB) | Peak RSS (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Effects on | 119.00 | 7.62 | 165.54 | 81.63 | 169.16 |
| Effects off | 2.20 | 0.61 | 170.51 | 86.16 | 170.51 |

These are short desktop samples, not phone power/thermal tests. Frame swaps count Qt frame
submissions; they do not prove compositor presentation timing or interaction latency.
The effects-off sample includes ordinary UI activity and is not a guarantee of zero repainting.
GPU utilization, total GPU memory and battery watts have not been measured. RSS includes shared
Qt/driver/library mappings; PSS apportions shared mappings. Values are sampled directly from
/proc; a launcher-inherited getrusage high-water mark is deliberately not used for memory.

Reproduce:

```sh
QT_FORCE_STDERR_LOGGING=1 ./build/field-signal --size 1440 --logical-size 720 \
  --theme hardline --palette phosphor --language en --page home \
  --effects on --animations on --measure-idle 10
```

Use `--effects off --animations off` for the comparison. Options persist in prototype settings;
restore preferred settings afterwards.

## Validation

- Release build succeeded.
- CTest passed: preferences/atomic note persistence, asynchronous real-directory navigation
  including superseded requests, window keyboard navigation, UI theme click, live scale changes,
  application search, note editing, and text retention through nine style/palette combinations.
- Five GPU smoke runs: Home, Overview, Settings in Russian, application catalog and Files.
  All loaded and captured successfully with no QML or shader errors.
- On this host Qt Wayland logs a text-input disableSurface focus warning on startup.
  The tested keyboard/notes interactions pass; native phone IME integration remains future work.

## Reference-aligned styling revision

Same host, 1440 × 1440 window / 720 logical units, Hardline/Phosphor, effects and
animations enabled. After the section/frame/material changes: 119.00 frame swaps/s,
10.21% of one CPU core, 172.82 MiB RSS, 80.31 MiB PSS over 10.00 seconds. This is a
short desktop sample; GPU cost and phone energy use remain unmeasured. The earlier table
records the original prototype, not an effects-off measurement of this revision.

Release build and CTest passed, including a regression check that selected Relay labels
use the light foreground across all three palettes. Thirteen GPU capture runs cover all
nine style/palette combinations, task overview, Russian Settings at 480/576 logical units,
and application search. Qt's journal had no QML/shader errors; the existing Wayland
text-input focus warning remains.

## Last-view snapshots

Snapshot capture runs once on return to the shell, with a 180 ms deadline; it is not a
continuous screencast. Up to six 720 × 720 decoded images are retained (under 12 MiB for
cached pixels). Each capture temporarily maps the output buffer and then releases it.
Qt can also hold GPU textures for visible cards. The figures above predate this change
and must not be interpreted as measurements of the nested compositor plus applications.

## Content caching and clock updates (2026-11-17)

The continuously animated background in `Main.qml` is intentional: `signal.frag` changes
grain and the rolling band with time. Its animation, shader, intensity and frame rate are
unchanged. The controls/text now occupy a separate live Qt Quick layer: the layer is
rendered again when its contents change, and reused during background-only frames. The
shade similarly caches its scrollable contents separately from the veil and grip runner.
Layers use native pixel dimensions, including the shell's layout scale and display DPR.
The 1440-pixel diagnostic screenshot temporarily bypasses the window-sized cache.

This trades texture memory for fewer draw submissions. At a 720 × 720 window with DPR 1,
the main content's RGBA texture is about 1.85 MiB (696 × 696 × 4 bytes); it scales with
physical pixel area. The shade needs an additional texture while its layer exists. These
are pixel-storage estimates, not measurements of total driver allocations. Caching is
disabled when the corresponding continuous background animation is disabled.

Home's second-by-second QML timer has been removed. Home, the header and the shade share
the shell's precise minute timer; the separate panel keeps it running while the main window
is hidden. The clock page polls only a visible running timer/stopwatch at its previous
250 ms precision. Alarm countdown labels wake at their next minute change, including
snoozed alarms whose deadline is not aligned to the wall-clock minute.

Panel layout and SIM models retain their delegates when unrelated fields change. Identical
panel snapshots are suppressed at both ends of the IPC connection; real state changes and
reconnection still notify the UI.

Validation in the restricted development environment (Qt 6.12):

- Release build succeeded. 14 of 17 CTest suites passed. `compositor`, `media`, and
  `modem-contract` could not run because binding local IPC/D-Bus sockets is prohibited
  (`Operation not permitted`); they must be rerun in a normal session.
- The new `render` suite uses the real Qt Quick RHI scene graph with its null backend.
  It counts subtree render calls: background frames continue, cached content does not
  redraw, and theme changes/navigation invalidate the cache. The shade also keeps its
  content cached while the veil animates and redraws it for a new notification. The suite
  checks native texture sizes at 1×, 1.5× and 2× layout scales. This backend produces no
  GPU pixels.
- `prototype` checks panel delegate identity across clock/battery updates, real signal
  updates, stopped/paused readouts, and stopwatch catch-up after hiding/showing the window,
  alongside the existing navigation, editing, shade and alarm tests.
- Two 1440 × 1440 software-backend Home exports from a 720-pixel window / 480-unit layout,
  with motion on/off, matched pixel-for-pixel after bypassing the cache during export.
  This checks export resolution, not GPU shader appearance.
- With `QSG_RENDERER_DEBUG=render`, the settled Home root pass changed from 98 batches
  (1 opaque + 97 alpha) to 4 (1 opaque + 3 alpha). This is a null-RHI draw-submission
  comparison, not a phone GPU-time, power, or FPS measurement. No GPU/display device is
  available in this sandbox. A software-backend idle sample already had zero frames before
  the change: the old Home timer caused redundant evaluations, not necessarily a repaint.

Run the render regression separately:

```sh
ctest --test-dir build --output-on-failure -R '^(render|prototype)$'
```

For hardware measurements use the earlier `--measure-idle` command with effects and
animations **on**. Frame rate should remain unchanged; compare CPU/GPU time and power,
and inspect text, scrolling and transitions on the phone. The older benchmark tables
above are historical and are not measurements of this revision.
