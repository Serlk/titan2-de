# Looks: themes a person picks by name

A look is a whole theme: one tap changes the shapes, the colors, the effects and the words.
Settings → Appearance has four tabs.

- **Themes** lists the looks as live samples drawn in their own style and colors. Tap a card to use it. Hold it to copy, share as a file, rename, reset or delete.
- **Make it yours** changes the current look: its names, words, captions, wallpaper, accent and boot splash.
- **Fine tune** moves each axis by hand: form, light, character, language, grid and text size.
- **Automatic** lets the light and the hour choose the look, and switches "effects as information".

## The four axes

| Axis | What it changes | Values |
|---|---|---|
| Form (style) | frames, corners, rules, the display font | hardline, raster, relay, studio, paper |
| Light (palette) | every color token | amber, phosphor, red, graphite, paper (light), contrast |
| Character (intensity) | how loud the effects are | calm, standard, overdrive, nightops |
| Words (vocabulary) | the shell's own names | plain, field |

Palettes live in `themes/palettes.json`, shared by all styles; a style file (`themes/<style>.json`)
keeps its geometry and selection rule. The styles `relay` and `paper` select with a dark tint, the others fill with the accent.
Tokens: `bg surface ink muted accent line selected onSelected danger success warning info` and `light`.
A user file `$XDG_CONFIG_HOME/FieldSignal/Prototype/themes/palettes.json` (version 1) overrides known colors.

## Built-in looks

| Look | Form · light · character · words | For |
|---|---|---|
| Everyday | studio · graphite · calm · plain | the default of a fresh profile |
| Sunlight | paper · paper · calm · plain | outdoors, maximum contrast |
| Night | studio · graphite · nightops · plain | dark rooms; do not disturb comes on |
| Terminal | hardline · amber · standard · field | the deck |
| Field | hardline · phosphor · standard · field | the original look |
| Overdrive | raster · phosphor · overdrive · field | the show |
| Large & clear | studio · contrast · calm, text 150 %, no motion | low vision |

A profile that existed before looks keeps exactly what it had, as an own look named "My setup".

## Every look is one's own

Any change made while a look is current stays with that look:

- **a built-in look** keeps the change in an overlay, `looks/builtin/<id>.json`; "Reset to original" drops it;
- **an own look** keeps it in its file, `looks/<id>.json`;
- the text size is a person's own and follows a look only when the look sets it ("Large & clear").

### Names

Every caption of the shell can be renamed for the current look and language. Make it yours → Names lists the names people meet first. Its search finds any other string.
An empty field restores the usual name. A look may hide a label, for example `mastheadTag`, the "FS / 01" corner. The catalog merges in this order:

1. English;
2. the language;
3. the plain vocabulary (`translations/plain.json`), when it is chosen;
4. the look's labels.

### Captions

Case, decoration and letter spacing of every caption. The section tabs, the home modules, the masthead and the shade follow them.

| Setting | Values |
|---|---|
| case | as written (capitals in the catalog become sentence case), CAPITALS, Each Word, lowercase |
| decoration | by style (raster brackets), none, `// x`, `[ x ]`, `> x`, `x_`, `# x`, `· x ·`, `‹ x ›` |
| spacing | 0…4 points |

### Wallpaper

A picture from Pictures, Downloads or DCIM is copied into the look and drawn in its palette once, on the CPU, then cached as a PNG (`src/wallpaper.cpp`). It has four treatments:

- **duotone** maps light and shade onto the background and the accent;
- **dither** prints with two inks through a Bayer matrix;
- **halftone** draws accent dots;
- **photo** fades the picture toward the background.

The strength sets how much of the picture shows through. "Color from photo" takes the accent from the picture and adjusts it until it reads on the background (contrast ≥ 4.5 : 1).
The lock screen gets the same picture when "Lock" is on.

### Sharing

"Share as a file" writes `<name>.fstheme` into Documents. It holds the look's JSON with the wallpaper embedded as base64, and no local paths.
"Import a theme" lists `.fstheme` files in Documents and Downloads.

### Boot splash

"Make a boot splash in these colors" writes a Plymouth script theme and a pbsplash SVG logo into `$XDG_DATA_HOME/FieldSignal/Prototype/bootsplash/`. Its `README.txt` gives the commands; installing needs root.

## Automatic

- **Bright light**: the light sensor (iio-sensor-proxy) switches to the Sunlight look, or any chosen look, after 3 s above 8000 lx. It goes back after 15 s under 2500 lx.
- **After sunset**: sunrise and sunset are calculated on the device from the weather city's coordinates (`src/sun.cpp`, NOAA approximation), or from the location when that is on.
- A look picked by hand while a rule holds stays until the condition changes. A rule switched off gives the person's look back.

## Effects as information

These are on by default and switched in Automatic:

- under 15 % and not charging, the accent fades and the panel's battery readout turns to the danger color;
- while charging, a scan line runs across the battery readout;
- with one bar or none, the signal bars hiss;
- a call or a message from a starred contact (`X-TITAN-FAVORITE`) arrives with a heartbeat of the frame.

## For developers

- `src/looks.{h,cpp}` holds the storage, the overlays, the sanitising and import/export. Data only: anything unknown falls back.
- `src/shell_looks.cpp` applies a look, its labels, captions, wallpaper, the adaptive rules and the quiet hours.
- `Theme.heading(text)` in QML gives a caption in the look's style. Use it, or `SectionLabel`, instead of `toUpperCase()`.
- `--look <id>` on the command line applies a look (screenshots, smoke runs).
- Tests: `tests/looks_test.cpp` (looks, sun, wallpaper, adaptive rules, low battery).
