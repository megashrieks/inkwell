# `text/font.h`

Bounds-checked OpenType and TrueType font parser for single font files and `.ttc` collections, exposing glyph lookup, horizontal advances, font names, and platform-consistent line metrics.

`text/font.h` treats font files as untrusted binary input: every table directory, `cmap`, `hmtx`, outline, and `name` read is bounds-checked, and malformed data returns failure or empty/missing glyphs rather than reading out of bounds. Supported font sources include TrueType quadratic outlines (`loca`/`glyf`), CFF Type 2 cubic outlines (`CFF `), and color glyph tables (`COLR` v0 + `CPAL`, `sbix`, and `CBDT`/`CBLC` bitmap strikes); variable fonts use their default instance, and CFF2, COLR v1 paint graphs, and SVG glyphs are not yet evaluated. Loaded `Font` objects are non-copyable and must be released with `font_unload`.

Public signatures share `u8`, `u16`, `u32`, `i32`, `f32`, and `usize` (`base/core.h`) as well as `Str` and `String` (`base/str.h`, via `base/base.h`).

```cpp
struct Font {
  u16 upem = 0;
  u16 weight = 400;
  u16 width = 5;
  bool italic = false;
  bool fixed_pitch = false;
};
```

Non-copyable loaded OpenType font handle owning either a read-only file mapping (when opened with `font_load`) or a borrowed view of caller-owned bytes (when initialized with `font_init`). Key public metadata fields include `u16 upem = 0` (`head` units per em, validated in `16..16384`), `u16 weight = 400` (`OS/2` `usWeightClass` clamped to `1..1000`, or `700` when `OS/2` is absent and `head` bold is set), `u16 width = 5` (`OS/2` `usWidthClass` clamped to `1..9`, where `5` is normal width), `bool italic = false` (`head` `macStyle` italic or `OS/2` italic/oblique), and `bool fixed_pitch = false` (`post` `isFixedPitch != 0`). Internally caches ASCII glyph IDs (`0..127`), table offsets, and OpenType layout caches; always release with `font_unload`.

