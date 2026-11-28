/*
	Phosphor - phosphor-metal-0.619.c
	A single-file macOS amber phosphor shell.

	Build:
		clang -x objective-c -Wall -Wextra -O2 phosphor-metal-0.619.c \
			-framework Cocoa -framework CoreText -framework QuartzCore -framework Metal -framework MetalKit -framework MetalPerformanceShaders -lutil -o Phosphor

	Run:
		./Phosphor
		./Phosphor -g 132x43

	Notes:
		This is intentionally a macOS-only source file.  It is named .c per the
		project convention, but it is compiled as Objective-C with -x objective-c
		so that it can use Cocoa/Core Animation directly.

		Version 0.437 makes the native 60 FPS Metal clock adaptive. MTKView now
		remains paused while the terminal is static, wakes for terminal output,
		cursor transitions, or phosphor persistence, and automatically pauses once
		all visible decay has completed. Cursor bloom continuity from 0.370 is
		unchanged. This removes the continuous full-frame Gaussian-blur workload
		that caused sluggish and flappy text rendering.

		Version 0.595 adds the Cursor Opacity preference. At the default value of
		255, the lit cursor completely covers the glyph beneath it. Lower values
		progressively reveal the inverse glyph; 0 preserves the 0.594 behavior.

		Version 0.596 removes Beam Angle and its associated rendering, profile,
		interpolation, and Preferences code.

		Version 0.597 updates the factory Default profile to use Cursor Brightness
		165 and migrates existing Default profiles to the revised settings.

		Version 0.598 updates the About dialog to report the current version.

		Version 0.599 keeps mouse selections attached to their text when terminal
		content scrolls, including alternate-screen regions and a full scrollback
		ring.

		Version 0.600 gives moving selections proper phosphor persistence. The live
		highlight follows its text while its previous raster positions remain behind
		and decay normally.

		Version 0.601 prevents moving selections from flashing by refreshing one
		persistence sample per raster cell and suppressing that sample wherever the
		live highlight still covers it.

	Version 0.619 improves the native-resolution font atlas: glyph contours are
	rasterized at 2x device resolution in a reusable, glyph-sized scratch bitmap
	with fractional baseline positioning, then area-downsampled to R8 coverage.
	No enlarged atlas is retained; pixel-snapped terminal cells, the GPU-owned
	phosphor reservoir, continuous box/block geometry, and CRT optics remain
	unchanged. The cubic font-size slider retains its existing response.

	Version 0.618 stores the native-resolution glyph atlas as a one-channel
	R8Unorm coverage mask instead of BGRA8. The mask is copied directly from
	the exact byte previously read by the BGRA shader, preserving antialiasing.
	The atlas now has only the rows required by its glyph count (25 rather
	than 32), and uses one glyph-width variant when narrow and wide cell widths
	are identical. Temporary Core Text bitmap and staging storage are released
	at the end of each rebuild; CRT shaders, glyph positions and persistence
	remain otherwise unchanged.

	Version 0.617 fixes Metal resource ownership: +1 `new...` returns no longer
	get a redundant `retain`, so font atlas and bloom texture rebuilds can
	release their previous GPU allocations. The instance buffer shrinks when
	the terminal grid becomes much smaller. Selection staging is allocated
	only while a selection is active. Pixel shaders and optical effects are
	unchanged.

	Version 0.616 fixes hairline gaps between adjoining Unicode block glyphs.
	The Metal shader now draws U+2580-U+259F in exact framebuffer-cell geometry,
	including half/eighth blocks and quadrants, while preserving the existing
	dim full-cell shading behavior of U+2591-U+2593. Native font glyphs,
	box-drawing strokes, beam, bloom and pixel persistence are unchanged.

	Version 0.615 removes the unused intensityBucketForEnergy() helper,
	completing the remaining legacy intensity-bucket cleanup.

	Version 0.614 removes the retired Cocoa and character-ghost Metal renderers.
	Only the GPU pixel-reservoir renderer remains. GPU allocation and
	shader failures are now reported instead of silently falling back.
	The 0.613 hue-aware VT100 reverse-screen fix is retained.

	Version 0.612 introduced the GPU-owned, native-pixel phosphor
    reservoir. Live glyphs are rasterized as monochrome light into an
    RG16Float render target, a compute shader decays and retains energy in two
    R16Float textures, and sharp light and bloom derive from that light field.
    The CRT optics, native-pixel glyph atlas, terminal/parser, and preferences
    remain unchanged.

	Version 0.610 distinguishes automatic terminal wraps from genuine line
	breaks when copying selections. A one-byte-per-row wrap marker follows
	scrollback, resizing and alternate-screen operations so copying a long
	shell command no longer inserts spurious newlines. No changes to Metal.

	Version 0.609 allocates scrollback lines on demand (trimming invisible
	trailing blanks), and sizes primary and alternate screen
	storage to the active terminal instead of three 1024x1024 buffers.
	The native-size glyph atlas and visual effects remain unchanged.

	Version 0.602 removes the legacy self-installer. Phosphor is now built and
		distributed as a standard macOS application bundle inside a drag-to-install
		disk image, with persistent bundle metadata and icon resources.

		Version 0.603 caps the animated Metal clock at 30 FPS for lower compositor
		overhead, while preserving the rolling beam's time-based movement.

		Version 0.604 introduces quarter-point font sizes and saves them in profiles.

		Version 0.605 rasterizes glyphs at the display's actual backing resolution,
		uses grayscale Core Text antialiasing, and maps glyph texture pixels 1:1
		onto framebuffer pixels. Fractional-width terminal cells are cropped by at
		most one pixel rather than stretching and resampling their glyphs, preserving
		consistent stem thickness. Atlas rebuilds when moving between display scales.

		Version 0.608 renders separate narrow and wide native-pixel glyphs for
		fractional-width terminal cells. It never crops the rightmost column of
		a glyph to squeeze it into a narrower cell, preserving full strokes in
		characters such as w and m. All display passes share the same atlas.

		Version 0.607 draws connected box-drawing strokes directly at framebuffer
		pixel resolution, removing atlas-edge and fractional-cell cropping seams.
		It also gives the Font Size slider a cubic 8-48 pt response curve, with
		0.05-point size increments and inverse mapping for saved profiles.

		Version 0.606 provides 0.05-point font-size increments, aligns the Font Size
		value field with the other preferences, and rasterizes the common single-
		stroke box-drawing characters as edge-to-edge native-pixel geometry so
		adjacent horizontal/vertical runs do not develop gaps at fractional sizes.

		The shell is attached through a pseudo-terminal, and TERM is set to
		xterm-256color.

*/

#define _DARWIN_C_SOURCE

#include <Cocoa/Cocoa.h>
#include <CoreText/CoreText.h>
#include <QuartzCore/QuartzCore.h>
#include <Metal/Metal.h>
#include <MetalKit/MetalKit.h>
#include <MetalPerformanceShaders/MetalPerformanceShaders.h>
#include <simd/simd.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <fcntl.h>
#include <util.h>
#include <signal.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pwd.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include <math.h>

#define PHOSPHOR_INITIAL_COLS	80
#define PHOSPHOR_INITIAL_ROWS	24
#define PHOSPHOR_MAX_COLS		1024
#define PHOSPHOR_MAX_ROWS		1024
#define WINDOW_MARGIN		28.0
#define CURSOR_TYPE_UNDERSCORE	0
#define CURSOR_TYPE_BLOCK		1
#define MAX_ESCAPE_ARGS		16

static CGFloat g_phosphorHue = 28.0;
static CGFloat g_phosphorSaturation = 1.0;
static CGFloat g_phosphorIntensity = 1.4117647059;
static CGFloat g_bezelBrightness = 0.0;
static CGFloat g_screenGlow = 0.0;
static CGFloat g_textGlow = 0.4370000000;
static CGFloat g_textGlowRadius = 23.0;
static CGFloat g_rasterLineStrength = 0.0151033449;
static CGFloat g_rasterLineThickness = 0.4378823529;
static CGFloat g_rasterLineDensity = 2.0;
static CGFloat g_fontSize = 16.0;
static CGFloat g_phosphorPersistenceSeconds = 2.6713725490;
static CGFloat g_phosphorDecaySeconds = 0.8476470588;
static CGFloat g_cursorBlinkRate = 0.500;
static CGFloat g_cursorBrightness = 1.0;
static CGFloat g_boldIntensity = 1.30;
static CGFloat g_colorSeparation = 0.63;
static int g_cursorType = CURSOR_TYPE_BLOCK;
static int g_scrollbackLines = 10000;
static CGFloat g_cellWidth = 10.0;
static CGFloat g_cellHeight = 20.0;
static int g_initialCols = PHOSPHOR_INITIAL_COLS;
static int g_initialRows = PHOSPHOR_INITIAL_ROWS;

static int g_settingHue = 23;
static int g_settingSaturation = 255;
static CGFloat g_settingFontSize = 16.0;
static int g_settingFontKerning = 0;
static int g_settingIntensity = 148;
static int g_settingBezelBrightness = 0;
static int g_settingScreenGlow = 0;
static int g_settingTextGlow = 102;
static int g_settingTextGlowRadius = 23;
static int g_settingPersistence = 25;
static int g_settingRasterLines = 4;
static int g_settingRasterDensity = 2;
static int g_settingBeamLeadingEdge = 51;
static int g_settingBeamTrailingEdge = 128;
static int g_settingBeamSharpness = 255;
static int g_settingBeamSpeed = 128;
static int g_settingBeamIntensity = 128;
static int g_settingBeamOpacity = 128;
static int g_settingAcid = 0;
static int g_settingCursorType = 1;
static int g_settingCursorBrightness = 255;
static int g_settingCursorOpacity = 255;
static int g_settingBlinkRate = 500;
static int g_settingBoldIntensity = 255;
static int g_settingColorSeparation = 11;
static int g_settingGamma = 128;
static NSString *g_settingFontName = @"Menlo";
static NSString *g_appliedFontName = nil;

static int g_masterFd = -1;
static pid_t g_childPid = -1;
static struct termios g_savedTermios;
static bool g_haveSavedTermios = false;
static NSFileHandle *g_ptyHandle = nil;

static NSString *normalizedTerminalFontName(NSString *name)
{
	NSFont *font;

	/*
		"Menlo" is Phosphor's canonical built-in font. Preserve that exact name
		instead of normalizing it to a PostScript face such as Menlo-Regular.
		This keeps the Default profile on the exact pre-font-selector rendering
		path used by 0.380 and earlier.
	*/
	if (name == nil ||
		[name length] == 0 ||
		[name isEqualToString:@"Default (Menlo)"] ||
		[name isEqualToString:@"Menlo"] ||
		[name isEqualToString:@"Menlo-Regular"])
	{
		return @"Menlo";
	}

	font = [NSFont fontWithName:name size:16.0];
	if (font != nil && [font isFixedPitch])
	{
		return [font fontName];
	}

	return @"Menlo";
}

static void setTerminalFontName(NSString *name)
{
	g_settingFontName = normalizedTerminalFontName(name);
}

typedef struct Cell
{
	unichar ch;
	int fg;
	int bg;
	int fgUnseparated;
	int fgSeparated;
	int bgUnseparated;
	int bgSeparated;
	bool bold;
	bool underline;
	bool blink;
	bool reverse;
} Cell;

typedef struct Parser
{
	int state;
	char buffer[128];
	int length;
	int charsetTarget;
	uint32_t utf8Codepoint;
	int utf8Remaining;
} Parser;

typedef struct ScrollbackLine
{
	Cell *cells;
	int cols;
	int storedCols;
	bool wrapsToNext;  /* The next screen row continues this logical line. */
} ScrollbackLine;


@class PhosphorView;

typedef struct
{
	vector_float2 origin;
	vector_float2 size;
	vector_float2 uvOrigin;
	vector_float2 uvSize;
	float foregroundEnergy;
	float backgroundEnergy;
	float alpha;
	uint32_t flags;
} MetalCellInstance;

typedef struct
{
    vector_uint2 size;
    float elapsedSeconds;
    float decaySeconds;
    uint32_t historyValid;
    float depositStrength;
} MetalReservoirParams;

typedef struct
{
	vector_float2 viewportSize;
	vector_float2 atlasSize;
	float hue;
	float saturation;
	float intensity;
	float rasterStrength;
	float rasterThickness;
	float rasterDensity;
	float bezelBrightness;
	float screenGlow;
	float textGlow;
	float beamPosition;
	float beamStrength;
	float beamLeadPixels;
	float beamTrailPixels;
	float beamCorePixels;
	float beamOpacity;
	float beamSharpness;
	float backingScale;
} MetalFrameUniforms;

enum
{
	METAL_CELL_CURSOR_BLOCK = 1u << 1,
	METAL_CELL_CURSOR_UNDERSCORE = 1u << 2,
	METAL_CELL_UNDERLINE = 1u << 3,
	METAL_CELL_SELECTED = 1u << 5,
	/* Screen-space stroke rendering, independent of atlas tile/UV boundaries. */
	METAL_CELL_BOX = 1u << 6,
	METAL_CELL_BOX_HEAVY = 1u << 7,
	METAL_CELL_BOX_LEFT = 1u << 8,
	METAL_CELL_BOX_RIGHT = 1u << 9,
	METAL_CELL_BOX_UP = 1u << 10,
	METAL_CELL_BOX_DOWN = 1u << 11,
	/* Procedural Unicode Block Elements (U+2580 - U+259F). No font side bearings. */
	METAL_CELL_BLOCK_ELEMENT = 1u << 12,
	METAL_CELL_BLOCK_VALUE_SHIFT = 16
};

#define METAL_ATLAS_COLUMNS 64
#define METAL_ATLAS_BASE_GLYPHS 256
#define METAL_ATLAS_GUTTER 14

/*
	The Metal atlas includes the common Unicode ranges used by terminal UIs,
	progress meters, text previews, and vector displays.

	Slots:
	  0x0000-0x00ff  Latin-1 / legacy byte values
	  0x2000-0x206f  General Punctuation
	  0x2070-0x209f  Superscripts and Subscripts
	  0x2190-0x21ff  Arrows
	  0x2200-0x22ff  Mathematical Operators
	  0x2300-0x23ff  Miscellaneous Technical
	  0x2500-0x257f  Box Drawing
	  0x2580-0x259f  Block Elements
	  0x25a0-0x25ff  Geometric Shapes
	  0x2800-0x28ff  Braille Patterns
*/
#define METAL_PUNCTUATION_BASE       0x2000
#define METAL_SUPERSUB_BASE           0x2070
#define METAL_SUPERSUB_COUNT          0x0030
#define METAL_PUNCTUATION_COUNT      0x0070
#define METAL_ARROWS_BASE            0x2190
#define METAL_ARROWS_COUNT           0x0070
#define METAL_MATH_BASE              0x2200
#define METAL_MATH_COUNT             0x0100
#define METAL_TECHNICAL_BASE         0x2300
#define METAL_TECHNICAL_COUNT        0x0100
#define METAL_BOX_DRAWING_BASE       0x2500
#define METAL_BOX_DRAWING_COUNT      0x0080
#define METAL_BLOCK_ELEMENTS_BASE    0x2580
#define METAL_BLOCK_ELEMENTS_COUNT   0x0020
#define METAL_GEOMETRIC_BASE         0x25a0
#define METAL_GEOMETRIC_COUNT        0x0060
#define METAL_BRAILLE_BASE           0x2800
#define METAL_BRAILLE_COUNT          0x0100

#define METAL_PUNCTUATION_OFFSET      METAL_ATLAS_BASE_GLYPHS
#define METAL_SUPERSUB_OFFSET         (METAL_PUNCTUATION_OFFSET + METAL_PUNCTUATION_COUNT)
#define METAL_ARROWS_OFFSET           (METAL_SUPERSUB_OFFSET + METAL_SUPERSUB_COUNT)
#define METAL_MATH_OFFSET             (METAL_ARROWS_OFFSET + METAL_ARROWS_COUNT)
#define METAL_TECHNICAL_OFFSET        (METAL_MATH_OFFSET + METAL_MATH_COUNT)
#define METAL_BOX_DRAWING_OFFSET      (METAL_TECHNICAL_OFFSET + METAL_TECHNICAL_COUNT)
#define METAL_BLOCK_ELEMENTS_OFFSET   (METAL_BOX_DRAWING_OFFSET + METAL_BOX_DRAWING_COUNT)
#define METAL_GEOMETRIC_OFFSET        (METAL_BLOCK_ELEMENTS_OFFSET + METAL_BLOCK_ELEMENTS_COUNT)
#define METAL_BRAILLE_OFFSET          (METAL_GEOMETRIC_OFFSET + METAL_GEOMETRIC_COUNT)
#define METAL_ATLAS_GLYPH_COUNT       (METAL_BRAILLE_OFFSET + METAL_BRAILLE_COUNT)
#define METAL_ATLAS_ROWS              ((METAL_ATLAS_GLYPH_COUNT + METAL_ATLAS_COLUMNS - 1) / METAL_ATLAS_COLUMNS)

static NSUInteger metalGlyphIndexForCharacter(unichar ch)
{
	if (ch <= 0x00ff)
	{
		return (NSUInteger)ch;
	}

	if (ch >= METAL_PUNCTUATION_BASE &&
		ch < METAL_PUNCTUATION_BASE + METAL_PUNCTUATION_COUNT)
	{
		return METAL_PUNCTUATION_OFFSET +
			(NSUInteger)(ch - METAL_PUNCTUATION_BASE);
	}

	if (ch >= METAL_SUPERSUB_BASE &&
		ch < METAL_SUPERSUB_BASE + METAL_SUPERSUB_COUNT)
	{
		return METAL_SUPERSUB_OFFSET +
			(NSUInteger)(ch - METAL_SUPERSUB_BASE);
	}

	if (ch >= METAL_ARROWS_BASE &&
		ch < METAL_ARROWS_BASE + METAL_ARROWS_COUNT)
	{
		return METAL_ARROWS_OFFSET +
			(NSUInteger)(ch - METAL_ARROWS_BASE);
	}

	if (ch >= METAL_MATH_BASE &&
		ch < METAL_MATH_BASE + METAL_MATH_COUNT)
	{
		return METAL_MATH_OFFSET +
			(NSUInteger)(ch - METAL_MATH_BASE);
	}

	if (ch >= METAL_TECHNICAL_BASE &&
		ch < METAL_TECHNICAL_BASE + METAL_TECHNICAL_COUNT)
	{
		return METAL_TECHNICAL_OFFSET +
			(NSUInteger)(ch - METAL_TECHNICAL_BASE);
	}

	if (ch >= METAL_BOX_DRAWING_BASE &&
		ch < METAL_BOX_DRAWING_BASE + METAL_BOX_DRAWING_COUNT)
	{
		return METAL_BOX_DRAWING_OFFSET +
			(NSUInteger)(ch - METAL_BOX_DRAWING_BASE);
	}

	if (ch >= METAL_BLOCK_ELEMENTS_BASE &&
		ch < METAL_BLOCK_ELEMENTS_BASE + METAL_BLOCK_ELEMENTS_COUNT)
	{
		return METAL_BLOCK_ELEMENTS_OFFSET +
			(NSUInteger)(ch - METAL_BLOCK_ELEMENTS_BASE);
	}

	if (ch >= METAL_GEOMETRIC_BASE &&
		ch < METAL_GEOMETRIC_BASE + METAL_GEOMETRIC_COUNT)
	{
		return METAL_GEOMETRIC_OFFSET +
			(NSUInteger)(ch - METAL_GEOMETRIC_BASE);
	}

	if (ch >= METAL_BRAILLE_BASE &&
		ch < METAL_BRAILLE_BASE + METAL_BRAILLE_COUNT)
	{
		return METAL_BRAILLE_OFFSET +
			(NSUInteger)(ch - METAL_BRAILLE_BASE);
	}

	return (NSUInteger)'?';
}

static unichar metalCharacterForGlyphIndex(NSUInteger index)
{
	if (index < METAL_ATLAS_BASE_GLYPHS)
	{
		return (unichar)index;
	}

	if (index >= METAL_PUNCTUATION_OFFSET &&
		index < METAL_PUNCTUATION_OFFSET + METAL_PUNCTUATION_COUNT)
	{
		return (unichar)(METAL_PUNCTUATION_BASE +
			(index - METAL_PUNCTUATION_OFFSET));
	}

	if (index >= METAL_SUPERSUB_OFFSET &&
		index < METAL_SUPERSUB_OFFSET + METAL_SUPERSUB_COUNT)
	{
		return (unichar)(METAL_SUPERSUB_BASE +
			(index - METAL_SUPERSUB_OFFSET));
	}

	if (index >= METAL_ARROWS_OFFSET &&
		index < METAL_ARROWS_OFFSET + METAL_ARROWS_COUNT)
	{
		return (unichar)(METAL_ARROWS_BASE +
			(index - METAL_ARROWS_OFFSET));
	}

	if (index >= METAL_MATH_OFFSET &&
		index < METAL_MATH_OFFSET + METAL_MATH_COUNT)
	{
		return (unichar)(METAL_MATH_BASE +
			(index - METAL_MATH_OFFSET));
	}

	if (index >= METAL_TECHNICAL_OFFSET &&
		index < METAL_TECHNICAL_OFFSET + METAL_TECHNICAL_COUNT)
	{
		return (unichar)(METAL_TECHNICAL_BASE +
			(index - METAL_TECHNICAL_OFFSET));
	}

	if (index >= METAL_BOX_DRAWING_OFFSET &&
		index < METAL_BOX_DRAWING_OFFSET + METAL_BOX_DRAWING_COUNT)
	{
		return (unichar)(METAL_BOX_DRAWING_BASE +
			(index - METAL_BOX_DRAWING_OFFSET));
	}

	if (index >= METAL_BLOCK_ELEMENTS_OFFSET &&
		index < METAL_BLOCK_ELEMENTS_OFFSET + METAL_BLOCK_ELEMENTS_COUNT)
	{
		return (unichar)(METAL_BLOCK_ELEMENTS_BASE +
			(index - METAL_BLOCK_ELEMENTS_OFFSET));
	}

	if (index >= METAL_GEOMETRIC_OFFSET &&
		index < METAL_GEOMETRIC_OFFSET + METAL_GEOMETRIC_COUNT)
	{
		return (unichar)(METAL_GEOMETRIC_BASE +
			(index - METAL_GEOMETRIC_OFFSET));
	}

	if (index >= METAL_BRAILLE_OFFSET &&
		index < METAL_BRAILLE_OFFSET + METAL_BRAILLE_COUNT)
	{
		return (unichar)(METAL_BRAILLE_BASE +
			(index - METAL_BRAILLE_OFFSET));
	}

	return ' ';
}

/*
	Core Text fonts often leave side bearings around box-drawing glyphs.
	Those bearings become visible as regular one-pixel breaks when the Metal
	atlas is mapped 1:1 into fractional-width terminal cells. Rasterize the
	common single-stroke box characters to the *full* native-pixel cell bounds.
	Do not modify ordinary font glyphs, dashed lines, or special symbols.
*/
#define BOX_DRAW_LEFT  (1u << 0)
#define BOX_DRAW_RIGHT (1u << 1)
#define BOX_DRAW_UP    (1u << 2)
#define BOX_DRAW_DOWN  (1u << 3)

static unsigned int metalBoxDrawingDirections(unichar ch, bool *heavy)
{
	*heavy = false;
	switch (ch)
	{
		case 0x2500: return BOX_DRAW_LEFT | BOX_DRAW_RIGHT; /* ─ */
		case 0x2502: return BOX_DRAW_UP | BOX_DRAW_DOWN; /* │ */
		case 0x250c: return BOX_DRAW_RIGHT | BOX_DRAW_DOWN; /* ┌ */
		case 0x2510: return BOX_DRAW_LEFT | BOX_DRAW_DOWN; /* ┐ */
		case 0x2514: return BOX_DRAW_RIGHT | BOX_DRAW_UP; /* └ */
		case 0x2518: return BOX_DRAW_LEFT | BOX_DRAW_UP; /* ┘ */
		case 0x251c: return BOX_DRAW_UP | BOX_DRAW_DOWN | BOX_DRAW_RIGHT; /* ├ */
		case 0x2524: return BOX_DRAW_UP | BOX_DRAW_DOWN | BOX_DRAW_LEFT; /* ┤ */
		case 0x252c: return BOX_DRAW_LEFT | BOX_DRAW_RIGHT | BOX_DRAW_DOWN; /* ┬ */
		case 0x2534: return BOX_DRAW_LEFT | BOX_DRAW_RIGHT | BOX_DRAW_UP; /* ┴ */
		case 0x253c: return BOX_DRAW_LEFT | BOX_DRAW_RIGHT | BOX_DRAW_UP | BOX_DRAW_DOWN; /* ┼ */
		case 0x2574: return BOX_DRAW_LEFT;  /* ╴ */
		case 0x2575: return BOX_DRAW_UP;    /* ╵ */
		case 0x2576: return BOX_DRAW_RIGHT; /* ╶ */
		case 0x2577: return BOX_DRAW_DOWN;  /* ╷ */

		/* Use the same continuous-cell geometry with thicker heavy strokes. */
		case 0x2501: *heavy = true; return BOX_DRAW_LEFT | BOX_DRAW_RIGHT;
		case 0x2503: *heavy = true; return BOX_DRAW_UP | BOX_DRAW_DOWN;
		case 0x250f: *heavy = true; return BOX_DRAW_RIGHT | BOX_DRAW_DOWN;
		case 0x2513: *heavy = true; return BOX_DRAW_LEFT | BOX_DRAW_DOWN;
		case 0x2517: *heavy = true; return BOX_DRAW_RIGHT | BOX_DRAW_UP;
		case 0x251b: *heavy = true; return BOX_DRAW_LEFT | BOX_DRAW_UP;
		case 0x2523: *heavy = true; return BOX_DRAW_UP | BOX_DRAW_DOWN | BOX_DRAW_RIGHT;
		case 0x252b: *heavy = true; return BOX_DRAW_UP | BOX_DRAW_DOWN | BOX_DRAW_LEFT;
		case 0x2533: *heavy = true; return BOX_DRAW_LEFT | BOX_DRAW_RIGHT | BOX_DRAW_DOWN;
		case 0x253b: *heavy = true; return BOX_DRAW_LEFT | BOX_DRAW_RIGHT | BOX_DRAW_UP;
		case 0x254b: *heavy = true; return BOX_DRAW_LEFT | BOX_DRAW_RIGHT | BOX_DRAW_UP | BOX_DRAW_DOWN;
		case 0x2578: *heavy = true; return BOX_DRAW_LEFT;
		case 0x2579: *heavy = true; return BOX_DRAW_UP;
		case 0x257a: *heavy = true; return BOX_DRAW_RIGHT;
		case 0x257b: *heavy = true; return BOX_DRAW_DOWN;
		default: return 0;
	}
}

/* Encode the line topology for true framebuffer-space glyph rasterization.
   The same flags work in live text, selection overlays, and bloom. */
static uint32_t metalBoxDrawingFlagsForCharacter(unichar ch)
{
	bool heavy;
	unsigned int directions;
	uint32_t flags;

	directions = metalBoxDrawingDirections(ch, &heavy);
	if (directions == 0)
	{
		return 0u;
	}

	flags = METAL_CELL_BOX | (heavy ? METAL_CELL_BOX_HEAVY : 0u);
	if ((directions & BOX_DRAW_LEFT) != 0)
	{
		flags |= METAL_CELL_BOX_LEFT;
	}
	if ((directions & BOX_DRAW_RIGHT) != 0)
	{
		flags |= METAL_CELL_BOX_RIGHT;
	}
	if ((directions & BOX_DRAW_UP) != 0)
	{
		flags |= METAL_CELL_BOX_UP;
	}
	if ((directions & BOX_DRAW_DOWN) != 0)
	{
		flags |= METAL_CELL_BOX_DOWN;
	}
	return flags;
}

/*
	Unicode Block Elements must fill the complete snapped framebuffer cell.
	Core Text's glyph outlines can have bearings and incomplete vertical
	coverage, making continuous mosaic artwork look like separate tiles.
	Encode the Unicode subshape once; the GPU creates its exact pixel geometry.
*/
static uint32_t metalCellShapeFlagsForCharacter(unichar ch)
{
	uint32_t flags;

	flags = metalBoxDrawingFlagsForCharacter(ch);
	if (ch >= 0x2580 && ch <= 0x259f)
	{
		flags |= METAL_CELL_BLOCK_ELEMENT |
			((uint32_t)(ch - 0x2580) << METAL_CELL_BLOCK_VALUE_SHIFT);
	}
	return flags;
}

static bool metalRasterizeContinuousBoxGlyph(CGContextRef context, unichar ch,
	CGRect tile, CGFloat backingScale)
{
	bool heavy;
	unsigned int directions;
	CGFloat x;
	CGFloat y;
	CGFloat width;
	CGFloat height;
	CGFloat thickness;
	CGFloat strokeX;
	CGFloat strokeY;

	directions = metalBoxDrawingDirections(ch, &heavy);
	if (directions == 0)
	{
		return false;
	}

	x = CGRectGetMinX(tile);
	y = CGRectGetMinY(tile);
	width = CGRectGetWidth(tile);
	height = CGRectGetHeight(tile);
	thickness = MAX(1.0, round(backingScale * (heavy ? 2.0 : 1.0)));
	thickness = MIN(thickness, MIN(width, height));
	strokeX = floor((width - thickness) * 0.5);
	strokeY = floor((height - thickness) * 0.5);

	CGContextSetRGBFillColor(context, 1.0, 1.0, 1.0, 1.0);
	if ((directions & BOX_DRAW_LEFT) != 0)
	{
		CGContextFillRect(context, CGRectMake(x, y + strokeY,
			strokeX + thickness, thickness));
	}
	if ((directions & BOX_DRAW_RIGHT) != 0)
	{
		CGContextFillRect(context, CGRectMake(x + strokeX, y + strokeY,
			width - strokeX, thickness));
	}
	if ((directions & BOX_DRAW_UP) != 0)
	{
		CGContextFillRect(context, CGRectMake(x + strokeX, y + strokeY,
			thickness, height - strokeY));
	}
	if ((directions & BOX_DRAW_DOWN) != 0)
	{
		CGContextFillRect(context, CGRectMake(x + strokeX, y,
			thickness, strokeY + thickness));
	}
	return true;
}

static unichar metalDisplayCharacterForCharacter(unichar ch)
{
	/*
		Do not use checkerboard texture density to simulate brightness.  Metal can
		render a genuinely dim solid cell, so Unicode shade blocks become U+2588
		and their coverage is represented as beam energy.
	*/
	if (ch == 0x2591 || ch == 0x2592 || ch == 0x2593)
	{
		return 0x2588;
	}

	return ch;
}

static float metalGlyphCoverageForCharacter(unichar ch)
{
	switch (ch)
	{
		case 0x2591:
			return 0.035f;
		case 0x2592:
			return 0.18f;
		case 0x2593:
			return 0.52f;
		default:
			return 1.0f;
	}
}

static NSString *phosphorMetalShaderSource(void)
{
	return @"#include <metal_stdlib>\n"
		"using namespace metal;\n"
		"struct Cell { float2 origin; float2 size; float2 uvOrigin; float2 uvSize;"
		" float fg; float bg; float alpha; uint flags; };\n"
		"struct Uniforms { float2 viewportSize; float2 atlasSize; float hue;"
		" float saturation; float intensity; float rasterStrength;"
		" float rasterThickness; float rasterDensity; float bezelBrightness; float screenGlow; float textGlow;"
		" float beamPosition; float beamStrength; float beamLeadPixels; float beamTrailPixels; float beamCorePixels; float beamOpacity; float beamSharpness; float backingScale; };\n"
		"struct VOut { float4 position [[position]]; float2 uv; float2 local;"
		" float2 pixel; float2 cellSize; float fg; float bg; float alpha; uint flags; };\n"
		"float3 hsv2rgb(float3 c) { float4 K=float4(1.0,2.0/3.0,1.0/3.0,3.0);"
		" float3 p=abs(fract(c.xxx+K.xyz)*6.0-K.www);"
		" return c.z*mix(K.xxx,clamp(p-K.xxx,0.0,1.0),c.y); }\n"
		"float rollingBeam(float2 pixel,constant Uniforms &u) {"
		" float beamY=u.beamPosition;"
		" float dy=pixel.y-beamY;"
		" float lead=max(u.beamLeadPixels,1.0);"
		" float trail=max(u.beamTrailPixels,1.0);"
		" float core=max(u.beamCorePixels,1.0);"
		" /* Leading/trailing envelopes remain the exact 0.427 exponentials. */"
		" float shoulder=(dy<0.0)?exp(dy/trail):exp(-dy/lead);"
		" float hot=exp(-abs(dy)/core);"
		" /* Sharpness changes only the small apex around the beam lip. */"
		" float sharp=clamp(u.beamSharpness,0.0,1.0);"
		" float radius=max(core*4.0,1.0);"
		" float q=clamp(abs(dy)/radius,0.0,1.0);"
		" float rounded=1.0-smoothstep(0.0,1.0,q);"
		" float cusp=1.0-q;"
		" float apex=mix(rounded,cusp,sharp);"
		" float apexGain=mix(0.30,1.0,sharp);"
		" float shapedHot=hot*(1.0-apex+apex*apexGain);"
		" return clamp(shoulder*0.72+shapedHot*1.65,0.0,2.25)*u.beamStrength; }\n"
		"vertex VOut phosphor_vertex(uint vid [[vertex_id]], uint iid [[instance_id]],"
		" const device Cell *cells [[buffer(0)]], constant Uniforms &u [[buffer(1)]]) {"
		" const float2 corners[6]={float2(0,0),float2(1,0),float2(0,1),"
		" float2(0,1),float2(1,0),float2(1,1)}; Cell c=cells[iid];"
		" float2 q=corners[vid]; float2 px=c.origin+q*c.size;"
		" float2 ndc=float2((px.x/u.viewportSize.x)*2.0-1.0,"
		" 1.0-(px.y/u.viewportSize.y)*2.0); VOut o;"
		" o.position=float4(ndc,0,1); o.uv=c.uvOrigin+q*c.uvSize;"
		" o.local=q; o.pixel=px; o.cellSize=c.size; o.fg=c.fg; o.bg=c.bg; o.alpha=c.alpha;"
		" o.flags=c.flags; return o; }\n"
		/* Connected box strokes terminate at framebuffer pixel edges.
		   The normal atlas crop can omit a pixel at fractional cell sizes. */
		"float continuousBoxCoverage(float2 local,float2 cellSize,uint flags,float scale) {"
		" float2 size=max(cellSize,float2(1.0));"
		" float2 p=floor(local*size);"
		" bool heavy=(flags & 128u)!=0u;"
		" float thickness=max(1.0,round(scale*(heavy?2.0:1.0)));"
		" thickness=min(thickness,min(size.x,size.y));"
		" float cx=floor((size.x-thickness)*0.5);"
		" float cy=floor((size.y-thickness)*0.5);"
		" bool h=p.y>=cy && p.y<cy+thickness;"
		" bool v=p.x>=cx && p.x<cx+thickness;"
		" bool left=(flags & 256u)!=0u && p.x<cx+thickness;"
		" bool right=(flags & 512u)!=0u && p.x>=cx;"
		" bool up=(flags & 1024u)!=0u && p.y<cy+thickness;"
		" bool down=(flags & 2048u)!=0u && p.y>=cy;"
		" return ((h && (left || right)) || (v && (up || down)))?1.0:0.0; }\n"
		/* Draw terminal block elements as device-pixel cell geometry, not fonts.
		   This avoids seams from text side bearings and glyph ascent/descent. */
		"float continuousBlockCoverage(float2 local,float2 cellSize,uint flags) {"
		" float2 size=max(cellSize,float2(1.0));"
		" float2 p=floor(local*size);"
		" uint k=(flags>>16u)&31u;"
		" /* Full block, and density shades (whose energy is scaled on CPU). */"
		" if(k==8u || (k>=17u && k<=19u)) return 1.0;"
		" if(k==0u) return p.y<size.y*0.5 ? 1.0 : 0.0;" // upper half
		" if(k>=1u && k<=7u)"
		"  return p.y>=size.y*float(8u-k)/8.0 ? 1.0 : 0.0;" // lower eighths
		" if(k>=9u && k<=15u)"
		"  return p.x<size.x*float(16u-k)/8.0 ? 1.0 : 0.0;" // left eighths
		" if(k==16u) return p.x>=size.x*0.5 ? 1.0 : 0.0;" // right half
		" if(k==20u) return p.y<size.y/8.0 ? 1.0 : 0.0;" // upper eighth
		" if(k==21u) return p.x>=size.x*7.0/8.0 ? 1.0 : 0.0;" // right eighth
		" bool left=p.x<size.x*0.5;"
		" bool top=p.y<size.y*0.5;"
		" uint quadrants=0u;"
		" switch(k) {"
		"  case 22u: quadrants=4u; break;" // lower left
		"  case 23u: quadrants=8u; break;" // lower right
		"  case 24u: quadrants=1u; break;" // upper left
		"  case 25u: quadrants=13u; break;" // upper left, lower left/right
		"  case 26u: quadrants=9u; break;" // upper left, lower right
		"  case 27u: quadrants=7u; break;" // upper left/right, lower left
		"  case 28u: quadrants=11u; break;" // upper left/right, lower right
		"  case 29u: quadrants=2u; break;" // upper right
		"  case 30u: quadrants=6u; break;" // upper right, lower left
		"  case 31u: quadrants=14u; break;" // upper right, lower left/right
		"  default: return 0.0;"
		" }"
		" uint bit=top ? (left ? 1u : 2u) : (left ? 4u : 8u);"
		" return (quadrants&bit)!=0u ? 1.0 : 0.0; }\n"
		"fragment float4 phosphor_fragment(VOut in [[stage_in]],"
		" texture2d<float> atlas [[texture(0)]], sampler samp [[sampler(0)]],"
		" constant Uniforms &u [[buffer(1)]]) {"
		" float glyph=((in.flags & 4096u)!=0u) ?"
		" continuousBlockCoverage(in.local,in.cellSize,in.flags) :"
		" (((in.flags & 64u)!=0u) ?"
		" continuousBoxCoverage(in.local,in.cellSize,in.flags,u.backingScale)"
		" : atlas.sample(samp,in.uv).r);"
		" if ((in.flags & 2u)!=0u) glyph=1.0;"
		" if ((in.flags & 4u)!=0u) glyph=step(0.80,in.local.y);"
		" if ((in.flags & 8u)!=0u) glyph=max(glyph,step(0.88,in.local.y));"
		" float selectedGlyph=clamp(glyph,0.0,1.0);"
		" bool selection=(in.flags & 32u)!=0u;"
		" float energy=selection ? mix(1.0,0.0,selectedGlyph) :"
		"  mix(in.bg,in.fg,selectedGlyph);"
		" float3 phosphor=hsv2rgb(float3(u.hue/360.0,u.saturation,"
		" clamp(energy*u.intensity,0.0,1.0)));"
		" float rasterPeriod=max(u.rasterDensity,2.0);"
		" float rasterPhase=fmod(floor(in.position.y),rasterPeriod);"
		" float rasterMask=1.0-step(u.rasterThickness,rasterPhase);"
		" float scan=1.0-u.rasterStrength*rasterMask;"
		" float beam=rollingBeam(in.pixel,u);"
		" float lit=clamp(energy,0.0,1.0);"
		" phosphor*=1.0+beam*lit*2.80;"
		" phosphor+=phosphor*beam*lit*0.55;"
		" float a;"
		" if (selection) {"
		"  a=0.90;"
		" } else {"
		"  float backgroundPresent=step(0.001,in.bg);"
		"  a=in.alpha*max(selectedGlyph,backgroundPresent);"
		" }"
		" return float4(phosphor*scan,a); }\n"
		"struct BloomOut { float4 position [[position]]; float2 uv; };\n"
		"vertex BloomOut bloom_vertex(uint vid [[vertex_id]]) {"
		" const float2 p[6]={float2(-1,-1),float2(1,-1),float2(-1,1),"
		" float2(-1,1),float2(1,-1),float2(1,1)};"
		" const float2 uv[6]={float2(0,1),float2(1,1),float2(0,0),"
		" float2(0,0),float2(1,1),float2(1,0)};"
		" BloomOut o; o.position=float4(p[vid],0,1); o.uv=uv[vid]; return o; }\n"
		"float roundedBoxDistance(float2 p,float2 halfSize,float radius) {"
		" float2 q=abs(p)-halfSize+radius;"
		" return length(max(q,0.0))+min(max(q.x,q.y),0.0)-radius; }\n"
		"fragment float4 crt_background_fragment(BloomOut in [[stage_in]],"
		" constant Uniforms &u [[buffer(1)]]) {"
		" float2 px=in.uv*u.viewportSize;"
		" float glowAmount=clamp(u.screenGlow/5.0,0.0,1.0);"
		" float topFalloff=exp(-in.uv.y*1.85);"
		" float upperBloom=exp(-pow((in.uv.y-0.10)/0.34,2.0));"
		" float centerX=1.0-smoothstep(0.18,0.96,abs(in.uv.x-0.5)*2.0);"
		" float gradient=glowAmount*(0.58*topFalloff+0.42*upperBloom)*"
		"  (0.62+0.38*centerX);"
		" float3 phosphor=hsv2rgb(float3(u.hue/360.0,u.saturation,1.0));"
		" float noise=fract(sin(dot(floor(px),float2(12.9898,78.233)))*43758.5453);"
		" float dither=(noise-0.5)/255.0;"
		" float3 background=max(float3(0.0),phosphor*gradient*0.22+dither);"
		" /* Very faint beam visibility in otherwise black phosphor. */"
		" float beam=rollingBeam(px,u);"
		" float beamFloor=beam*u.beamOpacity;"
		" background+=phosphor*beamFloor;"
		" float2 center=u.viewportSize*0.5;"
		" float2 halfSize=max(center-float2(8.0),float2(1.0));"
		" float distance=roundedBoxDistance(px-center,halfSize,24.0);"
		" float border=1.0-smoothstep(0.0,2.2,abs(distance));"
		" float bezelAmount=clamp(u.bezelBrightness,0.0,1.0);"
		" float borderEnergy=pow(bezelAmount,1.10)*1.20;"
		" background+=phosphor*border*borderEnergy;"
		" return float4(background,1.0); }\n"
		"fragment float4 bloom_composite_fragment(BloomOut in [[stage_in]],"
		" texture2d<float> bloom [[texture(0)]], sampler samp [[sampler(0)]],"
		" constant Uniforms &u [[buffer(1)]]) {"
		" float4 b=bloom.sample(samp,in.uv);"
		" float strength=clamp(u.textGlow*1.85,0.0,1.85);"
		" return float4(b.rgb*strength,b.a*strength); }\n"
        /* 0.612: glyphs generate light, not persistent glyph objects. */
        "float reservoirGlyph(VOut in, texture2d<float> atlas, sampler samp, constant Uniforms &u) {"
        " float g=((in.flags & 4096u)!=0u) ?"
        " continuousBlockCoverage(in.local,in.cellSize,in.flags) :"
        " (((in.flags & 64u)!=0u) ?"
        " continuousBoxCoverage(in.local,in.cellSize,in.flags,u.backingScale)"
        " : atlas.sample(samp,in.uv).r);"
        " if ((in.flags & 2u)!=0u) g=1.0;"
        " if ((in.flags & 4u)!=0u) g=step(0.80,in.local.y);"
        " if ((in.flags & 8u)!=0u) g=max(g,step(0.88,in.local.y));"
        " return clamp(g,0.0,1.0); }\n"
        "fragment float4 reservoir_emission_fragment(VOut in [[stage_in]],"
        " texture2d<float> atlas [[texture(0)]], sampler samp [[sampler(0)]],"
        " constant Uniforms &u [[buffer(1)]]) {"
        " float glyph=reservoirGlyph(in,atlas,samp,u);"
        " bool selected=(in.flags & 32u)!=0u;"
        " float e=selected ? (1.0-glyph) : mix(in.bg,in.fg,glyph);"
        " float a=selected ? 0.90 : in.alpha*max(glyph,step(0.001,in.bg));"
        " /* Glow uses squared foreground energy, not the background. */"
        " float halo=pow(clamp(in.fg,0.0,1.0),2.10)*glyph;"
        " return float4(max(e,0.0),halo,0.0,a); }\n"
        /* A persistent texture holds the ENERGY, not the current character. */
        "struct ReservoirParams { uint2 size; float elapsedSeconds;"
        " float decaySeconds; uint historyValid; float depositStrength; };\n"
        "kernel void reservoir_decay_kernel("
        " texture2d<float,access::read> oldLight [[texture(0)]],"
        " texture2d<float,access::read> liveLight [[texture(1)]],"
        " texture2d<float,access::write> nextLight [[texture(2)]],"
        " constant ReservoirParams &p [[buffer(0)]],"
        " uint2 gid [[thread_position_in_grid]]) {"
        " if (gid.x>=p.size.x || gid.y>=p.size.y) return;"
        " float old=p.historyValid!=0u ? oldLight.read(gid).r : 0.0;"
        " float fade=exp(-p.elapsedSeconds/max(p.decaySeconds,0.0001));"
        " float next=max(old*fade,liveLight.read(gid).r*p.depositStrength);"
        " nextLight.write(float4(next>0.035?next:0.0,0,0,1),gid); }\n"
        "float reservoirLightAt(float2 pos,texture2d<float> live,"
        " texture2d<float> history) {"
        " uint2 p=uint2(pos);"
        " return max(live.read(p).r,history.read(p).r*0.72); }\n"
        "fragment float4 reservoir_display_fragment(BloomOut in [[stage_in]],"
        " texture2d<float> live [[texture(0)]],"
        " texture2d<float> history [[texture(1)]],"
        " constant Uniforms &u [[buffer(1)]]) {"
        " float2 px=in.position.xy;"
        " float energy=reservoirLightAt(px,live,history);"
        " if (energy<0.001) discard_fragment();"
        " float3 phosphor=hsv2rgb(float3(u.hue/360.0,u.saturation,"
        " clamp(energy*u.intensity,0.0,1.0)));"
        " float phase=fmod(floor(px.y),max(u.rasterDensity,2.0));"
        " float scan=1.0-u.rasterStrength*(1.0-step(u.rasterThickness,phase));"
        " float beam=rollingBeam(px,u);"
        " phosphor*=1.0+beam*energy*2.80;"
        " phosphor+=phosphor*beam*energy*0.55;"
        " return float4(phosphor*scan,1.0); }\n"
        "fragment float4 reservoir_bloom_fragment(BloomOut in [[stage_in]],"
        " texture2d<float> live [[texture(0)]],"
        " texture2d<float> history [[texture(1)]],"
        " constant Uniforms &u [[buffer(1)]]) {"
        " uint2 p=uint2(in.position.xy);"
        " float direct=live.read(p).r;"
        " float remaining=history.read(p).r*0.72;"
        " float emission=(direct>=remaining) ? live.read(p).g :"
        " pow(clamp(remaining,0.0,1.0),1.05);"
        " float beam=rollingBeam(in.position.xy,u);"
        " emission*=1.0+beam*3.75;"
        " float3 c=hsv2rgb(float3(u.hue/360.0,u.saturation,"
        " clamp(emission,0.0,1.0)));"
        " c*=1.0+beam*0.85;"
        " return float4(c,emission); }\n";
}

@interface PhosphorMetalDelegate : NSObject <MTKViewDelegate>
{
	PhosphorView *owner;
}
- (instancetype)initWithOwner:(PhosphorView *)newOwner;
@end

@interface PhosphorView : NSView
{
	/* Keep the existing row stride, but only allocate rows actually needed.
	   This preserves all existing grid indexing and row-move semantics. */
	Cell (*cells)[PHOSPHOR_MAX_COLS];
	Cell (*alternateCells)[PHOSPHOR_MAX_COLS];
	int screenRowCapacity;
	/* One byte per row: distinguishes automatic terminal wraps from hard LF. */
	unsigned char lineWrapped[PHOSPHOR_MAX_ROWS];
	unsigned char alternateLineWrapped[PHOSPHOR_MAX_ROWS];
	ScrollbackLine *scrollback;
	int scrollbackCapacity;
	int scrollbackCount;
	int scrollbackStart;
	int viewportOffset;
	int terminalCols;
	int terminalRows;
	Parser parser;
	int cursorX;
	int cursorY;
	int savedX;
	int savedY;
	int currentFg;
	int currentBg;
	int currentFgUnseparated;
	int currentFgSeparated;
	int currentBgUnseparated;
	int currentBgSeparated;
	bool currentBold;
	bool currentDim;
	bool currentUnderline;
	bool currentBlink;
	bool currentReverse;
	bool haveAlternateScreen;
	bool alternateCursorSaved;
	int alternateSavedX;
	int alternateSavedY;
	int alternateSavedFg;
	int alternateSavedBg;
	int alternateSavedFgUnseparated;
	int alternateSavedFgSeparated;
	int alternateSavedBgUnseparated;
	int alternateSavedBgSeparated;
	bool alternateSavedBold;
	bool alternateSavedDim;
	bool alternateSavedUnderline;
	bool alternateSavedBlink;
	bool alternateSavedReverse;
	bool alternateRenditionSaved;
	bool cursorShown;
	bool applicationCursorKeys;
	bool applicationKeypad;
	bool smoothScrollMode;
	bool screenReverseMode;
	bool newlineMode;
	bool insertMode;
	bool originMode;
	bool autoWrapMode;
	bool tabStops[PHOSPHOR_MAX_COLS];
	int savedFg;
	int savedBg;
	int savedFgUnseparated;
	int savedFgSeparated;
	int savedBgUnseparated;
	int savedBgSeparated;
	bool savedBold;
	bool savedDim;
	bool savedUnderline;
	bool savedBlink;
	bool savedReverse;
	bool savedOriginMode;
	bool savedAutoWrapMode;
	bool savedG0SpecialGraphics;
	bool savedG1SpecialGraphics;
	bool savedUseG1Charset;
	bool g0SpecialGraphics;
	bool g1SpecialGraphics;
	bool useG1Charset;
	int scrollTop;
	int scrollBottom;
	NSTimer *resizeTimer;
	NSTimer *cursorTimer;
	NSTimer *cursorResumeTimer;
	NSTimer *textBlinkTimer;
	bool displayFrameRequested;
	bool cursorVisible;
	bool textBlinkVisible;
	bool wrapPending;
	unichar lastPrintedChar;
	NSFont *terminalFont;
	bool hasSelection;
	bool selecting;
	int selectionStartX;
	int selectionStartLine;
	int selectionEndX;
	int selectionEndLine;
	CFTimeInterval lastOutputActivity;
	CFTimeInterval cursorOutputBurstStart;
	NSUInteger cursorOutputBurstBytes;
	bool cursorSuppressedForOutput;
	bool liveResizeActive;
	bool liveResizeCommitPending;
	bool liveResizePreserveBottomAnchor;
	int liveResizeCursorDistanceFromBottom;
	int liveResizeFrozenCursorX;
	int liveResizeFrozenCursorY;
	bool liveResizeFrozenCursorShown;
	bool liveResizeFrozenCursorVisible;
	bool liveResizeFrozenCursorSuppressed;
	MTKView *metalView;
	PhosphorMetalDelegate *metalDelegate;
	id<MTLDevice> metalDevice;
	id<MTLCommandQueue> metalCommandQueue;
	id<MTLRenderPipelineState> metalPipeline;
	id<MTLRenderPipelineState> metalLiveMaxPipeline;
	id<MTLRenderPipelineState> metalBackgroundPipeline;
	id<MTLRenderPipelineState> metalBloomCompositePipeline;
    /* GPU pixel textures own the persistence state; no CPU glyph ghosts. */
    id<MTLRenderPipelineState> metalEmissionMaxPipeline;
    id<MTLRenderPipelineState> metalEmissionOverPipeline;
    id<MTLRenderPipelineState> metalReservoirBloomPipeline;
    id<MTLRenderPipelineState> metalReservoirDisplayPipeline;
    id<MTLComputePipelineState> metalReservoirComputePipeline;
    id<MTLTexture> metalEmissionTexture;
    id<MTLTexture> metalReservoirTextures[2];
    NSUInteger metalReservoirWidth;
    NSUInteger metalReservoirHeight;
    int metalReservoirReadIndex;
    bool metalReservoirValid;
    bool metalReservoirNeedsReset;
    CFTimeInterval metalReservoirLastFrame;
    CFTimeInterval metalReservoirAnimateUntil;
	id<MTLTexture> metalBloomSourceTexture;
	id<MTLTexture> metalBloomBlurTexture;
	MPSImageGaussianBlur *metalBloomBlur;
	CGFloat metalBloomSigma;
	NSUInteger metalBloomWidth;
	NSUInteger metalBloomHeight;
	id<MTLTexture> metalGlyphAtlas;
	id<MTLSamplerState> metalSampler;
	id<MTLSamplerState> metalGlyphSampler;
	id<MTLBuffer> metalInstanceBuffer;
	NSUInteger metalInstanceCapacity;
	Cell *metalScrollRowCache;
	NSUInteger metalScrollRowCacheCapacity;
	int metalScrollCacheOffset;
	int metalScrollCacheRows;
	int metalScrollCacheCols;
	bool metalScrollCacheValid;
	NSUInteger metalAtlasTileWidth;
	NSUInteger metalAtlasTileHeight;
	NSUInteger metalAtlasNarrowCellWidth;
	NSUInteger metalAtlasWideCellWidth;
	CGFloat metalAtlasFontSize;
	CGFloat metalAtlasBackingScale;
	bool metalReady;
	bool metalFrameInFlight;
	double beamSweepPosition;
	CFTimeInterval beamSweepLastTime;
	bool beamSweepInitialized;
}

- (BOOL)ensureScreenRows:(int)requiredRows;
- (void)appendBytes:(const unsigned char *)bytes length:(NSUInteger)length;
- (void)sendStringToPty:(NSString *)string;
- (void)sendBytesToPty:(const char *)bytes length:(NSUInteger)length;
- (void)updatePtyWindowSize;
- (void)schedulePtyWindowSizeUpdate;
- (void)applyPtyWindowSizeUpdate:(NSTimer *)timer;
- (void)schedulePersistenceDisplay;
- (void)scheduleLiveRedraw;
- (void)wakeMetalRenderer;
- (void)resumeCursorAfterOutput:(NSTimer *)timer;
- (void)scheduleCursorResumeAfterOutput;
- (void)resetCursorBlinkForKeystroke;
- (void)resetScrollRegion;
- (void)pushScrollbackRow:(int)row;
- (BOOL)popNewestScrollbackLineInto:(Cell *)line cols:(int *)cols
	wrapped:(bool *)wrapped;
- (void)scrollUpInRegionFrom:(int)top to:(int)bottom count:(int)count;
- (void)scrollDownInRegionFrom:(int)top to:(int)bottom count:(int)count;
- (void)cellForEvent:(NSEvent *)event x:(int *)outX y:(int *)outY;
- (int)absoluteLineForDisplayRow:(int)y;
- (Cell *)cellAtAbsoluteLine:(int)line x:(int)x;
- (void)normalizedSelectionStartX:(int *)startX startLine:(int *)startLine
	endX:(int *)endX endLine:(int *)endLine;
- (NSString *)selectedText;
- (NSString *)selectedTextPreservingLineBreaks:(BOOL)preserveLineBreaks;
- (void)shiftSelectionForScrollFrom:(int)top to:(int)bottom
	count:(int)count upward:(BOOL)upward;
- (void)shiftSelectionForScrollbackEviction;
- (void)copySelectionToPasteboard;
- (void)copySelectionToPasteboardPreservingLineBreaks:(BOOL)preserveLineBreaks;
- (void)pasteFromPasteboard;
- (void)cut:(id)sender;
- (void)copy:(id)sender;
- (void)copyWithLineBreaks:(id)sender;
- (void)paste:(id)sender;
- (void)clearScreen;
- (void)clearScreenWithPersistence;
- (void)blankLine:(int)y;
- (void)indexDownWithSoftWrap:(bool)softWrap;
- (bool)absoluteLineWrapsToNext:(int)line;
- (void)newLine;
- (void)indexDown;
- (void)putChar:(unichar)ch;
- (void)eraseCharacters:(int)count;
- (void)deleteCharacters:(int)count;
- (void)eraseToEndOfLine;
- (void)eraseToStartOfLine;
- (void)eraseLine;
- (void)eraseScreenFromCursor;
- (void)eraseScreenToCursor;
- (void)clampCursor;
- (int)lastOccupiedRow;
- (void)beginLiveResizeSession;
- (void)endLiveResizeSession;
- (void)applySGR:(int *)args count:(int)count;
- (void)handleCSI:(char)finalChar;
- (void)processByte:(unsigned char)c;
- (void)executeEmbeddedControl:(unsigned char)c;
- (unichar)translateCharacter:(unsigned char)c;
- (void)rebuildRenderingResources;
- (void)refreshColorSeparationEnergies;
- (void)setupMetalRenderer;
- (void)rebuildMetalGlyphAtlas;
- (void)ensureMetalBloomTexturesForView:(MTKView *)view;
- (BOOL)ensureMetalReservoirTexturesForView:(MTKView *)view;
- (void)rebuildMetalBloomKernelIfNeeded;
- (void)invalidateMetalScrollRowCache;
- (void)updateMetalScrollRowCache;
- (Cell *)metalDisplayCellAtX:(int)x y:(int)y;
- (BOOL)drawMetalFrameInView:(MTKView *)view;
- (void)metalFramePresented;

@end

static void restoreTerminal(void)
{
	if (g_haveSavedTermios)
	{
		tcsetattr(STDIN_FILENO, TCSANOW, &g_savedTermios);
	}
}

static void terminateChild(void)
{
	if (g_childPid > 0)
	{
		kill(g_childPid, SIGHUP);
		g_childPid = -1;
	}
}

static void makeFdNonblocking(int fd)
{
	int flags;

	flags = fcntl(fd, F_GETFL, 0);
	if (flags >= 0)
	{
		fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	}
}

static void spawnShell(void)
{
	struct winsize ws;
	struct passwd *passwordEntry;
	char *shell;
	const char *shellName;
	char loginShellName[256];
	char localeEnvironment[128];
	char *argv[2];
	NSString *localeIdentifier;
	NSString *normalizedLocale;

	memset(&ws, 0, sizeof(ws));
	ws.ws_col = (unsigned short)g_initialCols;
	ws.ws_row = (unsigned short)g_initialRows;
	ws.ws_xpixel = (unsigned short)(g_initialCols * g_cellWidth);
	ws.ws_ypixel = (unsigned short)(g_initialRows * g_cellHeight);

	/* Prefer the login shell configured for the user's macOS account. */
	passwordEntry = getpwuid(getuid());
	if (passwordEntry != NULL && passwordEntry->pw_shell != NULL &&
		passwordEntry->pw_shell[0] != '\0')
	{
		shell = passwordEntry->pw_shell;
	}
	else
	{
		shell = getenv("SHELL");
		if (shell == NULL || shell[0] == '\0')
		{
			shell = "/bin/zsh";
		}
	}

	shellName = strrchr(shell, '/');
	if (shellName != NULL)
	{
		shellName++;
	}
	else
	{
		shellName = shell;
	}

	/* A leading dash in argv[0] requests normal login-shell startup. */
	snprintf(loginShellName, sizeof(loginShellName), "-%s", shellName);
	argv[0] = loginShellName;
	argv[1] = NULL;

	/* Finder-launched applications do not always inherit LANG or LC_CTYPE.
	   Build the same kind of UTF-8 locale value Terminal.app supplies, but
	   use it only when the corresponding variable is genuinely absent. */
	localeEnvironment[0] = '\0';
	localeIdentifier = [[NSLocale currentLocale] localeIdentifier];
	if (localeIdentifier != nil && [localeIdentifier length] > 0)
	{
		normalizedLocale = [localeIdentifier stringByReplacingOccurrencesOfString:@"-"
			withString:@"_"];
		if ([normalizedLocale rangeOfString:@"."].location == NSNotFound)
		{
			normalizedLocale = [normalizedLocale stringByAppendingString:@".UTF-8"];
		}
		snprintf(localeEnvironment, sizeof(localeEnvironment), "%s",
			[normalizedLocale UTF8String]);
	}

	g_childPid = forkpty(&g_masterFd, NULL, NULL, &ws);
	if (g_childPid < 0)
	{
		perror("forkpty");
		exit(1);
	}

	if (g_childPid == 0)
	{
		/* execv() deliberately preserves the complete inherited environment.
		   Never replace it with a short, hand-built envp array: variables such
		   as HOME, USER, LOGNAME, TMPDIR, SSH_AUTH_SOCK, locale settings, and
		   __CF_USER_TEXT_ENCODING are all significant on macOS. */
		setenv("TERM", "xterm-256color", 1);
		setenv("SHELL", shell, 1);
		setenv("TERM_PROGRAM", "Phosphor", 1);
		setenv("TERM_PROGRAM_VERSION", "0.619", 1);

		if (getenv("COLORTERM") == NULL)
		{
			setenv("COLORTERM", "truecolor", 1);
		}

		if (localeEnvironment[0] != '\0')
		{
			if (getenv("LANG") == NULL)
			{
				setenv("LANG", localeEnvironment, 1);
			}
			if (getenv("LC_CTYPE") == NULL && getenv("LC_ALL") == NULL)
			{
				setenv("LC_CTYPE", localeEnvironment, 1);
			}
		}

		execv(shell, argv);
		perror("execv");
		_exit(127);
	}

	makeFdNonblocking(g_masterFd);
}

static CGFloat clampCGFloat(CGFloat value, CGFloat low, CGFloat high)
{
	if (value < low)
	{
		return low;
	}
	if (value > high)
	{
		return high;
	}
	return value;
}

static NSColor *phosphorColorForIntensity(CGFloat intensity)
{
	CGFloat hue;
	CGFloat saturation;
	CGFloat value;
	CGFloat chroma;
	CGFloat hprime;
	CGFloat x;
	CGFloat m;
	CGFloat r1;
	CGFloat g1;
	CGFloat b1;
	CGFloat r;
	CGFloat g;
	CGFloat b;
	CGFloat a;

	intensity = clampCGFloat(intensity * g_phosphorIntensity, 0.0, 1.0);
	hue = fmod(g_phosphorHue, 360.0);
	if (hue < 0.0)
	{
		hue += 360.0;
	}
	saturation = clampCGFloat(g_phosphorSaturation, 0.0, 1.0);
	value = intensity;
	chroma = value * saturation;
	hprime = hue / 60.0;
	x = chroma * (1.0 - fabs(fmod(hprime, 2.0) - 1.0));
	r1 = 0.0;
	g1 = 0.0;
	b1 = 0.0;

	if (hprime < 1.0)
	{
		r1 = chroma;
		g1 = x;
	}
	else if (hprime < 2.0)
	{
		r1 = x;
		g1 = chroma;
	}
	else if (hprime < 3.0)
	{
		g1 = chroma;
		b1 = x;
	}
	else if (hprime < 4.0)
	{
		g1 = x;
		b1 = chroma;
	}
	else if (hprime < 5.0)
	{
		r1 = x;
		b1 = chroma;
	}
	else
	{
		r1 = chroma;
		b1 = x;
	}

	m = value - chroma;
	r = r1 + m;
	g = g1 + m;
	b = b1 + m;
	a = 0.18 + (0.82 * intensity);

	return [NSColor colorWithCalibratedRed:r green:g blue:b alpha:a];
}


static int clampInt(int value, int low, int high);

static CGFloat rgbToPhosphorEnergyWithSeparation(int red, int green, int blue,
	bool background, CGFloat separation)
{
	CGFloat r;
	CGFloat g;
	CGFloat b;
	CGFloat maximum;
	CGFloat minimum;
	CGFloat saturation;
	CGFloat luminance;
	CGFloat energy;

	r = (CGFloat)clampInt(red, 0, 255) / 255.0;
	g = (CGFloat)clampInt(green, 0, 255) / 255.0;
	b = (CGFloat)clampInt(blue, 0, 255) / 255.0;

	maximum = fmax(r, fmax(g, b));
	minimum = fmin(r, fmin(g, b));
	saturation = (maximum <= 0.0001) ? 0.0 : (maximum - minimum) / maximum;
	luminance = (0.2126 * r) + (0.7152 * g) + (0.0722 * b);
	separation = clampCGFloat(separation, 0.0, 1.0);

	/*
		Neutral colors must preserve the complete luminance range exactly:
		pure black remains 0.0 and pure white reaches 1.0.  There is no
		artificial foreground floor.

		For chromatic colors, color separation may still influence how much
		beam energy survives conversion to the selected phosphor hue, but the
		result remains continuous from zero.
	*/
	if (saturation <= 0.0001)
	{
		energy = luminance;
	}
	else
	{
		CGFloat separatedEnergy;

		separatedEnergy = luminance * (0.48 + (0.52 * saturation));
		if (background)
		{
			separatedEnergy *= 0.34 + (0.36 * saturation);
		}

		energy = (luminance * (1.0 - separation)) +
			(separatedEnergy * separation);
	}

	return clampCGFloat(energy, 0.0, 1.0);
}

static CGFloat rgbToPhosphorEnergy(int red, int green, int blue, bool background)
{
	return rgbToPhosphorEnergyWithSeparation(red, green, blue, background,
		g_colorSeparation);
}

static int interpolateSeparatedEnergy(int unseparated, int separated)
{
	CGFloat amount;

	amount = clampCGFloat(g_colorSeparation, 0.0, 1.0);
	return clampInt((int)lrint((CGFloat)unseparated +
		((CGFloat)(separated - unseparated) * amount)), 0, 255);
}

static void rgbEnergyPair(int red, int green, int blue, bool background,
	int *unseparated, int *separated)
{
	*unseparated = clampInt((int)lrint(
		rgbToPhosphorEnergyWithSeparation(red, green, blue, background, 0.0) *
		255.0), 0, 255);
	*separated = clampInt((int)lrint(
		rgbToPhosphorEnergyWithSeparation(red, green, blue, background, 1.0) *
		255.0), 0, 255);
}

static int xtermPaletteEnergy(int index, bool background)
{
	static const int ansiRgb[16][3] =
	{
		{ 0, 0, 0 }, { 205, 0, 0 }, { 0, 205, 0 }, { 205, 205, 0 },
		{ 0, 0, 238 }, { 205, 0, 205 }, { 0, 205, 205 }, { 229, 229, 229 },
		{ 127, 127, 127 }, { 255, 0, 0 }, { 0, 255, 0 }, { 255, 255, 0 },
		{ 92, 92, 255 }, { 255, 0, 255 }, { 0, 255, 255 }, { 255, 255, 255 }
	};
	int red;
	int green;
	int blue;
	CGFloat energy;

	index = clampInt(index, 0, 255);

	if (index < 16)
	{
		red = ansiRgb[index][0];
		green = ansiRgb[index][1];
		blue = ansiRgb[index][2];
	}
	else if (index < 232)
	{
		int cube;
		int rIndex;
		int gIndex;
		int bIndex;
		static const int levels[6] = { 0, 95, 135, 175, 215, 255 };

		cube = index - 16;
		rIndex = cube / 36;
		gIndex = (cube / 6) % 6;
		bIndex = cube % 6;
		red = levels[rIndex];
		green = levels[gIndex];
		blue = levels[bIndex];
	}
	else
	{
		int gray;

		gray = 8 + ((index - 232) * 10);
		red = gray;
		green = gray;
		blue = gray;
	}

	energy = rgbToPhosphorEnergy(red, green, blue, background);
	return clampInt((int)lrint(energy * 255.0), 0, 255);
}

static void xtermPaletteEnergyPair(int index, bool background,
	int *unseparated, int *separated)
{
	CGFloat oldSeparation;

	oldSeparation = g_colorSeparation;
	g_colorSeparation = 0.0;
	*unseparated = xtermPaletteEnergy(index, background);
	g_colorSeparation = 1.0;
	*separated = xtermPaletteEnergy(index, background);
	g_colorSeparation = oldSeparation;
}

/*
	Gamma reshapes foreground text brightness after ANSI/color-separation
	mapping. 128 is exactly neutral. Lower values lift dim text; higher values
	push dim text darker. True black and full intensity remain fixed endpoints.
*/
static int gammaAdjustedForegroundEnergy(int energy)
{
	double normalized;
	double gamma;

	energy = clampInt(energy, 0, 255);
	if (energy <= 0 || energy >= 255 || g_settingGamma == 128)
	{
		return energy;
	}

	if (g_settingGamma < 128)
	{
		gamma = 0.35 +
			(0.65 * ((double)g_settingGamma / 128.0));
	}
	else
	{
		gamma = 1.0 +
			(1.5 * ((double)(g_settingGamma - 128) / 127.0));
	}

	normalized = (double)energy / 255.0;
	return clampInt((int)lrint(pow(normalized, gamma) * 255.0), 0, 255);
}

static void updateFontMetrics(void)
{
	CGFloat kerningScale;

	g_fontSize = clampCGFloat(g_fontSize, 8.0, 48.0);

	/*
		Font Kerning controls the horizontal terminal-cell advance without
		changing the glyph's point size. 0 preserves the existing spacing exactly;
		negative values tighten characters and positive values spread them apart.
	*/
	kerningScale = 1.0 +
		((CGFloat)clampInt(g_settingFontKerning, -50, 50) / 100.0);

	g_cellWidth = g_fontSize * 0.625 * kerningScale;
	g_cellHeight = g_fontSize * 1.25;
}

static int clampInt(int value, int low, int high)
{
	if (value < low)
	{
		return low;
	}
	if (value > high)
	{
		return high;
	}
	return value;
}

static void applyIntegerControls(int hue, int saturation, CGFloat fontSize, int intensity, int bezelBrightness, int screenGlow, int textGlow, int textGlowRadius, int persistence, int rasterLines, int rasterDensity, int cursorType, int cursorBrightness, int blinkRate, int boldIntensity, int colorSeparation)
{
	g_settingHue = clampInt(hue, 0, 359);
	g_settingSaturation = clampInt(saturation, 0, 255);
	g_settingFontSize = clampCGFloat(round(fontSize * 20.0) / 20.0, 8.0, 72.0);
	g_settingIntensity = clampInt(intensity, 0, 255);
	g_settingBezelBrightness = clampInt(bezelBrightness, 0, 255);
	g_settingScreenGlow = clampInt(screenGlow, 0, 255);
	g_settingTextGlow = clampInt(textGlow, 0, 255);
	g_settingTextGlowRadius = clampInt(textGlowRadius, 1, 50);
	g_settingPersistence = clampInt(persistence, 0, 255);
	g_settingRasterLines = clampInt(rasterLines, 0, 255);
	g_settingRasterDensity = clampInt(rasterDensity, 2, 12);
	g_settingCursorType = clampInt(cursorType, CURSOR_TYPE_UNDERSCORE, CURSOR_TYPE_BLOCK);
	g_settingCursorBrightness = clampInt(cursorBrightness, 0, 255);
	g_settingBlinkRate = clampInt(blinkRate, 0, 5000);
	g_settingBoldIntensity = clampInt(boldIntensity, 0, 255);
	g_settingColorSeparation = clampInt(colorSeparation, 0, 255);

	g_phosphorHue = (CGFloat)clampInt(hue, 0, 359);
	g_cursorType = clampInt(cursorType, CURSOR_TYPE_UNDERSCORE, CURSOR_TYPE_BLOCK);
	g_cursorBrightness = (CGFloat)clampInt(cursorBrightness, 0, 255) / 255.0;
	g_cursorBlinkRate = ((CGFloat)clampInt(blinkRate, 0, 5000)) / 1000.0;

	/*
		Bold is rendered as additional beam energy, not as a bold font.
		0 keeps bold at normal intensity; 128 preserves the default boost;
		255 makes ANSI bold unmistakably hotter.
	*/
	g_boldIntensity = 1.0 + (0.60 * ((CGFloat)clampInt(boldIntensity, 0, 255) / 255.0));
	g_colorSeparation = (CGFloat)clampInt(colorSeparation, 0, 255) / 255.0;
	g_phosphorSaturation = (CGFloat)clampInt(saturation, 0, 255) / 255.0;
	g_fontSize = g_settingFontSize;

	/*
		Intensity and screen glow are centered so 128 preserves the phosphor-7 look.
		This gives useful headroom above the default without making 255 absurdly hot.
	*/
	g_phosphorIntensity = 2.0 * ((CGFloat)clampInt(intensity, 0, 255) / 255.0);
	g_bezelBrightness = (CGFloat)clampInt(bezelBrightness, 0, 255) / 255.0;
	/* Screen glow deliberately has substantially more headroom at the top end. */
	g_screenGlow = 5.0 * ((CGFloat)clampInt(screenGlow, 0, 255) / 255.0);
	g_textGlow = (CGFloat)clampInt(textGlow, 0, 255) / 255.0;
	g_textGlowRadius = (CGFloat)clampInt(textGlowRadius, 1, 50);

	/*
		Raster line control is intentionally non-linear. Low values should be
		visibly faint, while high values should become unmistakably heavy.
		128 preserves approximately the phosphor-11/12 default look.
	*/
	{
		CGFloat rasterValue;

		rasterValue = (CGFloat)clampInt(rasterLines, 0, 255) / 255.0;
		g_rasterLineStrength = 0.015 + (0.42 * rasterValue * rasterValue);
		g_rasterLineThickness = 0.10 + (0.85 * rasterValue);

		if (rasterLines <= 0)
		{
			g_rasterLineStrength = 0.0;
			g_rasterLineThickness = 0.0;
		}
	}
	g_rasterLineDensity = (CGFloat)clampInt(rasterDensity, 2, 12);

	if (g_phosphorIntensity < 0.02)
	{
		g_phosphorIntensity = 0.02;
	}

	/*
		Map the complete 1-255 persistence control onto an extended visible-lifetime
		range.  The low end is effectively immediate, the midpoint is the natural
		general-purpose CRT setting, and the maximum remains visibly present for
		about three seconds.  A mild power curve gives the center of the slider more
		useful resolution than a straight linear mapping.
	*/
	{
		CGFloat normalizedPersistence;

		normalizedPersistence = ((CGFloat)clampInt(persistence, 1, 255) - 1.0) / 254.0;
		g_phosphorPersistenceSeconds = 0.03 + (7.97 * pow(normalizedPersistence, 1.35));
		g_phosphorDecaySeconds = g_phosphorPersistenceSeconds / 3.20;
	}
}

static void printUsage(const char *program)
{
	fprintf(stderr, "Usage: %s [options]\n", program);
	fprintf(stderr, "  -g COLSxROWS     Initial terminal geometry, 1-1024 each. Default: 80x24\n");
	fprintf(stderr, "  -cl hue          Phosphor hue, 0-359. Default: 23\n");
	fprintf(stderr, "  -sa saturation   Color saturation, 0-255. Default: 255\n");
	fprintf(stderr, "  -fs font-size    Font size in points (0.05 steps). Default: 16\n");
	fprintf(stderr, "  -in intensity    Brightness, 0-255. Default: 168\n");
	fprintf(stderr, "  -ab screen-glow  Screen Glow, 0-255. Default: 0\n");
	fprintf(stderr, "  -tg text-glow    Text Glow strength, 0-255. Default: 102\n");
	fprintf(stderr, "  -gr radius       Text Glow radius, 1-50. Default: 23\n");
	fprintf(stderr, "  -sb lines        Scrollback lines to buffer. Default: 4000\n");
	fprintf(stderr, "  -ph persistence  Phosphor persistence, 0-255. Default: 25\n");
	fprintf(stderr, "  -rl raster-lines Raster line visibility, 0-255. Default: 4\n");
	fprintf(stderr, "  -ct cursor-type  Cursor type: 0 underscore, 1 block. Default: 1\n");
	fprintf(stderr, "  -cb brightness   Cursor brightness, 0-255. Default: 255\n");
	fprintf(stderr, "  -br blink-ms     Cursor blink interval in milliseconds, 0 disables blink. Default: 500\n");
	fprintf(stderr, "  -bo intensity    ANSI bold intensity, 0-255. Default: 255\n");
	fprintf(stderr, "  -cs separation   Color-to-intensity separation, 0-255. Default: 11\n");
	fprintf(stderr, "  -h, --help       Show this help text.\n");
}

static bool parseIntegerOption(const char *text, int *value)
{
	char *end;
	long parsed;

	if (text == NULL || text[0] == '\0')
	{
		return false;
	}

	errno = 0;
	parsed = strtol(text, &end, 10);
	if (errno != 0 || end == text || *end != '\0')
	{
		return false;
	}

	*value = (int)parsed;
	return true;
}

static bool parseGeometryOption(const char *text, int *cols, int *rows)
{
	char *end;
	long parsedCols;
	long parsedRows;

	if (text == NULL || text[0] == '\0')
	{
		return false;
	}

	errno = 0;
	parsedCols = strtol(text, &end, 10);
	if (errno != 0 || end == text || (*end != 'x' && *end != 'X'))
	{
		return false;
	}

	text = end + 1;
	if (*text == '\0')
	{
		return false;
	}

	errno = 0;
	parsedRows = strtol(text, &end, 10);
	if (errno != 0 || end == text || *end != '\0')
	{
		return false;
	}

	if (parsedCols < 1 || parsedCols > PHOSPHOR_MAX_COLS ||
		parsedRows < 1 || parsedRows > PHOSPHOR_MAX_ROWS)
	{
		return false;
	}

	*cols = (int)parsedCols;
	*rows = (int)parsedRows;
	return true;
}

static int requireIntegerArgument(int *index, int argc, char **argv)
{
	int value;

	if (*index + 1 >= argc)
	{
		fprintf(stderr, "%s requires a value.\n", argv[*index]);
		printUsage(argv[0]);
		exit(1);
	}

	(*index)++;
	if (!parseIntegerOption(argv[*index], &value))
	{
		fprintf(stderr, "%s requires an integer value.\n", argv[*index - 1]);
		printUsage(argv[0]);
		exit(1);
	}

	return value;
}

static void parseArguments(int argc, char **argv)
{
	int i;
	int value;
	int hue;
	int saturation;
	CGFloat fontSize;
	int intensity;
	int bezelBrightness;
	int screenGlow;
	int textGlow;
	int textGlowRadius;
	int persistence;
	int rasterLines;
	int rasterDensity;
	int cursorType;
	int cursorBrightness;
	int blinkRate;
	int boldIntensity;
	int colorSeparation;

	hue = 23;
	saturation = 255;
	fontSize = 16;
	intensity = 148;
	bezelBrightness = 0;
	screenGlow = 0;
	textGlow = 102;
	textGlowRadius = 23;
	persistence = 25;
	rasterLines = 4;
	rasterDensity = 2;
	cursorType = CURSOR_TYPE_BLOCK;
	cursorBrightness = 255;
	blinkRate = 500;
	boldIntensity = 255;
	colorSeparation = 11;

	i = 1;
	while (i < argc)
	{
		if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)
		{
			printUsage(argv[0]);
			exit(0);
		}
		else if (strcmp(argv[i], "-g") == 0)
		{
			if (i + 1 >= argc)
			{
				fprintf(stderr, "-g requires COLSxROWS.\n");
				printUsage(argv[0]);
				exit(1);
			}

			i++;
			if (!parseGeometryOption(argv[i], &g_initialCols, &g_initialRows))
			{
				fprintf(stderr,
					"Invalid geometry '%s'; use COLSxROWS with each value from 1 to 1024.\n",
					argv[i]);
				printUsage(argv[0]);
				exit(1);
			}
		}
		else if (strcmp(argv[i], "-cl") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			hue = clampInt(value, 0, 359);
		}
		else if (strcmp(argv[i], "-sa") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			saturation = clampInt(value, 0, 255);
		}
		else if (strcmp(argv[i], "-fs") == 0)
		{
			char *end;
			double parsed;

			if (++i >= argc)
			{
				fprintf(stderr, "-fs requires a point size (e.g. 11.25).\n");
				exit(1);
			}
			end = NULL;
			errno = 0;
			parsed = strtod(argv[i], &end);
			if (errno != 0 || end == argv[i] || *end != '\0' || !isfinite(parsed))
			{
				fprintf(stderr, "Invalid font size: %s\n", argv[i]);
				exit(1);
			}
			fontSize = clampCGFloat(round(parsed * 20.0) / 20.0, 8.0, 72.0);
		}
		else if (strcmp(argv[i], "-in") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			intensity = clampInt(value, 0, 255);
		}
		else if (strcmp(argv[i], "-ab") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			screenGlow = clampInt(value, 0, 255);
		}
		else if (strcmp(argv[i], "-bb") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			bezelBrightness = clampInt(value, 0, 255);
		}
		else if (strcmp(argv[i], "-tg") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			textGlow = clampInt(value, 0, 255);
		}
		else if (strcmp(argv[i], "-gr") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			textGlowRadius = clampInt(value, 1, 80);
		}
		else if (strcmp(argv[i], "-sb") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			g_scrollbackLines = clampInt(value, 0, 250000);
		}
		else if (strcmp(argv[i], "-ph") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			persistence = clampInt(value, 0, 255);
		}
		else if (strcmp(argv[i], "-rl") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			rasterLines = clampInt(value, 0, 255);
		}
		else if (strcmp(argv[i], "-rd") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			rasterDensity = clampInt(value, 2, 12);
		}
		else if (strcmp(argv[i], "-ct") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			cursorType = clampInt(value, CURSOR_TYPE_UNDERSCORE, CURSOR_TYPE_BLOCK);
		}
		else if (strcmp(argv[i], "-cb") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			cursorBrightness = clampInt(value, 0, 255);
		}
		else if (strcmp(argv[i], "-br") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			blinkRate = clampInt(value, 0, 5000);
		}
		else if (strcmp(argv[i], "-bo") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			boldIntensity = clampInt(value, 0, 255);
		}
		else if (strcmp(argv[i], "-cs") == 0)
		{
			value = requireIntegerArgument(&i, argc, argv);
			colorSeparation = clampInt(value, 0, 255);
		}
		else if (strncmp(argv[i], "-psn_", 5) == 0)
		{
			/* Finder launch token used by some macOS releases. */
		}
		else
		{
			fprintf(stderr, "Unknown option: %s\n", argv[i]);
			printUsage(argv[0]);
			exit(1);
		}

		i++;
	}

	applyIntegerControls(hue, saturation, fontSize, intensity, bezelBrightness, screenGlow, textGlow, textGlowRadius, persistence, rasterLines, rasterDensity, cursorType, cursorBrightness, blinkRate, boldIntensity, colorSeparation);
	updateFontMetrics();
}


@implementation PhosphorMetalDelegate

- (instancetype)initWithOwner:(PhosphorView *)newOwner
{
	self = [super init];
	if (self)
	{
		owner = newOwner;
	}
	return self;
}

- (void)mtkView:(MTKView *)view drawableSizeWillChange:(CGSize)size
{
	(void)view;
	(void)size;
}

- (void)drawInMTKView:(MTKView *)view
{
	if ([owner drawMetalFrameInView:view])
	{
		[owner metalFramePresented];
	}
}

@end

/*
	Edge-to-edge snapping makes the x+1 boundary of cell x exactly equal the
	x boundary of its neighbor. Independent rounding of the nominal width used
	to introduce one-pixel overlaps/gaps at fractional font sizes.
*/
static float metalCellPixelWidthAtX(int x, float scale)
{
	return roundf((float)(WINDOW_MARGIN + (x + 1) * g_cellWidth) * scale) -
		roundf((float)(WINDOW_MARGIN + x * g_cellWidth) * scale);
}

static float metalCellPixelHeightAtY(int y, float scale)
{
	return roundf((float)(WINDOW_MARGIN + (y + 1) * g_cellHeight) * scale) -
		roundf((float)(WINDOW_MARGIN + y * g_cellHeight) * scale);
}

/*
	Fractional font sizes alternate between two physical cell widths. Each
	glyph has independently rasterized narrow/wide variants in the atlas.
	Selecting the matching native-pixel bitmap avoids right-side clipping
	and does not resample the font's antialiased strokes.
*/
static float metalGlyphAtlasXOffset(float pixelWidth, NSUInteger narrowWidth,
	NSUInteger wideWidth)
{
	/* When both snapped widths are identical, only one variant exists. */
	return (float)METAL_ATLAS_GUTTER +
		((wideWidth > narrowWidth && pixelWidth > (float)narrowWidth + 0.5f) ?
		 (float)(narrowWidth + METAL_ATLAS_GUTTER) : 0.0f);
}

@implementation PhosphorView

/*
	Phosphor stores only the terminal rows required by the current geometry.
	Pixel persistence belongs exclusively to Metal's two image textures.

	The 1024-column row stride is retained deliberately: it allows every
	existing memcpy/memmove/resize path to work without rewriting the terminal
	model. Only visible rows (+ modest growth headroom) are backed by memory.
*/
- (BOOL)ensureScreenRows:(int)requiredRows
{
	Cell (*newCells)[PHOSPHOR_MAX_COLS];
	Cell (*newAlternate)[PHOSPHOR_MAX_COLS];
	int capacity;

	if (requiredRows <= screenRowCapacity)
	{
		return YES;
	}
	if (requiredRows < 1 || requiredRows > PHOSPHOR_MAX_ROWS)
	{
		return NO;
	}

	capacity = ((requiredRows + 31) / 32) * 32;
	if (capacity > PHOSPHOR_MAX_ROWS)
	{
		capacity = PHOSPHOR_MAX_ROWS;
	}

	newCells = calloc((size_t)capacity, sizeof(*newCells));
	newAlternate = calloc((size_t)capacity, sizeof(*newAlternate));
	if (newCells == NULL || newAlternate == NULL)
	{
		free(newCells);
		free(newAlternate);
		return NO;
	}

	/* New rows must be blank terminal cells, not zero-valued NUL glyphs. */
	{
		for (int y = screenRowCapacity; y < capacity; y++)
		{
			for (int x = 0; x < PHOSPHOR_MAX_COLS; x++)
			{
				newCells[y][x].ch = ' ';
				newCells[y][x].fg = 255;
				newCells[y][x].fgUnseparated = 255;
				newCells[y][x].fgSeparated = 255;
				newAlternate[y][x] = newCells[y][x];
			}
		}
	}

	if (screenRowCapacity > 0)
	{
		memcpy(newCells, cells,
			(size_t)screenRowCapacity * sizeof(*newCells));
		memcpy(newAlternate, alternateCells,
			(size_t)screenRowCapacity * sizeof(*newAlternate));
	}

	free(cells);
	free(alternateCells);
	cells = newCells;
	alternateCells = newAlternate;
	screenRowCapacity = capacity;
	return YES;
}

- (instancetype)initWithFrame:(NSRect)frame
{
	self = [super initWithFrame:frame];
	if (self)
	{
		[self setWantsLayer:YES];
		self.layer.contentsScale = NSScreen.mainScreen.backingScaleFactor;
		self.layer.backgroundColor = [[NSColor blackColor] CGColor];

				lastOutputActivity = 0.0;
		cursorSuppressedForOutput = false;
		liveResizeActive = false;
		liveResizeCommitPending = false;
		liveResizePreserveBottomAnchor = false;
		liveResizeCursorDistanceFromBottom = 0;
		liveResizeFrozenCursorX = 0;
		liveResizeFrozenCursorY = 0;
		liveResizeFrozenCursorShown = false;
		liveResizeFrozenCursorVisible = false;
		liveResizeFrozenCursorSuppressed = false;
		metalView = nil;
		metalDelegate = nil;
		metalDevice = nil;
		metalCommandQueue = nil;
		metalPipeline = nil;
		metalBackgroundPipeline = nil;
		metalBloomCompositePipeline = nil;
        metalEmissionMaxPipeline = nil;
        metalEmissionOverPipeline = nil;
        metalReservoirBloomPipeline = nil;
        metalReservoirDisplayPipeline = nil;
        metalReservoirComputePipeline = nil;
        metalEmissionTexture = nil;
        metalReservoirTextures[0] = nil;
        metalReservoirTextures[1] = nil;
        metalReservoirWidth = 0;
        metalReservoirHeight = 0;
        metalReservoirReadIndex = 0;
        metalReservoirValid = false;
        metalReservoirNeedsReset = false;
        metalReservoirLastFrame = 0.0;
        metalReservoirAnimateUntil = 0.0;
		metalBloomSourceTexture = nil;
		metalBloomBlurTexture = nil;
		metalBloomBlur = nil;
		metalBloomSigma = 0.0;
		metalBloomWidth = 0;
		metalBloomHeight = 0;
		metalGlyphAtlas = nil;
		metalSampler = nil;
		metalGlyphSampler = nil;
		metalInstanceBuffer = nil;
		metalInstanceCapacity = 0;
		metalScrollRowCache = NULL;
		metalScrollRowCacheCapacity = 0;
		metalScrollCacheOffset = 0;
		metalScrollCacheRows = 0;
		metalScrollCacheCols = 0;
		metalScrollCacheValid = false;
		metalAtlasTileWidth = 0;
		metalAtlasTileHeight = 0;
		metalAtlasNarrowCellWidth = 0;
		metalAtlasWideCellWidth = 0;
		metalAtlasFontSize = 0.0;
		metalAtlasBackingScale = 0.0;
		metalReady = false;
		metalFrameInFlight = false;
		beamSweepPosition = 0.0;
		beamSweepLastTime = CACurrentMediaTime();
		beamSweepInitialized = false;
		if ([normalizedTerminalFontName(g_settingFontName) isEqualToString:@"Menlo"])
		{
			terminalFont = [[NSFont fontWithName:@"Menlo" size:g_fontSize] retain];
		}
		else
		{
			terminalFont = [[NSFont fontWithName:
				normalizedTerminalFontName(g_settingFontName)
				size:g_fontSize] retain];
		}
		if (terminalFont == nil)
		{
			terminalFont = [[NSFont userFixedPitchFontOfSize:g_fontSize] retain];
		}
		if (terminalFont == nil)
		{
			terminalFont = [[NSFont systemFontOfSize:g_fontSize] retain];
		}

		cursorX = 0;
		cursorY = 0;
		savedX = 0;
		savedY = 0;
		currentFg = 192;
		currentBg = 0;
		currentFgUnseparated = 192;
		currentFgSeparated = 192;
		currentBgUnseparated = 0;
		currentBgSeparated = 0;
		currentBold = false;
		currentDim = false;
		currentUnderline = false;
		currentBlink = false;
		currentReverse = false;
		haveAlternateScreen = false;
		alternateCursorSaved = false;
		alternateSavedX = 0;
		alternateSavedY = 0;
		alternateSavedFg = 192;
		alternateSavedBg = 0;
		alternateSavedFgUnseparated = 192;
		alternateSavedFgSeparated = 192;
		alternateSavedBgUnseparated = 0;
		alternateSavedBgSeparated = 0;
		alternateSavedBold = false;
		alternateSavedDim = false;
		alternateSavedUnderline = false;
		alternateSavedBlink = false;
		alternateSavedReverse = false;
		alternateRenditionSaved = false;
		cursorShown = true;
		applicationCursorKeys = false;
		applicationKeypad = false;
		smoothScrollMode = false;
		screenReverseMode = false;
		newlineMode = false;
		insertMode = false;
		originMode = false;
		autoWrapMode = true;
		for (int tabIndex = 0; tabIndex < PHOSPHOR_MAX_COLS; tabIndex++)
		{
			tabStops[tabIndex] = (tabIndex > 0 && (tabIndex % 8) == 0);
		}
		savedFg = 192;
		savedBg = 0;
		savedFgUnseparated = 192;
		savedFgSeparated = 192;
		savedBgUnseparated = 0;
		savedBgSeparated = 0;
		savedBold = false;
		savedDim = false;
		savedUnderline = false;
		savedBlink = false;
		savedReverse = false;
		savedOriginMode = false;
		savedAutoWrapMode = true;
		savedG0SpecialGraphics = false;
		savedG1SpecialGraphics = false;
		savedUseG1Charset = false;
		g0SpecialGraphics = false;
		g1SpecialGraphics = false;
		useG1Charset = false;
		parser.charsetTarget = 0;
		scrollTop = 0;
		scrollBottom = g_initialRows - 1;
		cursorVisible = true;
		textBlinkVisible = true;
		displayFrameRequested = true;
		wrapPending = false;
		lastPrintedChar = 0;
		parser.state = 0;
		parser.length = 0;
		parser.utf8Codepoint = 0;
		parser.utf8Remaining = 0;
		terminalCols = g_initialCols;
		terminalRows = g_initialRows;
		if (![self ensureScreenRows:terminalRows])
		{
			fprintf(stderr, "Phosphor: unable to allocate terminal screen\n");
			exit(1);
		}
		scrollbackCapacity = g_scrollbackLines;
		scrollbackCount = 0;
		scrollbackStart = 0;
		viewportOffset = 0;
		scrollback = NULL;
		if (scrollbackCapacity > 0)
		{
			scrollback = calloc((size_t)scrollbackCapacity, sizeof(ScrollbackLine));
		}

		[self clearScreen];

		resizeTimer = nil;
		cursorResumeTimer = nil;
		cursorSuppressedForOutput = false;
		cursorOutputBurstStart = 0.0;
		cursorOutputBurstBytes = 0;

		if (g_cursorBlinkRate > 0.0)
		{
			cursorTimer = [NSTimer scheduledTimerWithTimeInterval:g_cursorBlinkRate
				target:self
				selector:@selector(cursorTimer:)
				userInfo:nil
				repeats:YES];
		}
		else
		{
			cursorTimer = nil;
			cursorVisible = true;
		}

		textBlinkTimer = [NSTimer scheduledTimerWithTimeInterval:0.50
			target:self
			selector:@selector(textBlinkTimer:)
			userInfo:nil
			repeats:YES];

		{
			/*
				The view underneath Metal must have a deterministic black backing.
				During live growth, AppKit/Core Animation may expose newly added
				pixels before Metal has presented the next drawable. Without an
				explicit backing fill, stale window-server pixels can momentarily
				appear there as duplicated terminal contents.
			*/
			[self setWantsLayer:YES];
			self.layer.opaque = YES;
			self.layer.backgroundColor =
				[[NSColor blackColor] CGColor];

			[self setupMetalRenderer];
		}
	}

	return self;
}

- (BOOL)isFlipped
{
	return YES;
}

- (BOOL)acceptsFirstResponder
{
	return YES;
}

- (void)viewDidMoveToWindow
{
	[super viewDidMoveToWindow];
	[[self window] makeFirstResponder:self];

	/*
		Keep the backing layers synchronized with whichever display currently owns
		the window.
	*/
	if ([self window] != nil)
	{
		CGFloat backingScale;

		backingScale = [[self window] backingScaleFactor];
		if (backingScale <= 0.0)
		{
			backingScale = 1.0;
		}

		self.layer.contentsScale = backingScale;
		if (metalView != nil)
		{
			metalView.layer.contentsScale = backingScale;
			[metalView setDrawableSize:CGSizeMake(
				MAX(1.0, round([metalView bounds].size.width * backingScale)),
				MAX(1.0, round([metalView bounds].size.height * backingScale)))];
			if (metalReady && fabs(metalAtlasBackingScale - backingScale) > 0.01)
			{
				[self rebuildMetalGlyphAtlas];
				[self scheduleLiveRedraw];
			}
		}
	}
}

- (void)viewDidChangeBackingProperties
{
	CGFloat backingScale;

	[super viewDidChangeBackingProperties];

	/*
		Moving a window between displays can change the backing scale without
		changing the logical Cocoa window size. Update layer/drawable pixel
		dimensions atomically so the next Metal frame uses the same fixed-size
		character cells at the new display scale.
	*/
	backingScale = ([self window] != nil) ?
		[[self window] backingScaleFactor] : 1.0;
	if (backingScale <= 0.0)
	{
		backingScale = 1.0;
	}

	self.layer.contentsScale = backingScale;

	if (metalView != nil)
	{
		[CATransaction begin];
		[CATransaction setDisableActions:YES];

		metalView.layer.contentsScale = backingScale;
		[metalView setDrawableSize:CGSizeMake(
			MAX(1.0, round([metalView bounds].size.width * backingScale)),
			MAX(1.0, round([metalView bounds].size.height * backingScale)))];

		[CATransaction commit];

		/* Keep the atlas raster matched to the new display's pixel density. */
		if (metalReady && fabs(metalAtlasBackingScale - backingScale) > 0.01)
		{
			[self rebuildMetalGlyphAtlas];
		}

		/*
			Bloom textures are lazily recreated from drawableSize on the next frame.
		*/
		[self scheduleLiveRedraw];
	}
}

- (void)cellForEvent:(NSEvent *)event x:(int *)outX y:(int *)outY
{
	NSPoint point;
	int x;
	int y;

	point = [self convertPoint:[event locationInWindow] fromView:nil];
	x = (int)floor((point.x - WINDOW_MARGIN) / g_cellWidth);
	y = (int)floor((point.y - WINDOW_MARGIN) / g_cellHeight);

	if (x < 0)
	{
		x = 0;
	}
	if (y < 0)
	{
		y = 0;
	}
	if (x >= terminalCols)
	{
		x = terminalCols - 1;
	}
	if (y >= terminalRows)
	{
		y = terminalRows - 1;
	}

	*outX = x;
	*outY = y;
}

- (int)absoluteLineForDisplayRow:(int)y
{
	return scrollbackCount - viewportOffset + y;
}

- (Cell *)cellAtAbsoluteLine:(int)line x:(int)x
{
	int liveRow;

	if (x < 0 || x >= terminalCols ||
		line < 0 || line >= scrollbackCount + terminalRows)
	{
		return NULL;
	}

	if (line < scrollbackCount)
	{
		return [self scrollbackCellAtHistoryIndex:line x:x];
	}

	liveRow = line - scrollbackCount;
	if (liveRow < 0 || liveRow >= terminalRows)
	{
		return NULL;
	}

	return &cells[liveRow][x];
}

- (void)normalizedSelectionStartX:(int *)startX startLine:(int *)startLine
	endX:(int *)endX endLine:(int *)endLine
{
	long long a;
	long long b;

	a = (long long)selectionStartLine * (long long)terminalCols +
		(long long)selectionStartX;
	b = (long long)selectionEndLine * (long long)terminalCols +
		(long long)selectionEndX;

	if (a <= b)
	{
		*startX = selectionStartX;
		*startLine = selectionStartLine;
		*endX = selectionEndX;
		*endLine = selectionEndLine;
	}
	else
	{
		*startX = selectionEndX;
		*startLine = selectionEndLine;
		*endX = selectionStartX;
		*endLine = selectionStartLine;
	}
}

- (bool)absoluteLineWrapsToNext:(int)line
{
	int row;
	int slot;

	if (line < 0 || line >= scrollbackCount + terminalRows)
	{
		return false;
	}
	if (line < scrollbackCount)
	{
		if (scrollback == NULL || scrollbackCapacity <= 0)
		{
			return false;
		}
		slot = (scrollbackStart + line) % scrollbackCapacity;
		return scrollback[slot].wrapsToNext;
	}

	row = line - scrollbackCount;
	return lineWrapped[row] != 0;
}

- (NSString *)selectedText
{
	return [self selectedTextPreservingLineBreaks:NO];
}

- (NSString *)selectedTextPreservingLineBreaks:(BOOL)preserveLineBreaks
{
	NSMutableString *string;
	int startX;
	int startLine;
	int endX;
	int endLine;
	int line;
	int x;

	if (!hasSelection)
	{
		return @"";
	}

	[self normalizedSelectionStartX:&startX startLine:&startLine
		endX:&endX endLine:&endLine];

	string = [NSMutableString string];

	for (line = startLine; line <= endLine; line++)
	{
		int left;
		int right;
		int lastNonSpace;
		bool softWrap;

		left = (line == startLine) ? startX : 0;
		right = (line == endLine) ? endX : terminalCols - 1;
		softWrap = (line != endLine && [self absoluteLineWrapsToNext:line]);
		lastNonSpace = right;

		/* On a soft-wrapped line, trailing spaces are real input; don't
		   strip them before joining the next physical row. */
		while (!softWrap && lastNonSpace >= left)
		{
			Cell *cell;

			cell = [self cellAtAbsoluteLine:line x:lastNonSpace];
			if (cell != NULL && cell->ch != ' ')
			{
				break;
			}
			lastNonSpace--;
		}

		for (x = left; x <= lastNonSpace; x++)
		{
			Cell *cell;
			unichar ch;

			cell = [self cellAtAbsoluteLine:line x:x];
			ch = (cell != NULL) ? cell->ch : ' ';
			[string appendString:
				[NSString stringWithCharacters:&ch length:1]];
		}

		/* The default copy operation is intentionally a single logical
		   line, irrespective of how the output was painted on-screen.
		   Only the explicit preserve mode emits hard line breaks. */
		if (preserveLineBreaks && line != endLine && !softWrap)
		{
			[string appendString:@"\n"];
		}
	}

	return string;
}

- (void)shiftSelectionForScrollFrom:(int)top to:(int)bottom
	count:(int)count upward:(BOOL)upward
{
	int *selectionLines[2];
	int liveBase;
	bool selectionEndpointLost;

	if (count <= 0 || top > bottom)
	{
		return;
	}

	liveBase = scrollbackCount;
	selectionEndpointLost = false;
	selectionLines[0] = &selectionStartLine;
	selectionLines[1] = &selectionEndLine;

	if (hasSelection)
	{
		for (int endpoint = 0; endpoint < 2; endpoint++)
		{
			int row;
			int shiftedRow;

			row = *selectionLines[endpoint] - liveBase;
			if (row < top || row > bottom)
			{
				continue;
			}

			shiftedRow = upward ? row - count : row + count;
			if (shiftedRow < top || shiftedRow > bottom)
			{
				selectionEndpointLost = true;
				continue;
			}

			*selectionLines[endpoint] = liveBase + shiftedRow;
		}

		if (selectionEndpointLost)
		{
			hasSelection = false;
			selecting = false;
		}
	}

}

- (void)shiftSelectionForScrollbackEviction
{
	if (hasSelection)
	{
		selectionStartLine--;
		selectionEndLine--;

		if (selectionStartLine < 0 || selectionEndLine < 0)
		{
			hasSelection = false;
			selecting = false;
		}
	}

}

- (void)copySelectionToPasteboard
{
	[self copySelectionToPasteboardPreservingLineBreaks:NO];
}

- (void)copySelectionToPasteboardPreservingLineBreaks:(BOOL)preserveLineBreaks
{
	NSString *string;
	NSPasteboard *pasteboard;

	string = [self selectedTextPreservingLineBreaks:preserveLineBreaks];
	if (string == nil || [string length] == 0)
	{
		return;
	}

	pasteboard = [NSPasteboard generalPasteboard];
	[pasteboard clearContents];
	[pasteboard setString:string forType:NSPasteboardTypeString];
}

- (void)pasteFromPasteboard
{
	NSPasteboard *pasteboard;
	NSString *string;

	pasteboard = [NSPasteboard generalPasteboard];
	string = [pasteboard stringForType:NSPasteboardTypeString];
	if (string == nil || [string length] == 0)
	{
		return;
	}

	viewportOffset = 0;
	[self sendStringToPty:string];
}


- (void)cut:(id)sender
{
	(void)sender;

	if (!hasSelection)
	{
		return;
	}

	/*
		A terminal cannot safely delete arbitrary text that has already been
		emitted by the remote/application side.  "Cut" therefore copies the
		selected terminal text to the pasteboard and removes only Phosphor's
		selection highlight.
	*/
	[self copySelectionToPasteboard];
	hasSelection = false;
	selecting = false;
	[self scheduleLiveRedraw];
}

- (void)copy:(id)sender
{
	(void)sender;
	[self copySelectionToPasteboard];
}

- (void)copyWithLineBreaks:(id)sender
{
	(void)sender;
	[self copySelectionToPasteboardPreservingLineBreaks:YES];
}

- (void)paste:(id)sender
{
	(void)sender;
	[self pasteFromPasteboard];
}

- (void)wakeMetalRenderer
{
	if (metalReady && metalView != nil &&
		[metalView isPaused])
	{
		[metalView setPaused:NO];
	}
}

- (void)scheduleLiveRedraw
{
	metalReservoirAnimateUntil = CACurrentMediaTime() + g_phosphorPersistenceSeconds;
	displayFrameRequested = true;
	[self wakeMetalRenderer];
}

- (void)schedulePersistenceDisplay
{
	metalReservoirAnimateUntil = CACurrentMediaTime() + g_phosphorPersistenceSeconds;
	displayFrameRequested = true;
	[self wakeMetalRenderer];
}

- (void)scheduleCursorResumeAfterOutput
{
	if (cursorResumeTimer != nil)
	{
		[cursorResumeTimer invalidate];
		[cursorResumeTimer release];
		cursorResumeTimer = nil;
	}

	cursorResumeTimer = [[NSTimer timerWithTimeInterval:0.09
		target:self
		selector:@selector(resumeCursorAfterOutput:)
		userInfo:nil
		repeats:NO] retain];
	[[NSRunLoop mainRunLoop] addTimer:cursorResumeTimer
		forMode:NSRunLoopCommonModes];
}

- (void)resumeCursorAfterOutput:(NSTimer *)timer
{
	CFTimeInterval now;
	CFTimeInterval remaining;

	(void)timer;

	now = CACurrentMediaTime();
	remaining = 0.09 - (now - lastOutputActivity);

	/*
		If more PTY data arrived just before the timer fired, remain suppressed
		until a full 90 ms quiet interval has elapsed.
	*/
	if (remaining > 0.001)
	{
		[cursorResumeTimer invalidate];
		[cursorResumeTimer release];
		cursorResumeTimer = [[NSTimer timerWithTimeInterval:remaining
			target:self
			selector:@selector(resumeCursorAfterOutput:)
			userInfo:nil
			repeats:NO] retain];
		[[NSRunLoop mainRunLoop] addTimer:cursorResumeTimer
			forMode:NSRunLoopCommonModes];
		return;
	}

	[cursorResumeTimer invalidate];
	[cursorResumeTimer release];
	cursorResumeTimer = nil;

	cursorSuppressedForOutput = false;
	cursorOutputBurstStart = 0.0;
	cursorOutputBurstBytes = 0;

	cursorVisible = true;
	[self scheduleLiveRedraw];
}

- (void)resetCursorBlinkForKeystroke
{
	/*
		User input always begins a fresh cursor blink cycle in the ON state.
		This includes repeated/held keys and function/navigation keys.

		If bulk-output cursor suppression happens to be active, the keystroke
		immediately restores the cursor. Heavy subsequent PTY output can still
		suppress it again through the normal burst detector.
	*/
	cursorSuppressedForOutput = false;
	cursorOutputBurstStart = 0.0;
	cursorOutputBurstBytes = 0;

	if (cursorResumeTimer != nil)
	{
		[cursorResumeTimer invalidate];
		[cursorResumeTimer release];
		cursorResumeTimer = nil;
	}

	cursorVisible = true;

	/*
		NSTimer is repeating, so merely forcing cursorVisible=true would leave
		the old phase intact. Recreate it so the next blink occurs one complete
		blink interval after this keystroke.
	*/
	if (cursorTimer != nil)
	{
		[cursorTimer invalidate];
		cursorTimer = nil;
	}

	if (g_cursorBlinkRate > 0.0)
	{
		cursorTimer = [NSTimer scheduledTimerWithTimeInterval:g_cursorBlinkRate
			target:self
			selector:@selector(cursorTimer:)
			userInfo:nil
			repeats:YES];
	}

	[self scheduleLiveRedraw];
}

- (void)cursorTimer:(NSTimer *)timer
{
	(void)timer;

	if (cursorSuppressedForOutput)
	{
		return;
	}

	if (g_cursorBlinkRate <= 0.0 || viewportOffset != 0)
	{
		cursorVisible = true;
		return;
	}


	cursorVisible = !cursorVisible;
	[self scheduleLiveRedraw];
}

- (void)textBlinkTimer:(NSTimer *)timer
{
	(void)timer;
	textBlinkVisible = !textBlinkVisible;
	[self scheduleLiveRedraw];
}

- (int)maximumViewportOffset
{
	return scrollbackCount;
}

- (void)setViewportOffsetClamped:(int)newOffset
{
	int maximum;

	maximum = [self maximumViewportOffset];
	if (newOffset < 0)
	{
		newOffset = 0;
	}
	if (newOffset > maximum)
	{
		newOffset = maximum;
	}
    if (viewportOffset != newOffset)
    {
        metalReservoirNeedsReset = true;
        [self scheduleLiveRedraw];
    }
	viewportOffset = newOffset;
}

- (void)pushScrollbackRow:(int)row
{
	int slot;
	int storedCols;
	Cell *newCells;
	Cell *line;

	if (scrollback == NULL || scrollbackCapacity <= 0 ||
		row < 0 || row >= terminalRows)
	{
		return;
	}
	line = cells[row];

	/*
		Do not copy 1024 columns for an 80-column terminal. Furthermore, blank
		trailing cells with no visible background need not be saved. This is
		particularly useful for shell history and short command output.
	*/
	storedCols = terminalCols;
	while (storedCols > 0)
	{
		const Cell *tail = &line[storedCols - 1];
		if (tail->ch != ' ' || tail->reverse || tail->underline ||
			tail->bg != 0 || tail->bgUnseparated != 0 ||
			tail->bgSeparated != 0)
		{
			break;
		}
		storedCols--;
	}

	slot = (scrollbackStart + scrollbackCount) % scrollbackCapacity;
	newCells = NULL;
	if (storedCols > 0)
	{
		newCells = malloc((size_t)storedCols * sizeof(Cell));
		if (newCells == NULL)
		{
			return; /* Preserve existing history on allocation failure. */
		}
		memcpy(newCells, line, (size_t)storedCols * sizeof(Cell));
	}

	if (scrollbackCount >= scrollbackCapacity)
	{
		[self shiftSelectionForScrollbackEviction];
		scrollbackStart = (scrollbackStart + 1) % scrollbackCapacity;
	}
	else
	{
		scrollbackCount++;
	}

	free(scrollback[slot].cells);
	scrollback[slot].cells = newCells;
	scrollback[slot].cols = terminalCols;
	scrollback[slot].storedCols = storedCols;
	scrollback[slot].wrapsToNext = lineWrapped[row] != 0;
}

- (BOOL)popNewestScrollbackLineInto:(Cell *)line cols:(int *)cols
	wrapped:(bool *)wrapped
{
	int slot;
	int storedCols;

	if (scrollback == NULL || scrollbackCapacity <= 0 ||
		scrollbackCount <= 0 || line == NULL)
	{
		return NO;
	}

	slot = (scrollbackStart + scrollbackCount - 1) % scrollbackCapacity;
	storedCols = scrollback[slot].storedCols;

	/* Restore a complete blank physical row before copying saved content. */
	memset(line, 0, sizeof(Cell) * PHOSPHOR_MAX_COLS);
	for (int i = 0; i < PHOSPHOR_MAX_COLS; i++)
	{
		line[i].ch = ' ';
	}
	if (storedCols > 0 && scrollback[slot].cells != NULL)
	{
		memcpy(line, scrollback[slot].cells,
			(size_t)storedCols * sizeof(Cell));
	}

	if (cols != NULL)
	{
		*cols = scrollback[slot].cols;
	}
	if (wrapped != NULL)
	{
		*wrapped = scrollback[slot].wrapsToNext;
	}

	free(scrollback[slot].cells);
	scrollback[slot].cells = NULL;
	scrollback[slot].cols = 0;
	scrollback[slot].storedCols = 0;
	scrollback[slot].wrapsToNext = false;
	scrollbackCount--;
	if (scrollbackCount == 0)
	{
		scrollbackStart = 0;
	}

	return YES;
}

- (Cell *)scrollbackCellAtHistoryIndex:(int)historyIndex x:(int)x
{
	int slot;

	if (scrollback == NULL || historyIndex < 0 ||
		historyIndex >= scrollbackCount || x < 0 || x >= PHOSPHOR_MAX_COLS)
	{
		return NULL;
	}

	slot = (scrollbackStart + historyIndex) % scrollbackCapacity;
	if (x >= scrollback[slot].storedCols)
	{
		return NULL; /* Tail is visually blank. */
	}

	return &scrollback[slot].cells[x];
}

- (Cell *)displayCellAtX:(int)x y:(int)y
{
	int totalLines;
	int lineIndex;
	int currentIndex;

	if (x < 0 || x >= terminalCols || y < 0 || y >= terminalRows)
	{
		return NULL;
	}

	if (viewportOffset <= 0)
	{
		return &cells[y][x];
	}

	totalLines = scrollbackCount + terminalRows;
	lineIndex = totalLines - terminalRows - viewportOffset + y;

	if (lineIndex < 0)
	{
		return NULL;
	}
	if (lineIndex < scrollbackCount)
	{
		return [self scrollbackCellAtHistoryIndex:lineIndex x:x];
	}

	currentIndex = lineIndex - scrollbackCount;
	if (currentIndex < 0 || currentIndex >= terminalRows)
	{
		return NULL;
	}

	return &cells[currentIndex][x];
}

- (void)invalidateMetalScrollRowCache
{
	metalScrollCacheValid = false;
}

- (void)updateMetalScrollRowCache
{
	NSUInteger required;
	int delta;
	int y;
	int x;

	if (viewportOffset <= 0)
	{
		metalScrollCacheValid = false;
		return;
	}

	required = (NSUInteger)terminalRows * (NSUInteger)terminalCols;
	if (metalScrollRowCache == NULL ||
		metalScrollRowCacheCapacity < required)
	{
		Cell *newCache;

		newCache = realloc(metalScrollRowCache, required * sizeof(Cell));
		if (newCache == NULL)
		{
			metalScrollCacheValid = false;
			return;
		}

		metalScrollRowCache = newCache;
		metalScrollRowCacheCapacity = required;
		metalScrollCacheValid = false;
	}

	if (!metalScrollCacheValid ||
		metalScrollCacheRows != terminalRows ||
		metalScrollCacheCols != terminalCols)
	{
		for (y = 0; y < terminalRows; y++)
		{
			for (x = 0; x < terminalCols; x++)
			{
				Cell *sourceCell;

				sourceCell = [self displayCellAtX:x y:y];
				if (sourceCell != NULL)
				{
					metalScrollRowCache[y * terminalCols + x] = *sourceCell;
				}
				else
				{
					memset(&metalScrollRowCache[y * terminalCols + x],
						0, sizeof(Cell));
					metalScrollRowCache[y * terminalCols + x].ch = ' ';
				}
			}
		}

		metalScrollCacheOffset = viewportOffset;
		metalScrollCacheRows = terminalRows;
		metalScrollCacheCols = terminalCols;
		metalScrollCacheValid = true;
		return;
	}

	delta = viewportOffset - metalScrollCacheOffset;
	if (delta == 0)
	{
		return;
	}

	if (abs(delta) >= terminalRows)
	{
		metalScrollCacheValid = false;
		[self updateMetalScrollRowCache];
		return;
	}

	if (delta > 0)
	{
		memmove(
			&metalScrollRowCache[delta * terminalCols],
			&metalScrollRowCache[0],
			(NSUInteger)(terminalRows - delta) *
				(NSUInteger)terminalCols * sizeof(Cell));

		for (y = 0; y < delta; y++)
		{
			for (x = 0; x < terminalCols; x++)
			{
				Cell *sourceCell;

				sourceCell = [self displayCellAtX:x y:y];
				if (sourceCell != NULL)
				{
					metalScrollRowCache[y * terminalCols + x] = *sourceCell;
				}
				else
				{
					memset(&metalScrollRowCache[y * terminalCols + x],
						0, sizeof(Cell));
					metalScrollRowCache[y * terminalCols + x].ch = ' ';
				}
			}
		}
	}
	else
	{
		int rowsUp;

		rowsUp = -delta;
		memmove(
			&metalScrollRowCache[0],
			&metalScrollRowCache[rowsUp * terminalCols],
			(NSUInteger)(terminalRows - rowsUp) *
				(NSUInteger)terminalCols * sizeof(Cell));

		for (y = terminalRows - rowsUp; y < terminalRows; y++)
		{
			for (x = 0; x < terminalCols; x++)
			{
				Cell *sourceCell;

				sourceCell = [self displayCellAtX:x y:y];
				if (sourceCell != NULL)
				{
					metalScrollRowCache[y * terminalCols + x] = *sourceCell;
				}
				else
				{
					memset(&metalScrollRowCache[y * terminalCols + x],
						0, sizeof(Cell));
					metalScrollRowCache[y * terminalCols + x].ch = ' ';
				}
			}
		}
	}

	metalScrollCacheOffset = viewportOffset;
}

- (Cell *)metalDisplayCellAtX:(int)x y:(int)y
{
	if (x < 0 || x >= terminalCols || y < 0 || y >= terminalRows)
	{
		return NULL;
	}

	if (viewportOffset <= 0)
	{
		return &cells[y][x];
	}

	[self updateMetalScrollRowCache];
	if (!metalScrollCacheValid || metalScrollRowCache == NULL)
	{
		return [self displayCellAtX:x y:y];
	}

	return &metalScrollRowCache[y * terminalCols + x];
}

- (void)clearScreen
{
	/* A true terminal reset clears historical illumination. */
	metalReservoirNeedsReset = true;
	int y;
	int x;
	memset(lineWrapped, 0, sizeof(lineWrapped));

	for (y = 0; y < screenRowCapacity; y++)
	{
		for (x = 0; x < PHOSPHOR_MAX_COLS; x++)
		{
			cells[y][x].ch = ' ';
			cells[y][x].fg = 255;
			cells[y][x].bg = 0;
			cells[y][x].fgUnseparated = 255;
			cells[y][x].fgSeparated = 255;
			cells[y][x].bgUnseparated = 0;
			cells[y][x].bgSeparated = 0;
			cells[y][x].bold = false;
			cells[y][x].underline = false;
			cells[y][x].blink = false;
			cells[y][x].reverse = false;
		}
	}
}

- (void)clearScreenWithPersistence
{
	int y;
	int x;

	/* Do not reset phosphor: the GPU retains the last displayed light. */
	memset(lineWrapped, 0, sizeof(lineWrapped));
	for (y = 0; y < terminalRows; y++)
	{
		for (x = 0; x < terminalCols; x++)
		{
			cells[y][x].ch = ' ';
			cells[y][x].fg = 255;
			cells[y][x].bg = 0;
			cells[y][x].fgUnseparated = 255;
			cells[y][x].fgSeparated = 255;
			cells[y][x].bgUnseparated = 0;
			cells[y][x].bgSeparated = 0;
			cells[y][x].bold = false;
			cells[y][x].underline = false;
			cells[y][x].blink = false;
			cells[y][x].reverse = false;
		}
	}

	wrapPending = false;
	[self schedulePersistenceDisplay];
}

- (void)resetScrollRegion
{
	scrollTop = 0;
	scrollBottom = terminalRows - 1;
}

- (void)blankLine:(int)y
{
	int x;

	if (y < 0 || y >= terminalRows)
	{
		return;
	}
	lineWrapped[y] = 0;
	for (x = 0; x < terminalCols; x++)
	{
		cells[y][x].ch = ' ';
		cells[y][x].fgUnseparated = currentDim ? clampInt((currentFgUnseparated * 55) / 100, 0, 255) : currentFgUnseparated;
		cells[y][x].fgSeparated = currentDim ? clampInt((currentFgSeparated * 55) / 100, 0, 255) : currentFgSeparated;
		cells[y][x].bgUnseparated = currentBgUnseparated;
		cells[y][x].bgSeparated = currentBgSeparated;
		cells[y][x].fg = interpolateSeparatedEnergy(cells[y][x].fgUnseparated, cells[y][x].fgSeparated);
		cells[y][x].bg = interpolateSeparatedEnergy(cells[y][x].bgUnseparated, cells[y][x].bgSeparated);
		cells[y][x].bold = currentBold;
		cells[y][x].underline = currentUnderline;
		cells[y][x].blink = currentBlink;
		cells[y][x].reverse = currentReverse;
	}
}

- (void)scrollUpInRegionFrom:(int)top to:(int)bottom count:(int)count
{
	int y;
	int n;
	bool preservesAbsoluteLineNumbers;

	if (top < 0)
	{
		top = 0;
	}
	if (bottom >= terminalRows)
	{
		bottom = terminalRows - 1;
	}
	if (count < 1)
	{
		count = 1;
	}
	if (top > bottom)
	{
		return;
	}
	if (count > bottom - top + 1)
	{
		count = bottom - top + 1;
	}

	preservesAbsoluteLineNumbers =
		!haveAlternateScreen && top == 0 && bottom == terminalRows - 1 &&
		scrollback != NULL && scrollbackCapacity > 0;

	if (preservesAbsoluteLineNumbers)
	{
		for (n = 0; n < count; n++)
		{
			[self pushScrollbackRow:n];
		}
	}
	else
	{
		[self shiftSelectionForScrollFrom:top to:bottom
			count:count upward:YES];
	}

	for (y = top; y <= bottom - count; y++)
	{
		int x;

		for (x = 0; x < terminalCols; x++)
		{
		}
		memcpy(cells[y], cells[y + count], sizeof(cells[y]));
		lineWrapped[y] = lineWrapped[y + count];
	}
	for (y = bottom - count + 1; y <= bottom; y++)
	{
		int x;

		for (x = 0; x < terminalCols; x++)
		{
		}
		[self blankLine:y];
	}
}

- (void)scrollDownInRegionFrom:(int)top to:(int)bottom count:(int)count
{
	int y;

	if (top < 0)
	{
		top = 0;
	}
	if (bottom >= terminalRows)
	{
		bottom = terminalRows - 1;
	}
	if (count < 1)
	{
		count = 1;
	}
	if (top > bottom)
	{
		return;
	}
	if (count > bottom - top + 1)
	{
		count = bottom - top + 1;
	}

	[self shiftSelectionForScrollFrom:top to:bottom
		count:count upward:NO];

	for (y = bottom; y >= top + count; y--)
	{
		int x;

		for (x = 0; x < terminalCols; x++)
		{
		}
		memcpy(cells[y], cells[y - count], sizeof(cells[y]));
		lineWrapped[y] = lineWrapped[y - count];
	}
	for (y = top; y < top + count; y++)
	{
		int x;

		for (x = 0; x < terminalCols; x++)
		{
		}
		[self blankLine:y];
	}
}

- (void)indexDownWithSoftWrap:(bool)softWrap
{
	if (cursorY >= 0 && cursorY < terminalRows)
	{
		lineWrapped[cursorY] = softWrap ? 1 : 0;
	}
	wrapPending = false;
	if (cursorY == scrollBottom)
	{
		[self scrollUpInRegionFrom:scrollTop to:scrollBottom count:1];
	}
	else
	{
		cursorY++;
		if (cursorY >= terminalRows)
		{
			cursorY = terminalRows - 1;
		}
	}
}

- (void)indexDown
{
	[self indexDownWithSoftWrap:false];
}

- (void)newLine
{
	cursorX = 0;
	[self indexDown];
}

- (void)putChar:(unichar)ch
{
	int newFgUnseparated;
	int newFgSeparated;
	int newFg;
	int oldVisibleEnergy;
	int newVisibleEnergy;

	/*
		Real VT/xterm autowrap is delayed: writing in the final column leaves the
		cursor there with a pending wrap.  The wrap happens only when the next
		printable character arrives.  Shell line editors depend on this when they
		repaint long, wrapped command lines with cursor-up and erase-line sequences.
		If we scroll immediately on the final column, repeated up-arrow history
		recalls slowly walk the prompt upward.
	*/
	if (wrapPending)
	{
		if (autoWrapMode)
		{
			/* A delayed DECAWM wrap is *not* a newline. Preserve
			   that distinction when this row enters scrollback. */
			cursorX = 0;
			[self indexDownWithSoftWrap:true];
		}
		wrapPending = false;
	}

	if (cursorX < 0)
	{
		cursorX = 0;
	}
	if (cursorX >= terminalCols)
	{
		cursorX = terminalCols - 1;
	}
	if (cursorY < 0)
	{
		cursorY = 0;
	}
	if (cursorY >= terminalRows)
	{
		cursorY = terminalRows - 1;
	}

	/*
		VT insert mode (IRM, CSI 4 h) inserts the incoming character at the
		cursor and shifts the remainder of the row one cell to the right.
		Ncurses uses this as the safe "magic margin" technique for placing
		the lower-right corner without provoking an autowrap/scroll.  Earlier
		versions parsed IRM but never applied it, so that final corner cell was
		never created.  Shift terminal state only; the phosphor renderer remains
		unchanged.
	*/
	if (insertMode)
	{
		int x;

		for (x = terminalCols - 1; x > cursorX; x--)
		{
			cells[cursorY][x] = cells[cursorY][x - 1];
		}
	}

	/*
		Compute the new foreground energy before changing the cell.  Repainting
		the same glyph at the same or greater brightness must not re-strike the
		phosphor, but replacing a brighter state with a dimmer one must preserve
		the outgoing bright state in the persistence layer.
	*/
	newFgUnseparated = currentDim ?
		clampInt((currentFgUnseparated * 55) / 100, 0, 255) :
		currentFgUnseparated;
	newFgSeparated = currentDim ?
		clampInt((currentFgSeparated * 55) / 100, 0, 255) :
		currentFgSeparated;
	newFg = interpolateSeparatedEnergy(newFgUnseparated, newFgSeparated);

	/*
		Compare the energy actually presented by the cell.  Reverse video swaps
		foreground/background roles, so compare whichever component is visible
		as the glyph-bearing energy in the old and new states.
	*/
	oldVisibleEnergy = cells[cursorY][cursorX].reverse ?
		cells[cursorY][cursorX].bg : cells[cursorY][cursorX].fg;
	newVisibleEnergy = currentReverse ?
		interpolateSeparatedEnergy(currentBgUnseparated, currentBgSeparated) :
		newFg;

	/*
		Capture when the glyph changes, or when the same glyph is being replaced
		by a lower-energy rendition.  This lets bright phosphor decay naturally
		under a dimmer repaint while preserving the no-restrike optimization for
		equal or brighter redraws.
	*/
	if (cells[cursorY][cursorX].ch != ch ||
		newVisibleEnergy < oldVisibleEnergy)
	{
	}

	cells[cursorY][cursorX].ch = ch;
	cells[cursorY][cursorX].fgUnseparated = newFgUnseparated;
	cells[cursorY][cursorX].fgSeparated = newFgSeparated;
	cells[cursorY][cursorX].bgUnseparated = currentBgUnseparated;
	cells[cursorY][cursorX].bgSeparated = currentBgSeparated;
	cells[cursorY][cursorX].fg = newFg;
	cells[cursorY][cursorX].bg = interpolateSeparatedEnergy(
		cells[cursorY][cursorX].bgUnseparated,
		cells[cursorY][cursorX].bgSeparated);
	cells[cursorY][cursorX].bold = currentBold;
	cells[cursorY][cursorX].underline = currentUnderline;
	cells[cursorY][cursorX].blink = currentBlink;
	cells[cursorY][cursorX].reverse = currentReverse;
	lastPrintedChar = ch;

	if (cursorX == terminalCols - 1)
	{
		/* VT autowrap is delayed until another printable character arrives.
		   With DECAWM disabled, remain in the final column and overwrite there. */
		wrapPending = autoWrapMode;
	}
	else
	{
		cursorX++;
	}
}

- (void)eraseCharacters:(int)count
{
	int x;
	int end;

	if (count < 1)
	{
		count = 1;
	}

	end = cursorX + count;
	if (end > terminalCols)
	{
		end = terminalCols;
	}

	if (end == terminalCols)
	{
		lineWrapped[cursorY] = 0;
	}
	for (x = cursorX; x < end; x++)
	{
		cells[cursorY][x].ch = ' ';
	}
}

- (void)deleteCharacters:(int)count
{
	int x;
	int src;

	if (count < 1)
	{
		count = 1;
	}
	if (count > terminalCols - cursorX)
	{
		count = terminalCols - cursorX;
	}

	lineWrapped[cursorY] = 0;
	for (x = cursorX; x < terminalCols; x++)
	{
		src = x + count;
		if (src < terminalCols)
		{
			cells[cursorY][x] = cells[cursorY][src];
		}
		else
		{
			cells[cursorY][x].ch = ' ';
			cells[cursorY][x].fgUnseparated = currentDim ? clampInt((currentFgUnseparated * 55) / 100, 0, 255) : currentFgUnseparated;
			cells[cursorY][x].fgSeparated = currentDim ? clampInt((currentFgSeparated * 55) / 100, 0, 255) : currentFgSeparated;
			cells[cursorY][x].bgUnseparated = currentBgUnseparated;
			cells[cursorY][x].bgSeparated = currentBgSeparated;
			cells[cursorY][x].fg = interpolateSeparatedEnergy(cells[cursorY][x].fgUnseparated, cells[cursorY][x].fgSeparated);
			cells[cursorY][x].bg = interpolateSeparatedEnergy(cells[cursorY][x].bgUnseparated, cells[cursorY][x].bgSeparated);
			cells[cursorY][x].bold = currentBold;
			cells[cursorY][x].reverse = currentReverse;
		}
	}
}

- (void)eraseToEndOfLine
{
	int x;

	lineWrapped[cursorY] = 0;
	for (x = cursorX; x < terminalCols; x++)
	{
		cells[cursorY][x].ch = ' ';
	}
}

- (void)eraseToStartOfLine
{
	int x;
	for (x = 0; x <= cursorX && x < terminalCols; x++)
	{
		cells[cursorY][x].ch = ' ';
	}
}

- (void)eraseLine
{
	int x;

	lineWrapped[cursorY] = 0;
	for (x = 0; x < terminalCols; x++)
	{
		cells[cursorY][x].ch = ' ';
	}
}

- (void)eraseScreenFromCursor
{
	int y;
	int x;
	for (y = cursorY; y < terminalRows; y++)
	{
		lineWrapped[y] = 0;
		for (x = (y == cursorY ? cursorX : 0); x < terminalCols; x++)
		{
			cells[y][x].ch = ' ';
		}
	}
}

- (void)eraseScreenToCursor
{
	int y;
	int x;
	for (y = 0; y <= cursorY && y < terminalRows; y++)
	{
		lineWrapped[y] = 0;
		for (x = 0; x < (y == cursorY ? cursorX + 1 : terminalCols); x++)
		{
			cells[y][x].ch = ' ';
		}
	}
}

- (void)clampCursor
{
	if (cursorX < 0)
	{
		cursorX = 0;
	}
	if (cursorX >= terminalCols)
	{
		cursorX = terminalCols - 1;
	}
	if (cursorY < 0)
	{
		cursorY = 0;
	}
	if (cursorY >= terminalRows)
	{
		cursorY = terminalRows - 1;
	}
}

- (void)applySGR:(int *)args count:(int)count
{
	int i;
	int arg;

	if (count == 0)
	{
		currentFg = 192;
		currentBg = 0;
		currentFgUnseparated = 192;
		currentFgSeparated = 192;
		currentBgUnseparated = 0;
		currentBgSeparated = 0;
		currentBold = false;
		currentDim = false;
		currentUnderline = false;
		currentBlink = false;
		currentReverse = false;
		return;
	}

	for (i = 0; i < count; i++)
	{
		arg = args[i];
		if (arg == 0)
		{
			currentFg = 192;
			currentFgUnseparated = 192;
			currentFgSeparated = 192;
			currentBg = 0;
			currentBgUnseparated = 0;
			currentBgSeparated = 0;
			currentBold = false;
			currentDim = false;
			currentUnderline = false;
			currentBlink = false;
			currentReverse = false;
		}
		else if (arg == 1)
		{
			currentBold = true;
		}
		else if (arg == 2)
		{
			currentDim = true;
		}
		else if (arg == 4)
		{
			currentUnderline = true;
		}
		else if (arg == 5)
		{
			currentBlink = true;
		}
		else if (arg == 22)
		{
			currentBold = false;
			currentDim = false;
		}
		else if (arg == 24)
		{
			currentUnderline = false;
		}
		else if (arg == 25)
		{
			currentBlink = false;
		}
		else if (arg == 7)
		{
			currentReverse = true;
		}
		else if (arg == 27)
		{
			currentReverse = false;
		}
		else if (arg >= 30 && arg <= 37)
		{
			xtermPaletteEnergyPair(arg - 30, false,
				&currentFgUnseparated, &currentFgSeparated);
			currentFg = interpolateSeparatedEnergy(
				currentFgUnseparated, currentFgSeparated);
		}
		else if (arg >= 90 && arg <= 97)
		{
			xtermPaletteEnergyPair((arg - 90) + 8, false,
				&currentFgUnseparated, &currentFgSeparated);
			currentFg = interpolateSeparatedEnergy(
				currentFgUnseparated, currentFgSeparated);
			currentBold = true;
		}
		else if (arg == 39)
		{
			currentFg = 192;
			currentFgUnseparated = 192;
			currentFgSeparated = 192;
		}
		else if (arg >= 40 && arg <= 47)
		{
			xtermPaletteEnergyPair(arg - 40, true,
				&currentBgUnseparated, &currentBgSeparated);
			currentBg = interpolateSeparatedEnergy(
				currentBgUnseparated, currentBgSeparated);
		}
		else if (arg >= 100 && arg <= 107)
		{
			xtermPaletteEnergyPair((arg - 100) + 8, true,
				&currentBgUnseparated, &currentBgSeparated);
			currentBg = interpolateSeparatedEnergy(
				currentBgUnseparated, currentBgSeparated);
		}
		else if (arg == 38 || arg == 48)
		{
			bool background;

			background = (arg == 48);
			if (i + 1 < count && args[i + 1] == 5 && i + 2 < count)
			{
				if (background)
				{
					xtermPaletteEnergyPair(args[i + 2], true,
						&currentBgUnseparated, &currentBgSeparated);
					currentBg = interpolateSeparatedEnergy(
						currentBgUnseparated, currentBgSeparated);
				}
				else
				{
					xtermPaletteEnergyPair(args[i + 2], false,
						&currentFgUnseparated, &currentFgSeparated);
					currentFg = interpolateSeparatedEnergy(
						currentFgUnseparated, currentFgSeparated);
				}
				i += 2;
			}
			else if (i + 1 < count && args[i + 1] == 2 && i + 4 < count)
			{
				if (background)
				{
					rgbEnergyPair(args[i + 2], args[i + 3], args[i + 4], true,
						&currentBgUnseparated, &currentBgSeparated);
					currentBg = interpolateSeparatedEnergy(
						currentBgUnseparated, currentBgSeparated);
				}
				else
				{
					rgbEnergyPair(args[i + 2], args[i + 3], args[i + 4], false,
						&currentFgUnseparated, &currentFgSeparated);
					currentFg = interpolateSeparatedEnergy(
						currentFgUnseparated, currentFgSeparated);
				}
				i += 4;
			}
		}
		else if (arg == 49)
		{
			currentBg = 0;
			currentBgUnseparated = 0;
			currentBgSeparated = 0;
		}
	}
}

- (void)handleCSI:(char)finalChar
{
	char temp[128];
	char *save;
	char *token;
	int args[MAX_ESCAPE_ARGS];
	int count;
	int n;
	int m;
	bool privateMode;
	char *parseStart;

	char privatePrefix;
	char intermediates[16];
	int intermediateLength;
	int parameterValue;
	bool parameterStarted;
	int p;

	memset(args, 0, sizeof(args));
	count = 0;
	privatePrefix = '\0';
	intermediateLength = 0;
	parameterValue = 0;
	parameterStarted = false;
	memset(intermediates, 0, sizeof(intermediates));

	memset(temp, 0, sizeof(temp));
	memcpy(temp, parser.buffer, (size_t)parser.length);
	p = 0;
	if (temp[p] == '?' || temp[p] == '>' || temp[p] == '!' || temp[p] == '=')
	{
		privatePrefix = temp[p++];
	}

	while (p < parser.length && temp[p] >= 0x30 && temp[p] <= 0x3f)
	{
		if (temp[p] >= '0' && temp[p] <= '9')
		{
			parameterValue = (parameterValue * 10) + (temp[p] - '0');
			parameterStarted = true;
		}
		else if (temp[p] == ';')
		{
			if (count < MAX_ESCAPE_ARGS)
			{
				args[count++] = parameterStarted ? parameterValue : 0;
			}
			parameterValue = 0;
			parameterStarted = false;
		}
		p++;
	}
	if (parameterStarted || count > 0)
	{
		if (count < MAX_ESCAPE_ARGS)
		{
			args[count++] = parameterStarted ? parameterValue : 0;
		}
	}

	while (p < parser.length && temp[p] >= 0x20 && temp[p] <= 0x2f)
	{
		if (intermediateLength < (int)sizeof(intermediates) - 1)
		{
			intermediates[intermediateLength++] = temp[p];
		}
		p++;
	}
	intermediates[intermediateLength] = '\0';
	privateMode = (privatePrefix == '?');
	parseStart = temp;
	(void)save;
	(void)token;
	(void)parseStart;

	n = (count > 0 && args[0] != 0) ? args[0] : 1;
	m = (count > 1 && args[1] != 0) ? args[1] : 1;

	if (privateMode && (finalChar == 'h' || finalChar == 'l'))
	{
		bool setMode;
		int i;

		setMode = (finalChar == 'h');
		for (i = 0; i < count; i++)
		{
			if (args[i] == 1)
			{
				applicationCursorKeys = setMode;
			}
			else if (args[i] == 25)
			{
				cursorShown = setMode;
			}
			else if (args[i] == 4)
			{
				/*
					DECSCLM: smooth scrolling mode.  Phosphor keeps the same
					terminal semantics in both modes; the flag is retained so
					VT100 mode state is represented correctly.
				*/
				smoothScrollMode = setMode;
			}
			else if (args[i] == 5)
			{
				/* DECSCNM: reverse the entire screen presentation. */
				screenReverseMode = setMode;
				[self scheduleLiveRedraw];
			}
			else if (args[i] == 6)
			{
				originMode = setMode;
				cursorX = 0;
				cursorY = originMode ? scrollTop : 0;
			}
			else if (args[i] == 7)
			{
				autoWrapMode = setMode;
				wrapPending = false;
			}
			else if (args[i] == 3)
			{
				/*
					DECCOLM: switch between the VT100's 80- and 132-column
					modes.  The visible Cocoa content width, internal cell grid,
					and PTY geometry must all agree; vttest uses both modes in
					its first cursor-positioning tests.
				*/
				int requestedCols;
				NSWindow *terminalWindow;
				NSSize requestedContentSize;

				requestedCols = setMode ? 132 : 80;
				terminalWindow = [self window];

				if (terminalWindow != nil)
				{
					requestedContentSize = NSMakeSize(
						(WINDOW_MARGIN * 2.0) +
						((CGFloat)requestedCols * g_cellWidth),
						(WINDOW_MARGIN * 2.0) +
						((CGFloat)terminalRows * g_cellHeight));
					[terminalWindow setContentSize:requestedContentSize];
				}
				else
				{
					terminalCols = requestedCols;
					[self updatePtyWindowSize];
				}

				[self clearScreen];
				[self resetScrollRegion];
				cursorX = 0;
				cursorY = 0;
			}
			else if (args[i] == 47 || args[i] == 1047 || args[i] == 1049)
			{
				if (setMode)
				{
					if (!haveAlternateScreen)
					{
						memcpy(alternateCells, cells,
							(size_t)screenRowCapacity * sizeof(cells[0]));
						memcpy(alternateLineWrapped, lineWrapped,
							sizeof(lineWrapped));
						haveAlternateScreen = true;

						/* DECSET 1049 saves the normal-screen cursor before
						   entering the alternate screen.  Ncurses relies on
						   this to return the shell prompt to the invocation row. */
						if (args[i] == 1049)
						{
							alternateSavedX = cursorX;
							alternateSavedY = cursorY;
							alternateCursorSaved = true;

							alternateSavedFg = currentFg;
							alternateSavedBg = currentBg;
							alternateSavedFgUnseparated = currentFgUnseparated;
							alternateSavedFgSeparated = currentFgSeparated;
							alternateSavedBgUnseparated = currentBgUnseparated;
							alternateSavedBgSeparated = currentBgSeparated;
							alternateSavedBold = currentBold;
							alternateSavedDim = currentDim;
							alternateSavedUnderline = currentUnderline;
							alternateSavedBlink = currentBlink;
							alternateSavedReverse = currentReverse;
							alternateRenditionSaved = true;
						}
					}
					[self clearScreen];
					cursorX = 0;
					cursorY = 0;
					[self resetScrollRegion];
				}
				else if (haveAlternateScreen)
				{
					memcpy(cells, alternateCells,
						(size_t)screenRowCapacity * sizeof(cells[0]));
					memcpy(lineWrapped, alternateLineWrapped,
						sizeof(lineWrapped));
					haveAlternateScreen = false;

					if (args[i] == 1049 && alternateCursorSaved)
					{
						cursorX = alternateSavedX;
						cursorY = alternateSavedY;
					}
					else
					{
						cursorX = 0;
						cursorY = 0;
					}

					if (args[i] == 1049 && alternateRenditionSaved)
					{
						currentFg = alternateSavedFg;
						currentBg = alternateSavedBg;
						currentFgUnseparated = alternateSavedFgUnseparated;
						currentFgSeparated = alternateSavedFgSeparated;
						currentBgUnseparated = alternateSavedBgUnseparated;
						currentBgSeparated = alternateSavedBgSeparated;
						currentBold = alternateSavedBold;
						currentDim = alternateSavedDim;
						currentUnderline = alternateSavedUnderline;
						currentBlink = alternateSavedBlink;
						currentReverse = alternateSavedReverse;
					}

					alternateCursorSaved = false;
					alternateRenditionSaved = false;
					[self clampCursor];
					[self resetScrollRegion];
				}
			}
		}
		[self scheduleLiveRedraw];
		return;
	}

	if (!privateMode && (finalChar == 'h' || finalChar == 'l'))
	{
		bool setMode;
		int i;

		setMode = (finalChar == 'h');
		for (i = 0; i < count; i++)
		{
			if (args[i] == 4)
			{
				insertMode = setMode;
			}
			else if (args[i] == 20)
			{
				newlineMode = setMode;
			}
		}
		return;
	}

	if (privatePrefix == '!' && strcmp(intermediates, "") == 0 && finalChar == 'p')
	{
		/* DECSTR: soft terminal reset. Preserve screen contents. */
		currentFg = 192;
		currentBg = 0;
		currentFgUnseparated = 192;
		currentFgSeparated = 192;
		currentBgUnseparated = 0;
		currentBgSeparated = 0;
		currentBold = false;
		currentDim = false;
		currentReverse = false;
		insertMode = false;
		applicationCursorKeys = false;
		applicationKeypad = false;
		newlineMode = false;
		originMode = false;
		autoWrapMode = true;
		cursorShown = true;
		g0SpecialGraphics = false;
		g1SpecialGraphics = false;
		useG1Charset = false;
		[self resetScrollRegion];
		cursorX = 0;
		cursorY = 0;
		return;
	}

	if (finalChar != 'm')
	{
		wrapPending = false;
	}

	switch (finalChar)
	{
		case 'A':
			cursorY -= n;
			[self clampCursor];
			break;

		case 'B':
			cursorY += n;
			[self clampCursor];
			break;

		case 'C':
			cursorX += n;
			[self clampCursor];
			break;

		case 'D':
			cursorX -= n;
			[self clampCursor];
			break;

		case 'E':
			cursorY += n;
			cursorX = 0;
			[self clampCursor];
			break;

		case 'F':
			cursorY -= n;
			cursorX = 0;
			[self clampCursor];
			break;

		case 'a':
			cursorX += n;
			[self clampCursor];
			break;

		case 'e':
			cursorY += n;
			[self clampCursor];
			break;

		case 'G':
			cursorX = n - 1;
			[self clampCursor];
			break;

		case 'H':
		case 'f':
			cursorY = (originMode ? scrollTop : 0) + n - 1;
			cursorX = m - 1;
			[self clampCursor];
			break;

		case 'd':
			cursorY = (originMode ? scrollTop : 0) + n - 1;
			[self clampCursor];
			break;

		case 'J':
			if (count == 0 || args[0] == 0)
			{
				[self eraseScreenFromCursor];
			}
			else if (args[0] == 1)
			{
				[self eraseScreenToCursor];
			}
			else if (args[0] == 2)
			{
				[self clearScreenWithPersistence];
				cursorX = 0;
				cursorY = 0;
			}
			else if (args[0] == 3)
			{
				scrollbackCount = 0;
				scrollbackStart = 0;
			}
			break;

		case 'K':
			if (count == 0 || args[0] == 0)
			{
				[self eraseToEndOfLine];
			}
			else if (args[0] == 1)
			{
				[self eraseToStartOfLine];
			}
			else if (args[0] == 2)
			{
				[self eraseLine];
			}
			break;

		case 'I':
		{
			int tabsToMove;
			tabsToMove = n;
			while (tabsToMove-- > 0)
			{
				int next = cursorX + 1;
				while (next < terminalCols && !tabStops[next])
				{
					next++;
				}
				cursorX = (next < terminalCols) ? next : terminalCols - 1;
			}
			break;
		}

		case 'Z':
		{
			int tabsToMove;
			tabsToMove = n;
			while (tabsToMove-- > 0)
			{
				int previous = cursorX - 1;
				while (previous > 0 && !tabStops[previous])
				{
					previous--;
				}
				cursorX = (previous >= 0) ? previous : 0;
			}
			break;
		}

		case 'g':
			if (count == 0 || args[0] == 0)
			{
				tabStops[cursorX] = false;
			}
			else if (args[0] == 3)
			{
				for (int tabIndex = 0; tabIndex < PHOSPHOR_MAX_COLS; tabIndex++)
				{
					tabStops[tabIndex] = false;
				}
			}
			break;

		case 'X':
			[self eraseCharacters:n];
			break;

		case 'P':
			[self deleteCharacters:n];
			break;

		case '@':
		{
			int x;
		
			if (n > terminalCols - cursorX)
			{
				n = terminalCols - cursorX;
			}
			for (x = terminalCols - 1; x >= cursorX + n; x--)
			{
				cells[cursorY][x] = cells[cursorY][x - n];
			}
			for (x = cursorX; x < cursorX + n && x < terminalCols; x++)
			{
				cells[cursorY][x].ch = ' ';
				cells[cursorY][x].fg = currentDim ? clampInt((currentFg * 55) / 100, 0, 255) : currentFg;
				cells[cursorY][x].bg = currentBg;
				cells[cursorY][x].bold = currentBold;
				cells[cursorY][x].underline = currentUnderline;
				cells[cursorY][x].blink = currentBlink;
				cells[cursorY][x].reverse = currentReverse;
			}
			break;
		}

		case 'L':
			if (cursorY >= scrollTop && cursorY <= scrollBottom)
			{
				[self scrollDownInRegionFrom:cursorY to:scrollBottom count:n];
			}
			break;

		case 'M':
			if (cursorY >= scrollTop && cursorY <= scrollBottom)
			{
				[self scrollUpInRegionFrom:cursorY to:scrollBottom count:n];
			}
			break;

		case 'S':
			[self scrollUpInRegionFrom:scrollTop to:scrollBottom count:n];
			break;

		case 'T':
			[self scrollDownInRegionFrom:scrollTop to:scrollBottom count:n];
			break;

		case 'b':
			/* REP: repeat the most recently printed graphic character. */
			if (lastPrintedChar != 0)
			{
				int repeatIndex;

				for (repeatIndex = 0; repeatIndex < n; repeatIndex++)
				{
					[self putChar:lastPrintedChar];
				}
			}
			break;

		case 'r':
			if (count == 0)
			{
				[self resetScrollRegion];
			}
			else
			{
				scrollTop = clampInt(n - 1, 0, terminalRows - 1);
				scrollBottom = clampInt(m - 1, 0, terminalRows - 1);
				if (scrollBottom <= scrollTop)
				{
					[self resetScrollRegion];
				}
			}
			cursorX = 0;
			cursorY = originMode ? scrollTop : 0;
			break;

		case 'm':
			[self applySGR:args count:count];
			break;

		case 's':
			savedX = cursorX;
			savedY = cursorY;
			break;

		case 'u':
			cursorX = savedX;
			cursorY = savedY;
			[self clampCursor];
			break;

		case 'n':
			if (privateMode && count > 0 && args[0] == 6)
			{
				char reply[64];
				int row;

				row = originMode ? (cursorY - scrollTop + 1) : (cursorY + 1);
				snprintf(reply, sizeof(reply), "\033[?%d;%dR", row, cursorX + 1);
				[self sendBytesToPty:reply length:strlen(reply)];
			}
			else if (!privateMode && count > 0 && args[0] == 5)
			{
				[self sendBytesToPty:"\033[0n" length:4];
			}
			else if (!privateMode && count > 0 && args[0] == 6)
			{
				char reply[64];
				int row;

				row = originMode ? (cursorY - scrollTop + 1) : (cursorY + 1);
				snprintf(reply, sizeof(reply), "\033[%d;%dR", row, cursorX + 1);
				[self sendBytesToPty:reply length:strlen(reply)];
			}
			break;

		case 'c':
			if (privatePrefix == '>')
			{
				/* Secondary DA: identify as a modern VT100-compatible emulator. */
				[self sendBytesToPty:"\033[>0;177;0c" length:11];
			}
			else if (!privateMode)
			{
				/* Primary device attributes: VT100 with advanced video option. */
				[self sendBytesToPty:"\033[?1;2c" length:7];
			}
			break;

		default:
			break;
	}
}

- (unichar)translateCharacter:(unsigned char)c
{
	bool special;

	special = useG1Charset ? g1SpecialGraphics : g0SpecialGraphics;
	if (!special)
	{
		return (unichar)c;
	}

	/* VT100 DEC Special Graphics character set.  ncurses uses these bytes
	   for borders, separators, arrows, and status-field decoration. */
	switch (c)
	{
		case '`': return 0x25C6; /* diamond */
		case 'a': return 0x2592; /* checkerboard */
		case 'f': return 0x00B0; /* degree */
		case 'g': return 0x00B1; /* plus/minus */
		case 'j': return 0x2518; /* lower right */
		case 'k': return 0x2510; /* upper right */
		case 'l': return 0x250C; /* upper left */
		case 'm': return 0x2514; /* lower left */
		case 'n': return 0x253C; /* crossing */
		case 'o': return 0x23BA; /* scan line 1 */
		case 'p': return 0x23BB; /* scan line 3 */
		case 'q': return 0x2500; /* horizontal */
		case 'r': return 0x23BC; /* scan line 7 */
		case 's': return 0x23BD; /* scan line 9 */
		case 't': return 0x251C; /* left tee */
		case 'u': return 0x2524; /* right tee */
		case 'v': return 0x2534; /* bottom tee */
		case 'w': return 0x252C; /* top tee */
		case 'x': return 0x2502; /* vertical */
		case 'y': return 0x2264; /* less/equal */
		case 'z': return 0x2265; /* greater/equal */
		case '{': return 0x03C0; /* pi */
		case '|': return 0x2260; /* not equal */
		case '}': return 0x00A3; /* pound */
		case '~': return 0x00B7; /* middle dot */
		default: return (unichar)c;
	}
}


- (void)executeEmbeddedControl:(unsigned char)c
{
	/*
		VT100 C0 controls remain active while an ESC or CSI sequence is being
		collected.  They perform their normal action without terminating the
		surrounding sequence.  CAN, SUB, and ESC are handled by the parser
		itself because they alter or cancel sequence collection.
	*/
	if (c == 0x07)
	{
		NSBeep();
	}
	else if (c == 0x08)
	{
		wrapPending = false;
		cursorX--;
		[self clampCursor];
	}
	else if (c == 0x09)
	{
		int next;

		wrapPending = false;
		next = cursorX + 1;
		while (next < terminalCols && !tabStops[next])
		{
			next++;
		}
		cursorX = (next < terminalCols) ? next : terminalCols - 1;
	}
	else if (c == 0x0A || c == 0x0B || c == 0x0C)
	{
		[self indexDown];
	}
	else if (c == 0x0D)
	{
		wrapPending = false;
		lineWrapped[cursorY] = 0;
		cursorX = 0;
		if (newlineMode)
		{
			[self indexDown];
		}
	}
	else if (c == 0x0E)
	{
		useG1Charset = true;
	}
	else if (c == 0x0F)
	{
		useG1Charset = false;
	}
}

- (void)processByte:(unsigned char)c
{
	/*
		Parser states:
			0 = ground
			1 = ESC received
			2 = CSI sequence
			3 = OSC string
			4 = DCS/SOS/PM/APC string
			5 = ESC seen inside a control string (waiting for ST '\\')
			6 = one-byte character-set/designation sequence

		CSI parameter and intermediate bytes must be consumed until a final byte
		in the range 0x40-0x7e arrives.  Treating an intermediate byte (notably
		the space in DECSCUSR, CSI Ps SP q) as a final byte causes the remaining
		bytes to leak onto the screen as ordinary text.  Vim emits several such
		xterm sequences while moving its cursor.
	*/
	if (parser.state == 0)
	{
		/* Decode UTF-8 before interpreting standalone C1 bytes.  Modern
		   ncurses uses Unicode line drawing whenever the locale permits it. */
		if (parser.utf8Remaining > 0)
		{
			if ((c & 0xC0) == 0x80)
			{
				parser.utf8Codepoint = (parser.utf8Codepoint << 6) | (uint32_t)(c & 0x3F);
				parser.utf8Remaining--;
				if (parser.utf8Remaining == 0)
				{
					unichar decoded;
					decoded = (parser.utf8Codepoint <= 0xFFFFU) ?
						(unichar)parser.utf8Codepoint : (unichar)0xFFFD;
					[self putChar:decoded];
				}
				return;
			}
			parser.utf8Remaining = 0;
			parser.utf8Codepoint = 0;
		}

		if (c == 0x9B)
		{
			parser.state = 2;
			parser.length = 0;
		}
		else if (c == 0x9D)
		{
			parser.state = 3;
			parser.length = 0;
		}
		else if (c == 0x90 || c == 0x98 || c == 0x9E || c == 0x9F)
		{
			parser.state = 4;
			parser.length = 0;
		}
		else if (c == 0x0E)
		{
			useG1Charset = true;
		}
		else if (c == 0x0F)
		{
			useG1Charset = false;
		}
		else if (c == 0x1B)
		{
			parser.state = 1;
			parser.length = 0;
		}
		else if (c == '\r')
		{
			wrapPending = false;
			lineWrapped[cursorY] = 0;
			cursorX = 0;
			if (newlineMode)
			{
				[self indexDown];
			}
		}
		else if (c == '\n' || c == 0x0B || c == 0x0C)
		{
			[self indexDown];
		}
		else if (c == '\b' || c == 0x7F)
		{
			wrapPending = false;
			cursorX--;
			[self clampCursor];
		}
		else if (c == '\t')
		{
			int next;

			wrapPending = false;
			next = cursorX + 1;
			while (next < terminalCols && !tabStops[next])
			{
				next++;
			}
			cursorX = (next < terminalCols) ? next : terminalCols - 1;
		}
		else if (c >= 0xC2 && c <= 0xDF)
		{
			parser.utf8Codepoint = (uint32_t)(c & 0x1F);
			parser.utf8Remaining = 1;
		}
		else if (c >= 0xE0 && c <= 0xEF)
		{
			parser.utf8Codepoint = (uint32_t)(c & 0x0F);
			parser.utf8Remaining = 2;
		}
		else if (c >= 0xF0 && c <= 0xF4)
		{
			parser.utf8Codepoint = (uint32_t)(c & 0x07);
			parser.utf8Remaining = 3;
		}
		else if (c >= 32)
		{
			[self putChar:[self translateCharacter:c]];
		}
	}
	else if (parser.state == 1)
	{
		if (c == 0x18 || c == 0x1A)
		{
			/* CAN/SUB abort the escape sequence. */
			parser.state = 0;
			parser.length = 0;
		}
		else if (c == 0x1B)
		{
			/* A new ESC restarts escape-sequence collection. */
			parser.state = 1;
			parser.length = 0;
		}
		else if (c < 0x20)
		{
			[self executeEmbeddedControl:c];
		}
		else if (c == '[')
		{
			parser.state = 2;
			parser.length = 0;
		}
		else if (c == ']')
		{
			parser.state = 3;
			parser.length = 0;
		}
		else if (c == 'P' || c == 'X' || c == '^' || c == '_')
		{
			parser.state = 4;
			parser.length = 0;
		}
		else if (c == '(' || c == ')' || c == '*' || c == '+' ||
			 c == '-' || c == '.' || c == '/' || c == '#')
		{
			/* VT100 G0/G1 character-set designation.  G2/G3 and DEC line
			   attributes are consumed for compatibility. */
			parser.charsetTarget = (c == '#') ? 4 : ((c == ')') ? 1 : 0);
			parser.state = 6;
		}
		else if (c == '7')
		{
			savedX = cursorX;
			savedY = cursorY;
			savedFg = currentFg;
			savedBg = currentBg;
			savedFgUnseparated = currentFgUnseparated;
			savedFgSeparated = currentFgSeparated;
			savedBgUnseparated = currentBgUnseparated;
			savedBgSeparated = currentBgSeparated;
			savedBold = currentBold;
			savedDim = currentDim;
			savedUnderline = currentUnderline;
			savedBlink = currentBlink;
			savedReverse = currentReverse;
			savedOriginMode = originMode;
			savedAutoWrapMode = autoWrapMode;
			savedG0SpecialGraphics = g0SpecialGraphics;
			savedG1SpecialGraphics = g1SpecialGraphics;
			savedUseG1Charset = useG1Charset;
			parser.state = 0;
		}
		else if (c == '8')
		{
			wrapPending = false;
			cursorX = savedX;
			cursorY = savedY;
			currentFg = savedFg;
			currentBg = savedBg;
			currentFgUnseparated = savedFgUnseparated;
			currentFgSeparated = savedFgSeparated;
			currentBgUnseparated = savedBgUnseparated;
			currentBgSeparated = savedBgSeparated;
			currentBold = savedBold;
			currentDim = savedDim;
			currentUnderline = savedUnderline;
			currentBlink = savedBlink;
			currentReverse = savedReverse;
			originMode = savedOriginMode;
			autoWrapMode = savedAutoWrapMode;
			g0SpecialGraphics = savedG0SpecialGraphics;
			g1SpecialGraphics = savedG1SpecialGraphics;
			useG1Charset = savedUseG1Charset;
			[self clampCursor];
			parser.state = 0;
		}
		else if (c == 'H')
		{
			/* HTS: set a horizontal tab stop at the current column. */
			tabStops[cursorX] = true;
			parser.state = 0;
		}
		else if (c == 'Z')
		{
			/* DECID: same response as primary DA. */
			[self sendBytesToPty:"\033[?1;2c" length:7];
			parser.state = 0;
		}
		else if (c == '=')
		{
			applicationKeypad = true;
			parser.state = 0;
		}
		else if (c == '>')
		{
			applicationKeypad = false;
			parser.state = 0;
		}
		else if (c == 'D')
		{
			[self indexDown];
			parser.state = 0;
		}
		else if (c == 'E')
		{
			[self newLine];
			cursorX = 0;
			parser.state = 0;
		}
		else if (c == 'M')
		{
			wrapPending = false;
			if (cursorY == scrollTop)
			{
				[self scrollDownInRegionFrom:scrollTop to:scrollBottom count:1];
			}
			else if (cursorY > 0)
			{
				/* RI outside the top margin moves on the physical screen. */
				cursorY--;
			}
			parser.state = 0;
		}
		else if (c == 'c')
		{
			wrapPending = false;
			currentFg = 192;
			currentFgUnseparated = 192;
			currentFgSeparated = 192;
			currentBg = 0;
			currentBgUnseparated = 0;
			currentBgSeparated = 0;
			currentBold = false;
			currentDim = false;
			currentUnderline = false;
			currentBlink = false;
			currentReverse = false;
			insertMode = false;
			applicationCursorKeys = false;
			applicationKeypad = false;
			smoothScrollMode = false;
			screenReverseMode = false;
			newlineMode = false;
			cursorShown = true;
			originMode = false;
			autoWrapMode = true;
			g0SpecialGraphics = false;
			g1SpecialGraphics = false;
			useG1Charset = false;
			for (int tabIndex = 0; tabIndex < PHOSPHOR_MAX_COLS; tabIndex++)
			{
				tabStops[tabIndex] = (tabIndex > 0 && (tabIndex % 8) == 0);
			}
			[self resetScrollRegion];
			[self clearScreen];
			cursorX = 0;
			cursorY = 0;
			parser.state = 0;
		}
		else
		{
			/* ESC = and ESC > select keypad modes; other single-byte ESC
			   functions that we do not emulate are safely consumed here. */
			parser.state = 0;
		}
	}
	else if (parser.state == 2)
	{
		if (c == 0x18 || c == 0x1A)
		{
			/* CAN/SUB abort the sequence. */
			parser.state = 0;
			parser.length = 0;
		}
		else if (c == 0x1B)
		{
			parser.state = 1;
			parser.length = 0;
		}
		else if (c >= 0x20 && c <= 0x3F)
		{
			/* Parameter bytes (0x30-0x3f) and intermediate bytes
			   (0x20-0x2f) are all part of the CSI sequence. */
			if (parser.length < (int)sizeof(parser.buffer) - 1)
			{
				parser.buffer[parser.length++] = (char)c;
				parser.buffer[parser.length] = '\0';
			}
		}
		else if (c >= 0x40 && c <= 0x7E)
		{
			[self handleCSI:(char)c];
			parser.state = 0;
			parser.length = 0;
		}
		else if (c < 0x20)
		{
			/*
				C0 controls inside CSI execute immediately, but sequence
				collection continues.  vttest deliberately inserts BS, HT,
				CR, LF, SO, and SI into cursor-control sequences.
			*/
			[self executeEmbeddedControl:c];
		}
		else
		{
			parser.state = 0;
			parser.length = 0;
		}
	}
	else if (parser.state == 3 || parser.state == 4)
	{
		/* OSC terminates with BEL or ST.  DCS/SOS/PM/APC terminate with ST.
		   Their payloads are intentionally ignored. */
		if ((parser.state == 3 && c == 0x07) || c == 0x9C)
		{
			parser.state = 0;
		}
		else if (c == 0x1B)
		{
			parser.state = 5;
		}
	}
	else if (parser.state == 5)
	{
		if (c == '\\')
		{
			parser.state = 0;
		}
		else if (c != 0x1B)
		{
			/* False alarm: remain inside the ignored control string. */
			parser.state = 4;
		}
	}
	else if (parser.state == 6)
	{
		if (parser.charsetTarget == 4 && c == '8')
		{
			for (int y = 0; y < terminalRows; y++)
			{
				for (int x = 0; x < terminalCols; x++)
				{
					cells[y][x].ch = 'E';
					cells[y][x].fgUnseparated = currentFgUnseparated;
					cells[y][x].fgSeparated = currentFgSeparated;
					cells[y][x].bgUnseparated = currentBgUnseparated;
					cells[y][x].bgSeparated = currentBgSeparated;
					cells[y][x].fg = interpolateSeparatedEnergy(cells[y][x].fgUnseparated, cells[y][x].fgSeparated);
					cells[y][x].bg = interpolateSeparatedEnergy(cells[y][x].bgUnseparated, cells[y][x].bgSeparated);
					cells[y][x].bold = currentBold;
					cells[y][x].reverse = currentReverse;
				}
			}
			cursorX = 0;
			cursorY = 0;
			[self scheduleLiveRedraw];
		}
		else if (parser.charsetTarget == 0)
		{
			g0SpecialGraphics = (c == '0');
		}
		else if (parser.charsetTarget == 1)
		{
			g1SpecialGraphics = (c == '0');
		}
		parser.state = 0;
	}
}


- (void)appendBytes:(const unsigned char *)bytes length:(NSUInteger)length
{
	NSUInteger i;
	CFTimeInterval parseStarted;

	parseStarted = CACurrentMediaTime();

	/*
		Cursor suppression is deliberately based on OUTPUT VOLUME, not duration.

		A person can type indefinitely, or hold a key down indefinitely, and the
		cursor should remain visible. Those cases produce only a small number of
		bytes per short interval.

		A program repainting a screen or dumping text produces kilobytes almost
		immediately. Accumulate bytes inside a 120 ms burst window and hide the
		cursor only after that burst exceeds 2048 bytes.

		This cleanly separates interactive typing/key-repeat from genuinely heavy
		terminal output without trying to infer intent from elapsed time alone.
	*/
	if (cursorOutputBurstStart <= 0.0 ||
		parseStarted - lastOutputActivity > 0.09 ||
		parseStarted - cursorOutputBurstStart > 0.15)
	{
		cursorOutputBurstStart = parseStarted;
		cursorOutputBurstBytes = 0;
	}

	cursorOutputBurstBytes += length;
	lastOutputActivity = parseStarted;

	if (!cursorSuppressedForOutput &&
		parseStarted - cursorOutputBurstStart <= 0.15 &&
		cursorOutputBurstBytes >= 512)
	{
		cursorSuppressedForOutput = true;
		[self scheduleCursorResumeAfterOutput];
	}
	else if (cursorSuppressedForOutput)
	{
		[self scheduleCursorResumeAfterOutput];
	}


	if (viewportOffset > 0)
	{
		viewportOffset = 0;
		[self invalidateMetalScrollRowCache];
	}


	for (i = 0; i < length; i++)
	{
		[self processByte:bytes[i]];
	}

	if (!cursorSuppressedForOutput)
	{
		cursorVisible = true;
	}
	[self scheduleLiveRedraw];

}

- (void)keyDown:(NSEvent *)event
{
	[self resetCursorBlinkForKeystroke];

	NSString *characters;
	unichar ch;
	const char *utf8;
	NSUInteger modifiers;

	characters = [event charactersIgnoringModifiers];
	modifiers = [event modifierFlags];

	if ((modifiers & NSEventModifierFlagCommand) && characters != nil && [characters length] > 0)
	{
		ch = [characters characterAtIndex:0];
		if (ch == 'c' || ch == 'C')
		{
			[self copySelectionToPasteboardPreservingLineBreaks:
				(modifiers & NSEventModifierFlagShift) != 0];
			return;
		}
		if (ch == 'v' || ch == 'V')
		{
			[self pasteFromPasteboard];
			return;
		}
	}

	if (characters != nil && [characters length] > 0)
	{
		ch = [characters characterAtIndex:0];

		if (ch == NSPageUpFunctionKey)
		{
			if (modifiers & NSEventModifierFlagShift)
			{
				[self setViewportOffsetClamped:viewportOffset + terminalRows];
			}
			else
			{
				viewportOffset = 0;
				[self sendBytesToPty:"\033[5~" length:4];
			}
			return;
		}
		if (ch == NSPageDownFunctionKey)
		{
			if (modifiers & NSEventModifierFlagShift)
			{
				[self setViewportOffsetClamped:viewportOffset - terminalRows];
			}
			else
			{
				viewportOffset = 0;
				[self sendBytesToPty:"\033[6~" length:4];
			}
			return;
		}
		if (ch == NSHomeFunctionKey && (modifiers & NSEventModifierFlagCommand))
		{
			[self setViewportOffsetClamped:[self maximumViewportOffset]];
			return;
		}
		if (ch == NSEndFunctionKey && (modifiers & NSEventModifierFlagCommand))
		{
			[self setViewportOffsetClamped:0];
			return;
		}
		if (ch == NSUpArrowFunctionKey)
		{
			viewportOffset = 0;
			[self sendBytesToPty:(applicationCursorKeys ? "\033OA" : "\033[A") length:3];
			return;
		}
		if (ch == NSDownArrowFunctionKey)
		{
			viewportOffset = 0;
			[self sendBytesToPty:(applicationCursorKeys ? "\033OB" : "\033[B") length:3];
			return;
		}
		if (ch == NSRightArrowFunctionKey)
		{
			viewportOffset = 0;
			[self sendBytesToPty:(applicationCursorKeys ? "\033OC" : "\033[C") length:3];
			return;
		}
		if (ch == NSLeftArrowFunctionKey)
		{
			viewportOffset = 0;
			[self sendBytesToPty:(applicationCursorKeys ? "\033OD" : "\033[D") length:3];
			return;
		}
		if (ch == NSHomeFunctionKey)
		{
			viewportOffset = 0;
			[self sendBytesToPty:"\033[H" length:3];
			return;
		}
		if (ch == NSEndFunctionKey)
		{
			viewportOffset = 0;
			[self sendBytesToPty:"\033[F" length:3];
			return;
		}
		if (ch == '\r' || ch == '\n')
		{
			viewportOffset = 0;
			[self sendBytesToPty:(newlineMode ? "\r\n" : "\r") length:(newlineMode ? 2 : 1)];
			return;
		}
		if (ch == NSDeleteFunctionKey)
		{
			viewportOffset = 0;
			[self sendBytesToPty:"\033[3~" length:4];
			return;
		}
		if (ch >= NSF1FunctionKey && ch <= NSF4FunctionKey)
		{
			static const char *pfKeys[] = { "\033OP", "\033OQ", "\033OR", "\033OS" };
			viewportOffset = 0;
			[self sendBytesToPty:pfKeys[ch - NSF1FunctionKey] length:3];
			return;
		}
		if (ch >= NSF5FunctionKey && ch <= NSF12FunctionKey)
		{
			static const char *functionKeys[] =
			{
				"\033[15~", "\033[17~", "\033[18~", "\033[19~",
				"\033[20~", "\033[21~", "\033[23~", "\033[24~"
			};
			const char *sequence;
			viewportOffset = 0;
			sequence = functionKeys[ch - NSF5FunctionKey];
			[self sendBytesToPty:sequence length:strlen(sequence)];
			return;
		}
	}

	viewportOffset = 0;
	characters = [event characters];
	if (characters == nil || [characters length] == 0)
	{
		return;
	}

	utf8 = [characters UTF8String];
	if (utf8 != NULL)
	{
		[self sendBytesToPty:utf8 length:strlen(utf8)];
	}
}

- (void)mouseDown:(NSEvent *)event
{
	int displayY;

	[[self window] makeFirstResponder:self];


	[self cellForEvent:event x:&selectionStartX y:&displayY];
	selectionStartLine = [self absoluteLineForDisplayRow:displayY];
	selectionEndX = selectionStartX;
	selectionEndLine = selectionStartLine;
	hasSelection = true;
	selecting = true;
	[self scheduleLiveRedraw];
}

- (void)mouseDragged:(NSEvent *)event
{
	int displayY;

	if (!selecting)
	{
		return;
	}

	[self cellForEvent:event x:&selectionEndX y:&displayY];
	selectionEndLine = [self absoluteLineForDisplayRow:displayY];
	[self scheduleLiveRedraw];
}

- (void)mouseUp:(NSEvent *)event
{
	int displayY;

	if (!selecting)
	{
		return;
	}

	[self cellForEvent:event x:&selectionEndX y:&displayY];
	selectionEndLine = [self absoluteLineForDisplayRow:displayY];
	selecting = false;

	if (selectionStartX == selectionEndX &&
		selectionStartLine == selectionEndLine)
	{
		hasSelection = false;
	}

	[self scheduleLiveRedraw];
}


- (void)rightMouseDown:(NSEvent *)event
{
	NSMenu *menu;
	NSMenuItem *cutItem;
	NSMenuItem *copyItem;
	NSMenuItem *copyWithLineBreaksItem;
	NSMenuItem *pasteItem;
	NSPasteboard *pasteboard;
	NSString *pasteString;
	BOOL selectionAvailable;
	BOOL pasteAvailable;

	[[self window] makeFirstResponder:self];

	selectionAvailable = hasSelection && [[self selectedText] length] > 0;

	pasteboard = [NSPasteboard generalPasteboard];
	pasteString = [pasteboard stringForType:NSPasteboardTypeString];
	pasteAvailable = pasteString != nil && [pasteString length] > 0;

	menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];

	cutItem = [[[NSMenuItem alloc] initWithTitle:@"Cut"
		action:@selector(cut:) keyEquivalent:@""] autorelease];
	[cutItem setTarget:self];
	[cutItem setEnabled:selectionAvailable];
	[menu addItem:cutItem];

	copyItem = [[[NSMenuItem alloc] initWithTitle:@"Copy"
		action:@selector(copy:) keyEquivalent:@""] autorelease];
	[copyItem setTarget:self];
	[copyItem setEnabled:selectionAvailable];
	[menu addItem:copyItem];

	copyWithLineBreaksItem = [[[NSMenuItem alloc]
		initWithTitle:@"Copy with Line Breaks"
		action:@selector(copyWithLineBreaks:)
		keyEquivalent:@""] autorelease];
	[copyWithLineBreaksItem setTarget:self];
	[copyWithLineBreaksItem setEnabled:selectionAvailable];
	[menu addItem:copyWithLineBreaksItem];

	pasteItem = [[[NSMenuItem alloc] initWithTitle:@"Paste"
		action:@selector(paste:) keyEquivalent:@""] autorelease];
	[pasteItem setTarget:self];
	[pasteItem setEnabled:pasteAvailable];
	[menu addItem:pasteItem];

	[NSMenu popUpContextMenu:menu withEvent:event forView:self];
}

- (void)scrollWheel:(NSEvent *)event
{
	static CGFloat accumulatedScroll = 0.0;
	CGFloat delta;
	CGFloat unitsPerRow;
	int rowDelta;
	int maximumOffset;

	if (scrollbackCount <= 0)
	{
		return;
	}

	/*
		High-resolution wheels and trackpads produce many fractional events.
		Accumulate those events into terminal-row movements so the Metal view is
		not redrawn for every tiny delta.
	*/
	delta = [event scrollingDeltaY];
	unitsPerRow = [event hasPreciseScrollingDeltas] ? 12.0 : 1.0;
	accumulatedScroll += delta / unitsPerRow;

	rowDelta = (int)trunc(accumulatedScroll);
	if (rowDelta == 0)
	{
		return;
	}

	accumulatedScroll -= (CGFloat)rowDelta;
	maximumOffset = scrollbackCount;
	[self setViewportOffsetClamped:
		clampInt(viewportOffset + rowDelta, 0, maximumOffset)];
	cursorVisible = (viewportOffset == 0);

	[self scheduleLiveRedraw];
}

- (void)flagsChanged:(NSEvent *)event
{
	(void)event;
}

- (void)sendStringToPty:(NSString *)string
{
	const char *utf8;

	utf8 = [string UTF8String];
	if (utf8 != NULL)
	{
		[self sendBytesToPty:utf8 length:strlen(utf8)];
	}
}

- (void)sendBytesToPty:(const char *)bytes length:(NSUInteger)length
{
	NSUInteger offset;

	viewportOffset = 0;

	if (g_masterFd < 0 || bytes == NULL || length == 0)
	{
		return;
	}

	offset = 0;
	while (offset < length)
	{
		ssize_t result;

		result = write(g_masterFd, bytes + offset, length - offset);
		if (result > 0)
		{
			offset += (NSUInteger)result;
			continue;
		}

		if (result < 0 && errno == EINTR)
		{
			continue;
		}

		if (result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
		{
			fd_set writeSet;
			struct timeval timeout;
			int ready;

			FD_ZERO(&writeSet);
			FD_SET(g_masterFd, &writeSet);
			timeout.tv_sec = 0;
			timeout.tv_usec = 100000;

			ready = select(g_masterFd + 1, NULL, &writeSet, NULL, &timeout);
			if (ready > 0)
			{
				continue;
			}
			if (ready < 0 && errno == EINTR)
			{
				continue;
			}
		}

		break;
	}
}

- (void)updatePtyWindowSize
{
	struct winsize ws;

	if (g_masterFd < 0)
	{
		return;
	}

	memset(&ws, 0, sizeof(ws));
	ws.ws_col = (unsigned short)terminalCols;
	ws.ws_row = (unsigned short)terminalRows;
	ws.ws_xpixel = (unsigned short)lrint((CGFloat)terminalCols * g_cellWidth);
	ws.ws_ypixel = (unsigned short)lrint((CGFloat)terminalRows * g_cellHeight);

	/*
		TIOCSWINSZ updates the PTY geometry and causes the kernel to deliver
		SIGWINCH to the foreground process group. Do not send duplicate signals
		manually; full-screen applications can receive hundreds of resize events
		during a live Cocoa drag.
	*/
	(void)ioctl(g_masterFd, TIOCSWINSZ, &ws);
}

- (void)schedulePtyWindowSizeUpdate
{
	/*
		Coalesce live-resize traffic. The view geometry changes immediately, but
		the PTY receives at most one update every 30 ms. This is responsive while
		avoiding SIGWINCH storms that can destabilize bpytop/btop.
	*/
	if (resizeTimer != nil)
	{
		[resizeTimer invalidate];
		resizeTimer = nil;
	}

	resizeTimer = [NSTimer scheduledTimerWithTimeInterval:0.030
		target:self
		selector:@selector(applyPtyWindowSizeUpdate:)
		userInfo:nil
		repeats:NO];
}

- (void)applyPtyWindowSizeUpdate:(NSTimer *)timer
{
	(void)timer;

	resizeTimer = nil;
	[self updatePtyWindowSize];
}

- (void)setupMetalRenderer
{
	NSError *error;
	id<MTLLibrary> library;
	id<MTLFunction> vertexFunction;
	id<MTLFunction> fragmentFunction;
	id<MTLFunction> backgroundFunction;
	id<MTLFunction> bloomVertexFunction;
	id<MTLFunction> bloomCompositeFunction;
    id<MTLFunction> emissionFunction;
    id<MTLFunction> reservoirDisplayFunction;
    id<MTLFunction> reservoirBloomFunction;
    id<MTLFunction> reservoirComputeFunction;
	MTLRenderPipelineDescriptor *pipelineDescriptor;
	MTLSamplerDescriptor *samplerDescriptor;

	metalDevice = [MTLCreateSystemDefaultDevice() retain];
	if (metalDevice == nil)
	{
		fprintf(stderr, "Phosphor requires a Metal-capable GPU.\n");
        exit(EXIT_FAILURE);
	}

	metalCommandQueue = [metalDevice newCommandQueue];
	error = nil;
	library = [metalDevice newLibraryWithSource:phosphorMetalShaderSource()
		options:nil error:&error];
	if (library == nil)
	{
		fprintf(stderr, "Metal shader compilation failed: %s\n",
			[[error localizedDescription] UTF8String]);
		exit(EXIT_FAILURE);
	}

	vertexFunction = [library newFunctionWithName:@"phosphor_vertex"];
	fragmentFunction = [library newFunctionWithName:@"phosphor_fragment"];
	backgroundFunction = [library newFunctionWithName:@"crt_background_fragment"];
	bloomVertexFunction = [library newFunctionWithName:@"bloom_vertex"];
	bloomCompositeFunction = [library newFunctionWithName:@"bloom_composite_fragment"];
    emissionFunction = [library newFunctionWithName:@"reservoir_emission_fragment"];
    reservoirDisplayFunction = [library newFunctionWithName:@"reservoir_display_fragment"];
    reservoirBloomFunction = [library newFunctionWithName:@"reservoir_bloom_fragment"];
    reservoirComputeFunction = [library newFunctionWithName:@"reservoir_decay_kernel"];

	pipelineDescriptor = [[[MTLRenderPipelineDescriptor alloc] init] autorelease];
	[pipelineDescriptor setVertexFunction:vertexFunction];
	[pipelineDescriptor setFragmentFunction:fragmentFunction];
	pipelineDescriptor.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
	pipelineDescriptor.colorAttachments[0].blendingEnabled = YES;
	pipelineDescriptor.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
	pipelineDescriptor.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
	pipelineDescriptor.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
	pipelineDescriptor.colorAttachments[0].destinationRGBBlendFactor =
		MTLBlendFactorOneMinusSourceAlpha;
	pipelineDescriptor.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
	pipelineDescriptor.colorAttachments[0].destinationAlphaBlendFactor =
		MTLBlendFactorOneMinusSourceAlpha;

	metalPipeline = [metalDevice newRenderPipelineStateWithDescriptor:pipelineDescriptor
		error:&error];

	/*
		The phosphor is energy, not paint: the inverse cursor and selected text
		retain dedicated overlays so they stay crisp above the pixel reservoir.
	*/
	pipelineDescriptor.colorAttachments[0].blendingEnabled = YES;
	pipelineDescriptor.colorAttachments[0].rgbBlendOperation = MTLBlendOperationMax;
	pipelineDescriptor.colorAttachments[0].alphaBlendOperation = MTLBlendOperationMax;
	pipelineDescriptor.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
	pipelineDescriptor.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOne;
	pipelineDescriptor.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
	pipelineDescriptor.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOne;

	metalLiveMaxPipeline =
		[metalDevice newRenderPipelineStateWithDescriptor:pipelineDescriptor
			error:&error];

	/* Restore the normal pipeline blend state for later pipeline descriptors. */
	pipelineDescriptor.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
	pipelineDescriptor.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
	pipelineDescriptor.colorAttachments[0].sourceRGBBlendFactor =
		MTLBlendFactorSourceAlpha;
	pipelineDescriptor.colorAttachments[0].destinationRGBBlendFactor =
		MTLBlendFactorOneMinusSourceAlpha;
	pipelineDescriptor.colorAttachments[0].sourceAlphaBlendFactor =
		MTLBlendFactorOne;
	pipelineDescriptor.colorAttachments[0].destinationAlphaBlendFactor =
		MTLBlendFactorOneMinusSourceAlpha;

	/*
		The CRT background is an opaque full-screen pass containing the vertical
		phosphor glow and inset rounded screen outline.
	*/
	[pipelineDescriptor setVertexFunction:bloomVertexFunction];
	[pipelineDescriptor setFragmentFunction:backgroundFunction];
	pipelineDescriptor.colorAttachments[0].blendingEnabled = NO;
	metalBackgroundPipeline =
		[metalDevice newRenderPipelineStateWithDescriptor:pipelineDescriptor
			error:&error];

	/*
		The blurred full-screen texture is composited additively behind the sharp
		terminal image.
	*/
	[pipelineDescriptor setVertexFunction:bloomVertexFunction];
	[pipelineDescriptor setFragmentFunction:bloomCompositeFunction];
	pipelineDescriptor.colorAttachments[0].blendingEnabled = YES;
	pipelineDescriptor.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
	pipelineDescriptor.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOne;
	pipelineDescriptor.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
	pipelineDescriptor.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOne;
	metalBloomCompositePipeline =
		[metalDevice newRenderPipelineStateWithDescriptor:pipelineDescriptor
			error:&error];

    /* Two half-float channels: native-pixel light and the glyph halo. */
    [pipelineDescriptor setVertexFunction:vertexFunction];
    [pipelineDescriptor setFragmentFunction:emissionFunction];
    pipelineDescriptor.colorAttachments[0].pixelFormat = MTLPixelFormatRG16Float;
    pipelineDescriptor.colorAttachments[0].blendingEnabled = YES;
    pipelineDescriptor.colorAttachments[0].rgbBlendOperation = MTLBlendOperationMax;
    pipelineDescriptor.colorAttachments[0].alphaBlendOperation = MTLBlendOperationMax;
    pipelineDescriptor.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
    pipelineDescriptor.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOne;
    pipelineDescriptor.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
    pipelineDescriptor.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOne;
    metalEmissionMaxPipeline =
        [metalDevice newRenderPipelineStateWithDescriptor:pipelineDescriptor
            error:&error];

    /* A selected cell's inverse background must be able to darken text. */
    pipelineDescriptor.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
    pipelineDescriptor.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
    pipelineDescriptor.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
    pipelineDescriptor.colorAttachments[0].destinationRGBBlendFactor =
        MTLBlendFactorOneMinusSourceAlpha;
    pipelineDescriptor.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
    pipelineDescriptor.colorAttachments[0].destinationAlphaBlendFactor =
        MTLBlendFactorOneMinusSourceAlpha;
    metalEmissionOverPipeline =
        [metalDevice newRenderPipelineStateWithDescriptor:pipelineDescriptor
            error:&error];

    [pipelineDescriptor setVertexFunction:bloomVertexFunction];
    [pipelineDescriptor setFragmentFunction:reservoirDisplayFunction];
    pipelineDescriptor.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    pipelineDescriptor.colorAttachments[0].blendingEnabled = YES;
    pipelineDescriptor.colorAttachments[0].rgbBlendOperation = MTLBlendOperationMax;
    pipelineDescriptor.colorAttachments[0].alphaBlendOperation = MTLBlendOperationMax;
    pipelineDescriptor.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
    pipelineDescriptor.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOne;
    pipelineDescriptor.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
    pipelineDescriptor.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOne;
    metalReservoirDisplayPipeline =
        [metalDevice newRenderPipelineStateWithDescriptor:pipelineDescriptor
            error:&error];

    [pipelineDescriptor setFragmentFunction:reservoirBloomFunction];
    pipelineDescriptor.colorAttachments[0].blendingEnabled = NO;
    metalReservoirBloomPipeline =
        [metalDevice newRenderPipelineStateWithDescriptor:pipelineDescriptor
            error:&error];

    metalReservoirComputePipeline =
        [metalDevice newComputePipelineStateWithFunction:reservoirComputeFunction
            error:&error];

	[vertexFunction release];
	[fragmentFunction release];
	[backgroundFunction release];
	[bloomVertexFunction release];
	[bloomCompositeFunction release];
    [emissionFunction release];
    [reservoirDisplayFunction release];
    [reservoirBloomFunction release];
    [reservoirComputeFunction release];
	[library release];

	if (metalPipeline == nil || metalLiveMaxPipeline == nil ||
		metalBackgroundPipeline == nil || metalBloomCompositePipeline == nil ||
        metalEmissionMaxPipeline == nil || metalEmissionOverPipeline == nil ||
        metalReservoirDisplayPipeline == nil || metalReservoirBloomPipeline == nil ||
        metalReservoirComputePipeline == nil)
	{
		fprintf(stderr, "Metal pipeline creation failed: %s\n",
			[[error localizedDescription] UTF8String]);
		exit(EXIT_FAILURE);
	}

	samplerDescriptor = [[[MTLSamplerDescriptor alloc] init] autorelease];
	/* Keep full-frame bloom sampling linear; only glyphs need native texels. */
	samplerDescriptor.minFilter = MTLSamplerMinMagFilterLinear;
	samplerDescriptor.magFilter = MTLSamplerMinMagFilterLinear;
	samplerDescriptor.sAddressMode = MTLSamplerAddressModeClampToEdge;
	samplerDescriptor.tAddressMode = MTLSamplerAddressModeClampToEdge;
	metalSampler = [metalDevice newSamplerStateWithDescriptor:samplerDescriptor];

	/* Core Text already antialiases the glyph mask at device-pixel resolution. */
	samplerDescriptor.minFilter = MTLSamplerMinMagFilterNearest;
	samplerDescriptor.magFilter = MTLSamplerMinMagFilterNearest;
	metalGlyphSampler = [metalDevice newSamplerStateWithDescriptor:samplerDescriptor];
	[self rebuildMetalBloomKernelIfNeeded];

	metalView = [[MTKView alloc] initWithFrame:[self bounds] device:metalDevice];
	[metalView setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
	[metalView setColorPixelFormat:MTLPixelFormatBGRA8Unorm];
	[metalView setClearColor:MTLClearColorMake(0.0, 0.0, 0.0, 1.0)];
	/*
		Use MTKView's display-synchronized 30 Hz clock, but only while the
		terminal is changing.  The view normally rests paused. New terminal output,
		cursor transitions, or active phosphor decay wake it; once the image becomes
		static it pauses again. This retains smooth vsync-paced decay without running
		the expensive full-frame bloom pipeline continuously.
	*/
	[metalView setPreferredFramesPerSecond:30];
	[metalView setEnableSetNeedsDisplay:NO];
	/*
		The rolling raster beam is time-driven, so Metal must keep presenting
		frames even when terminal contents are otherwise static.
	*/
	[metalView setPaused:NO];
	[metalView setFramebufferOnly:YES];
	[metalView setWantsLayer:YES];

	/*
		When the MTKView grows, the old drawable remains top-left anchored until
		the next Metal frame arrives. Explicitly fill everything outside that old
		drawable with opaque black so newly exposed pixels can never show stale
		backing-store contents.
	*/
	metalView.layer.opaque = YES;
	metalView.layer.backgroundColor =
		[[NSColor blackColor] CGColor];
	metalView.layer.masksToBounds = YES;

	/*
		Core Animation's default contentsGravity ("resize") stretches the most
		recently presented drawable to fill the layer's new bounds the instant
		AppKit changes the view's frame, which happens before Metal has had a
		chance to render a frame at the new size. That stretch is what reads as
		a brief scale/wiggle while dragging the window edge. Anchoring the
		existing contents at the top-left avoids any resampling of the image;
		the drawable itself is kept in sync with the view every frame, so the
		anchored content is replaced almost immediately with a correctly sized
		frame instead of ever being visibly scaled.
	*/
	metalView.layer.contentsGravity = kCAGravityTopLeft;
	metalDelegate = [[PhosphorMetalDelegate alloc] initWithOwner:self];
	[metalView setDelegate:metalDelegate];
	[self addSubview:metalView positioned:NSWindowBelow relativeTo:nil];

	[self rebuildMetalGlyphAtlas];
	metalReady = metalGlyphAtlas != nil;
    metalReservoirAnimateUntil = CACurrentMediaTime() + g_phosphorPersistenceSeconds;
	if (!metalReady)
	{
		fprintf(stderr, "Phosphor: unable to create native-pixel Metal glyph atlas.\n");
		exit(EXIT_FAILURE);
	}
	[metalView draw];
}

- (void)rebuildMetalBloomKernelIfNeeded
{
	CGFloat requestedSigma;

	if (metalDevice == nil)
	{
		return;
	}

	requestedSigma = clampCGFloat(g_textGlowRadius, 1.0, 80.0);
	if (metalBloomBlur != nil &&
		fabs(metalBloomSigma - requestedSigma) < 0.001)
	{
		return;
	}

	[metalBloomBlur release];
	metalBloomBlur = [[MPSImageGaussianBlur alloc]
		initWithDevice:metalDevice sigma:(float)requestedSigma];
	metalBloomSigma = requestedSigma;
}

- (void)ensureMetalBloomTexturesForView:(MTKView *)view
{
	NSUInteger width;
	NSUInteger height;
	MTLTextureDescriptor *descriptor;

	width = (NSUInteger)MAX(1.0, view.drawableSize.width);
	height = (NSUInteger)MAX(1.0, view.drawableSize.height);

	if (metalBloomSourceTexture != nil &&
		metalBloomBlurTexture != nil &&
		metalBloomWidth == width &&
		metalBloomHeight == height)
	{
		return;
	}

	[metalBloomSourceTexture release];
	metalBloomSourceTexture = nil;
	[metalBloomBlurTexture release];
	metalBloomBlurTexture = nil;

	descriptor = [MTLTextureDescriptor
		texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
		width:width
		height:height
		mipmapped:NO];
	descriptor.storageMode = MTLStorageModePrivate;
	descriptor.usage = MTLTextureUsageRenderTarget |
		MTLTextureUsageShaderRead |
		MTLTextureUsageShaderWrite;

	metalBloomSourceTexture =
		[metalDevice newTextureWithDescriptor:descriptor];
	metalBloomBlurTexture =
		[metalDevice newTextureWithDescriptor:descriptor];
	metalBloomWidth = width;
	metalBloomHeight = height;
}

/* One RG16Float live-light/glow surface and two R16Float phosphor reservoirs.
   Every texel corresponds to one actual framebuffer pixel: no font resampling. */
- (BOOL)ensureMetalReservoirTexturesForView:(MTKView *)view
{
    NSUInteger width;
    NSUInteger height;
    MTLTextureDescriptor *descriptor;

    width = (NSUInteger)MAX(1.0, view.drawableSize.width);
    height = (NSUInteger)MAX(1.0, view.drawableSize.height);
    if (metalEmissionTexture != nil && metalReservoirTextures[0] != nil &&
        metalReservoirTextures[1] != nil &&
        metalReservoirWidth == width && metalReservoirHeight == height)
    {
        return YES;
    }

    [metalEmissionTexture release];
    metalEmissionTexture = nil;
    for (int i = 0; i < 2; i++)
    {
        [metalReservoirTextures[i] release];
        metalReservoirTextures[i] = nil;
    }

    descriptor = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:MTLPixelFormatRG16Float
        width:width height:height mipmapped:NO];
    descriptor.storageMode = MTLStorageModePrivate;
    descriptor.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    metalEmissionTexture = [metalDevice newTextureWithDescriptor:descriptor];

    descriptor = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:MTLPixelFormatR16Float
        width:width height:height mipmapped:NO];
    descriptor.storageMode = MTLStorageModePrivate;
    descriptor.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    for (int i = 0; i < 2; i++)
    {
        metalReservoirTextures[i] =
            [metalDevice newTextureWithDescriptor:descriptor];
    }
    metalReservoirWidth = width;
    metalReservoirHeight = height;
    metalReservoirReadIndex = 0;
    metalReservoirValid = false;
    metalReservoirNeedsReset = false;
    metalReservoirLastFrame = 0.0;

    return metalEmissionTexture != nil && metalReservoirTextures[0] != nil &&
        metalReservoirTextures[1] != nil;
}

/*
	Rasterize each glyph at 2x its final device-pixel resolution and area-filter
	its grayscale coverage into the same compact R8 atlas.

	Only a single glyph-sized scratch bitmap is supersampled. Building a 2x
	atlas would use four times the pixels (and significantly more temporary RAM).
	Fractional placement is retained until after the high-resolution draw;
	the final atlas remains 1:1 with the display and uses nearest sampling.

	Terminal-cell geometry, box/block primitives, CRT effects, and glow are
	unchanged. The additional samples only improve ordinary glyph contours.
*/
#define METAL_GLYPH_SUPERSAMPLE 2u

- (void)rebuildMetalGlyphAtlas
{
	const NSUInteger columns = METAL_ATLAS_COLUMNS;
	const NSUInteger rows = METAL_ATLAS_ROWS;
	const NSUInteger glyphCount = METAL_ATLAS_GLYPH_COUNT;
	const NSUInteger samples = METAL_GLYPH_SUPERSAMPLE;
	CGFloat scale;
	NSUInteger width;
	NSUInteger height;
	NSUInteger narrowCellWidth;
	NSUInteger wideCellWidth;
	NSUInteger interiorHeight;
	NSUInteger tileWidth;
	NSUInteger tileHeight;
	NSUInteger scratchWidth;
	NSUInteger scratchHeight;
	BOOL needsWideVariant;

	if (metalDevice == nil)
	{
		return;
	}

	scale = ([self window] != nil) ?
		[[self window] backingScaleFactor] : [NSScreen.mainScreen backingScaleFactor];
	if (scale <= 0.0)
	{
		scale = 1.0;
	}

	/* Preserve native-pixel fractional cell widths and their independent variants. */
	narrowCellWidth = MAX((NSUInteger)floor(g_cellWidth * scale + 0.00001), 1u);
	wideCellWidth = MAX((NSUInteger)ceil(g_cellWidth * scale - 0.00001), 1u);
	wideCellWidth = MAX(wideCellWidth, narrowCellWidth);
	needsWideVariant = wideCellWidth > narrowCellWidth;
	interiorHeight = MAX((NSUInteger)ceil(g_cellHeight * scale), 1u);
	tileWidth = narrowCellWidth + (METAL_ATLAS_GUTTER * 2) +
		(needsWideVariant ? wideCellWidth + METAL_ATLAS_GUTTER : 0);
	tileHeight = interiorHeight + (METAL_ATLAS_GUTTER * 2);
	width = columns * tileWidth;
	height = rows * tileHeight;
	scratchWidth = wideCellWidth * samples;
	scratchHeight = interiorHeight * samples;

	if (width == 0 || height == 0 || width > SIZE_MAX / height ||
		scratchWidth > SIZE_MAX / scratchHeight)
	{
		fprintf(stderr, "Phosphor: glyph atlas dimensions overflow.\n");
		return;
	}

	@autoreleasepool
	{
		NSBitmapImageRep *bitmap;
		NSGraphicsContext *context;
		CGContextRef cgContext;
		CTFontRef coreTextFont;
		CGColorRef whiteColor;
		NSDictionary *attributes;
		MTLTextureDescriptor *descriptor;
		id<MTLTexture> replacementAtlas;
		unsigned char *pixels;
		unsigned char *coverage;
		NSUInteger bytesPerRow;
		size_t coverageBytes;

		/* The scratch bitmap is one character cell, not the entire atlas. */
		bitmap = [[[NSBitmapImageRep alloc]
			initWithBitmapDataPlanes:NULL
			pixelsWide:(NSInteger)scratchWidth
			pixelsHigh:(NSInteger)scratchHeight
			bitsPerSample:8
			samplesPerPixel:4
			hasAlpha:YES
			isPlanar:NO
			colorSpaceName:NSDeviceRGBColorSpace
			bitmapFormat:NSBitmapFormatAlphaFirst
			bytesPerRow:0
			bitsPerPixel:0] autorelease];
		if (bitmap == nil)
		{
			fprintf(stderr, "Phosphor: unable to allocate glyph raster scratch.\n");
			return;
		}

		context = [NSGraphicsContext graphicsContextWithBitmapImageRep:bitmap];
		if (context == nil)
		{
			fprintf(stderr, "Phosphor: unable to create glyph raster context.\n");
			return;
		}

		pixels = [bitmap bitmapData];
		bytesPerRow = [bitmap bytesPerRow];
		if (pixels == NULL || bytesPerRow < scratchWidth * 4)
		{
			fprintf(stderr, "Phosphor: invalid glyph raster scratch bitmap.\n");
			return;
		}

		coverageBytes = (size_t)width * (size_t)height;
		coverage = calloc(coverageBytes, 1);
		if (coverage == NULL)
		{
			fprintf(stderr, "Phosphor: unable to allocate compact glyph coverage.\n");
			return;
		}

		[NSGraphicsContext saveGraphicsState];
		[NSGraphicsContext setCurrentContext:context];
		cgContext = [context CGContext];
		CGContextSaveGState(cgContext);
		CGContextSetShouldAntialias(cgContext, true);
		CGContextSetAllowsAntialiasing(cgContext, true);
		/* Grayscale coverage; no RGB/LCD color-fringe smoothing. */
		CGContextSetShouldSmoothFonts(cgContext, false);
		CGContextSetAllowsFontSmoothing(cgContext, false);
		/* Allow fractional placement in the supersampled pixel grid. */
		CGContextSetShouldSubpixelPositionFonts(cgContext, true);
		CGContextSetAllowsFontSubpixelPositioning(cgContext, true);
		CGContextSetShouldSubpixelQuantizeFonts(cgContext, false);
		CGContextSetAllowsFontSubpixelQuantization(cgContext, false);
		CGContextSetTextMatrix(cgContext, CGAffineTransformIdentity);

		{
			NSString *atlasFontName;

			atlasFontName = normalizedTerminalFontName(g_settingFontName);
			coreTextFont = CTFontCreateWithName((CFStringRef)atlasFontName,
				g_fontSize * scale * (CGFloat)samples, NULL);
		}
		if (coreTextFont == NULL)
		{
			CGContextRestoreGState(cgContext);
			[NSGraphicsContext restoreGraphicsState];
			free(coverage);
			fprintf(stderr, "Phosphor: unable to create supersampled glyph font.\n");
			return;
		}

		whiteColor = CGColorCreateGenericRGB(1.0, 1.0, 1.0, 1.0);
		attributes = [NSDictionary dictionaryWithObjectsAndKeys:
			(id)coreTextFont, (id)kCTFontAttributeName,
			(id)whiteColor, (id)kCTForegroundColorAttributeName,
			nil];

		for (NSUInteger code = 0; code < glyphCount; code++)
		{
			@autoreleasepool
			{
				unichar ch;
				NSString *string;
				NSAttributedString *attributedString;
				CTLineRef line;
				CGFloat ascent;
				CGFloat descent;
				CGFloat leading;
				double lineWidth;

				ch = metalCharacterForGlyphIndex(code);
				if (code < 32 || code == 127)
				{
					ch = ' ';
				}

				string = [NSString stringWithCharacters:&ch length:1];
				attributedString = [[[NSAttributedString alloc]
					initWithString:string attributes:attributes] autorelease];
				line = CTLineCreateWithAttributedString(
					(CFAttributedStringRef)attributedString);
				ascent = 0.0;
				descent = 0.0;
				leading = 0.0;
				lineWidth = CTLineGetTypographicBounds(line,
					&ascent, &descent, &leading);

				for (NSUInteger variant = 0;
					variant < (needsWideVariant ? 2u : 1u); variant++)
				{
					NSUInteger interiorWidth;
					NSUInteger atlasX;
					NSUInteger atlasY;
					CGRect scratchTile;
					CGFloat baselineX;
					CGFloat baselineY;

					interiorWidth = (variant == 0) ? narrowCellWidth : wideCellWidth;
					atlasX = (code % columns) * tileWidth + METAL_ATLAS_GUTTER;
					if (variant != 0)
					{
						atlasX += narrowCellWidth + METAL_ATLAS_GUTTER;
					}
					/* CGContext's vertical origin is lower-left; the bitmap data
					   and Metal atlas rows are both top-to-bottom. */
					atlasY = (code / columns) * tileHeight + METAL_ATLAS_GUTTER;

					CGContextSetBlendMode(cgContext, kCGBlendModeCopy);
					CGContextSetRGBFillColor(cgContext, 0.0, 0.0, 0.0, 0.0);
					CGContextFillRect(cgContext, CGRectMake(0.0, 0.0,
						(CGFloat)scratchWidth, (CGFloat)scratchHeight));
					CGContextSetBlendMode(cgContext, kCGBlendModeNormal);

					scratchTile = CGRectMake(0.0, 0.0,
						(CGFloat)(interiorWidth * samples),
						(CGFloat)scratchHeight);
					baselineX = (CGRectGetWidth(scratchTile) - (CGFloat)lineWidth) * 0.5;
					baselineY = (CGRectGetHeight(scratchTile) - (ascent + descent)) * 0.5 +
						descent;

					if (!metalRasterizeContinuousBoxGlyph(cgContext, ch,
						scratchTile, scale * (CGFloat)samples))
					{
						/* No whole-pixel rounding: keep the font's actual curves. */
						CGContextSetTextPosition(cgContext, baselineX, baselineY);
						CTLineDraw(line, cgContext);
					}

					/* Average the 2x2 coverage samples for every native pixel.
					   This preserves stroke area rather than stretching glyph masks. */
					for (NSUInteger y = 0; y < interiorHeight; y++)
					{
						unsigned char *destination = coverage +
							(atlasY + y) * width + atlasX;
						for (NSUInteger x = 0; x < interiorWidth; x++)
						{
							NSUInteger sx = x * samples;
							NSUInteger sy = y * samples;
							unsigned int sum = 0;
							for (NSUInteger yy = 0; yy < samples; yy++)
							{
								const unsigned char *source = pixels +
									(sy + yy) * bytesPerRow + sx * 4;
								for (NSUInteger xx = 0; xx < samples; xx++)
								{
									sum += source[xx * 4 + 3];
								}
							}
							destination[x] = (unsigned char)
								((sum + (samples * samples / 2)) / (samples * samples));
						}
					}
				}
				CFRelease(line);
			}
		}

		CGColorRelease(whiteColor);
		CFRelease(coreTextFont);
		CGContextRestoreGState(cgContext);
		[context flushGraphics];
		[NSGraphicsContext restoreGraphicsState];

		descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
			MTLPixelFormatR8Unorm width:width height:height mipmapped:NO];
		descriptor.usage = MTLTextureUsageShaderRead;
		replacementAtlas = [metalDevice newTextureWithDescriptor:descriptor];
		if (replacementAtlas == nil)
		{
			free(coverage);
			fprintf(stderr, "Phosphor: unable to allocate R8 glyph atlas.\n");
			return;
		}

		[replacementAtlas replaceRegion:MTLRegionMake2D(0, 0, width, height)
			mipmapLevel:0 withBytes:coverage bytesPerRow:width];
		free(coverage);

		/* Publish the new atlas and its UV geometry together. */
		[metalGlyphAtlas release];
		metalGlyphAtlas = replacementAtlas;
		metalAtlasNarrowCellWidth = narrowCellWidth;
		metalAtlasWideCellWidth = wideCellWidth;
		metalAtlasTileWidth = tileWidth;
		metalAtlasTileHeight = tileHeight;
		metalAtlasFontSize = g_fontSize;
		metalAtlasBackingScale = scale;
		metalReservoirNeedsReset = true;
	}
}

- (void)metalFramePresented
{
	bool moreFramesNeeded;

	displayFrameRequested = false;

	/* Pause after the reservoir has finished decaying when beam speed is zero. */
    moreFramesNeeded = (g_settingBeamSpeed > 0) || displayFrameRequested ||
        (CACurrentMediaTime() < metalReservoirAnimateUntil);
	if (!moreFramesNeeded && metalView != nil)
	{
		[metalView setPaused:YES];
	}
}

- (BOOL)drawMetalFrameInView:(MTKView *)view
{
	id<CAMetalDrawable> drawable;
	MTLRenderPassDescriptor *renderPass;
	MTLRenderPassDescriptor *bloomPass;
    MTLRenderPassDescriptor *emissionPass;
	id<MTLCommandBuffer> commandBuffer;
	id<MTLRenderCommandEncoder> encoder;
	MetalCellInstance *instances;
	MetalFrameUniforms uniforms;
	NSUInteger required;
	NSUInteger count;
			NSUInteger selectedCount;
	MetalCellInstance *selectedInstances;
	float backingScaleX;
	float backingScaleY;
	MTLScissorRect phosphorScissor;
	CFTimeInterval now;
	int y;
	int x;
	int metalSelectionLeft;
	int metalSelectionStartLine;
	int metalSelectionRight;
	int metalSelectionEndLine;
	bool metalSelectionActive;
	int drawCursorX;
	int drawCursorY;
	bool drawCursorShown;
	bool drawCursorVisible;
	bool drawCursorSuppressed;
	bool cursorGlyphOverlayPresent;

	/*
		During live resize, cursor POSITION must follow the same continuously
		reflowing logical terminal state as the text. Freezing X/Y at drag start
		left the cursor behind while its line moved.

		Preserve only the cursor's visual/blink state for the duration of the drag;
		use the live cursor coordinates so the cursor travels with the text.
	*/
	drawCursorX = cursorX;
	drawCursorY = cursorY;
	drawCursorShown = liveResizeActive ? liveResizeFrozenCursorShown : cursorShown;
	drawCursorVisible = liveResizeActive ? liveResizeFrozenCursorVisible : cursorVisible;
	drawCursorSuppressed = liveResizeActive ?
		liveResizeFrozenCursorSuppressed : cursorSuppressedForOutput;

	metalSelectionActive = hasSelection;
	metalSelectionLeft = 0;
	metalSelectionStartLine = 0;
	metalSelectionRight = -1;
	metalSelectionEndLine = -1;
	if (metalSelectionActive)
	{
		[self normalizedSelectionStartX:&metalSelectionLeft
			startLine:&metalSelectionStartLine
			endX:&metalSelectionRight
			endLine:&metalSelectionEndLine];
	}

	if (!metalReady)
	{
		return NO;
	}

	/* Never overwrite shared Metal instance data while a frame is in flight. */
	@synchronized(self)
	{
		if (metalFrameInFlight)
		{
			return NO;
		}
		metalFrameInFlight = true;
	}

	selectedCount = 0;
	cursorGlyphOverlayPresent = false;
	selectedInstances = NULL;

	drawable = [view currentDrawable];
	renderPass = [view currentRenderPassDescriptor];
	if (drawable == nil || renderPass == nil)
	{
		@synchronized(self)
		{
			metalFrameInFlight = false;
		}

		return NO;
	}

	/*
		Use the window's backing scale as the authoritative point-to-pixel
		conversion.

		When a window crosses between Retina and non-Retina displays, AppKit may
		update MTKView bounds and drawableSize on different frames. Deriving scale
		from drawableSize / bounds during that transition can briefly produce a
		bogus ratio and make every terminal cell suddenly much larger or smaller.
	*/
	{
		CGFloat backingScale;

		backingScale = ([self window] != nil) ?
			[[self window] backingScaleFactor] : 1.0;
		if (backingScale <= 0.0)
		{
			backingScale = 1.0;
		}

		backingScaleX = (float)backingScale;
		backingScaleY = (float)backingScale;
	}

	/*
		Sharp phosphor must never appear outside the CRT border. The background
		shader draws the bezel line about eight points in from the drawable edge;
		use a slightly larger ten-point inset for the text illumination passes.
	*/
	{
		NSUInteger insetX;
		NSUInteger insetY;
		NSUInteger drawableWidth;
		NSUInteger drawableHeight;

		drawableWidth = (NSUInteger)MAX(1.0, view.drawableSize.width);
		drawableHeight = (NSUInteger)MAX(1.0, view.drawableSize.height);
		insetX = (NSUInteger)MAX(1.0, round(10.0 * backingScaleX));
		insetY = (NSUInteger)MAX(1.0, round(10.0 * backingScaleY));

		phosphorScissor.x = MIN(insetX, drawableWidth - 1);
		phosphorScissor.y = MIN(insetY, drawableHeight - 1);
		phosphorScissor.width =
			(drawableWidth > (insetX * 2)) ?
			(drawableWidth - (insetX * 2)) : 1;
		phosphorScissor.height =
			(drawableHeight > (insetY * 2)) ?
			(drawableHeight - (insetY * 2)) : 1;
	}

	required = (NSUInteger)terminalRows * (NSUInteger)terminalCols + 8u;
	/* Keep enough headroom for output bursts, but do not permanently retain
	   the enormous instance buffer from an earlier oversized window. */
	if (metalInstanceBuffer == nil || metalInstanceCapacity < required ||
		(metalInstanceCapacity > 4096u &&
		 required < metalInstanceCapacity / 4u))
	{
		NSUInteger capacity;
		id<MTLBuffer> replacement;

		capacity = 1024;
		while (capacity < required)
		{
			capacity *= 2;
		}
		replacement = [metalDevice newBufferWithLength:
			capacity * sizeof(MetalCellInstance)
			options:MTLResourceStorageModeShared];
		if (replacement == nil)
		{
			fprintf(stderr, "Phosphor: unable to allocate Metal instance buffer.\n");
			@synchronized(self)
			{
				metalFrameInFlight = false;
			}
			return NO;
		}
		[metalInstanceBuffer release];
		metalInstanceBuffer = replacement; /* newBuffer... already returns +1. */
		metalInstanceCapacity = capacity;
	}

	instances = (MetalCellInstance *)[metalInstanceBuffer contents];
	count = 0;
	/* No selection means no temporary cell-sized staging allocation.
	   All ordinary glyphs go directly into the reusable Metal buffer. */
	selectedInstances = NULL;
	if (metalSelectionActive)
	{
		selectedInstances = (MetalCellInstance *)calloc(
			(NSUInteger)terminalRows * (NSUInteger)terminalCols + 1u,
			sizeof(MetalCellInstance));
		if (selectedInstances == NULL)
		{
			@synchronized(self)
			{
				metalFrameInFlight = false;
			}
			return NO;
		}
	}
	now = CACurrentMediaTime();

	/* Live cell pass. */
	for (y = 0; y < terminalRows; y++)
	{
		for (x = 0; x < terminalCols; x++)
		{
			Cell *cell;
			int foregroundEnergy;
			int backgroundEnergy;
			unsigned int code;
			MetalCellInstance instance;
			bool cellSelected;

			{
				int absoluteLine;

				absoluteLine = [self absoluteLineForDisplayRow:y];
				cellSelected = metalSelectionActive &&
					absoluteLine >= metalSelectionStartLine &&
					absoluteLine <= metalSelectionEndLine &&
					x >= ((absoluteLine == metalSelectionStartLine) ?
						metalSelectionLeft : 0) &&
					x <= ((absoluteLine == metalSelectionEndLine) ?
						metalSelectionRight : terminalCols - 1);
			}

			cell = [self metalDisplayCellAtX:x y:y];
			if (cell == NULL)
			{
				continue;
			}
			if (cell->ch == ' ' && cell->bg <= 0 && !cellSelected)
			{
				continue;
			}
			if (cell->blink && !textBlinkVisible)
			{
				continue;
			}

			foregroundEnergy = cell->fg;
			backgroundEnergy = cell->bg;
			if (cell->reverse != screenReverseMode)
			{
				int temporary;

				temporary = foregroundEnergy;
				foregroundEnergy = backgroundEnergy;
				backgroundEnergy = temporary;
			}
			if (cell->bold)
			{
				foregroundEnergy = clampInt((int)lrint(
					(CGFloat)foregroundEnergy * g_boldIntensity), 0, 255);
			}
			foregroundEnergy =
				gammaAdjustedForegroundEnergy(foregroundEnergy);

			code = (unsigned int)metalGlyphIndexForCharacter(
				metalDisplayCharacterForCharacter(cell->ch));
			instance.origin = (vector_float2){
				roundf((float)(WINDOW_MARGIN + x * g_cellWidth) * backingScaleX),
				roundf((float)(WINDOW_MARGIN + y * g_cellHeight) * backingScaleY)
			};
			instance.size = (vector_float2){
				metalCellPixelWidthAtX(x, backingScaleX),
				metalCellPixelHeightAtY(y, backingScaleY)
			};
			{
				float atlasWidth;
				float atlasHeight;
				float tileX;
				float tileY;

				atlasWidth = (float)(METAL_ATLAS_COLUMNS * metalAtlasTileWidth);
				atlasHeight = (float)(METAL_ATLAS_ROWS * metalAtlasTileHeight);
				tileX = (float)(code % METAL_ATLAS_COLUMNS) *
					(float)metalAtlasTileWidth;
				tileY = (float)(code / METAL_ATLAS_COLUMNS) *
					(float)metalAtlasTileHeight;
				instance.uvOrigin = (vector_float2){
					(tileX + metalGlyphAtlasXOffset(instance.size.x,
						metalAtlasNarrowCellWidth, metalAtlasWideCellWidth)) / atlasWidth,
					(tileY + METAL_ATLAS_GUTTER) / atlasHeight
				};
				instance.uvSize = (vector_float2){
					metalCellPixelWidthAtX(x, backingScaleX) / atlasWidth,
					metalCellPixelHeightAtY(y, backingScaleY) / atlasHeight
				};
			}
			instance.foregroundEnergy =
				((float)foregroundEnergy / 255.0f) *
				metalGlyphCoverageForCharacter(cell->ch);
			instance.backgroundEnergy = (float)backgroundEnergy / 255.0f;
			instance.alpha = 1.0f;
			instance.flags = (cell->underline ? METAL_CELL_UNDERLINE : 0) |
				metalCellShapeFlagsForCharacter(cell->ch);
			if (cellSelected)
			{
				instance.flags |= METAL_CELL_SELECTED;
				selectedInstances[selectedCount++] = instance;
			}
			else
			{
				instances[count++] = instance;
			}
		}
	}

	/*
		Append selected cells after ordinary live phosphor. This lets the draw pass
		use source-over only for selection while ordinary terminal phosphor uses
		maximum-energy composition.
	*/
	{
		NSUInteger selectedIndex;

		for (selectedIndex = 0; selectedIndex < selectedCount; selectedIndex++)
		{
			instances[count++] = selectedInstances[selectedIndex];
		}
	}

	/*
		Live cursor. During a live window resize this is drawn from the
		frozen snapshot captured at the start of the drag (see
		beginLiveResizeSession) so it stays in step with its bloom halo above
		instead of disappearing while the halo remains.
	*/
	if (drawCursorShown && drawCursorVisible && !drawCursorSuppressed &&
		viewportOffset == 0 && count < metalInstanceCapacity)
	{
		MetalCellInstance cursorInstance;
		memset(&cursorInstance, 0, sizeof(cursorInstance));
		cursorInstance.origin = (vector_float2){
			roundf((float)(WINDOW_MARGIN + drawCursorX * g_cellWidth) * backingScaleX),
			roundf((float)(WINDOW_MARGIN + drawCursorY * g_cellHeight) * backingScaleY)
		};
		cursorInstance.size = (vector_float2){
			metalCellPixelWidthAtX(drawCursorX, backingScaleX),
			metalCellPixelHeightAtY(drawCursorY, backingScaleY)
		};
		cursorInstance.foregroundEnergy =
			(float)clampCGFloat(1.20 * g_cursorBrightness, 0.0, 1.10);
		cursorInstance.alpha = 1.0f;
		cursorInstance.flags = (g_cursorType == CURSOR_TYPE_BLOCK) ?
			METAL_CELL_CURSOR_BLOCK : METAL_CELL_CURSOR_UNDERSCORE;
		instances[count++] = cursorInstance;

		/*
			The cursor itself uses maximum-energy blending. Cursor Opacity controls
			the source-over alpha of the separate black inverse glyph: 255 omits it
			entirely, while 0 preserves the fully visible 0.594 treatment.
		*/
		if (g_settingCursorOpacity < 255)
		{
			Cell *cursorCell;

			cursorCell = [self metalDisplayCellAtX:drawCursorX y:drawCursorY];
			if (cursorCell != NULL && cursorCell->ch != ' ' &&
				(!cursorCell->blink || textBlinkVisible) &&
				count < metalInstanceCapacity)
			{
				MetalCellInstance cursorGlyphInstance;
				unsigned int cursorCode;
				float atlasWidth;
				float atlasHeight;
				float tileX;
				float tileY;

				cursorCode = (unsigned int)metalGlyphIndexForCharacter(
					metalDisplayCharacterForCharacter(cursorCell->ch));

				memset(&cursorGlyphInstance, 0, sizeof(cursorGlyphInstance));
				cursorGlyphInstance.origin = (vector_float2){
					roundf((float)(WINDOW_MARGIN +
						drawCursorX * g_cellWidth) * backingScaleX),
					roundf((float)(WINDOW_MARGIN +
						drawCursorY * g_cellHeight) * backingScaleY)
				};
				cursorGlyphInstance.size = (vector_float2){
					metalCellPixelWidthAtX(drawCursorX, backingScaleX),
					metalCellPixelHeightAtY(drawCursorY, backingScaleY)
				};

				atlasWidth =
					(float)(METAL_ATLAS_COLUMNS * metalAtlasTileWidth);
				atlasHeight =
					(float)(METAL_ATLAS_ROWS * metalAtlasTileHeight);
				tileX = (float)(cursorCode % METAL_ATLAS_COLUMNS) *
					(float)metalAtlasTileWidth;
				tileY = (float)(cursorCode / METAL_ATLAS_COLUMNS) *
					(float)metalAtlasTileHeight;

				cursorGlyphInstance.uvOrigin = (vector_float2){
					(tileX + metalGlyphAtlasXOffset(cursorGlyphInstance.size.x,
						metalAtlasNarrowCellWidth, metalAtlasWideCellWidth)) / atlasWidth,
					(tileY + METAL_ATLAS_GUTTER) / atlasHeight
				};
				cursorGlyphInstance.uvSize = (vector_float2){
					metalCellPixelWidthAtX(drawCursorX, backingScaleX) / atlasWidth,
					metalCellPixelHeightAtY(drawCursorY, backingScaleY) / atlasHeight
				};

				cursorGlyphInstance.foregroundEnergy = 0.0f;
				cursorGlyphInstance.backgroundEnergy = 0.0f;
				cursorGlyphInstance.alpha =
					1.0f - ((float)g_settingCursorOpacity / 255.0f);
				cursorGlyphInstance.flags =
					(cursorCell->underline ? METAL_CELL_UNDERLINE : 0) |
					metalCellShapeFlagsForCharacter(cursorCell->ch);

				instances[count++] = cursorGlyphInstance;
				cursorGlyphOverlayPresent = true;
			}
		}
	}


	uniforms.viewportSize = (vector_float2){
		(float)view.drawableSize.width,
		(float)view.drawableSize.height
	};
	uniforms.atlasSize = (vector_float2){
		(float)(METAL_ATLAS_COLUMNS * metalAtlasTileWidth),
		(float)(METAL_ATLAS_ROWS * metalAtlasTileHeight)
	};
	uniforms.hue = (float)g_phosphorHue;
	uniforms.saturation = (float)g_phosphorSaturation;
	uniforms.intensity = (float)g_phosphorIntensity;
	uniforms.rasterStrength = (float)g_rasterLineStrength;
	uniforms.rasterThickness = (float)g_rasterLineThickness;
	uniforms.rasterDensity = (float)g_rasterLineDensity;
	uniforms.bezelBrightness = (float)g_bezelBrightness;
	uniforms.screenGlow = (float)g_screenGlow;
	uniforms.textGlow = (float)g_textGlow;
	uniforms.backingScale = backingScaleY;
	{
		double beamTraverseSeconds;
		double normalizedSpeed;
		double cellPixelHeight;
		double leadPixels;
		double trailPixels;
		double corePixels;
		double visibleHeight;
		double velocity;

		/*
			Beam geometry is tied to character-row height, not viewport height.
			This keeps the optical shape and peak concentration identical when
			the terminal window is made taller or shorter.

			The 0.413 appearance corresponds approximately to:
			  leading edge  = 0.50 row
			  trailing edge = 3.75 rows
			  hot core      = 0.20 row
		*/
		cellPixelHeight = MAX(1.0,
			(double)g_cellHeight * (double)backingScaleY);
		leadPixels = cellPixelHeight *
			(2.50 * ((double)g_settingBeamLeadingEdge / 255.0));
		trailPixels = cellPixelHeight *
			(7.50 * ((double)g_settingBeamTrailingEdge / 255.0));
		corePixels = cellPixelHeight * 0.20;

		uniforms.beamLeadPixels = (float)leadPixels;
		uniforms.beamTrailPixels = (float)trailPixels;
		uniforms.beamCorePixels = (float)corePixels;
		uniforms.beamSharpness =
			(float)((double)g_settingBeamSharpness / 255.0);
		{
			double opacityRatio;

			/*
				Beam Opacity is intentionally nonlinear:
				  0   = invisible over black
				  128 = exact 0.421 background visibility (0.0075)
				  255 = roughly eight times the 0.421 visibility

				The cubic curve keeps the subtle range easy to tune while giving
				the far right of the slider a genuinely dramatic effect.
			*/
			opacityRatio = (double)g_settingBeamOpacity / 128.0;
			uniforms.beamOpacity = (float)(0.0075 *
				opacityRatio * opacityRatio * opacityRatio);
		}

		if (g_settingBeamSpeed <= 0 || liveResizeActive)
		{
			/*
				Keep the persistent beam clock synchronized while the sweep is hidden,
				so turning it back on does not apply all suppressed elapsed time at
				once.
			*/
			beamSweepLastTime = now;

			/*
				Turn the sweeping beam off entirely for the duration of a live
				window resize. Its position is derived from the current
				drawable height, which is itself changing continuously during
				the drag; even with the elapsed-time clock frozen, recomputing
				the beam's velocity and travel distance against a constantly
				changing height still made it visibly jump. Simplest and
				clearest is to just not draw it until the drag settles.
			*/
			uniforms.beamPosition = -100000.0f;
			uniforms.beamStrength = 0.0f;
		}
		else
		{
			/*
				Beam Speed controls a fixed sweep VELOCITY, not a fixed traversal
				time. Resizing the window must never make the beam itself move faster
				or slower; a taller window should simply take longer to cross.

				The velocity scale is referenced to Phosphor's original 80x24
				terminal height so the familiar Beam Speed values retain their
				approximately original visual meaning at the default geometry.
			*/
			normalizedSpeed = (double)g_settingBeamSpeed / 255.0;
			(void)normalizedSpeed;

			if (g_settingBeamSpeed <= 128)
			{
				double lowT;

				lowT = (double)g_settingBeamSpeed / 128.0;
				beamTraverseSeconds =
					48.0 * pow(12.0 / 48.0, lowT);
			}
			else
			{
				double highT;

				highT = ((double)g_settingBeamSpeed - 128.0) / 127.0;
				beamTraverseSeconds =
					12.0 * pow(0.75 / 12.0, highT);
			}

			visibleHeight = MAX(1.0, (double)view.drawableSize.height);
			{
				double referenceHeight;
				double backingScale;

				/*
					Use the original 24-row terminal height as the fixed velocity
					reference. Convert points to backing pixels so the apparent sweep
					speed remains consistent on Retina and non-Retina displays.
				*/
				backingScale = ([self window] != nil) ?
					(double)[[self window] backingScaleFactor] : 1.0;
				if (backingScale <= 0.0)
				{
					backingScale = 1.0;
				}

				referenceHeight =
					((WINDOW_MARGIN * 2.0) +
					 (PHOSPHOR_INITIAL_ROWS * g_cellHeight)) * backingScale;

				velocity = referenceHeight / beamTraverseSeconds;
			}

			/*
				The beam shoulders are Gaussian. One nominal lead/trail width is
				only one sigma, where the glow is still quite visible (e^-1).
				Do not wrap there: let each shoulder travel several sigmas fully
				offscreen so the sweep disappears naturally rather than snapping.

				This changes only the offscreen dwell/travel distance. The actual
				top-to-bottom beam velocity remains exactly the requested speed.
			*/
			{
				/*
					The beam shoulders are exponential, so clearance is measured in
					e-folding lengths. More importantly, beam POSITION is persistent.

					Do not derive position from fmod(absoluteTime,totalDuration).
					During a profile slew, Beam Speed and edge widths change every
					frame; that continuously changes totalDuration and used to make the
					beam jump wildly around the screen.

					Instead, advance the existing physical beam center by velocity*dt.
					Changing profiles can smoothly alter velocity and shape without
					recomputing or discontinuously resetting sweep phase.
				*/
				const double beamLeadClearanceLengths = 8.0;
				const double beamTrailClearanceLengths = 10.0;
				double startClearance;
				double endClearance;
				double deltaTime;
				double minimumPosition;
				double maximumPosition;

				startClearance = leadPixels * beamLeadClearanceLengths;
				endClearance = trailPixels * beamTrailClearanceLengths;
				minimumPosition = -startClearance;
				maximumPosition = visibleHeight + endClearance;

				if (!beamSweepInitialized)
				{
					beamSweepPosition = minimumPosition;
					beamSweepLastTime = now;
					beamSweepInitialized = true;
				}

				deltaTime = (double)(now - beamSweepLastTime);
				if (deltaTime < 0.0)
				{
					deltaTime = 0.0;
				}
				if (deltaTime > 0.25)
				{
					deltaTime = 0.25;
				}
				beamSweepLastTime = now;

				beamSweepPosition += velocity * deltaTime;

				/*
					If changing edge widths moves the legal offscreen boundaries,
					keep the current physical position whenever possible. Wrap only
					when the beam has genuinely passed beyond the new bottom boundary.
				*/
				if (beamSweepPosition > maximumPosition)
				{
					beamSweepPosition = minimumPosition;
				}

				uniforms.beamPosition = (float)beamSweepPosition;
			}
			uniforms.beamStrength =
				(float)((double)g_settingBeamIntensity / 128.0);
		}
	}

	/*
		DECSCNM (CSI ? 5 h) is the VT100 light-background mode used by
		vttest. The earlier constant RGB clear color was always amber,
		ignoring the current phosphor profile. Keep the previous approximate
		brightness (0.32 * the default intensity ~= 0.45) while deriving
		the RGB channels from exactly the same HSV conversion as the text.
		The alpha of a drawable clear must remain fully opaque.
	*/
	if (screenReverseMode)
	{
		NSColor *reverseColor;
		CGFloat red;
		CGFloat green;
		CGFloat blue;
		CGFloat alpha;

		reverseColor = phosphorColorForIntensity(0.32);
		[reverseColor getRed:&red green:&green blue:&blue alpha:&alpha];
		renderPass.colorAttachments[0].clearColor =
			MTLClearColorMake((double)red, (double)green,
				(double)blue, 1.0);
	}
	else
	{
		renderPass.colorAttachments[0].clearColor =
			MTLClearColorMake(0.0, 0.0, 0.0, 1.0);
	}
	renderPass.colorAttachments[0].loadAction = MTLLoadActionClear;
	renderPass.colorAttachments[0].storeAction = MTLStoreActionStore;

	[self ensureMetalBloomTexturesForView:view];
    if (![self ensureMetalReservoirTexturesForView:view])
    {
        fprintf(stderr, "Phosphor: unable to allocate GPU phosphor textures.\n");
        free(selectedInstances);
        @synchronized(self)
        {
            metalFrameInFlight = false;
        }
        return NO;
    }
	commandBuffer = [metalCommandQueue commandBuffer];

    {
        NSUInteger liveBase;
        NSUInteger selectedBase;
        NSUInteger ordinaryCount;
        BOOL liveCursorPresent;
        int nextIndex;
        MetalReservoirParams reservoirParams;
        id<MTLComputeCommandEncoder> computeEncoder;
        id<MTLTexture> newHistory;
        id<MTLTexture> oldHistory;

        liveBase = 0u;
        liveCursorPresent = drawCursorShown && drawCursorVisible &&
            !drawCursorSuppressed && viewportOffset == 0;
        selectedBase = count - selectedCount -
            (liveCursorPresent ? 1u : 0u) -
            (cursorGlyphOverlayPresent ? 1u : 0u);
        ordinaryCount = selectedBase - liveBase;

        /* First pass: rasterize terminal illumination into a single-channel
           native-pixel texture. Text and glyph UVs retain 0.608 accuracy. */
        emissionPass = [MTLRenderPassDescriptor renderPassDescriptor];
        emissionPass.colorAttachments[0].texture = metalEmissionTexture;
        emissionPass.colorAttachments[0].loadAction = MTLLoadActionClear;
        emissionPass.colorAttachments[0].storeAction = MTLStoreActionStore;
        emissionPass.colorAttachments[0].clearColor =
            MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
        encoder = [commandBuffer renderCommandEncoderWithDescriptor:emissionPass];
        [encoder setScissorRect:phosphorScissor];
        [encoder setVertexBuffer:metalInstanceBuffer offset:0 atIndex:0];
        [encoder setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
        [encoder setFragmentTexture:metalGlyphAtlas atIndex:0];
        [encoder setFragmentSamplerState:metalGlyphSampler atIndex:0];
        [encoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
        [encoder setRenderPipelineState:metalEmissionMaxPipeline];
        if (ordinaryCount > 0)
        {
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                vertexStart:0 vertexCount:6
                instanceCount:ordinaryCount baseInstance:liveBase];
        }
        if (selectedCount > 0)
        {
            [encoder setRenderPipelineState:metalEmissionOverPipeline];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                vertexStart:0 vertexCount:6
                instanceCount:selectedCount baseInstance:selectedBase];
        }
        if (liveCursorPresent)
        {
            [encoder setRenderPipelineState:metalEmissionMaxPipeline];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                vertexStart:0 vertexCount:6 instanceCount:1
                baseInstance:count - 1 - (cursorGlyphOverlayPresent ? 1u : 0u)];
        }
        [encoder endEncoding];

        /* Second pass: decay the prior pixel field and deposit the current
           illumination. This is the ONLY phosphor persistence owner. */
        nextIndex = 1 - metalReservoirReadIndex;
        oldHistory = metalReservoirTextures[metalReservoirReadIndex];
        newHistory = metalReservoirTextures[nextIndex];
        memset(&reservoirParams, 0, sizeof(reservoirParams));
        reservoirParams.size = (vector_uint2){
            (unsigned int)metalReservoirWidth,
            (unsigned int)metalReservoirHeight
        };
        reservoirParams.elapsedSeconds = metalReservoirLastFrame > 0.0 ?
            (float)MAX(0.0, now - metalReservoirLastFrame) : 0.0f;
        reservoirParams.decaySeconds = (float)MAX(0.001, g_phosphorDecaySeconds);
        reservoirParams.historyValid = (metalReservoirValid &&
            !metalReservoirNeedsReset) ? 1u : 0u;
        reservoirParams.depositStrength = 0.88f;

        computeEncoder = [commandBuffer computeCommandEncoder];
        [computeEncoder setComputePipelineState:metalReservoirComputePipeline];
        [computeEncoder setTexture:oldHistory atIndex:0];
        [computeEncoder setTexture:metalEmissionTexture atIndex:1];
        [computeEncoder setTexture:newHistory atIndex:2];
        [computeEncoder setBytes:&reservoirParams
            length:sizeof(reservoirParams) atIndex:0];
        {
            MTLSize threads;
            MTLSize groups;
            threads = MTLSizeMake(16, 16, 1);
            groups = MTLSizeMake(
                (metalReservoirWidth + threads.width - 1) / threads.width,
                (metalReservoirHeight + threads.height - 1) / threads.height, 1);
            [computeEncoder dispatchThreadgroups:groups
                threadsPerThreadgroup:threads];
        }
        [computeEncoder endEncoding];

        metalReservoirReadIndex = nextIndex;
        metalReservoirLastFrame = now;
        metalReservoirValid = true;
        metalReservoirNeedsReset = false;

        /* Third pass: bloom *both* current and retired light. The beam is
           deliberately applied after persistence, never baked into history. */
        if (g_textGlow > 0.0 && metalBloomSourceTexture != nil &&
            metalBloomBlurTexture != nil)
        {
            bloomPass = [MTLRenderPassDescriptor renderPassDescriptor];
            bloomPass.colorAttachments[0].texture = metalBloomSourceTexture;
            bloomPass.colorAttachments[0].loadAction = MTLLoadActionClear;
            bloomPass.colorAttachments[0].storeAction = MTLStoreActionStore;
            bloomPass.colorAttachments[0].clearColor =
                MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
            encoder = [commandBuffer renderCommandEncoderWithDescriptor:bloomPass];
            [encoder setRenderPipelineState:metalReservoirBloomPipeline];
            [encoder setFragmentTexture:metalEmissionTexture atIndex:0];
            [encoder setFragmentTexture:newHistory atIndex:1];
            [encoder setFragmentBytes:&uniforms
                length:sizeof(uniforms) atIndex:1];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                vertexStart:0 vertexCount:6];
            [encoder endEncoding];
            [metalBloomBlur encodeToCommandBuffer:commandBuffer
                sourceTexture:metalBloomSourceTexture
                destinationTexture:metalBloomBlurTexture];
        }

        /* Fourth pass: composite the CRT background/blur, then display
           illuminated pixels with a max-energy blend, no raster scaling. */
        encoder = [commandBuffer renderCommandEncoderWithDescriptor:renderPass];
        if (!screenReverseMode)
        {
            [encoder setRenderPipelineState:metalBackgroundPipeline];
            [encoder setFragmentBytes:&uniforms
                length:sizeof(uniforms) atIndex:1];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                vertexStart:0 vertexCount:6];
        }
        if (g_textGlow > 0.0 && metalBloomBlurTexture != nil)
        {
            [encoder setRenderPipelineState:metalBloomCompositePipeline];
            [encoder setFragmentTexture:metalBloomBlurTexture atIndex:0];
            [encoder setFragmentSamplerState:metalSampler atIndex:0];
            [encoder setFragmentBytes:&uniforms
                length:sizeof(uniforms) atIndex:1];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                vertexStart:0 vertexCount:6];
        }
        [encoder setScissorRect:phosphorScissor];
        [encoder setRenderPipelineState:metalReservoirDisplayPipeline];
        [encoder setFragmentTexture:metalEmissionTexture atIndex:0];
        [encoder setFragmentTexture:newHistory atIndex:1];
        [encoder setFragmentBytes:&uniforms
            length:sizeof(uniforms) atIndex:1];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle
            vertexStart:0 vertexCount:6];

        /* Preserve visible overlay order: selection is source-over,
           the lit cursor is max-energy on top of selection, and only then may
           the optional black inverse cursor glyph cover its strokes. */
        if (selectedCount > 0 || liveCursorPresent || cursorGlyphOverlayPresent)
        {
            [encoder setVertexBuffer:metalInstanceBuffer offset:0 atIndex:0];
            [encoder setVertexBytes:&uniforms
                length:sizeof(uniforms) atIndex:1];
            [encoder setFragmentTexture:metalGlyphAtlas atIndex:0];
            [encoder setFragmentSamplerState:metalGlyphSampler atIndex:0];
            [encoder setFragmentBytes:&uniforms
                length:sizeof(uniforms) atIndex:1];
            if (selectedCount > 0)
            {
                [encoder setRenderPipelineState:metalPipeline];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                    vertexStart:0 vertexCount:6
                    instanceCount:selectedCount baseInstance:selectedBase];
            }
            if (liveCursorPresent)
            {
                [encoder setRenderPipelineState:metalLiveMaxPipeline];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                    vertexStart:0 vertexCount:6 instanceCount:1
                    baseInstance:count - 1 - (cursorGlyphOverlayPresent ? 1u : 0u)];
            }
            if (cursorGlyphOverlayPresent)
            {
                [encoder setRenderPipelineState:metalPipeline];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                    vertexStart:0 vertexCount:6
                    instanceCount:1 baseInstance:count - 1];
            }
        }
        [encoder endEncoding];
    }
	[commandBuffer presentDrawable:drawable];

	/*
		GPU timing becomes valid after completion. Aggregate it under a small
		synchronization block because Metal may invoke completion off the main thread.
	*/
	[commandBuffer addCompletedHandler:^(id<MTLCommandBuffer> completedBuffer)
	{
		(void)completedBuffer;
		@synchronized(self)
		{
			metalFrameInFlight = false;
		}
	}];

	[commandBuffer commit];
	free(selectedInstances);
	selectedInstances = NULL;
	return YES;
}


- (int)lastOccupiedRow
{
	int y;
	int x;

	for (y = terminalRows - 1; y >= 0; y--)
	{
		for (x = 0; x < terminalCols; x++)
		{
			Cell *cell;

			cell = &cells[y][x];
			if (cell->ch != ' ' || cell->bg > 0)
			{
				return y;
			}
		}
	}

	return cursorY;
}

- (void)beginLiveResizeSession
{
	int occupiedBottom;

	liveResizeActive = true;
	liveResizeCommitPending = false;
	liveResizePreserveBottomAnchor = false;
	liveResizeCursorDistanceFromBottom = 0;
	/*
		Freeze the cursor's drawn position and on/off blink phase at whatever
		they happen to be the moment the drag starts, rather than either
		hiding the cursor or having it continuously chase the reflowing text.
		The bloom/halo pass and the sharp cursor pass both read from this
		frozen snapshot for the duration of the drag, so the glow and the
		glyph it belongs to always stay together instead of the glow being
		left behind on its own.
	*/
	liveResizeFrozenCursorX = cursorX;
	liveResizeFrozenCursorY = cursorY;
	liveResizeFrozenCursorShown = cursorShown;
	liveResizeFrozenCursorVisible = cursorVisible;
	liveResizeFrozenCursorSuppressed = cursorSuppressedForOutput;

	if (haveAlternateScreen || viewportOffset != 0 || terminalRows <= 0)
	{
		return;
	}

	/*
		Choose the anchoring rule once, at the beginning of the drag.

		If occupied content already reaches the bottom, preserve the bottom anchor
		for the entire gesture. Otherwise keep the content top-anchored even if
		the window later becomes short enough that the content touches the bottom.
	*/
	occupiedBottom = [self lastOccupiedRow];
	if (occupiedBottom >= terminalRows - 1)
	{
		liveResizeCursorDistanceFromBottom = (terminalRows - 1) - cursorY;
		if (liveResizeCursorDistanceFromBottom < 0)
		{
			liveResizeCursorDistanceFromBottom = 0;
		}
		liveResizePreserveBottomAnchor = true;
	}
}

- (void)endLiveResizeSession
{
	if (!liveResizeActive)
	{
		return;
	}

	/*
		The terminal has already been reflowing continuously throughout the
		drag, so this is just a final sync against the settled frame size
		while the anchoring rule captured at drag start is still available.
	*/
	liveResizeCommitPending = true;
	[self setFrameSize:[self frame].size];
	liveResizeCommitPending = false;

	liveResizeActive = false;
	liveResizePreserveBottomAnchor = false;
	liveResizeCursorDistanceFromBottom = 0;
}

- (void)setFrameSize:(NSSize)newSize
{
	int newCols;
	int newRows;
	int oldRows;
	int cursorDistanceFromBottom;
	bool preserveBottomAnchor;

	oldRows = terminalRows;
	cursorDistanceFromBottom = 0;
	preserveBottomAnchor = false;

	if (liveResizeActive)
	{
		/*
			Every intermediate call during a drag reflows immediately, using
			the anchoring mode captured once at the start of the drag so the
			content doesn't flip between top- and bottom-anchored behavior
			mid-gesture.
		*/
		preserveBottomAnchor = liveResizePreserveBottomAnchor;
		cursorDistanceFromBottom = liveResizeCursorDistanceFromBottom;
	}
	else if (!haveAlternateScreen && viewportOffset == 0 && oldRows > 0)
	{
		int occupiedBottom;

		occupiedBottom = [self lastOccupiedRow];
		if (occupiedBottom >= oldRows - 1)
		{
			cursorDistanceFromBottom = (oldRows - 1) - cursorY;
			if (cursorDistanceFromBottom < 0)
			{
				cursorDistanceFromBottom = 0;
			}
			preserveBottomAnchor = true;
		}
	}

	[super setFrameSize:newSize];

	/*
		The Metal drawable always follows the window's actual bounds, live or
		not, so the CRT border/bezel is redrawn at the real window edge rather
		than lagging behind it.
	*/
	if (metalView != nil)
	{
		[metalView setFrame:[self bounds]];
	}

	/*
		Reflow the logical terminal geometry to match the window's current
		size immediately, whether or not a drag is in progress. Rows/columns
		are purely a logical change; no cell is ever stretched or scaled to
		fit, only added, removed, or rewrapped as the grid dimensions change.
	*/
	newCols = (int)floor((newSize.width - (WINDOW_MARGIN * 2.0)) / g_cellWidth);
	newRows = (int)floor((newSize.height - (WINDOW_MARGIN * 2.0)) / g_cellHeight);

	/*
		As with rows, do not force a logical minimum wider than the CRT can
		actually display. If fewer than 20 complete cells fit, advertising 20
		columns causes the rightmost text to extend beyond the visible raster.

		Count only columns that fully fit inside the drawable terminal area.
	*/
	newCols = clampInt(newCols, 1, PHOSPHOR_MAX_COLS);
	/*
		Do not force the logical terminal to remain at least eight rows tall.
		If the window is physically too short for eight complete cells, doing so
		advertises a row whose bottom lies outside the drawable CRT area. That is
		what caused the partially clipped prompt row at geometries such as 107x8.

		The command-line geometry already permits one-row terminals, so resizing
		should obey the same lower bound: count only rows that actually fit.
	*/
	newRows = clampInt(newRows, 1, PHOSPHOR_MAX_ROWS);
	if (newRows > screenRowCapacity && ![self ensureScreenRows:newRows])
	{
		NSBeep();
		return;
	}

	if (newCols != terminalCols || newRows != terminalRows)
	{
		bool rowsChanged;
		int blankRowsAtTop;

		rowsChanged = (newRows != oldRows);
		blankRowsAtTop = 0;

		if (rowsChanged && preserveBottomAnchor)
		{
			/*
				Genuine bottom-anchored resize. Preserve the established behavior:
				shrinking pushes complete top rows into scrollback; enlargement
				restores them above the visible terminal.
			*/
			if (newRows < oldRows)
			{
				int removedRows;
				int y;

				removedRows = oldRows - newRows;

				for (y = 0; y < removedRows; y++)
				{
					[self pushScrollbackRow:y];
				}

				memmove(cells[0], cells[removedRows],
					(size_t)newRows * sizeof(cells[0]));
				memmove(lineWrapped, lineWrapped + removedRows,
					(size_t)newRows);

				memset(cells[newRows], 0,
					(size_t)removedRows * sizeof(cells[0]));
				memset(lineWrapped + newRows, 0, (size_t)removedRows);
			}
			else
			{
				int addedRows;
				int restoredRows;
				int y;

				addedRows = newRows - oldRows;

				memmove(cells[addedRows], cells[0],
					(size_t)oldRows * sizeof(cells[0]));
				memmove(lineWrapped + addedRows, lineWrapped,
					(size_t)oldRows);

				memset(cells[0], 0,
					(size_t)addedRows * sizeof(cells[0]));
				memset(lineWrapped, 0, (size_t)addedRows);

				restoredRows = 0;
				for (y = addedRows - 1; y >= 0; y--)
				{
					int storedCols;

					storedCols = 0;
					bool restoredWrap;

					restoredWrap = false;
					if (![self popNewestScrollbackLineInto:cells[y]
						cols:&storedCols wrapped:&restoredWrap])
					{
						break;
					}
					lineWrapped[y] = restoredWrap ? 1 : 0;
					restoredRows++;
				}

				blankRowsAtTop = addedRows - restoredRows;
			}
		}
		else if (rowsChanged)
		{
			/*
				Top-anchored resize.

				During the drag the view is only cropped. On commit, leave existing
				rows exactly where they are whenever the cursor still fits. If the
				new bottom edge would exclude the cursor, shift upward by only the
				minimum number of complete rows required.

				Do NOT remember those rows as resize-specific scrollback and do NOT
				restore them on later growth. The shell receives SIGWINCH after the
				commit and is the authoritative source for any prompt/input-line
				redisplay. Synthetic restoration here was what caused duplicated
				prompts and the visible block being pushed downward.
			*/
			if (newRows < oldRows)
			{
				int requiredShift;
				int y;

				requiredShift = cursorY - (newRows - 1);
				if (requiredShift < 0)
				{
					requiredShift = 0;
				}
				if (requiredShift > oldRows - newRows)
				{
					requiredShift = oldRows - newRows;
				}

				for (y = 0; y < requiredShift; y++)
				{
					[self pushScrollbackRow:y];
				}

				if (requiredShift > 0)
				{
					memmove(cells[0], cells[requiredShift],
						(size_t)(oldRows - requiredShift) *
						sizeof(cells[0]));
					memmove(lineWrapped, lineWrapped + requiredShift,
						(size_t)(oldRows - requiredShift));

					cursorY -= requiredShift;
				}

				if (newRows < screenRowCapacity)
				{
					memset(cells[newRows], 0,
						(size_t)(screenRowCapacity - newRows) *
						sizeof(cells[0]));
					memset(lineWrapped + newRows, 0,
						(size_t)(screenRowCapacity - newRows));
				}
			}
			else
			{
				/*
					Growth of a top-anchored terminal simply reveals new blank rows
					below the existing contents. Nothing is inserted above them.
				*/
				memset(cells[oldRows], 0,
					(size_t)(newRows - oldRows) * sizeof(cells[0]));
				memset(lineWrapped + oldRows, 0, (size_t)(newRows - oldRows));
			}
		}

		terminalCols = newCols;
		terminalRows = newRows;

		if (rowsChanged && preserveBottomAnchor)
		{
			int y;

			cursorY = (terminalRows - 1) - cursorDistanceFromBottom;

			for (y = 0; y < blankRowsAtTop; y++)
			{
				[self blankLine:y];
			}

			hasSelection = false;
			selecting = false;
		}
		else if (rowsChanged)
		{
			/*
				Top-anchored resizing may have shifted/restored only the minimum
				number of rows around the cursor. Selection coordinates are no
				longer guaranteed to describe the same visible cells.
			*/
			hasSelection = false;
			selecting = false;
		}

		wrapPending = false;
		[self resetScrollRegion];
		[self clampCursor];
		[self invalidateMetalScrollRowCache];
		[self schedulePtyWindowSizeUpdate];

		if ([self window] != nil)
		{
			[[self window] setTitle:[NSString stringWithFormat:@"Phosphor 0.619 (%dx%d)",
				terminalCols, terminalRows]];
		}

		[self scheduleLiveRedraw];
	}
}


- (void)refreshColorSeparationEnergies
{
	int y;
	int x;

	currentFg = interpolateSeparatedEnergy(
		currentFgUnseparated, currentFgSeparated);
	currentBg = interpolateSeparatedEnergy(
		currentBgUnseparated, currentBgSeparated);
	savedFg = interpolateSeparatedEnergy(
		savedFgUnseparated, savedFgSeparated);
	savedBg = interpolateSeparatedEnergy(
		savedBgUnseparated, savedBgSeparated);

	for (y = 0; y < screenRowCapacity; y++)
	{
		for (x = 0; x < PHOSPHOR_MAX_COLS; x++)
		{
			cells[y][x].fg = interpolateSeparatedEnergy(
				cells[y][x].fgUnseparated, cells[y][x].fgSeparated);
			cells[y][x].bg = interpolateSeparatedEnergy(
				cells[y][x].bgUnseparated, cells[y][x].bgSeparated);
			alternateCells[y][x].fg = interpolateSeparatedEnergy(
				alternateCells[y][x].fgUnseparated,
				alternateCells[y][x].fgSeparated);
			alternateCells[y][x].bg = interpolateSeparatedEnergy(
				alternateCells[y][x].bgUnseparated,
				alternateCells[y][x].bgSeparated);
		}
	}

	for (int historyIndex = 0; historyIndex < scrollbackCount; historyIndex++)
	{
		ScrollbackLine *line;

		line = &scrollback[(scrollbackStart + historyIndex) %
			scrollbackCapacity];
		for (x = 0; x < line->storedCols; x++)
		{
			line->cells[x].fg = interpolateSeparatedEnergy(
				line->cells[x].fgUnseparated,
				line->cells[x].fgSeparated);
			line->cells[x].bg = interpolateSeparatedEnergy(
				line->cells[x].bgUnseparated,
				line->cells[x].bgSeparated);
		}
	}

	[self scheduleLiveRedraw];
}

- (void)rebuildRenderingResources
{
	NSFont *newFont;

	if (metalReady)
	{
		[self rebuildMetalBloomKernelIfNeeded];
	}

	if ([normalizedTerminalFontName(g_settingFontName) isEqualToString:@"Menlo"])
	{
		newFont = [[NSFont fontWithName:@"Menlo" size:g_fontSize] retain];
	}
	else
	{
		newFont = [[NSFont fontWithName:
			normalizedTerminalFontName(g_settingFontName)
			size:g_fontSize] retain];
	}
	if (newFont == nil)
	{
		newFont = [[NSFont userFixedPitchFontOfSize:g_fontSize] retain];
	}
	if (newFont == nil)
	{
		newFont = [[NSFont systemFontOfSize:g_fontSize] retain];
	}

	[terminalFont release];
	terminalFont = newFont;

	[cursorTimer invalidate];
	cursorTimer = nil;
	cursorVisible = true;

	if (g_cursorBlinkRate > 0.0)
	{
		cursorTimer = [NSTimer scheduledTimerWithTimeInterval:g_cursorBlinkRate
			target:self
			selector:@selector(cursorTimer:)
			userInfo:nil
			repeats:YES];
	}

	[self setFrameSize:[self frame].size];

	if (metalReady)
	{
		[self rebuildMetalGlyphAtlas];
	}

	[self scheduleLiveRedraw];
	[metalView setNeedsDisplay:YES];
}

- (void)dealloc
{
	[resizeTimer invalidate];
	if (cursorResumeTimer != nil)
	{
		[cursorResumeTimer invalidate];
		[cursorResumeTimer release];
		cursorResumeTimer = nil;
	}
	[cursorTimer invalidate];
	[textBlinkTimer invalidate];
	[metalView setDelegate:nil];
	[metalView release];
	[metalDelegate release];
	[metalInstanceBuffer release];
	[metalSampler release];
	[metalGlyphSampler release];
	[metalGlyphAtlas release];
	[metalBloomSourceTexture release];
	[metalBloomBlurTexture release];
	[metalBloomBlur release];
	[metalBloomCompositePipeline release];
    [metalEmissionTexture release];
    [metalReservoirTextures[0] release];
    [metalReservoirTextures[1] release];
    [metalEmissionMaxPipeline release];
    [metalEmissionOverPipeline release];
    [metalReservoirBloomPipeline release];
    [metalReservoirDisplayPipeline release];
    [metalReservoirComputePipeline release];
	[metalBackgroundPipeline release];
	[metalPipeline release];
	[metalLiveMaxPipeline release];
	[metalCommandQueue release];
	[metalDevice release];
	free(metalScrollRowCache);

	if (scrollback != NULL)
	{
		for (int i = 0; i < scrollbackCapacity; i++)
		{
			free(scrollback[i].cells);
		}
		free(scrollback);
		scrollback = NULL;
	}
	free(cells);
	free(alternateCells);
	[terminalFont release];
	[super dealloc];
}

@end


static NSString *const g_applicationIconBase64 =
	@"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"
	"AAAAAElFTkSuQmCC";

static NSImage *createEmbeddedApplicationIcon(void)
{
	NSData *data;

	data = [[[NSData alloc] initWithBase64EncodedString:g_applicationIconBase64
		options:0] autorelease];
	return [[[NSImage alloc] initWithData:data] autorelease];
}

typedef struct PhosphorSettings
{
	int hue;
	int saturation;
	CGFloat fontSize;
	int fontKerning;
	int intensity;
	int bezelBrightness;
	int screenGlow;
	int textGlow;
	int textGlowRadius;
	int persistence;
	int rasterLines;
	int rasterDensity;
	int beamLeadingEdge;
	int beamTrailingEdge;
	int beamSharpness;
	int beamSpeed;
	int beamIntensity;
	int beamOpacity;
	int cursorType;
	int cursorBrightness;
	int cursorOpacity;
	int blinkRate;
	int boldIntensity;
	int colorSeparation;
	int acid;
	int gamma;
} PhosphorSettings;

static PhosphorSettings currentSettings(void)
{
	PhosphorSettings settings;

	settings.hue = g_settingHue;
	settings.saturation = g_settingSaturation;
	settings.fontSize = g_settingFontSize;
	settings.fontKerning = g_settingFontKerning;
	settings.intensity = g_settingIntensity;
	settings.bezelBrightness = g_settingBezelBrightness;
	settings.screenGlow = g_settingScreenGlow;
	settings.textGlow = g_settingTextGlow;
	settings.textGlowRadius = g_settingTextGlowRadius;
	settings.persistence = g_settingPersistence;
	settings.rasterLines = g_settingRasterLines;
	settings.rasterDensity = g_settingRasterDensity;
	settings.beamLeadingEdge = g_settingBeamLeadingEdge;
	settings.beamTrailingEdge = g_settingBeamTrailingEdge;
	settings.beamSharpness = g_settingBeamSharpness;
	settings.beamSpeed = g_settingBeamSpeed;
	settings.beamIntensity = g_settingBeamIntensity;
	settings.beamOpacity = g_settingBeamOpacity;
	settings.cursorType = g_settingCursorType;
	settings.cursorBrightness = g_settingCursorBrightness;
	settings.cursorOpacity = g_settingCursorOpacity;
	settings.blinkRate = g_settingBlinkRate;
	settings.boldIntensity = g_settingBoldIntensity;
	settings.colorSeparation = g_settingColorSeparation;
	settings.acid = g_settingAcid;
	settings.gamma = g_settingGamma;
	return settings;
}

static NSDictionary *dictionaryForSettings(PhosphorSettings settings, NSString *name)
{
	return [NSDictionary dictionaryWithObjectsAndKeys:
		(name != nil ? name : @"Untitled"), @"name",
		[NSNumber numberWithInt:settings.hue], @"hue",
		[NSNumber numberWithInt:settings.saturation], @"saturation",
		[NSNumber numberWithDouble:settings.fontSize], @"fontSize",
		[NSNumber numberWithInt:settings.fontKerning], @"fontKerning",
		(normalizedTerminalFontName(g_settingFontName)), @"fontName",
		[NSNumber numberWithInt:settings.intensity], @"intensity",
		[NSNumber numberWithInt:settings.bezelBrightness], @"bezelBrightness",
		[NSNumber numberWithInt:settings.screenGlow], @"screenGlow",
		[NSNumber numberWithInt:settings.textGlow], @"textGlow",
		[NSNumber numberWithInt:settings.textGlowRadius], @"textGlowRadius",
		[NSNumber numberWithInt:settings.persistence], @"persistence",
		[NSNumber numberWithInt:settings.rasterLines], @"rasterLines",
		[NSNumber numberWithInt:settings.rasterDensity], @"rasterDensity",
		[NSNumber numberWithInt:settings.beamLeadingEdge], @"beamLeadingEdge",
		[NSNumber numberWithInt:settings.beamTrailingEdge], @"beamTrailingEdge",
		[NSNumber numberWithInt:settings.beamSharpness], @"beamSharpness",
		[NSNumber numberWithInt:settings.beamSpeed], @"beamSpeed",
		[NSNumber numberWithInt:settings.beamIntensity], @"beamIntensity",
		[NSNumber numberWithInt:settings.beamOpacity], @"beamOpacity",
		[NSNumber numberWithInt:settings.cursorType], @"cursorType",
		[NSNumber numberWithInt:settings.cursorBrightness], @"cursorBrightness",
		[NSNumber numberWithInt:settings.cursorOpacity], @"cursorOpacity",
		[NSNumber numberWithInt:settings.blinkRate], @"blinkRate",
		[NSNumber numberWithInt:settings.boldIntensity], @"boldIntensity",
		[NSNumber numberWithInt:settings.colorSeparation], @"colorSeparation",
		[NSNumber numberWithInt:settings.acid], @"acid",
		[NSNumber numberWithInt:settings.gamma], @"gamma",
		nil];
}

static int integerFromProfile(NSDictionary *profile, NSString *key, int fallback)
{
	NSNumber *number;

	number = [profile objectForKey:key];
	return (number != nil) ? [number intValue] : fallback;
}

static PhosphorSettings settingsFromDictionary(NSDictionary *profile)
{
	PhosphorSettings settings;

	settings.hue = integerFromProfile(profile, @"hue", 23);
	settings.saturation = integerFromProfile(profile, @"saturation", 255);
	settings.fontSize = ([profile objectForKey:@"fontSize"] != nil) ?
		[[profile objectForKey:@"fontSize"] doubleValue] : 16.0;
	settings.fontSize = clampCGFloat(round(settings.fontSize * 20.0) / 20.0, 8.0, 72.0);
	settings.fontKerning = clampInt(
		integerFromProfile(profile, @"fontKerning", 0), -50, 50);
	settings.intensity = integerFromProfile(profile, @"intensity", 148);
	settings.bezelBrightness = integerFromProfile(profile, @"bezelBrightness", 0);
	settings.screenGlow = integerFromProfile(profile, @"screenGlow",
		integerFromProfile(profile, @"ambientGlow", 0));
	settings.textGlow = integerFromProfile(profile, @"textGlow", 102);
	settings.textGlowRadius = clampInt(
		integerFromProfile(profile, @"textGlowRadius", 23), 1, 50);
	settings.persistence = integerFromProfile(profile, @"persistence", 25);
	settings.rasterLines = integerFromProfile(profile, @"rasterLines", 4);
	settings.rasterDensity = integerFromProfile(profile, @"rasterDensity", 2);
	settings.beamLeadingEdge = integerFromProfile(profile, @"beamLeadingEdge", 51);
	settings.beamTrailingEdge = integerFromProfile(profile, @"beamTrailingEdge", 128);
	settings.beamSharpness = integerFromProfile(profile, @"beamSharpness", 255);
	settings.beamSpeed = integerFromProfile(profile, @"beamSpeed", 128);
	settings.beamIntensity = integerFromProfile(profile, @"beamIntensity", 128);
	settings.beamOpacity = integerFromProfile(profile, @"beamOpacity", 128);
	settings.cursorType = integerFromProfile(profile, @"cursorType", 1);
	settings.cursorBrightness = integerFromProfile(profile, @"cursorBrightness", 255);
	settings.cursorOpacity = integerFromProfile(profile, @"cursorOpacity", 255);
	settings.blinkRate = integerFromProfile(profile, @"blinkRate", 500);
	settings.boldIntensity = integerFromProfile(profile, @"boldIntensity", 255);
	settings.colorSeparation = integerFromProfile(profile, @"colorSeparation", 11);
	settings.acid = integerFromProfile(profile, @"acid", 0);
	settings.gamma = integerFromProfile(profile, @"gamma", 128);
	return settings;
}

static PhosphorSettings makeSettings(int hue, int saturation, int fontSize,
	int intensity, int bezelBrightness, int screenGlow, int textGlow, int textGlowRadius, int persistence, int rasterLines,
	int rasterDensity, int cursorType, int cursorBrightness, int blinkRate, int boldIntensity,
	int colorSeparation)
{
	PhosphorSettings settings;

	settings.hue = hue;
	settings.saturation = saturation;
	settings.fontSize = fontSize;
	settings.fontKerning = 0;
	settings.intensity = intensity;
	settings.bezelBrightness = bezelBrightness;
	settings.screenGlow = screenGlow;
	settings.textGlow = textGlow;
	settings.textGlowRadius = textGlowRadius;
	settings.persistence = persistence;
	settings.rasterLines = rasterLines;
	settings.rasterDensity = rasterDensity;
	settings.beamLeadingEdge = 51;
	settings.beamTrailingEdge = 128;
	settings.beamSharpness = 255;
	settings.beamSpeed = 128;
	settings.beamIntensity = 128;
	settings.beamOpacity = 128;
	settings.cursorType = cursorType;
	settings.cursorBrightness = cursorBrightness;
	settings.cursorOpacity = 255;
	settings.blinkRate = blinkRate;
	settings.boldIntensity = boldIntensity;
	settings.colorSeparation = colorSeparation;
	settings.acid = 0;
	settings.gamma = 128;
	return settings;
}

static PhosphorSettings makeSettingsWithBeam(int hue, int saturation, int fontSize,
	int intensity, int bezelBrightness, int screenGlow, int textGlow,
	int textGlowRadius, int persistence, int rasterLines, int rasterDensity,
	int beamLeadingEdge, int beamTrailingEdge, int beamSharpness, int beamSpeed,
	int beamIntensity, int beamOpacity, int cursorType, int cursorBrightness, int blinkRate,
	int boldIntensity, int colorSeparation)
{
	PhosphorSettings settings;

	settings = makeSettings(hue, saturation, fontSize, intensity,
		bezelBrightness, screenGlow, textGlow, textGlowRadius, persistence,
		rasterLines, rasterDensity, cursorType, cursorBrightness, blinkRate,
		boldIntensity, colorSeparation);

	settings.beamLeadingEdge = beamLeadingEdge;
	settings.beamTrailingEdge = beamTrailingEdge;
	settings.beamSharpness = beamSharpness;
	settings.beamSpeed = beamSpeed;
	settings.beamIntensity = beamIntensity;
	settings.beamOpacity = beamOpacity;

	return settings;
}

static NSDictionary *dictionaryForSettingsWithFont(
	PhosphorSettings settings, NSString *name, NSString *fontName)
{
	NSMutableDictionary *dictionary;

	dictionary = [[dictionaryForSettings(settings, name) mutableCopy] autorelease];
	if (fontName != nil)
	{
		[dictionary setObject:normalizedTerminalFontName(fontName)
			forKey:@"fontName"];
	}

	return dictionary;
}

static NSArray *factoryProfiles(void)
{
	return [NSArray arrayWithObjects:
		dictionaryForSettingsWithFont(
			makeSettingsWithBeam(159, 215, 16, 159, 116, 47, 53, 7,
				22, 4, 2, 2, 248, 128, 130, 255, 128, 1, 165, 500, 255, 16),
			@"Default", @"Menlo"),
		dictionaryForSettings(
			makeSettingsWithBeam(38, 255, 16, 158, 0, 0, 42, 10,
				38, 5, 2, 51, 128, 255, 128, 128, 128,
				1, 255, 500, 245, 14),
			@"Amber Waves"),
		dictionaryForSettings(
			makeSettingsWithBeam(48, 0, 16, 188, 0, 0, 57, 14,
				25, 3, 2, 51, 128, 255, 128, 128, 128,
				1, 235, 500, 220, 7),
			@"Monochrome White"),
		dictionaryForSettings(
			makeSettingsWithBeam(0, 0, 16, 100, 0, 0, 47, 23,
				31, 8, 2, 51, 128, 255, 128, 128, 128,
				1, 235, 500, 230, 28),
			@"Zenith Grey"),
		dictionaryForSettings(makeSettings(174, 220, 16, 166, 0, 0, 102, 23, 30, 3, 2, 1, 250, 500, 235, 13), @"Global Thermonuclear War"),
		dictionaryForSettings(makeSettings(159, 215, 16, 255, 0, 179, 102, 23, 46, 4, 2, 1, 255, 500, 255, 16), @"NCR Mint"),
		dictionaryForSettings(
			makeSettingsWithBeam(120, 235, 16, 164, 0, 0, 49, 12,
				47, 7, 2, 51, 128, 255, 128, 128, 128,
				1, 255, 500, 235, 18),
			@"Teletype Green"),
		dictionaryForSettings(
			makeSettingsWithBeam(24, 255, 16, 178, 0, 0, 31, 7,
				23, 2, 2, 51, 128, 255, 128, 128, 128,
				1, 255, 500, 255, 9),
			@"Nixie Tube"),
		dictionaryForSettings(
			makeSettingsWithBeam(18, 255, 16, 206, 0, 255, 102, 23,
				49, 4, 2, 51, 128, 255, 0, 128, 128,
				1, 255, 500, 250, 12),
			@"Gas Plasma Orange"),
		dictionaryForSettings(
			makeSettingsWithBeam(356, 255, 16, 228, 0, 0, 24, 7,
				42, 6, 2, 51, 128, 255, 0, 128, 128,
				1, 250, 500, 245, 19),
			@"Big Iron Red"),
		dictionaryForSettings(
			makeSettingsWithBeam(59, 85, 16, 228, 120, 255, 235, 15,
				42, 207, 2, 0, 255, 255, 255, 128, 255,
				1, 250, 360, 245, 19),
			@"Vault-Tec"),
		nil];
}

@interface VerticallyCenteredTextFieldCell : NSTextFieldCell
@end

@implementation VerticallyCenteredTextFieldCell

- (NSRect)drawingRectForBounds:(NSRect)bounds
{
	NSRect drawingRect;
	NSSize textSize;

	drawingRect = [super drawingRectForBounds:bounds];
	textSize = [[self attributedStringValue] size];
	if (textSize.height < drawingRect.size.height)
	{
		drawingRect.origin.y += floor((drawingRect.size.height - textSize.height) / 2.0);
		drawingRect.size.height = textSize.height;
	}
	return drawingRect;
}

@end

@interface AppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate, NSTableViewDataSource, NSTableViewDelegate, NSTextFieldDelegate>
{
	NSWindow *window;
	PhosphorView *phosphorView;
	NSPanel *preferencesPanel;
	NSMutableDictionary *preferenceControls;
	NSPopUpButton *fontPopup;
	NSMutableArray *profiles;
	NSTableView *profileTable;
	NSInteger selectedProfile;
	NSTimer *slewTimer;
	NSTimer *acidTimer;
	CFTimeInterval acidLastTime;
	double acidHuePosition;
	PhosphorSettings slewStart;
	PhosphorSettings slewTarget;
	CFTimeInterval slewStarted;
	PhosphorSettings cancelSettings;
	NSInteger cancelProfile;
}

- (void)buildApplicationMenu;
- (void)buildPreferencesPanel;
- (void)showPreferences:(id)sender;
- (void)showAbout:(id)sender;
- (void)newWindow:(id)sender;
- (void)preferenceChanged:(id)sender;
- (void)fontPreferenceChanged:(id)sender;
- (void)populateFontPopup;
- (void)selectFontInPopup:(NSString *)fontName;
- (void)preferenceValueEntered:(id)sender;
- (void)controlTextDidEndEditing:(NSNotification *)notification;
- (void)applyPreferences:(id)sender;
- (void)savePreferences:(id)sender;
- (void)restoreDefaults:(id)sender;
- (void)cancelPreferences:(id)sender;
- (void)closePreferences:(id)sender;
- (void)addProfile:(id)sender;
- (void)deleteProfile:(id)sender;
- (void)editProfile:(id)sender;
- (void)duplicateProfile:(id)sender;
- (void)loadProfiles;
- (void)writeProfiles;
- (void)selectProfileAtIndex:(NSInteger)index slew:(BOOL)slew;
- (void)updateControlsFromSettings:(PhosphorSettings)settings;
- (PhosphorSettings)settingsFromControls;
- (void)startSlewToSettings:(PhosphorSettings)settings;
- (void)slewTick:(NSTimer *)timer;
- (void)acidTick:(NSTimer *)timer;
- (void)applySettingsImmediately:(PhosphorSettings)settings;
- (NSSlider *)addPreferenceRowToView:(NSView *)view label:(NSString *)label
	minimum:(double)minimum maximum:(double)maximum value:(double)value
	tag:(NSInteger)tag y:(CGFloat)y;
@end

@implementation AppDelegate

enum
{
	PREF_HUE = 100,
	PREF_SATURATION,
	PREF_FONT_SIZE,
	PREF_INTENSITY,
	PREF_BEZEL_BRIGHTNESS,
	PREF_SCREEN_GLOW,
	PREF_TEXT_GLOW,
	PREF_TEXT_GLOW_RADIUS,
	PREF_PERSISTENCE,
	PREF_RASTER,
	PREF_RASTER_DENSITY,
	PREF_BEAM_LEADING_EDGE,
	PREF_BEAM_TRAILING_EDGE,
	PREF_BEAM_SHARPNESS,
	PREF_BEAM_SPEED,
	PREF_BEAM_INTENSITY,
	PREF_BEAM_OPACITY,
	PREF_CURSOR_TYPE,
	PREF_CURSOR_BRIGHTNESS,
	PREF_CURSOR_OPACITY,
	PREF_BLINK_RATE,
	PREF_BOLD,
	PREF_COLOR_SEPARATION,
	PREF_ACID,
	PREF_GAMMA,
	PREF_FONT_KERNING
};


/* Cubic Font Size slider: reserve most travel for the 8-16 pt range.
   8 and 48 are absolute point-size endpoints, not stored slider values.
   Every persisted / displayed font size remains in real points. */
static double fontSizeFromSliderPosition(double position)
{
	double normalized;

	normalized = clampCGFloat((position - 8.0) / 40.0, 0.0, 1.0);
	return 8.0 + (40.0 * normalized * normalized * normalized);
}

static double fontSliderPositionFromSize(double size)
{
	double normalized;

	normalized = clampCGFloat((size - 8.0) / 40.0, 0.0, 1.0);
	return 8.0 + (40.0 * cbrt(normalized));
}

/*
	Persistence uses a quadratic UI curve. The stored/application value remains
	the original 0-255 value; only the physical slider position is remapped.
	This gives the low persistence range substantially more slider travel.
*/
static int persistenceValueFromSliderPosition(double position)
{
	double normalized;

	normalized = position / 255.0;
	if (normalized < 0.0)
	{
		normalized = 0.0;
	}
	if (normalized > 1.0)
	{
		normalized = 1.0;
	}

	return clampInt((int)lrint(255.0 * normalized * normalized), 0, 255);
}

static double persistenceSliderPositionFromValue(int value)
{
	double normalized;

	normalized = (double)clampInt(value, 0, 255) / 255.0;
	return 255.0 * sqrt(normalized);
}

- (NSString *)configurationPath
{
	return [NSHomeDirectory() stringByAppendingPathComponent:@".phosphor"];
}

- (void)loadProfiles
{
	NSDictionary *root;
	NSArray *savedProfiles;
	NSString *selectedProfileName;
	NSInteger savedSelectedProfile;
	NSInteger configurationFormatVersion;

	root = [NSDictionary dictionaryWithContentsOfFile:[self configurationPath]];
	configurationFormatVersion = integerFromProfile(root, @"formatVersion", 1);
	savedProfiles = [root objectForKey:@"profiles"];
	savedSelectedProfile = integerFromProfile(root, @"selectedProfile", 0);
	selectedProfileName = nil;
	if (savedSelectedProfile >= 0 && savedSelectedProfile < (NSInteger)[savedProfiles count])
	{
		selectedProfileName = [[[savedProfiles objectAtIndex:(NSUInteger)savedSelectedProfile] objectForKey:@"name"] copy];
	}
	profiles = [[NSMutableArray alloc] init];
	if ([savedProfiles isKindOfClass:[NSArray class]] && [savedProfiles count] > 0)
	{
		[profiles addObjectsFromArray:savedProfiles];
	}
	else
	{
		[profiles addObjectsFromArray:factoryProfiles()];
	}

	BOOL hasDefault = NO;
	BOOL hasNcrMint = NO;
	BOOL migratedBeamSettings = NO;
	BOOL migratedDefaultProfile = NO;
	for (NSUInteger i = 0; i < [profiles count]; i++)
	{
		NSDictionary *profile = [profiles objectAtIndex:i];
		NSString *name = [profile objectForKey:@"name"];

		if ([profile objectForKey:@"beamLeadingEdge"] == nil ||
			[profile objectForKey:@"beamTrailingEdge"] == nil ||
			[profile objectForKey:@"beamSharpness"] == nil ||
			[profile objectForKey:@"beamSpeed"] == nil ||
			[profile objectForKey:@"beamIntensity"] == nil ||
			[profile objectForKey:@"beamOpacity"] == nil)
		{
			NSMutableDictionary *updated;

			updated = [[profile mutableCopy] autorelease];

			if ([updated objectForKey:@"beamLeadingEdge"] == nil)
			{
				[updated setObject:[NSNumber numberWithInt:51]
					forKey:@"beamLeadingEdge"];
			}
			if ([updated objectForKey:@"beamTrailingEdge"] == nil)
			{
				[updated setObject:[NSNumber numberWithInt:128]
					forKey:@"beamTrailingEdge"];
			}
			if ([updated objectForKey:@"beamSharpness"] == nil)
			{
				[updated setObject:[NSNumber numberWithInt:255]
					forKey:@"beamSharpness"];
			}
			if ([updated objectForKey:@"beamSpeed"] == nil)
			{
				[updated setObject:[NSNumber numberWithInt:128]
					forKey:@"beamSpeed"];
			}
			if ([updated objectForKey:@"beamIntensity"] == nil)
			{
				[updated setObject:[NSNumber numberWithInt:128]
					forKey:@"beamIntensity"];
			}
			if ([updated objectForKey:@"beamOpacity"] == nil)
			{
				[updated setObject:[NSNumber numberWithInt:128]
					forKey:@"beamOpacity"];
			}

			[profiles replaceObjectAtIndex:i withObject:updated];
			profile = updated;
			name = [profile objectForKey:@"name"];
			migratedBeamSettings = YES;
		}
		if ([name isEqualToString:@"Default"])
		{
			hasDefault = YES;

			if (configurationFormatVersion < 3)
			{
				NSDictionary *newDefault;

				newDefault = [factoryProfiles() objectAtIndex:0];
				[profiles replaceObjectAtIndex:i withObject:newDefault];
				profile = newDefault;
				name = [profile objectForKey:@"name"];
				migratedDefaultProfile = YES;
			}
		}
		else if ([name isEqualToString:@"NCR Mint"])
		{
			hasNcrMint = YES;
		}
		else if ([name isEqualToString:@"Zenith Grey"])
		{
			NSMutableDictionary *updated = [[profile mutableCopy] autorelease];
			[updated setObject:[NSNumber numberWithInt:100] forKey:@"intensity"];
			[profiles replaceObjectAtIndex:i withObject:updated];
		}
	}
	if (!hasDefault)
	{
		[profiles insertObject:[factoryProfiles() objectAtIndex:0] atIndex:0];
	}
	if (!hasNcrMint)
	{
		for (NSDictionary *factoryProfile in factoryProfiles())
		{
			if ([[factoryProfile objectForKey:@"name"] isEqualToString:@"NCR Mint"])
			{
				[profiles addObject:factoryProfile];
				break;
			}
		}
	}

	/* Keep Teletype Green lower in the built-in list, including existing files. */
	for (NSUInteger i = 0; i < [profiles count]; i++)
	{
		if ([[[profiles objectAtIndex:i] objectForKey:@"name"] isEqualToString:@"Teletype Green"])
		{
			id teletypeProfile = [[profiles objectAtIndex:i] retain];
			NSUInteger destination = MIN((NSUInteger)6, [profiles count] - 1);
			[profiles removeObjectAtIndex:i];
			[profiles insertObject:teletypeProfile atIndex:destination];
			[teletypeProfile release];
			break;
		}
	}

	selectedProfile = 0;
	if (selectedProfileName != nil)
	{
		for (NSUInteger i = 0; i < [profiles count]; i++)
		{
			if ([[[profiles objectAtIndex:i] objectForKey:@"name"] isEqualToString:selectedProfileName])
			{
				selectedProfile = (NSInteger)i;
				break;
			}
		}
		[selectedProfileName release];
	}
	else if (savedSelectedProfile >= 0 && savedSelectedProfile < (NSInteger)[profiles count])
	{
		selectedProfile = savedSelectedProfile;
	}

	if (migratedBeamSettings || migratedDefaultProfile)
	{
		[self writeProfiles];
	}
}

- (void)writeProfiles
{
	NSDictionary *root;

	root = [NSDictionary dictionaryWithObjectsAndKeys:
		profiles, @"profiles",
		[NSNumber numberWithInteger:selectedProfile], @"selectedProfile",
		[NSNumber numberWithInt:3], @"formatVersion",
		nil];
	[root writeToFile:[self configurationPath] atomically:YES];
}

- (void)buildApplicationMenu
{
	NSMenu *menuBar;
	NSMenuItem *applicationMenuItem;
	NSMenu *applicationMenu;
	NSMenuItem *aboutItem;
	NSMenuItem *preferencesItem;
	NSMenuItem *quitItem;
	NSMenuItem *fileMenuItem;
	NSMenu *fileMenu;
	NSMenuItem *newWindowItem;

	menuBar = [[[NSMenu alloc] initWithTitle:@""] autorelease];
	applicationMenuItem = [[[NSMenuItem alloc] initWithTitle:@"Phosphor" action:nil keyEquivalent:@""] autorelease];
	[menuBar addItem:applicationMenuItem];
	applicationMenu = [[[NSMenu alloc] initWithTitle:@"Phosphor"] autorelease];

	aboutItem = [[[NSMenuItem alloc] initWithTitle:@"About Phosphor…"
		action:@selector(showAbout:) keyEquivalent:@""] autorelease];
	[aboutItem setTarget:self];
	[applicationMenu addItem:aboutItem];
	[applicationMenu addItem:[NSMenuItem separatorItem]];

	preferencesItem = [[[NSMenuItem alloc] initWithTitle:@"Preferences…"
		action:@selector(showPreferences:) keyEquivalent:@","] autorelease];
	[preferencesItem setTarget:self];
	[applicationMenu addItem:preferencesItem];

	[applicationMenu addItem:[NSMenuItem separatorItem]];

	quitItem = [[[NSMenuItem alloc] initWithTitle:@"Quit Phosphor"
		action:@selector(terminate:) keyEquivalent:@"q"] autorelease];
	[applicationMenu addItem:quitItem];
	[applicationMenuItem setSubmenu:applicationMenu];

	fileMenuItem = [[[NSMenuItem alloc] initWithTitle:@"File" action:nil keyEquivalent:@""] autorelease];
	[menuBar addItem:fileMenuItem];
	fileMenu = [[[NSMenu alloc] initWithTitle:@"File"] autorelease];
	newWindowItem = [[[NSMenuItem alloc] initWithTitle:@"New Window"
		action:@selector(newWindow:) keyEquivalent:@"n"] autorelease];
	[newWindowItem setTarget:self];
	[fileMenu addItem:newWindowItem];
	[fileMenuItem setSubmenu:fileMenu];

	[NSApp setMainMenu:menuBar];
}

- (void)newWindow:(id)sender
{
	NSTask *task;
	NSString *executablePath;

	(void)sender;
	executablePath = [[NSBundle mainBundle] executablePath];
	if (executablePath == nil)
	{
		executablePath = [[[NSProcessInfo processInfo] arguments] objectAtIndex:0];
	}

	task = [[[NSTask alloc] init] autorelease];
	[task setLaunchPath:executablePath];
	[task setArguments:[NSArray array]];
	@try
	{
		[task launch];
	}
	@catch (NSException *exception)
	{
		NSAlert *alert;

		alert = [[[NSAlert alloc] init] autorelease];
		[alert setMessageText:@"Unable to Open New Window"];
		[alert setInformativeText:[exception reason]];
		[alert runModal];
	}
}

- (NSSlider *)addPreferenceRowToView:(NSView *)view label:(NSString *)label
	minimum:(double)minimum maximum:(double)maximum value:(double)value
	tag:(NSInteger)tag y:(CGFloat)y
{
	NSTextField *labelField;
	NSSlider *slider;
	NSTextField *valueField;

	labelField = [[[NSTextField alloc] initWithFrame:NSMakeRect(8.0, y, 132.0, 22.0)] autorelease];
	[labelField setStringValue:label];
	[labelField setBezeled:NO];
	[labelField setDrawsBackground:NO];
	[labelField setEditable:NO];
	[labelField setSelectable:NO];
	[labelField setAlignment:NSTextAlignmentRight];
	[view addSubview:labelField];

	slider = [[[NSSlider alloc] initWithFrame:NSMakeRect(144.0, y, 256.0, 22.0)] autorelease];
	[slider setMinValue:minimum];
	[slider setMaxValue:maximum];
	if (tag == PREF_FONT_SIZE)
	{
		[slider setDoubleValue:fontSliderPositionFromSize(value)];
	}
	else if (tag == PREF_PERSISTENCE)
	{
		[slider setDoubleValue:persistenceSliderPositionFromValue((int)lrint(value))];
	}
	else
	{
		[slider setDoubleValue:value];
	}
	[slider setContinuous:YES];
	[slider setTag:tag];
	[slider setTarget:self];
	[slider setAction:@selector(preferenceChanged:)];
	[view addSubview:slider];

	/* All numeric value fields share the same frame and right edge. */
	valueField = [[[NSTextField alloc] initWithFrame:
		NSMakeRect(424.0, y, 58.0, 22.0)] autorelease];
	if (tag == PREF_FONT_SIZE)
	{
		[valueField setDoubleValue:value];
		[valueField setFormatter:[[[NSNumberFormatter alloc] init] autorelease]];
		[(NSNumberFormatter *)[valueField formatter] setMinimumFractionDigits:2];
		[(NSNumberFormatter *)[valueField formatter] setMaximumFractionDigits:2];
	}
	else
	{
		[valueField setIntegerValue:(NSInteger)lrint(value)];
	}
	[valueField setBezeled:YES];
	[valueField setEditable:YES];
	[valueField setSelectable:YES];
	[valueField setAlignment:NSTextAlignmentRight];
	[valueField setTag:tag + 1000];
	[valueField setTarget:self];
	[valueField setAction:@selector(preferenceValueEntered:)];
	[valueField setDelegate:self];
	[view addSubview:valueField];

	[preferenceControls setObject:slider forKey:[NSNumber numberWithInteger:tag]];
	[preferenceControls setObject:valueField forKey:[NSNumber numberWithInteger:tag + 1000]];
	return slider;
}

- (void)populateFontPopup
{
	NSArray *available;
	NSMutableArray *fixed;
	NSString *name;

	if (fontPopup == nil)
	{
		return;
	}

	fixed = [NSMutableArray array];
	available = [[NSFontManager sharedFontManager] availableFonts];
	for (name in available)
	{
		NSFont *font;

		font = [NSFont fontWithName:name size:16.0];
		if (font != nil && [font isFixedPitch])
		{
			[fixed addObject:[font fontName]];
		}
	}

	[fixed sortUsingSelector:@selector(localizedCaseInsensitiveCompare:)];

	[fontPopup removeAllItems];
	[fontPopup addItemWithTitle:@"Default (Menlo)"];

	for (name in fixed)
	{
		if ([name isEqualToString:@"Menlo"] ||
			[name isEqualToString:@"Menlo-Regular"])
		{
			continue;
		}

		[fontPopup addItemWithTitle:name];
	}
}

- (void)selectFontInPopup:(NSString *)fontName
{
	NSString *normalized;
	NSInteger index;

	if (fontPopup == nil)
	{
		return;
	}

	normalized = normalizedTerminalFontName(fontName);
	if ([normalized isEqualToString:@"Menlo"])
	{
		index = [fontPopup indexOfItemWithTitle:@"Default (Menlo)"];
	}
	else
	{
		index = [fontPopup indexOfItemWithTitle:normalized];
	}

	if (index < 0 && [fontPopup numberOfItems] > 0)
	{
		index = 0;
	}

	if (index >= 0)
	{
		[fontPopup selectItemAtIndex:index];
	}
}

- (void)fontPreferenceChanged:(id)sender
{
	NSString *fontName;

	(void)sender;

	fontName = [[fontPopup selectedItem] title];
	setTerminalFontName(fontName);
	[self applySettingsImmediately:[self settingsFromControls]];
}

- (void)buildPreferencesPanel
{
	NSView *content;
	NSBox *profileSeparator;
	NSBox *columnSeparator;
	NSScrollView *profileScroll;
	NSTableColumn *column;
	VerticallyCenteredTextFieldCell *profileCell;
	NSView *leftSettingsView;
	NSView *rightSettingsView;
	NSButton *button;
	CGFloat leftY;
	CGFloat rightY;

	if (preferencesPanel != nil)
	{
		return;
	}

	preferenceControls = [[NSMutableDictionary alloc] init];

	/*
		Two-column settings layout. The profile list remains at the left;
		all slider rows retain their existing dimensions and behavior.
	*/
	preferencesPanel = [[NSPanel alloc]
		initWithContentRect:NSMakeRect(0.0, 0.0, 1300.0, 571.0)
		styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
		backing:NSBackingStoreBuffered
		defer:NO];
	[preferencesPanel setTitle:@"Phosphor Profiles & Preferences"];
	[preferencesPanel setReleasedWhenClosed:NO];
	[preferencesPanel setFloatingPanel:NO];
	[preferencesPanel setHidesOnDeactivate:NO];
	[preferencesPanel setBecomesKeyOnlyIfNeeded:NO];

	content = [preferencesPanel contentView];

	profileSeparator = [[[NSBox alloc]
		initWithFrame:NSMakeRect(260.0, 16.0, 1.0, 537.0)] autorelease];
	[profileSeparator setBoxType:NSBoxSeparator];
	[content addSubview:profileSeparator];

	columnSeparator = [[[NSBox alloc]
		initWithFrame:NSMakeRect(765.0, 87.0, 1.0, 376.0)] autorelease];
	[columnSeparator setBoxType:NSBoxSeparator];
	[content addSubview:columnSeparator];

	profileScroll = [[[NSScrollView alloc]
		initWithFrame:NSMakeRect(16.0, 56.0, 230.0, 497.0)] autorelease];
	[profileScroll setHasVerticalScroller:NO];
	[profileScroll setBorderType:NSNoBorder];
	[profileScroll setFocusRingType:NSFocusRingTypeNone];
	[profileScroll setWantsLayer:YES];
	[[profileScroll layer] setCornerRadius:8.0];
	[[profileScroll layer] setMasksToBounds:YES];
	[[profileScroll layer] setBorderWidth:1.0];
	[[profileScroll layer] setBorderColor:
		[[NSColor colorWithCalibratedWhite:0.42 alpha:1.0] CGColor]];
	[[profileScroll layer] setBackgroundColor:[[NSColor blackColor] CGColor]];
	[[profileScroll contentView] setDrawsBackground:YES];
	[[profileScroll contentView] setBackgroundColor:[NSColor blackColor]];

	profileTable = [[NSTableView alloc]
		initWithFrame:[[profileScroll contentView] bounds]];
	[profileTable setBackgroundColor:[NSColor blackColor]];
	[profileTable setFocusRingType:NSFocusRingTypeNone];
	[profileTable setRowHeight:26.0];
	[profileTable setIntercellSpacing:NSMakeSize(0.0, 0.0)];

	column = [[[NSTableColumn alloc] initWithIdentifier:@"profile"] autorelease];
	[column setWidth:218.0];

	profileCell = [[[VerticallyCenteredTextFieldCell alloc]
		initTextCell:@""] autorelease];
	[profileCell setAlignment:NSTextAlignmentLeft];
	[profileCell setTextColor:[NSColor whiteColor]];
	[profileCell setBackgroundColor:[NSColor blackColor]];
	[profileCell setDrawsBackground:NO];
	[profileCell setLineBreakMode:NSLineBreakByTruncatingTail];
	[profileCell setWraps:NO];
	[profileCell setScrollable:YES];

	[column setDataCell:profileCell];
	[[column headerCell] setStringValue:@"Profiles"];
	[profileTable addTableColumn:column];
	[profileTable setHeaderView:nil];
	[profileTable setDataSource:self];
	[profileTable setDelegate:self];
	[profileTable setAllowsEmptySelection:NO];
	[profileTable setDoubleAction:@selector(editProfile:)];
	[profileTable setTarget:self];

	[profileScroll setDocumentView:profileTable];
	[content addSubview:profileScroll];

	button = [[[NSButton alloc]
		initWithFrame:NSMakeRect(16.0, 16.0, 34.0, 30.0)] autorelease];
	[button setTitle:@"+"];
	[button setTarget:self];
	[button setAction:@selector(addProfile:)];
	[content addSubview:button];

	button = [[[NSButton alloc]
		initWithFrame:NSMakeRect(52.0, 16.0, 34.0, 30.0)] autorelease];
	[button setTitle:@"−"];
	[button setTarget:self];
	[button setAction:@selector(deleteProfile:)];
	[content addSubview:button];

	button = [[[NSButton alloc]
		initWithFrame:NSMakeRect(92.0, 16.0, 72.0, 30.0)] autorelease];
	[button setTitle:@"Rename"];
	[button setTarget:self];
	[button setAction:@selector(editProfile:)];
	[content addSubview:button];

	button = [[[NSButton alloc]
		initWithFrame:NSMakeRect(168.0, 16.0, 78.0, 30.0)] autorelease];
	[button setTitle:@"Duplicate"];
	[button setTarget:self];
	[button setAction:@selector(duplicateProfile:)];
	[content addSubview:button];

	/*
		Font selector spans the complete two-column settings region.
	*/
	{
		NSTextField *fontLabel;
		NSBox *fontSeparator;
		CGFloat selectorX;
		CGFloat selectorWidth;

		selectorX = 295.0;
		selectorWidth = 967.0;

		fontLabel = [[[NSTextField alloc]
			initWithFrame:NSMakeRect(selectorX, 527.0,
				selectorWidth, 22.0)] autorelease];
		[fontLabel setStringValue:@"Font Selection:"];
		[fontLabel setEditable:NO];
		[fontLabel setSelectable:NO];
		[fontLabel setBordered:NO];
		[fontLabel setDrawsBackground:NO];
		[fontLabel setAlignment:NSTextAlignmentCenter];
		[fontLabel setFont:[NSFont systemFontOfSize:13.0]];
		[content addSubview:fontLabel];

		fontPopup = [[NSPopUpButton alloc]
			initWithFrame:NSMakeRect(selectorX, 499.0,
				selectorWidth, 28.0)
			pullsDown:NO];
		[fontPopup setTarget:self];
		[fontPopup setAction:@selector(fontPreferenceChanged:)];
		[content addSubview:fontPopup];

		[self populateFontPopup];
		[self selectFontInPopup:g_settingFontName];

		fontSeparator = [[[NSBox alloc]
			initWithFrame:NSMakeRect(selectorX, 486.0,
				selectorWidth, 1.0)] autorelease];
		[fontSeparator setBoxType:NSBoxSeparator];
		[content addSubview:fontSeparator];
	}

	leftSettingsView = [[[NSView alloc]
		initWithFrame:NSMakeRect(260.0, 45.0, 462.0, 438.0)] autorelease];
	rightSettingsView = [[[NSView alloc]
		initWithFrame:NSMakeRect(780.0, 76.0, 462.0, 407.0)] autorelease];

	[content addSubview:leftSettingsView];
	[content addSubview:rightSettingsView];

	/*
		Give the bottom button row a little more breathing room by moving both
		slider columns upward 8 points. Column widths and control geometry remain
		unchanged.
	*/
	leftY = 406.0;
	rightY = 375.0;

	/*
		Column 1: general display and raster controls.
	*/
	[self addPreferenceRowToView:leftSettingsView
		label:@"Hue" minimum:0 maximum:359
		value:g_settingHue tag:PREF_HUE y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Saturation" minimum:0 maximum:255
		value:g_settingSaturation tag:PREF_SATURATION y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Font Size" minimum:8 maximum:48
		value:g_settingFontSize tag:PREF_FONT_SIZE y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Font Kerning" minimum:-50 maximum:50
		value:g_settingFontKerning tag:PREF_FONT_KERNING y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Intensity" minimum:0 maximum:255
		value:g_settingIntensity tag:PREF_INTENSITY y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Bezel Brightness" minimum:0 maximum:255
		value:g_settingBezelBrightness tag:PREF_BEZEL_BRIGHTNESS y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Screen Glow" minimum:0 maximum:255
		value:g_settingScreenGlow tag:PREF_SCREEN_GLOW y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Text Glow" minimum:0 maximum:255
		value:g_settingTextGlow tag:PREF_TEXT_GLOW y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Glow Radius" minimum:1 maximum:50
		value:g_settingTextGlowRadius tag:PREF_TEXT_GLOW_RADIUS y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Persistence" minimum:0 maximum:255
		value:g_settingPersistence tag:PREF_PERSISTENCE y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Raster Effect" minimum:0 maximum:255
		value:g_settingRasterLines tag:PREF_RASTER y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Raster Density" minimum:2 maximum:12
		value:g_settingRasterDensity tag:PREF_RASTER_DENSITY y:leftY]; leftY -= 31.0;
	[self addPreferenceRowToView:leftSettingsView
		label:@"Color Separation" minimum:0 maximum:255
		value:g_settingColorSeparation tag:PREF_COLOR_SEPARATION y:leftY];

	/*
		Column 2: beam and cursor controls.
	*/
	[self addPreferenceRowToView:rightSettingsView
		label:@"Beam Leading Edge" minimum:0 maximum:255
		value:g_settingBeamLeadingEdge tag:PREF_BEAM_LEADING_EDGE y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Beam Trailing Edge" minimum:0 maximum:255
		value:g_settingBeamTrailingEdge tag:PREF_BEAM_TRAILING_EDGE y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Beam Sharpness" minimum:0 maximum:255
		value:g_settingBeamSharpness tag:PREF_BEAM_SHARPNESS y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Beam Speed" minimum:0 maximum:255
		value:g_settingBeamSpeed tag:PREF_BEAM_SPEED y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Beam Intensity" minimum:0 maximum:255
		value:g_settingBeamIntensity tag:PREF_BEAM_INTENSITY y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Beam Opacity" minimum:0 maximum:255
		value:g_settingBeamOpacity tag:PREF_BEAM_OPACITY y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Cursor Type" minimum:0 maximum:1
		value:g_settingCursorType tag:PREF_CURSOR_TYPE y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Cursor Brightness" minimum:0 maximum:255
		value:g_settingCursorBrightness tag:PREF_CURSOR_BRIGHTNESS y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Cursor Opacity" minimum:0 maximum:255
		value:g_settingCursorOpacity tag:PREF_CURSOR_OPACITY y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Blink Rate (ms)" minimum:0 maximum:2000
		value:g_settingBlinkRate tag:PREF_BLINK_RATE y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Bold Intensity" minimum:0 maximum:255
		value:g_settingBoldIntensity tag:PREF_BOLD y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Gamma" minimum:0 maximum:255
		value:g_settingGamma tag:PREF_GAMMA y:rightY]; rightY -= 31.0;
	[self addPreferenceRowToView:rightSettingsView
		label:@"Psychedelic" minimum:0 maximum:255
		value:g_settingAcid tag:PREF_ACID y:rightY];

	button = [[[NSButton alloc]
		initWithFrame:NSMakeRect(934.0, 16.0, 118.0, 30.0)] autorelease];
	[button setTitle:@"Restore Defaults"];
	[button setTarget:self];
	[button setAction:@selector(restoreDefaults:)];
	[content addSubview:button];

	button = [[[NSButton alloc]
		initWithFrame:NSMakeRect(1056.0, 16.0, 124.0, 30.0)] autorelease];
	[button setTitle:@"Save As Default"];
	[button setTarget:self];
	[button setAction:@selector(savePreferences:)];
	[content addSubview:button];

	button = [[[NSButton alloc]
		initWithFrame:NSMakeRect(1184.0, 16.0, 78.0, 30.0)] autorelease];
	[button setTitle:@"Apply"];
	[button setKeyEquivalent:@"\r"];
	[button setTarget:self];
	[button setAction:@selector(applyPreferences:)];
	[content addSubview:button];
}

- (NSInteger)numberOfRowsInTableView:(NSTableView *)tableView
{
	(void)tableView;
	return (NSInteger)[profiles count];
}

- (id)tableView:(NSTableView *)tableView objectValueForTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row
{
	(void)tableView;
	(void)tableColumn;
	if (row < 0 || row >= (NSInteger)[profiles count]) return @"";
	return [[profiles objectAtIndex:(NSUInteger)row] objectForKey:@"name"];
}

- (void)tableViewSelectionDidChange:(NSNotification *)notification
{
	NSInteger row;
	(void)notification;
	row = [profileTable selectedRow];
	if (row >= 0) [self selectProfileAtIndex:row slew:YES];
}

- (void)showAbout:(id)sender
{
	NSDictionary *options;
	NSMutableParagraphStyle *paragraphStyle;
	NSDictionary *attributes;
	NSAttributedString *credits;
	(void)sender;

	paragraphStyle = [[[NSMutableParagraphStyle alloc] init] autorelease];
	[paragraphStyle setAlignment:NSTextAlignmentCenter];
	attributes = [NSDictionary dictionaryWithObjectsAndKeys:
		paragraphStyle, NSParagraphStyleAttributeName,
		[NSFont systemFontOfSize:12.0], NSFontAttributeName,
		nil];
	credits = [[[NSAttributedString alloc] initWithString:
		@"100% vibecoded using ChatGPT.\n\nCopyleft (c) 1974-2044 Teletype Corporation"
		attributes:attributes] autorelease];

	options = [NSDictionary dictionaryWithObjectsAndKeys:
		@"Phosphor v0.619", @"ApplicationName",
		createEmbeddedApplicationIcon(), @"ApplicationIcon",
		credits, @"Credits",
		nil];
	[NSApp orderFrontStandardAboutPanelWithOptions:options];
}

- (void)showPreferences:(id)sender
{
	PhosphorSettings liveSettings;

	(void)sender;
	[self buildPreferencesPanel];
	[self selectFontInPopup:g_settingFontName];

	/*
		Opening Preferences is an inspection of the renderer's current live state,
		not an implicit request to reload the last selected profile. Preserve the
		active profile internally for Cancel/Save behavior, but leave the profile
		list visually unselected until the user explicitly chooses one.
	*/
	liveSettings = currentSettings();
	cancelSettings = liveSettings;
	cancelProfile = selectedProfile;

	[profileTable reloadData];
	[profileTable deselectAll:nil];
	[self updateControlsFromSettings:liveSettings];

	[preferencesPanel center];
	[preferencesPanel makeKeyAndOrderFront:nil];
	[NSApp activateIgnoringOtherApps:YES];
}

- (PhosphorSettings)settingsFromControls
{
	PhosphorSettings settings;
	settings.hue = [[preferenceControls objectForKey:@(PREF_HUE)] intValue];
	settings.saturation = [[preferenceControls objectForKey:@(PREF_SATURATION)] intValue];
	settings.fontSize = [[preferenceControls objectForKey:@(PREF_FONT_SIZE + 1000)] doubleValue];
	settings.fontKerning = [[preferenceControls objectForKey:@(PREF_FONT_KERNING)] intValue];
	settings.intensity = [[preferenceControls objectForKey:@(PREF_INTENSITY)] intValue];
	settings.bezelBrightness = [[preferenceControls objectForKey:@(PREF_BEZEL_BRIGHTNESS)] intValue];
	settings.screenGlow = [[preferenceControls objectForKey:@(PREF_SCREEN_GLOW)] intValue];
	settings.textGlow = [[preferenceControls objectForKey:@(PREF_TEXT_GLOW)] intValue];
	settings.textGlowRadius = [[preferenceControls objectForKey:@(PREF_TEXT_GLOW_RADIUS)] intValue];
	settings.persistence = [[preferenceControls objectForKey:@(PREF_PERSISTENCE + 1000)] intValue];
	settings.rasterLines = [[preferenceControls objectForKey:@(PREF_RASTER)] intValue];
	settings.rasterDensity = [[preferenceControls objectForKey:@(PREF_RASTER_DENSITY)] intValue];
	settings.beamLeadingEdge = [[preferenceControls objectForKey:@(PREF_BEAM_LEADING_EDGE)] intValue];
	settings.beamTrailingEdge = [[preferenceControls objectForKey:@(PREF_BEAM_TRAILING_EDGE)] intValue];
	settings.beamSharpness = [[preferenceControls objectForKey:@(PREF_BEAM_SHARPNESS)] intValue];
	settings.beamSpeed = [[preferenceControls objectForKey:@(PREF_BEAM_SPEED)] intValue];
	settings.beamIntensity = [[preferenceControls objectForKey:@(PREF_BEAM_INTENSITY)] intValue];
	settings.beamOpacity = [[preferenceControls objectForKey:@(PREF_BEAM_OPACITY)] intValue];
	settings.cursorType = [[preferenceControls objectForKey:@(PREF_CURSOR_TYPE)] intValue];
	settings.cursorBrightness = [[preferenceControls objectForKey:@(PREF_CURSOR_BRIGHTNESS)] intValue];
	settings.cursorOpacity = [[preferenceControls objectForKey:@(PREF_CURSOR_OPACITY)] intValue];
	settings.blinkRate = [[preferenceControls objectForKey:@(PREF_BLINK_RATE)] intValue];
	settings.boldIntensity = [[preferenceControls objectForKey:@(PREF_BOLD)] intValue];
	settings.colorSeparation = [[preferenceControls objectForKey:@(PREF_COLOR_SEPARATION)] intValue];
	settings.acid = [[preferenceControls objectForKey:@(PREF_ACID)] intValue];
	settings.gamma = [[preferenceControls objectForKey:@(PREF_GAMMA)] intValue];
	return settings;
}

- (void)updateControlsFromSettings:(PhosphorSettings)settings
{
	int values[24] = { settings.hue, settings.saturation, 0, settings.intensity,
		settings.bezelBrightness, settings.screenGlow, settings.textGlow, settings.textGlowRadius, settings.persistence,
		settings.rasterLines, settings.rasterDensity, settings.beamLeadingEdge, settings.beamTrailingEdge,
		settings.beamSharpness, settings.beamSpeed, settings.beamIntensity, settings.beamOpacity,
		settings.cursorType, settings.cursorBrightness, settings.cursorOpacity,
		settings.blinkRate, settings.boldIntensity, settings.colorSeparation, settings.acid };
	for (NSInteger i = 0; i < 24; i++)
	{
		NSInteger tag = PREF_HUE + i;

		if (tag == PREF_FONT_SIZE)
		{
			[[preferenceControls objectForKey:@(tag)]
				setDoubleValue:fontSliderPositionFromSize(settings.fontSize)];
			[[preferenceControls objectForKey:@(tag + 1000)] setDoubleValue:settings.fontSize];
			continue;
		}
		if (tag == PREF_PERSISTENCE)
		{
			[[preferenceControls objectForKey:@(tag)]
				setDoubleValue:persistenceSliderPositionFromValue(values[i])];
		}
		else
		{
			[[preferenceControls objectForKey:@(tag)] setIntegerValue:values[i]];
		}

		[[preferenceControls objectForKey:@(tag + 1000)] setIntegerValue:values[i]];
	}

	[[preferenceControls objectForKey:@(PREF_GAMMA)]
		setIntegerValue:settings.gamma];
	[[preferenceControls objectForKey:@(PREF_GAMMA + 1000)]
		setIntegerValue:settings.gamma];

	[[preferenceControls objectForKey:@(PREF_FONT_KERNING)]
		setIntegerValue:settings.fontKerning];
	[[preferenceControls objectForKey:@(PREF_FONT_KERNING + 1000)]
		setIntegerValue:settings.fontKerning];
}

- (void)preferenceChanged:(id)sender
{
	NSInteger tag;
	int value;
	NSTextField *field;

	tag = [sender tag];

	if (tag == PREF_FONT_SIZE)
	{
		CGFloat size = round(fontSizeFromSliderPosition([sender doubleValue]) * 20.0) / 20.0;
		[sender setDoubleValue:fontSliderPositionFromSize(size)];
		field = [preferenceControls objectForKey:@(tag + 1000)];
		[field setDoubleValue:size];
		[self applySettingsImmediately:[self settingsFromControls]];
		return;
	}
	if (tag == PREF_PERSISTENCE)
	{
		value = persistenceValueFromSliderPosition([sender doubleValue]);
	}
	else
	{
		value = (int)lrint([sender doubleValue]);
		[sender setIntegerValue:value];
	}

	field = [preferenceControls objectForKey:@(tag + 1000)];
	[field setIntegerValue:value];
	[self applySettingsImmediately:[self settingsFromControls]];
}

- (void)preferenceValueEntered:(id)sender
{
	NSInteger fieldTag;
	NSInteger sliderTag;
	int value;
	NSSlider *slider;

	fieldTag = [sender tag];
	sliderTag = fieldTag - 1000;
	slider = [preferenceControls objectForKey:@(sliderTag)];
	if (slider == nil)
	{
		return;
	}

	if (sliderTag == PREF_FONT_SIZE)
	{
		double size = [sender doubleValue];
		size = clampCGFloat(round(size * 20.0) / 20.0,
			[slider minValue], [slider maxValue]);
		[sender setDoubleValue:size];
		[slider setDoubleValue:fontSliderPositionFromSize(size)];
		[self applySettingsImmediately:[self settingsFromControls]];
		return;
	}

	value = [sender intValue];
	value = clampInt(value, (int)lrint([slider minValue]), (int)lrint([slider maxValue]));
	[sender setIntegerValue:value];

	if (sliderTag == PREF_PERSISTENCE)
	{
		[slider setDoubleValue:persistenceSliderPositionFromValue(value)];
	}
	else
	{
		[slider setIntegerValue:value];
	}

	[self applySettingsImmediately:[self settingsFromControls]];
}

- (void)controlTextDidEndEditing:(NSNotification *)notification
{
	id field;

	field = [notification object];
	if ([field isKindOfClass:[NSTextField class]])
	{
		[self preferenceValueEntered:field];
	}
}

- (void)applySettingsImmediately:(PhosphorSettings)settings
{
	PhosphorSettings previous;
	bool rebuildResources;
	bool refreshSeparation;
	bool fontChanged;

	previous = currentSettings();
	fontChanged = g_appliedFontName == nil ||
		![g_appliedFontName isEqualToString:normalizedTerminalFontName(g_settingFontName)];
	rebuildResources =
		fontChanged ||
		previous.hue != settings.hue ||
		previous.saturation != settings.saturation ||
		previous.fontSize != settings.fontSize ||
		previous.fontKerning != settings.fontKerning ||
		previous.blinkRate != settings.blinkRate ||
		previous.textGlowRadius != settings.textGlowRadius;
	refreshSeparation =
		previous.colorSeparation != settings.colorSeparation;

	applyIntegerControls(settings.hue, settings.saturation, settings.fontSize,
		settings.intensity, settings.bezelBrightness, settings.screenGlow, settings.textGlow,
		settings.textGlowRadius, settings.persistence, settings.rasterLines,
		settings.rasterDensity, settings.cursorType, settings.cursorBrightness, settings.blinkRate,
		settings.boldIntensity, settings.colorSeparation);
	g_settingBeamLeadingEdge = clampInt(settings.beamLeadingEdge, 0, 255);
	g_settingBeamTrailingEdge = clampInt(settings.beamTrailingEdge, 0, 255);
	g_settingBeamSharpness = clampInt(settings.beamSharpness, 0, 255);
	g_settingBeamSpeed = clampInt(settings.beamSpeed, 0, 255);
	g_settingBeamIntensity = clampInt(settings.beamIntensity, 0, 255);
	g_settingBeamOpacity = clampInt(settings.beamOpacity, 0, 255);
	g_settingCursorOpacity = clampInt(settings.cursorOpacity, 0, 255);
	g_settingAcid = clampInt(settings.acid, 0, 255);
	g_settingGamma = clampInt(settings.gamma, 0, 255);
	g_settingFontKerning = clampInt(settings.fontKerning, -50, 50);

	if (previous.hue != settings.hue || previous.acid != settings.acid)
	{
		acidHuePosition = (double)settings.hue;
		acidLastTime = CACurrentMediaTime();
	}

	updateFontMetrics();

	if (fontChanged)
	{
		g_appliedFontName = normalizedTerminalFontName(g_settingFontName);
	}

	if (refreshSeparation)
	{
		[phosphorView refreshColorSeparationEnergies];
	}
	if (rebuildResources)
	{
		[phosphorView rebuildRenderingResources];
	}
	else
	{
		[phosphorView scheduleLiveRedraw];
	}
}

- (void)startSlewToSettings:(PhosphorSettings)settings
{
	if (slewTimer != nil)
	{
		[slewTimer invalidate];
		[slewTimer release];
		slewTimer = nil;
	}
	slewStart = currentSettings();
	slewTarget = settings;
	slewStarted = CACurrentMediaTime();
	slewTimer = [[NSTimer scheduledTimerWithTimeInterval:(1.0 / 60.0)
		target:self selector:@selector(slewTick:) userInfo:nil repeats:YES] retain];
}

static int interpolateInt(int a, int b, CGFloat t)
{
	return (int)lrint((CGFloat)a + ((CGFloat)(b - a) * t));
}

- (void)acidTick:(NSTimer *)timer
{
	CFTimeInterval now;
	double elapsed;
	double normalized;
	double cycleSeconds;
	double degreesPerSecond;
	int hue;
	NSSlider *hueSlider;
	NSTextField *hueField;

	(void)timer;

	now = CACurrentMediaTime();
	elapsed = (double)(now - acidLastTime);
	acidLastTime = now;

	if (g_settingAcid <= 0)
	{
		acidHuePosition = (double)g_settingHue;
		return;
	}

	if (elapsed < 0.0)
	{
		elapsed = 0.0;
	}
	if (elapsed > 0.25)
	{
		elapsed = 0.25;
	}

	/*
		Acid is an exponential hue-cycle speed control:
		  1   = about 120 seconds per complete 0..359 cycle
		  128 = about 8 seconds per cycle
		  255 = about 0.5 seconds per cycle
	*/
	normalized = ((double)g_settingAcid - 1.0) / 254.0;
	cycleSeconds = 120.0 * pow(0.5 / 120.0, normalized);
	degreesPerSecond = 360.0 / cycleSeconds;

	acidHuePosition += degreesPerSecond * elapsed;
	while (acidHuePosition >= 360.0)
	{
		acidHuePosition -= 360.0;
	}
	while (acidHuePosition < 0.0)
	{
		acidHuePosition += 360.0;
	}

	hue = (int)floor(acidHuePosition);
	g_settingHue = hue;
	g_phosphorHue = (CGFloat)hue;

	/*
		The Hue control itself follows Acid, so Preferences shows the actual
		live hue rather than a hidden rendering offset.
	*/
	hueSlider = [preferenceControls objectForKey:@(PREF_HUE)];
	hueField = [preferenceControls objectForKey:@(PREF_HUE + 1000)];
	if (hueSlider != nil)
	{
		[hueSlider setIntegerValue:hue];
	}
	if (hueField != nil)
	{
		[hueField setIntegerValue:hue];
	}

	[phosphorView scheduleLiveRedraw];
}

- (void)slewTick:(NSTimer *)timer
{
	CGFloat t;
	CGFloat eased;
	PhosphorSettings s;
	int hueDelta;
	(void)timer;

	t = (CGFloat)((CACurrentMediaTime() - slewStarted) / 0.90);
	if (t > 1.0) t = 1.0;
	eased = t * t * (3.0 - (2.0 * t));
	hueDelta = slewTarget.hue - slewStart.hue;
	if (hueDelta > 180) hueDelta -= 360;
	if (hueDelta < -180) hueDelta += 360;
	s.hue = (slewStart.hue + (int)lrint((CGFloat)hueDelta * eased) + 360) % 360;
	s.saturation = interpolateInt(slewStart.saturation, slewTarget.saturation, eased);
	s.fontSize = round((slewStart.fontSize +
		(slewTarget.fontSize - slewStart.fontSize) * eased) * 20.0) / 20.0;
	s.fontKerning = interpolateInt(
		slewStart.fontKerning, slewTarget.fontKerning, eased);
	s.intensity = interpolateInt(slewStart.intensity, slewTarget.intensity, eased);
	s.bezelBrightness = interpolateInt(slewStart.bezelBrightness, slewTarget.bezelBrightness, eased);
	s.screenGlow = interpolateInt(slewStart.screenGlow, slewTarget.screenGlow, eased);
	s.textGlow = interpolateInt(slewStart.textGlow, slewTarget.textGlow, eased);
	s.textGlowRadius = interpolateInt(slewStart.textGlowRadius, slewTarget.textGlowRadius, eased);
	s.persistence = interpolateInt(slewStart.persistence, slewTarget.persistence, eased);
	s.rasterLines = interpolateInt(slewStart.rasterLines, slewTarget.rasterLines, eased);
	s.rasterDensity = interpolateInt(slewStart.rasterDensity, slewTarget.rasterDensity, eased);
	s.beamLeadingEdge = interpolateInt(slewStart.beamLeadingEdge, slewTarget.beamLeadingEdge, eased);
	s.beamTrailingEdge = interpolateInt(slewStart.beamTrailingEdge, slewTarget.beamTrailingEdge, eased);
	s.beamSharpness = interpolateInt(slewStart.beamSharpness, slewTarget.beamSharpness, eased);
	s.beamSpeed = interpolateInt(slewStart.beamSpeed, slewTarget.beamSpeed, eased);
	s.beamIntensity = interpolateInt(slewStart.beamIntensity, slewTarget.beamIntensity, eased);
	s.beamOpacity = interpolateInt(slewStart.beamOpacity, slewTarget.beamOpacity, eased);
	s.cursorType = (t < 0.5) ? slewStart.cursorType : slewTarget.cursorType;
	s.cursorBrightness = interpolateInt(slewStart.cursorBrightness, slewTarget.cursorBrightness, eased);
	s.cursorOpacity = interpolateInt(slewStart.cursorOpacity, slewTarget.cursorOpacity, eased);
	s.blinkRate = interpolateInt(slewStart.blinkRate, slewTarget.blinkRate, eased);
	s.boldIntensity = interpolateInt(slewStart.boldIntensity, slewTarget.boldIntensity, eased);
	s.colorSeparation = interpolateInt(slewStart.colorSeparation, slewTarget.colorSeparation, eased);
	s.acid = interpolateInt(slewStart.acid, slewTarget.acid, eased);
	s.gamma = interpolateInt(slewStart.gamma, slewTarget.gamma, eased);
	[self applySettingsImmediately:s];
	[phosphorView scheduleLiveRedraw];
	if (t >= 1.0)
	{
		[slewTimer invalidate];
		[slewTimer release];
		slewTimer = nil;
	}
}

- (void)selectProfileAtIndex:(NSInteger)index slew:(BOOL)slew
{
	PhosphorSettings settings;
	if (index < 0 || index >= (NSInteger)[profiles count]) return;
	selectedProfile = index;
	{
		NSDictionary *profile;
		NSString *fontName;

		profile = [profiles objectAtIndex:(NSUInteger)index];
		fontName = [profile objectForKey:@"fontName"];
		setTerminalFontName(fontName != nil ? fontName : @"Menlo");
		[self selectFontInPopup:g_settingFontName];
		settings = settingsFromDictionary(profile);
	}
	[self updateControlsFromSettings:settings];
	if (slew) [self startSlewToSettings:settings];
	else [self applySettingsImmediately:settings];
}

- (void)applyPreferences:(id)sender
{
	PhosphorSettings settings;
	NSString *name;

	(void)sender;
	if (fontPopup != nil && [fontPopup selectedItem] != nil)
	{
		setTerminalFontName([[fontPopup selectedItem] title]);
	}
	settings = [self settingsFromControls];

	/*
		Apply commits the sliders to the currently active profile. The profile
		list may be visually unselected when Preferences first opens, but
		selectedProfile still identifies the active profile context.
	*/
	if (selectedProfile >= 0 &&
		selectedProfile < (NSInteger)[profiles count])
	{
		name = [[profiles objectAtIndex:(NSUInteger)selectedProfile]
			objectForKey:@"name"];
		[profiles replaceObjectAtIndex:(NSUInteger)selectedProfile
			withObject:dictionaryForSettings(settings, name)];
		[self writeProfiles];
		[profileTable reloadData];
	}

	[self startSlewToSettings:settings];
	[self closePreferences:nil];
}

- (void)savePreferences:(id)sender
{
	PhosphorSettings settings;
	NSString *name;

	(void)sender;

	if (selectedProfile < 0 ||
		selectedProfile >= (NSInteger)[profiles count])
	{
		NSBeep();
		return;
	}

	if (fontPopup != nil && [fontPopup selectedItem] != nil)
	{
		setTerminalFontName([[fontPopup selectedItem] title]);
	}

	settings = [self settingsFromControls];
	name = [[profiles objectAtIndex:(NSUInteger)selectedProfile]
		objectForKey:@"name"];

	/*
		"Save As Default" means: save the controls into the profile currently
		being edited, and make that profile the one Phosphor starts with next
		time.  The previous implementation always overwrote the profile literally
		named "Default", which made edits to Amber Waves, Vault-Tec, etc. appear
		not to save.
	*/
	[profiles replaceObjectAtIndex:(NSUInteger)selectedProfile
		withObject:dictionaryForSettings(settings, name)];

	[self writeProfiles];
	[profileTable reloadData];
	[profileTable selectRowIndexes:
		[NSIndexSet indexSetWithIndex:(NSUInteger)selectedProfile]
		byExtendingSelection:NO];

	[self updateControlsFromSettings:settings];
	[self startSlewToSettings:settings];
}

- (void)restoreDefaults:(id)sender
{
	(void)sender;
	[profiles removeAllObjects];
	[profiles addObjectsFromArray:factoryProfiles()];
	selectedProfile = 0;
	[profileTable reloadData];
	[profileTable selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO];
	[self selectProfileAtIndex:0 slew:YES];
}

- (void)cancelPreferences:(id)sender
{
	(void)sender;
	selectedProfile = cancelProfile;
	[self startSlewToSettings:cancelSettings];
	[preferencesPanel orderOut:nil];
	[window makeKeyAndOrderFront:nil];
	[window makeFirstResponder:phosphorView];
}

- (void)closePreferences:(id)sender
{
	(void)sender;
	[preferencesPanel orderOut:nil];
	[window makeKeyAndOrderFront:nil];
	[window makeFirstResponder:phosphorView];
}

- (void)addProfile:(id)sender
{
	NSAlert *alert;
	NSTextField *field;
	(void)sender;
	alert = [[[NSAlert alloc] init] autorelease];
	[alert setMessageText:@"New Profile"];
	[alert addButtonWithTitle:@"Add"];
	[alert addButtonWithTitle:@"Cancel"];
	field = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 260, 24)] autorelease];
	[field setStringValue:@"New Profile"];
	[alert setAccessoryView:field];
	if ([alert runModal] == NSAlertFirstButtonReturn)
	{
		NSString *name = [[field stringValue] length] ? [field stringValue] : @"New Profile";
		[profiles addObject:dictionaryForSettings([self settingsFromControls], name)];
		selectedProfile = (NSInteger)[profiles count] - 1;
		[profileTable reloadData];
		[profileTable selectRowIndexes:[NSIndexSet indexSetWithIndex:(NSUInteger)selectedProfile] byExtendingSelection:NO];
	}
}

- (void)deleteProfile:(id)sender
{
	(void)sender;
	if ([profiles count] <= 1 || selectedProfile < 0) { NSBeep(); return; }
	[profiles removeObjectAtIndex:(NSUInteger)selectedProfile];
	if (selectedProfile >= (NSInteger)[profiles count]) selectedProfile = (NSInteger)[profiles count] - 1;
	[profileTable reloadData];
	[profileTable selectRowIndexes:[NSIndexSet indexSetWithIndex:(NSUInteger)selectedProfile] byExtendingSelection:NO];
	[self selectProfileAtIndex:selectedProfile slew:YES];
}

- (void)duplicateProfile:(id)sender
{
	NSDictionary *profile;
	NSString *name;
	NSString *duplicateName;
	NSInteger suffix;
	BOOL nameExists;
	(void)sender;

	if (selectedProfile < 0 || selectedProfile >= (NSInteger)[profiles count])
	{
		NSBeep();
		return;
	}
	profile = [profiles objectAtIndex:(NSUInteger)selectedProfile];
	name = [profile objectForKey:@"name"];
	duplicateName = [NSString stringWithFormat:@"%@ Copy", name];
	suffix = 2;
	do
	{
		nameExists = NO;
		for (NSDictionary *candidate in profiles)
		{
			if ([[candidate objectForKey:@"name"] isEqualToString:duplicateName])
			{
				nameExists = YES;
				duplicateName = [NSString stringWithFormat:@"%@ Copy %ld", name, (long)suffix++];
				break;
			}
		}
	}
	while (nameExists);

	[profiles insertObject:dictionaryForSettings(settingsFromDictionary(profile), duplicateName)
		atIndex:(NSUInteger)(selectedProfile + 1)];
	selectedProfile++;
	[profileTable reloadData];
	[profileTable selectRowIndexes:[NSIndexSet indexSetWithIndex:(NSUInteger)selectedProfile]
		byExtendingSelection:NO];
	[profileTable scrollRowToVisible:selectedProfile];
}

- (void)editProfile:(id)sender
{
	NSAlert *alert;
	NSTextField *field;
	NSDictionary *profile;
	(void)sender;
	if (selectedProfile < 0 || selectedProfile >= (NSInteger)[profiles count]) return;
	profile = [profiles objectAtIndex:(NSUInteger)selectedProfile];
	alert = [[[NSAlert alloc] init] autorelease];
	[alert setMessageText:@"Rename Profile"];
	[alert addButtonWithTitle:@"Rename"];
	[alert addButtonWithTitle:@"Cancel"];
	field = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 260, 24)] autorelease];
	[field setStringValue:[profile objectForKey:@"name"]];
	[alert setAccessoryView:field];
	if ([alert runModal] == NSAlertFirstButtonReturn && [[field stringValue] length] > 0)
	{
		[profiles replaceObjectAtIndex:(NSUInteger)selectedProfile
			withObject:dictionaryForSettings(settingsFromDictionary(profile), [field stringValue])];
		[profileTable reloadData];
	}
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
	NSRect frame;
	NSUInteger style;
	(void)notification;

	[self loadProfiles];
	[self buildApplicationMenu];
	{
		NSDictionary *profile;
		NSString *fontName;

		profile = [profiles objectAtIndex:(NSUInteger)selectedProfile];
		fontName = [profile objectForKey:@"fontName"];
		setTerminalFontName(fontName != nil ? fontName : @"Menlo");
		[self applySettingsImmediately:settingsFromDictionary(profile)];
	}
	spawnShell();
	frame = NSMakeRect(100.0, 100.0,
		WINDOW_MARGIN * 2.0 + g_initialCols * g_cellWidth,
		WINDOW_MARGIN * 2.0 + g_initialRows * g_cellHeight);
	style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
		NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
	window = [[NSWindow alloc] initWithContentRect:frame styleMask:style
		backing:NSBackingStoreBuffered defer:NO];
	[window setReleasedWhenClosed:NO];
	[window setDelegate:self];
	[window setBackgroundColor:[NSColor blackColor]];
	[window setOpaque:YES];
	phosphorView = [[PhosphorView alloc] initWithFrame:NSMakeRect(0.0, 0.0, frame.size.width, frame.size.height)];
	[window setContentView:phosphorView];
	[window setTitle:[NSString stringWithFormat:@"Phosphor 0.619 (%dx%d)",
		g_initialCols, g_initialRows]];
	[window makeKeyAndOrderFront:nil];
	[window makeFirstResponder:phosphorView];
	[NSApp setApplicationIconImage:createEmbeddedApplicationIcon()];

	acidHuePosition = (double)g_settingHue;
	acidLastTime = CACurrentMediaTime();
	acidTimer = [[NSTimer scheduledTimerWithTimeInterval:(1.0 / 60.0)
		target:self
		selector:@selector(acidTick:)
		userInfo:nil
		repeats:YES] retain];

	g_ptyHandle = [[NSFileHandle alloc] initWithFileDescriptor:g_masterFd closeOnDealloc:NO];
	[[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(ptyDataAvailable:)
		name:NSFileHandleReadCompletionNotification object:g_ptyHandle];
	[g_ptyHandle readInBackgroundAndNotify];

}

- (void)windowWillStartLiveResize:(NSNotification *)notification
{
	(void)notification;
	[phosphorView beginLiveResizeSession];
}

- (void)windowDidEndLiveResize:(NSNotification *)notification
{
	(void)notification;
	[phosphorView endLiveResizeSession];
	[phosphorView scheduleLiveRedraw];
}

- (void)windowDidResize:(NSNotification *)notification
{
	(void)notification;

	/*
		AppKit has already called -setFrameSize: on the view (which reflows
		the logical terminal to match) as part of laying out the window; just
		make sure a redraw is queued so the new geometry is presented.
	*/
	[phosphorView scheduleLiveRedraw];
}

- (void)ptyDataAvailable:(NSNotification *)notification
{
	NSData *data;
	data = [[notification userInfo] objectForKey:NSFileHandleNotificationDataItem];
	if (data != nil && [data length] > 0)
	{
		[phosphorView appendBytes:(const unsigned char *)[data bytes] length:[data length]];
		[g_ptyHandle readInBackgroundAndNotify];
	}
	else [NSApp terminate:nil];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender
{
	(void)sender;
	return YES;
}

- (void)applicationWillTerminate:(NSNotification *)notification
{
	(void)notification;
	[self writeProfiles];
	if (slewTimer != nil) { [slewTimer invalidate]; [slewTimer release]; slewTimer = nil; }
	if (acidTimer != nil) { [acidTimer invalidate]; [acidTimer release]; acidTimer = nil; }
	[profileTable release];
	[profiles release];
	[preferencesPanel release];
	[fontPopup release];
	fontPopup = nil;
	[preferenceControls release];
	terminateChild();
	restoreTerminal();
}

@end

int main(int argc, char **argv)
{
	/*
		Set the Unix process name before creating an autorelease pool, parsing
		arguments, or touching Cocoa.  When Phosphor is run as a standalone
		executable, macOS otherwise derives the displayed application name from
		the executable's original lowercase filename.
	*/
	setprogname("Phosphor");

	if (argc > 0 && argv != NULL)
	{
		argv[0] = (char *)"Phosphor";
	}

	@autoreleasepool
	{
		NSApplication *app;
		AppDelegate *delegate;

		[[NSProcessInfo processInfo] setProcessName:@"Phosphor"];
		[[NSUserDefaults standardUserDefaults] setObject:@"Phosphor"
			forKey:@"NSApplicationName"];

		parseArguments(argc, argv);
		atexit(restoreTerminal);
		app = [NSApplication sharedApplication];
		[app setActivationPolicy:NSApplicationActivationPolicyRegular];
		delegate = [[AppDelegate alloc] init];
		[app setDelegate:delegate];
		[app activateIgnoringOtherApps:YES];
		[app run];
	}
	return 0;
}
