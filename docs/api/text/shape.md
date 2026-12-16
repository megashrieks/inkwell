# `text/shape.h`

Horizontal text shaper converting Unicode code points into positioned `Glyph` runs with per-character font fallback, OpenType GSUB/GPOS features, letter spacing, bidi mirroring, and OS native shaping for complex scripts.

`text/shape.h` turns a slice of `ShapeChar` inputs in one `FontStyle` into `16`-byte `Glyph` values indexed against a shared `Array<FaceRef>` face table. It splits input into runs of uniform face, OpenType script, and bidi level; applies OS native shaping to supported Indic, Southeast Asian, and right-to-left scripts (such as Arabic, Hebrew, Syriac, Thaana, and NKo) in bounded runs of up to `8192` characters; and shapes all other runs through the built-in OpenType pipeline (`cmap`, GSUB `'tnum'` and `'liga'`, `hmtx` advances, GPOS `'kern'` or legacy `kern` in visual order, and grapheme-cluster `letter_spacing`). Output glyphs remain in logical order even in right-to-left runs.

Public signatures share `u8`, `u16`, `u32`, `i16`, and `f32` (`base/core.h`), `Slice` and `Array` (`base/array.h`), and `FontCollection`, `FontStyle`, and `FaceRef` (`text/fonts.h`).

```cpp
struct ShapeChar {
  u32 cp;
  u32 src;
};
```

One logical input character passed to `shape`: `u32 cp` is the Unicode scalar value after whitespace processing and text transform, and `u32 src` is the byte offset in the original UTF-8 source string that carets and hit-testing map back to.

Example (`type_ShapeChar.inc`):

```cpp
#include "text/shape.h"

using namespace iw;
using namespace iw::text;

auto example(const ShapeParams& p, Slice<const ShapeChar> chars, Array<FaceRef>* faces, Array<Glyph>* out) {
  return shape(p, chars, 1, faces, out);
}
```

Calls `shape(p, chars, 1, faces, out)` to shape `chars` under `ShapeParams p`, starting `Glyph::ch` cluster indices at `char_base = 1`, populating `faces` with the primary and any fallback `FaceRef` entries, and appending shaped `Glyph` values to `out`.

```cpp
enum GlyphFlags : u8 {
  GlyphInvisible = 1, GlyphSpace = 2, GlyphTab = 4, GlyphNewline = 8, GlyphWideOffset = 16
};
```

Unscoped `u8` bitmask enum stored in `Glyph::flags`: `GlyphInvisible = 1` (drawn as nothing: controls, newlines, tabs, default ignorables), `GlyphSpace = 2` (`U+0020` or `U+00A0` justification opportunity), `GlyphTab = 4` (`U+0009`, advance assigned later by tab-stop layout), `GlyphNewline = 8` (hard line break character), and `GlyphWideOffset = 16` (`dx`/`dy` scaled in `1/4` px units instead of `1/64` px).

Example (`type_GlyphFlags.inc`):

```cpp
#include "text/shape.h"

using namespace iw;
using namespace iw::text;

constexpr auto example = GlyphFlags::GlyphInvisible;
```

Binds compile-time constant `example` to `GlyphFlags::GlyphInvisible` (`1`), the bit flag tested during rendering and measurement to skip drawing control characters, tabs, newlines, and default-ignorable code points while keeping their `Glyph::ch` cluster entries intact.

```cpp
struct Glyph {
  u16 id = 0;
  u8 face = 0;
  u8 flags = 0;
  f32 advance = 0;
  i16 dx = 0, dy = 0;
  u32 ch = 0;
  f32 offset_unit() const;
  f32 offset_x() const;
  f32 offset_y() const;
};
```

