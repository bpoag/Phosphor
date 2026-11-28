# Phosphor 0.619

**A native macOS terminal emulator with a GPU-driven phosphor CRT simulation.**

Phosphor recreates the look and behavior of vintage monochrome computer terminals while remaining a usable macOS shell. Instead of drawing text and placing a CRT filter over it, Phosphor models the display as an illuminated surface: characters deposit light, the surface retains energy, and that energy fades over time.

The terminal runs locally through a pseudo-terminal (PTY). Its display is rendered with Apple's Metal framework, with Core Text used to rasterize fonts and a GPU-resident phosphor reservoir used to retain pixel-level afterimages.

> **Current source version:** 0.619. Phosphor is an evolving project; VT compatibility, performance, and rendering details are still being refined.

<!-- Add a screenshot or short video of Phosphor here. -->

## Features

- **GPU-based phosphor persistence.** Pixel-level afterimages decay independently of the characters currently on screen, including during scrolling and cursor movement.
- **CRT display effects.** Adjustable phosphor hue and saturation, brightness, bloom, screen glow, raster lines, beam movement, color separation, gamma, and bezel illumination.
- **Native-pixel typography.** Core Text glyph rasterization, a compact single-channel (`R8Unorm`) Metal atlas, and 2× supersampled glyph coverage in v0.619. Connected box-drawing strokes and Unicode block elements use pixel-aligned geometry to avoid seams.
- **Terminal functionality.** A local login shell, ANSI/VT-style escape-sequence handling, UTF-8 input, cursor positioning, scrolling regions, alternate screen, character attributes, and scrollback.
- **Monochrome interpretation of ANSI colors.** ANSI, 256-color, and RGB color sequences are accepted and represented as brightness/energy on the chosen phosphor color rather than displayed as independent RGB colors.
- **Native macOS interface.** Resizable window, selectable fixed-pitch fonts, configurable profiles, clipboard integration, mouse selection, and keyboard-based scrollback navigation.
- **No browser or Electron runtime.** The application is written as a single Objective-C source file (with a `.c` extension by project convention).

## Requirements

- macOS with a Metal-capable GPU.
- Apple's command-line developer tools / Clang and the macOS SDK.
- Cocoa, Core Text, QuartzCore, Metal, MetalKit, and MetalPerformanceShaders (system frameworks).

Phosphor is macOS-only. No minimum macOS version is established here; compatibility should be verified on the intended system.

## Build and run

The source uses a `.c` filename but **must be compiled as Objective-C** with `-x objective-c`.

```sh
clang -x objective-c -Wall -Wextra -O2 phosphor-metal-0.619.c \
  -framework Cocoa \
  -framework CoreText \
  -framework QuartzCore \
  -framework Metal \
  -framework MetalKit \
  -framework MetalPerformanceShaders \
  -lutil -o Phosphor
```

Launch it from Terminal:

```sh
./Phosphor
```

Or specify the initial character grid:

```sh
./Phosphor -g 132x43
```

The default grid is **80 columns × 24 rows**. The application launches the account's configured login shell, sets `TERM=xterm-256color`, and identifies itself through `TERM_PROGRAM=Phosphor` and `TERM_PROGRAM_VERSION`.

The source can also be distributed in a normal macOS `.app` bundle; the direct command above builds a standalone executable, **not** a complete app bundle or disk image.

## Customization

Open **Phosphor → Preferences…** (`Command-,`) to select a font, adjust the display effects, and create, duplicate, rename, or apply profiles.

Controls include:

| Display | Typography and terminal | Beam and cursor |
| --- | --- | --- |
| Hue and saturation | Font selection | Beam speed |
| Intensity and gamma | Font size and kerning | Beam intensity and opacity |
| Text glow and glow radius | Bold intensity | Leading/trailing edge and sharpness |
| Screen glow | Color separation | Cursor type, brightness, and opacity |
| Raster effect and density | Persistence | Blink rate |
| Bezel brightness | Profiles | Psychedelic effect |

The font-size slider has a **cubic response curve**; the letters themselves are rasterized by Core Text. In v0.619, ordinary glyph contours are rasterized at 2× device resolution and downsampled into the native-resolution atlas. Box-drawing and block-element geometry is handled separately to maintain continuous strokes.

Saved profiles are stored in `~/.phosphor`.

### Useful command-line options

```text
-h, --help         Show command-line help
-g COLSxROWS       Initial terminal dimensions
-cl N              Phosphor hue (0–359)
-sa N              Saturation (0–255)
-fs POINTS         Font size; 0.05-point increments
-in N              Intensity (0–255)
-tg N              Text glow (0–255)
-gr N              Glow radius (1–50)
-ph N              Persistence (0–255)
-rl N              Raster effect (0–255)
-sb N              Scrollback limit (0–250000 lines)
-ct N              Cursor type: 0 underscore, 1 block
-br N              Cursor blink interval in milliseconds; 0 disables blinking
```

Some additional appearance controls are available through Preferences. Run `./Phosphor --help` for the executable's command-line usage text.

## Keyboard and mouse

| Action | Shortcut |
| --- | --- |
| Preferences | `Command-,` |
| New window | `Command-N` |
| Copy selection as a single line | `Command-C` |
| Copy selection with line breaks | `Shift-Command-C` |
| Paste | `Command-V` |
| Scrollback one page up / down | `Shift-Page Up` / `Shift-Page Down` |
| Jump to oldest / newest visible history | `Command-Home` / `Command-End` |

Drag with the mouse to select text; the context menu offers copy, copy with line breaks, cut, and paste. Normal `Page Up` and `Page Down` keys are passed to terminal applications.

## How the rendering works

Phosphor separates **terminal state** from **display state**:

1. The CPU interprets shell output, escape sequences, and terminal-grid changes.
2. Core Text rasterizes glyphs into a compact native-resolution coverage atlas; Metal renders current illumination into an offscreen texture.
3. A Metal compute stage maintains a pair of phosphor-energy textures, retaining and decaying light at the pixel level.
4. The display pipeline combines live illumination with the residual phosphor image and applies beam, bloom, raster, and other CRT effects.
5. The resulting frame is presented through MetalKit.

This is a **physically inspired visual simulation**, not a cycle-accurate emulation of a particular CRT or terminal model. The renderer uses one GPU-resident pixel-history approach; the retired legacy Cocoa and character-ghost rendering paths are not part of the current architecture.

## Testing and development

`vttest` is useful for exercising cursor movement, attributes, scrolling regions, reverse-video behavior, and other VT-style control sequences. Compatibility is still under development; advertising `xterm-256color` does not imply complete xterm or VT100 conformance.

For performance testing, compare idle behavior, high-volume scrolling, font-size changes, and repeated window resizing. Phosphor's glyph atlas and offscreen textures consume GPU resources, and memory usage varies with terminal dimensions, font size, backing resolution, and scrollback contents. **There is no fixed memory cap.**

The v0.619 source introduces supersampled font coverage; if comparing its appearance to older versions, pay particular attention to curved stroke ends, fractional sizes, and the continuity of box/block glyphs.

## Project status

Phosphor is under active development. The current renderer prioritizes the visual character of a phosphor display while preserving terminal usability. Bug reports that include the Phosphor version, macOS version, GPU, reproduction steps, and (for rendering defects) a screenshot or recording are especially useful.

## License

**A redistribution license has not been specified in the supplied source.** Add an explicit `LICENSE` file before treating this repository as open source or publishing licensing terms.
