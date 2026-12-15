

https://github.com/user-attachments/assets/d495f4ee-e473-4190-9d65-7876e992da3a



https://github.com/user-attachments/assets/b772a5c6-a1fe-46c1-abaa-324eadf75265



https://github.com/user-attachments/assets/35fd7875-7b47-444f-9a89-6b872d861851



https://github.com/user-attachments/assets/eb86df06-f44a-45d7-9ad6-7a00cb068a12



https://github.com/user-attachments/assets/80425515-008d-4044-9764-4b1ae64968b6



[README.md](https://github.com/user-attachments/files/36359002/README.md)

# Phosphor

**A native, GPU-accelerated macOS terminal emulator inspired by the glow of vintage CRT displays.**

Phosphor brings the visual character of classic monochrome computer terminals to modern Macs. It is a fully interactive terminal emulator, not a screensaver or a visual filter applied to another terminal.

Rather than simply drawing text with a glowing outline, Phosphor treats the display as an illuminated phosphor surface. Characters deposit light, previously illuminated pixels retain energy, and that energy gradually fades. Scrolling text, moving cursors and changing screen contents leave behind luminous afterimages, much like a vintage CRT.

Written in Objective-C and built on Apple's native Cocoa, Core Text and Metal frameworks, Phosphor runs directly on macOS without Electron, a browser engine or third-party runtime dependencies.

**Current release: 0.620 · Universal 2 · Apple Silicon and Intel**

<!-- Add a screenshot or animated demonstration here. -->

## Features

### GPU-powered CRT simulation

- **Phosphor persistence:** GPU-resident pixel-level light history produces fading afterimages independently of the text currently on screen.
- **Adjustable phosphor color:** Recreate amber, green, white or other monochrome displays using hue and saturation controls.
- **Bloom and glow:** Independently adjust text glow, glow radius, screen glow, brightness, gamma and bezel illumination.
- **Rolling electron beam:** Configure beam speed, intensity, opacity, sharpness and leading/trailing edges.
- **Raster effects:** Adjust the visibility and density of horizontal scanlines.
- **Configurable cursor:** Choose block or underscore styles and adjust brightness, opacity and blink rate.
- **Psychedelic mode:** Experiment with additional animated color effects.

### Native typography and rendering

- Core Text font rasterization with support for installed fixed-pitch fonts, including Menlo.
- Native-resolution Metal glyph atlas with 2× supersampled glyph coverage and a compact single-channel texture format.
- Adjustable font size and kerning, including fractional font sizes in 0.05-point increments.
- Pixel-aligned box-drawing strokes and procedural Unicode block elements for continuous terminal graphics.
- High-resolution display support and rendering that adapts to terminal activity and phosphor decay.

### A real, usable terminal

- Runs your configured local login shell through a pseudo-terminal (PTY).
- Supports common ANSI/VT-style control sequences, cursor movement, text attributes, scrolling regions, alternate-screen applications and UTF-8 input.
- Interprets ANSI, 256-color and RGB color sequences as variations in phosphor intensity rather than conventional multicolored terminal output.
- Resizable terminal windows, configurable scrollback and keyboard-based history navigation.
- Mouse text selection, clipboard integration and copying with or without preserved line breaks.
- Launches directly from Finder or the Dock, without opening Terminal.app.
- Supports additional independent terminal windows via Command-N.

### Profiles and customization

Open **Phosphor → Preferences…** (Command-,) to customize the appearance of your terminal. Create, duplicate, rename and apply profiles to preserve different display styles. Settings are stored locally in `~/.phosphor`.

| Display | Typography | Beam and cursor |
| --- | --- | --- |
| Hue and saturation | Font selection | Beam speed |
| Intensity and gamma | Font size and kerning | Beam intensity and opacity |
| Text glow and glow radius | Bold intensity | Leading and trailing edges |
| Screen glow and bezel brightness | Color separation | Beam sharpness |
| Raster effect and density | Phosphor persistence | Cursor style, brightness and opacity |
| Psychedelic effect | Saved profiles | Blink rate |

## System requirements

| Component | Requirement |
| --- | --- |
| Operating system | macOS 12 Monterey or later (build deployment target) |
| Processor | Apple Silicon (arm64) or Intel (x86_64) |
| Graphics | Metal-capable GPU compatible with the Metal and Metal Performance Shaders renderer |
| Additional software | None for the prebuilt application |

Phosphor is distributed as a **Universal 2** application. Both processor architectures are included in a single application bundle, and macOS automatically selects the native executable. Rosetta is not required for the native Apple Silicon slice.

The deployment target does not guarantee compatibility with every Mac or GPU. Older Intel systems and patched macOS installations may require additional testing.

## Download and installation

Download `Phosphor-0.620-universal.dmg` from the project's Releases page, or use the alternative `Phosphor-0.620-universal.zip` archive.

1. Open the downloaded disk image (or extract the ZIP archive).
2. Drag `Phosphor.app` into your Applications folder.
3. Eject the disk image if applicable.
4. Open Phosphor from Applications.

No installation script, compiler, Xcode, Homebrew or developer account is required to use the prebuilt app.

### First launch on macOS

Phosphor is independently distributed outside the Mac App Store. The standard release uses ad-hoc code signing and is not notarized by Apple.

If macOS blocks the first launch, verify that you obtained the application from a trusted source. Open **System Settings → Privacy & Security** and use **Open Anyway** for Phosphor if available. On macOS Monterey, look under **System Preferences → Security & Privacy → General**. There is no need to disable Gatekeeper system-wide.

See [Apple's guidance on opening apps safely](https://support.apple.com/en-us/102445).

If the release includes `SHA256SUMS.txt`, you can optionally verify the downloaded DMG or ZIP with:

```sh
shasum -a 256 -c SHA256SUMS.txt
```

Run this from the directory containing both release archives and the checksum file. A matching checksum verifies file integrity, not the identity or trustworthiness of its publisher.

## Keyboard shortcuts

| Shortcut | Action |
| --- | --- |
| Command-, | Open Preferences |
| Command-N | Open a new terminal window |
| Command-C | Copy selection as a single line |
| Shift-Command-C | Copy selection with line breaks |
| Command-V | Paste |
| Shift-Page Up / Down | Scroll backward / forward one page |
| Command-Home | Jump to the oldest available history |
| Command-End | Return to the live terminal |
| Command-Q | Quit Phosphor |

Drag the mouse to select text. The contextual menu provides copy, copy with line breaks, cut and paste actions. Unmodified Page Up and Page Down are forwarded to the running terminal application.

## How it works

Phosphor separates terminal state from display state. The CPU interprets shell output, escape sequences and terminal grid changes, while the GPU handles the simulated display.

1. A local login shell communicates with Phosphor through a PTY.
2. Core Text rasterizes glyphs into a compact coverage atlas.
3. Metal renders the illuminated characters into an offscreen texture.
4. A GPU compute stage retains and decays pixel-level phosphor energy in persistent textures.
5. The display pipeline combines live illumination and residual light, applying beam, bloom, raster and other CRT effects before presenting the result through MetalKit.

The distinction is important: phosphor persistence is associated with **light at a pixel**, not merely a character in a terminal buffer. When a character moves or disappears, its light can remain behind and decay naturally.

Phosphor is a physically inspired visual simulation, rather than a cycle-accurate emulation of a particular historical terminal or CRT.

## Building from source

These steps are only for developers who want to build or modify Phosphor themselves.

### Requirements

- A Mac with full Xcode installed and selected.
- A macOS SDK and toolchain capable of targeting both arm64 and x86_64.
- No third-party libraries or package managers.

From the source directory:

```sh
chmod +x build.sh
./build.sh
```

Alternatively, open `Phosphor.xcodeproj` in Xcode, select the Phosphor scheme and choose **Product → Build** or **Product → Run**.

The build script creates a Release build, checks for both CPU architectures, verifies the code signature and produces:

```text
dist/
  Phosphor.app
  Phosphor-0.620-universal.zip
```

To launch the compiled application:

```sh
open dist/Phosphor.app
```

To verify the universal binary:

```sh
lipo -archs dist/Phosphor.app/Contents/MacOS/Phosphor
```

The output should include both `x86_64` and `arm64`.

### Packaging a release

After a successful build, run:

```sh
chmod +x package-release.sh
./package-release.sh
```

The packaging script uses the existing application without recompiling it. It creates:

```text
release/
  Phosphor-0.620-universal.dmg
  Phosphor-0.620-universal.zip
  SHA256SUMS.txt
  INSTALL.md
```

The standard build is ad-hoc signed. Developers with a Developer ID Application certificate may optionally provide the `DEVELOPER_ID_IDENTITY` environment variable at build time; Apple notarization is a separate step.

### Command-line options

Although Phosphor is a native graphical app, it can also be launched directly from a shell with command-line options. For example:

```sh
/Applications/Phosphor.app/Contents/MacOS/Phosphor -g 132x43
```

| Option | Description |
| --- | --- |
| `-g COLSxROWS` | Initial terminal grid (default 80×24) |
| `-cl N` | Phosphor hue, 0–359 |
| `-sa N` | Saturation, 0–255 |
| `-fs POINTS` | Font size |
| `-in N` | Brightness, 0–255 |
| `-tg N` | Text glow, 0–255 |
| `-gr N` | Glow radius, 1–50 |
| `-ph N` | Persistence, 0–255 |
| `-rl N` | Raster visibility, 0–255 |
| `-sb N` | Scrollback limit, 0–250000 lines |
| `-ct N` | Cursor type: 0 underscore, 1 block |
| `-br N` | Cursor blink interval in milliseconds; 0 disables blinking |
| `-h`, `--help` | Show command-line help |

Phosphor sets `TERM=xterm-256color`, `TERM_PROGRAM=Phosphor` and `TERM_PROGRAM_VERSION=0.620` in its shell environment. Finder-launched sessions start in the user's home directory; direct invocations from an existing terminal preserve the working directory.

## Project structure

```text
Phosphor.xcodeproj/    Xcode project and build scheme
Sources/Phosphor.m    Terminal engine, native UI and Metal renderer
Resources/            Application metadata and icon
build.sh              Universal 2 application build script
package-release.sh    DMG, ZIP and checksum packaging script
```

## What's new in 0.620

Version 0.620 packages the existing 0.619 terminal engine and GPU renderer as a standalone macOS application. It introduces a Universal 2 Xcode build, native bundle metadata and icon resources, Finder-friendly shell startup and public-release packaging. The preceding renderer's supersampled font atlas, GPU phosphor persistence and CRT optics are retained.

## Project status and feedback

Phosphor is an evolving project. Terminal escape-sequence compatibility and GPU behavior are subject to ongoing refinement. Setting `TERM=xterm-256color` does not imply complete xterm or VT100 conformance.

When reporting a bug, please include the Phosphor version, macOS version, Mac model or CPU architecture, GPU and steps to reproduce the issue. Screenshots or short recordings are particularly useful for visual or rendering problems.

## License

See the project's license, if provided. No source redistribution or reuse license is specified in the supplied 0.620 source package.