Compact `16`-byte positioned glyph produced by `shape`: `u16 id` (font glyph ID), `u8 face` (index into the `Array<FaceRef>` face table), `u8 flags` (`GlyphFlags` bitmask), `f32 advance` (pixel advance including kerning and letter spacing), `i16 dx, dy` (pen offsets with y downward, encoded in `1/64` px units or `1/4` px when `GlyphWideOffset` is set), and `u32 ch` (logical index of the first character in this glyph's cluster, offset by `char_base`).

Example (`type_Glyph.inc`):

```cpp
#include "text/shape.h"

using namespace iw;
using namespace iw::text;

decltype(auto) example(const Glyph& self) {
  return self.offset_x();
}
```

Calls `self.offset_x()` on a `Glyph` to decode its signed `16`-bit `dx` offset into horizontal pixels (`dx / 64.0f` normally, or `dx * 0.25f` when `GlyphWideOffset` is set), ready to add to the running pen `x` coordinate.

```cpp
// Glyph member
f32 offset_unit() const;
```

Returns the pixel size of one fixed-point unit in `dx` and `dy`: `0.25f` when `flags & GlyphWideOffset` is set (covering `[-8192, +8191.75]` px for rare large GPOS offsets), or `1.0f / 64` (`0.015625f`, covering `[-512, +511.984375]` px) otherwise.

Example (`Glyph_offset_unit.inc`):

```cpp
#include "text/shape.h"

using namespace iw;
using namespace iw::text;

decltype(auto) example(const Glyph& self) {
  return self.offset_unit();
}
```

Calls `self.offset_unit()` on a `Glyph` to obtain the pixel multiplier (`1.0f / 64` or `0.25f`) applied to `dx` and `dy` based on whether `GlyphWideOffset` is set in `flags`. Useful when inspecting or accumulating quantized pen offsets directly.

```cpp
// Glyph member
f32 offset_x() const;
```

Returns the horizontal glyph placement offset from the pen position in pixels, computed as `(f32)dx * offset_unit()`. Add to the running pen `x` coordinate before rasterizing the glyph without altering the pen advance to the following glyph.

Example: `type_Glyph.inc`, above.

```cpp
// Glyph member
f32 offset_y() const;
```

Returns the vertical glyph placement offset from the baseline pen position in pixels (with positive `y` pointing downward), computed as `(f32)dy * offset_unit()`. Add to the line baseline `y` coordinate when positioning marks, accents, or GPOS vertical adjustments.

Example (`Glyph_offset_y.inc`):

```cpp
#include "text/shape.h"

using namespace iw;
using namespace iw::text;

decltype(auto) example(const Glyph& self) {
  return self.offset_y();
}
```

Calls `self.offset_y()` on a `Glyph` to decode its signed `16`-bit `dy` placement offset into downward-positive vertical pixels, automatically respecting `GlyphWideOffset` scaling (`1/64` px or `1/4` px) for baseline-relative glyph drawing.

```cpp
enum ShapeFeature : u8 {
  FeatureKern = 1, FeatureLiga = 2, FeatureTnum = 4
};
```

Unscoped `u8` bitmask enum controlling optional OpenType features in `ShapeParams::features`: `FeatureKern = 1` (GPOS `'kern'` pair adjustment, or legacy `kern` table fallback), `FeatureLiga = 2` (GSUB `'liga'` standard ligatures; automatically suppressed whenever `letter_spacing != 0` per CSS), and `FeatureTnum = 4` (GSUB `'tnum'` tabular figures).

Example (`type_ShapeFeature.inc`):

```cpp
#include "text/shape.h"

using namespace iw;
using namespace iw::text;

constexpr auto example = ShapeFeature::FeatureKern;
```

Binds compile-time constant `example` to `ShapeFeature::FeatureKern` (`1`), the feature flag enabling GPOS or legacy pair kerning in `ShapeParams::features`. Combine `FeatureKern`, `FeatureLiga`, and `FeatureTnum` with bitwise OR to customize OpenType shaping.

```cpp
struct ShapeParams {
  FontCollection* fonts = nullptr;
  FontStyle style;
  f32 size = 16;
  f32 letter_spacing = 0;
  u8 features = FeatureKern | FeatureLiga;
  u8 uniform_level = 0;
  u32 script = 0;
  const u8* levels = nullptr;
  u8 level_at(u32 i) const;
};
```

Configuration passed to `shape`: `FontCollection* fonts = nullptr` (for primary match and fallback), `FontStyle style`, `f32 size = 16` (em size in pixels), `f32 letter_spacing = 0` (extra pixels added after each non-newline grapheme cluster; nonzero disables `FeatureLiga`), `u8 features = FeatureKern | FeatureLiga`, `u8 uniform_level = 0` (UAX #9 bidi level used when `levels` is null), `u32 script = 0` (preceding OpenType script tag inherited by leading common/inherited characters; `0` defaults to `'latn'`), and `const u8* levels = nullptr` (optional per-character UAX #9 levels).

```cpp
void shape(const ShapeParams& p, Slice<const ShapeChar> chars, u32 char_base, Array<FaceRef>* faces, Array<Glyph>* out);
```

Shapes `chars` under `p` and appends positioned `Glyph` entries in logical order to `out`, assigning `Glyph::ch` starting from `char_base`. If `faces` is empty, resolves `fonts_match(p.fonts, p.style)` as `faces[0]`; otherwise uses caller-supplied `faces[0]` as primary, appending fallback faces up to `255` entries total (with color-glyph preference for `Emoji_Presentation` code points). If `faces[0].font` is null, appends `chars.len` invisible zero-advance glyphs. Odd bidi levels mirror paired punctuation (UAX #9 rule L4) and kern pairs in visual order; supported complex scripts run through the OS native shaper when available (at `16` px then zeroed geometry if `p.size == 0`) with nominal OpenType fallback.

Example: `type_ShapeChar.inc`, above.

```cpp
// ShapeParams member
u8 level_at(u32 i) const;
```

Inline helper returning `levels ? levels[i] : uniform_level`, giving the UAX #9 embedding level for character index `i` without branching on `levels` at every call site. Odd levels indicate right-to-left runs; even levels indicate left-to-right runs.

Example (`ShapeParams_level_at.inc`):

```cpp
#include "text/shape.h"

using namespace iw;
using namespace iw::text;

bool example(const ShapeParams& params, u32 index) { return params.level_at(index) & 1; }
```

Tests `params.level_at(index) & 1` to determine whether character `index` lies in a right-to-left run (odd embedding level), safely handling both per-character `levels` arrays and scalar `uniform_level` when mirroring or ordering runs.