Example (`type_Font.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(Font* f) {
  return font_unload(f);
}
```

Passes a `Font*` handle to `font_unload(f)` to unmap any owned font file, release internal lookup and kerning caches, and reset `*f` to its default empty state. Safe to invoke on an unloaded or default-constructed `Font`.

```cpp
bool font_load(Font* f, Str path, u32 index = 0, String* err = nullptr);
```

Memory-maps the font file at `path` read-only via `file_map` and initializes `*f` for collection face `index` (`0` for single-font files or the face index inside a `.ttc` collection). Returns `true` on success, transferring ownership of the `FileMap` to `*f` until `font_unload(f)`. On failure, unmaps the file, resets `*f` to an empty `Font`, appends a human-readable diagnostic to `err` when non-null, and returns `false`. Asserts in debug builds that `*f` is not already loaded (`!f->data`).

Example (`font_load.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(Font* f, Str path) {
  return font_load(f, path);
}
```

Loads face `0` from the file at `path` into `f` via `font_load(f, path)` using default `index = 0` and `err = nullptr`, returning `true` when the file maps and parses as a valid OpenType font. Pair every successful load with `font_unload(f)`.

```cpp
bool font_init(Font* f, const u8* data, usize size, u32 index = 0, String* err = nullptr);
```

Initializes `*f` directly from caller-owned OpenType bytes `[data, data + size)` for face `index`, requiring `12 <= size <= 0x7FFFFFFF` and an unloaded `*f` (`IW_ASSERT(!f->data)`). Validates required tables (`head`, `hhea`, `maxp`, `cmap`, `hmtx`), at least one glyph representation (`loca`+`glyf`, `CFF `, valid `sbix`, or valid `CBDT`+`CBLC`), `16 <= upem <= 16384`, and a Unicode or symbol `cmap` subtable; assigns a non-zero cache `id` and precomputes the 128-entry ASCII glyph map. Appends a failure reason to `err` when non-null. Caller must keep `data` valid until `font_unload(f)`.

Example (`font_init.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(Font* f, const u8* data) {
  return font_init(f, data, 1);
}
```

Calls `font_init(f, data, 1)` with a 1-byte length, demonstrating the signature for in-memory font initialization. In real code pass the full byte length (at least `12` bytes for an OpenType header) and keep `data` alive until `font_unload(f)`.

```cpp
void font_unload(Font* f);
```

Releases all resources owned by `*f`: unmaps `f->file` if loaded via `font_load`, destroys internal OpenType layout and kerning caches, and placement-constructs a fresh default `Font` into `*f`. Safe to call on a default-constructed or already-unloaded `Font`.

Example: `type_Font.inc`, above.

```cpp
u32 font_count(const u8* data, usize size);
```

Inspects the first `12` bytes of `[data, data + size)` to count faces in a font buffer without loading any face. Returns `min(numFonts, (min(size, 0x7FFFFFFF) - 12) / 4)` for a `.ttc` collection (`'ttcf'`), `1` for a single OpenType/TrueType sfnt header (`0x00010000`, `'true'`, or `'OTTO'`), and `0` for buffers shorter than `12` bytes or unrecognized formats.

Example (`font_count.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(const u8* data) {
  return font_count(data, 1);
}
```

Queries the face count of `data` via `font_count(data, 1)`, which returns `0` because OpenType headers require at least `12` bytes. Pass the full mapped file length to iterate `index` from `0` to `count - 1` when inspecting a `.ttc` collection.

```cpp
u16 font_glyph(const Font& f, u32 codepoint);
```

Maps Unicode scalar value `codepoint` to its 16-bit glyph ID in `f`, returning `0` (`.notdef`) when unmapped or out of `f.num_glyphs`. Code points `< 128` return immediately from the precomputed `f.ascii` array; higher code points search the selected `cmap` subtable (preferring Unicode format 12, then Unicode format 4, then Windows symbol format 4 which also retries `0x20..0xFF` at `0xF020..0xF0FF`).

Example (`font_glyph.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(const Font& f) {
  return font_glyph(f, 1);
}
```

Looks up the glyph ID for code point `1` (`U+0001`) in `f` via `font_glyph(f, 1)` through the cached ASCII table, returning `0` (`.notdef`) when the font defines no glyph for that control character.

```cpp
i32 font_advance(const Font& f, u16 glyph);
```

Returns the horizontal advance width of `glyph` in font design units from `hmtx`, or `0` when `f.num_hmetrics == 0` or `glyph >= f.num_glyphs`. Following OpenType `hmtx` rules, glyph IDs at or above `f.num_hmetrics` reuse the advance of entry `f.num_hmetrics - 1`. Multiply by `font_scale(f, px)` to obtain pixels.

Example (`font_advance.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(const Font& f) {
  return font_advance(f, 1);
}
```

Reads the horizontal advance width in font design units for glyph ID `1` via `font_advance(f, 1)`, returning `0` if `f` has no horizontal metrics or fewer than two glyphs. Scale the returned units by `font_scale(f, px)` for pixel layout.

```cpp
inline f32 font_scale(const Font& f, f32 px);
```

Inline conversion helper returning `px / (f32)f.upem`: the scale factor that converts font design units (advances, kerning, and `FontMetrics` values) to pixels at font size `px`. Requires an initialized `Font` with `f.upem > 0`.

Example (`font_scale.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(const Font& f) {
  return font_scale(f, 1.f);
}
```

Computes the design-unit-to-pixel multiplier for a `1.f`-pixel em size via `font_scale(f, 1.f)` (`1.0f / f.upem`). Multiply any font-unit advance or vertical metric by `font_scale(f, px)` to obtain pixel coordinates at em size `px`.

```cpp
bool font_name(const Font& f, u16 name_id, String* out);
```

Extracts OpenType `name` table record `name_id` (such as `1` family, `2` subfamily, `4` full name, `16` typographic family, or `17` typographic subfamily) into `*out` as UTF-8. Clears `*out` up front and returns `false` when the table or record is absent or empty. Scores records preferring Windows Unicode English (`platform 3`, encoding `1` or `10`, language `0x409`), then other Windows Unicode, then Unicode (`platform 0`), then Mac Roman (`platform 1`, encoding `0`, mapping non-ASCII bytes to `'?'`).

Example (`font_name.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(const Font& f, String* out) {
  return font_name(f, 1, out);
}
```

Extracts name ID `1` (the legacy font family name) from `f` into `out` via `font_name(f, 1, out)`, replacing any prior contents of `out` and returning `true` when a non-empty record is found.

```cpp
bool font_family_name(const Font& f, String* out);
```

Extracts the preferred family name of `f` into `*out` as UTF-8 by requesting typographic family ID `16` first and falling back to legacy family ID `1` (`font_name(f, 16, out) || font_name(f, 1, out)`). Returns `false` with `*out` cleared if neither record exists.

Example (`font_family_name.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(const Font& f, String* out) {
  return font_family_name(f, out);
}
```

Reads the preferred family name of `f` into `out` via `font_family_name(f, out)`, checking typographic family name `16` (which groups extended weight families under one name) before legacy name `1`. Clears `out` first and returns `false` when neither record is present.

```cpp
struct FontMetrics {
  f32 ascent = 0, descent = 0, line_gap = 0;
};
```

Vertical line metrics in font design units returned by `font_metrics`: `f32 ascent = 0` (positive distance above the baseline), `f32 descent = 0` (positive distance below the baseline for normal fonts), and `f32 line_gap = 0` (extra inter-line leading, always clamped to `>= 0.0f`). Multiply each field by `font_scale(f, px)` for pixel heights.

Example (`type_FontMetrics.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(const FontMetrics& value) { return value.line_gap; }
```

Reads the `line_gap` field from a `FontMetrics` value, giving the non-negative inter-line leading in font design units. Summing `ascent + descent + line_gap` and multiplying by `font_scale(f, px)` yields the font's natural single-line pixel height.

```cpp
enum class MetricsRule : u8 {
  Windows, Mac, Linux
};
```

Scoped `u8` enum selecting which OpenType metric tables `font_metrics` consults: `MetricsRule::Windows` uses `OS/2` typo metrics when `USE_TYPO_METRICS` is set and non-zero, otherwise `OS/2` `win_ascent`/`win_descent` with the `hhea` line-spacing surplus as `line_gap`; `MetricsRule::Mac` always uses `hhea`; `MetricsRule::Linux` uses `OS/2` typo metrics when `USE_TYPO_METRICS` is set and non-zero, otherwise `hhea` (falling back to `OS/2` typo if both `hhea` ascender and descender are zero).

Example (`type_MetricsRule.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

constexpr auto example = MetricsRule::Windows;
```

Binds compile-time constant `example` to `MetricsRule::Windows`, selecting Windows-style `OS/2` vertical metric rules when calling `font_metrics` explicitly. Passing an explicit rule lets cross-platform tools or layout tests reproduce another OS's line height deterministically.

```cpp
MetricsRule const kPlatformMetrics;
```

Compile-time `MetricsRule` constant matching the host operating system: `MetricsRule::Windows` on Windows (`IW_OS_WINDOWS`), `MetricsRule::Mac` on macOS (`IW_OS_MACOS`), and `MetricsRule::Linux` on Linux. Used as the default `rule` argument of `font_metrics`.

Example (`kPlatformMetrics.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example() { return kPlatformMetrics; }
```

Returns `kPlatformMetrics`, the compile-time `MetricsRule` constant for the current host OS (`Windows`, `Mac`, or `Linux`). Passing it to `font_metrics` matches the default single-argument call `font_metrics(f)` while making the rule explicit.

```cpp
FontMetrics font_metrics(const Font& f, MetricsRule rule = kPlatformMetrics);
```

Computes `FontMetrics` (`ascent`, `descent`, `line_gap` in font design units) for `f` under `rule` (defaulting to `kPlatformMetrics`). Negates signed `hhea`/`OS/2` descenders so `ascent` and `descent` are both positive distances from the baseline for normal fonts, and clamps `line_gap` to `>= 0.0f`.

Example (`font_metrics.inc`):

```cpp
#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(const Font& f) {
  return font_metrics(f);
}
```

Computes vertical line metrics for `f` using the host platform's default `kPlatformMetrics` rule via `font_metrics(f)`. Multiply the returned `ascent`, `descent`, and `line_gap` by `font_scale(f, px)` to obtain pixel line metrics.
