#pragma once
// Shaping v0: characters to positioned glyphs for horizontal text, one style per call. Per
// character font selection (the style's face, else the fallback chain), script and bidi level runs,
// cmap, GSUB ('liga' by default, 'tnum' on request), advances, GPOS 'kern' pair adjustment (the
// legacy kern table when the font has no GPOS kerning), letter spacing after each grapheme cluster
// (which also turns optional ligatures off, as in CSS), mirrored glyphs in right to left runs. On
// the nominal path, default ignorable characters (ZWJ, variation selectors, soft hyphen...) and
// controls get invisible zero width glyphs. Native runs pass join controls to the shaper.
//
// Supported Indic, Southeast Asian and right to left scripts (Arabic, Hebrew, Syriac, Thaana,
// NKo) use the native shaper on a matching face when available, in runs of one bidi level.
// Script_Extensions keeps compatible marks with the base. Cluster indices remain logical even
// when the shaper reorders marks; multiple glyphs can share an index. Runs carry their face and
// script; glyphs stay in logical order (text layout draws right to left runs from their last
// glyph). Other scripts retain the nominal path. Not yet applied on that path: GSUB
// ccmp/locl/calt/clig, GPOS mark/mkmk/cursive attachment, vertical text.
#include "text/fonts.h"
#include "text/unicode.h"

namespace iw::text {

// A character to shape: the code point after white-space processing and text-transform, and the
// byte offset of the source code point it came from (carets and selections use source offsets).
struct ShapeChar {
  u32 cp;
  u32 src;
};

enum GlyphFlags : u8 {
  GlyphInvisible = 1,  // drawn as nothing (controls, default ignorables)
  GlyphSpace = 2,      // U+0020, U+00A0 and other spaces: justification opportunity
  GlyphTab = 4,        // U+0009: its advance is set by line layout (tab stops)
  GlyphNewline = 8,    // a hard line break character
  GlyphWideOffset = 16,  // dx and dy count 1/4 px: an offset beyond 1/64 px's +-512 px (rare GPOS)
};

struct Glyph {
  u16 id = 0;
  u8 face = 0;    // index into the shaped text's face table
  u8 flags = 0;   // GlyphFlags
  f32 advance = 0;  // px: advance, kerning and letter spacing
  i16 dx = 0, dy = 0;  // 1/64 px (like FreeType's 26.6; GlyphWideOffset: 1/4 px): offset from the
                       // pen position (y down)
  u32 ch = 0;     // index of the first character of the glyph's cluster
  f32 offset_unit() const { return (flags & GlyphWideOffset) ? 0.25f : 1.0f / 64; }
  f32 offset_x() const { return (f32)dx * offset_unit(); }
  f32 offset_y() const { return (f32)dy * offset_unit(); }
};
static_assert(sizeof(Glyph) == 16);
// Adds (x, y) px to a glyph's offset. Offsets past +-512 px switch the glyph to 1/4 px units.
inline void glyph_offset_add(Glyph& g, f32 x, f32 y) {
  if (x == 0 && y == 0) return;
  f32 per_px = 1 / g.offset_unit();
  f32 nx = (f32)g.dx + roundf(x * per_px), ny = (f32)g.dy + roundf(y * per_px);
  if (!(g.flags & GlyphWideOffset) && (fabsf(nx) > 32767 || fabsf(ny) > 32767)) {
    g.flags |= GlyphWideOffset;
    nx = roundf(nx * (1.0f / 16)), ny = roundf(ny * (1.0f / 16));
  }
  auto clamp16 = [](f32 v) { return (i16)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); };
  g.dx = clamp16(nx);
  g.dy = clamp16(ny);
}

enum ShapeFeature : u8 {
  FeatureKern = 1,
  FeatureLiga = 2,
  FeatureTnum = 4,
};

struct ShapeParams {
  FontCollection* fonts = nullptr;
  FontStyle style;
  f32 size = 16;           // px
  f32 letter_spacing = 0;  // px after each grapheme cluster
  u8 features = FeatureKern | FeatureLiga;
  u8 uniform_level = 0;  // exact level when levels is null (e.g. Latin in an RTL paragraph: 2)
  // The script of the text before chars (an OpenType script tag, see shape_char_script; 0: chars
  // start the text). Runs break where the face or the script changes; characters of no particular
  // script and compatible marks take the preceding script (this one at the start; Latin at the
  // start of the text), so a character's run depends on the text before it only, never after it.
  u32 script = 0;
  // UAX #9 level of each character of chars (null: use uniform_level). Runs also break where the level
  // changes; right to left runs (odd levels) draw the Bidi_Mirroring_Glyph of mirrored characters
  // and kern their glyph pairs in visual order. Glyphs stay in logical order.
  const u8* levels = nullptr;
  u8 level_at(u32 i) const { return levels ? levels[i] : uniform_level; }
};

// Appends the glyphs of chars (in logical order) to out. faces is the face table glyphs index
// into: faces[0] is the style's face (added when the table is empty), fallback faces are added
// as they are needed (at most 255). Glyph::ch indices count from char_base.
void shape(const ShapeParams& p, Slice<const ShapeChar> chars, u32 char_base, Array<FaceRef>* faces, Array<Glyph>* out);

// True for code points drawn as nothing with zero advance (controls and default ignorables).
bool shape_invisible(u32 cp);
// The script tag shaping uses for a code point's own script (e.g. 'latn', 'deva', 'beng' or
// 'thai'), 'DFLT' for other letters; 0 for common characters that inherit ShapeParams::script.
u32 shape_char_script(u32 cp);

}  // namespace iw::text
