#pragma once
// OpenType fonts: table directory (single fonts and collections), metrics (hhea, OS/2, post),
// names, character to glyph mapping (cmap formats 4 and 12), glyph outlines (TrueType quadratic
// splines, simple and composite, and CFF Type 2 charstrings, CID-keyed fonts included) and the
// OpenType layout lookups the shaper applies: GSUB single and ligature substitution, GPOS pair
// adjustment, and the legacy kern table.
// Font files are untrusted input: every read is bounds checked and malformed data yields empty
// or missing glyphs, never out of bounds access.
// Color glyphs: the tables are located here (COLR v0 layers with CPAL palettes, sbix and CBDT/CBLC
// PNG strikes; fonts with only bitmap strikes load too) and drawn by the glyph atlas
// (atlas_color_glyph). Not supported yet: variable font instances (fvar/gvar/HVAR: the default
// instance is used), CFF2, COLR v1 paint graphs (their v0 layers are used), SVG glyphs.
#include "base/base.h"
#include "gfx/path.h"

namespace iw::text {

constexpr u32 ot_tag(char a, char b, char c, char d) {
  return (u32)(u8)a << 24 | (u32)(u8)b << 16 | (u32)(u8)c << 8 | (u32)(u8)d;
}

// A GPOS pair adjustment (font units).
struct PairAdjust {
  i16 x_place1 = 0, y_place1 = 0, x_advance1 = 0;
  i16 x_place2 = 0, y_place2 = 0, x_advance2 = 0;
  bool second_consumed = false;  // the second glyph had a value record: the next pair starts after it
};

// Lookup indices of an OpenType feature for a script (shaping cache entry).
struct FeatureLookups {
  u32 script = 0, feature = 0;
  u8 count = 0;
  u16 lookups[13] = {};
  Array<u64> cover;  // GSUB: glyphs the lookups can apply to (font_lookup_coverage), a bit each
};

// Font::color bits. Layers: COLR v0 records and CPAL palette 0; Foreground: a layer takes the text
// color (palette entry 0xFFFF), so the glyph's pixels depend on it; Sbix, Cbdt: PNG bitmap strikes.
enum FontColor : u8 { ColorLayers = 1, ColorForeground = 2, ColorSbix = 4, ColorCbdt = 8 };

// Non-copyable: a loaded font owns its file mapping.
namespace cbdt {
struct Cache;
}
namespace native_shape { struct FaceHandle; }
struct Font {
  FileMap file;  // owned mapping when loaded with font_load
  const u8* data = nullptr;
  u32 size = 0;
  u16 id = 0;    // unique per initialized font (glyph cache keys)
  u16 upem = 0;  // font units per em
  i16 ascender = 0, descender = 0, line_gap = 0;  // hhea, font units, y up (descender is negative)
  u16 num_glyphs = 0, num_hmetrics = 0;
  bool long_loca = false;
  bool cmap_symbol = false;  // Windows symbol cmap: U+0020..U+00FF also tried as U+F020..U+F0FF
  u16 cmap_format = 0;
  u32 cmap_sub = 0, cmap_sub_len = 0;  // chosen cmap subtable (file offset, bytes to the end of cmap)
  u32 hmtx = 0, hmtx_len = 0;
  u32 loca = 0, loca_len = 0;
  u32 glyf = 0, glyf_len = 0;
  u16 ascii[128] = {};  // glyph ids of U+0000..U+007F

  // Style and metrics from OS/2, head and post (defaults when a table is missing), font units.
  u16 weight = 400;  // usWeightClass
  u16 width = 5;  // usWidthClass: 5 normal, below condensed, above expanded
  bool italic = false;  // fsSelection italic or oblique, or head macStyle italic
  bool use_typo_metrics = false;  // fsSelection USE_TYPO_METRICS
  bool fixed_pitch = false;  // post isFixedPitch
#if IW_OS_MACOS || defined(IW_TEST_MAC_ASCENT)
  bool mac_ascent_adjustment = false;
#endif
  i16 typo_ascender = 0, typo_descender = 0, typo_line_gap = 0;
  u16 win_ascent = 0, win_descent = 0;
  i16 x_height = 0, cap_height = 0;  // OS/2 version 2+, else measured on the 'x' and 'H' outlines
  i16 underline_position = 0, underline_thickness = 0;  // post: top of the underline, y up
  i16 strikeout_position = 0, strikeout_size = 0;  // OS/2: top of the strikeout, y up
  // OS/2: the recommended em size of subscripts and superscripts and their baseline offsets
  // (subscripts below the baseline, superscripts above it; positive in the normal direction).
  i16 subscript_size = 0, subscript_offset = 0;
  i16 superscript_size = 0, superscript_offset = 0;
  i16 italic_angle = 0;  // post, degrees (counterclockwise from vertical: negative leans right)

  // Tables read on demand (file offset and length, 0 when absent).
  u32 name = 0, name_len = 0;
  u32 gsub = 0, gsub_len = 0;
  u32 gpos = 0, gpos_len = 0;
  u32 kern = 0, kern_len = 0;

  // CFF outlines (glyf absent): INDEX offsets into the file.
  bool cff = false;
  u32 cff_off = 0, cff_len = 0;  // the CFF table
  u32 cff_charstrings = 0;  // INDEX offsets relative to the CFF table
  u32 cff_gsubrs = 0;
  u32 cff_subrs = 0;      // local subroutines of a name-keyed font (0: none)
  u32 cff_fdarray = 0;    // CID-keyed: Font DICT INDEX (0: not CID-keyed)
  u32 cff_fdselect = 0;   // CID-keyed: FDSelect

  // Color glyph tables (file offset and length, 0 when absent) and what they hold (FontColor bits).
  u32 colr = 0, colr_len = 0, cpal = 0, cpal_len = 0;
  u32 sbix = 0, sbix_len = 0;
  u32 cbdt = 0, cbdt_len = 0, cblc = 0, cblc_len = 0;
  u8 color = 0;

  // Shaping caches, filled on first use by the shaper (text/shape.cpp).
  mutable FeatureLookups lookup_cache[8];
  mutable u8 lookup_cache_len = 0;
private:
  u32 collection_index = 0;
  mutable Array<u64> cbdt_valid;
  mutable u32 cbdt_strikes = 0;
  mutable bool cbdt_ready = false;
  friend struct cbdt::Cache;
  friend struct native_shape::FaceHandle;
  friend bool font_init(Font*, const u8*, usize, u32, String*);
public:
  mutable HashMap<u32, PairAdjust> pair_cache;  // (left << 16 | right) -> kerning of the pair
  mutable Array<u64> kern_slots;  // direct-mapped pairs that only change the first advance

  Font() = default;
  Font(const Font&) = delete;
  Font& operator=(const Font&) = delete;
};

// index selects the font inside a collection (.ttc). err (optional) receives the reason on failure.
bool font_load(Font* f, Str path, u32 index = 0, String* err = nullptr);
// The data must outlive the font.
bool font_init(Font* f, const u8* data, usize size, u32 index = 0, String* err = nullptr);
void font_unload(Font* f);
// Number of fonts in a font file: the collection size for a .ttc, 1 for a single font, 0 when the
// data is not a font.
u32 font_count(const u8* data, usize size);

// Glyph id for a code point, 0 (.notdef) when the font has none.
u16 font_glyph(const Font& f, u32 codepoint);
// Horizontal advance in font units.
i32 font_advance(const Font& f, u16 glyph);
// Replaces out with the glyph outline in font units (y up). Composite glyphs are flattened into
// one path; CFF outlines are cubic. A valid inkless glyph succeeds with an empty path.
// A missing glyph or malformed outline returns false with an empty path.
// No allocation once out has grown to the largest glyph (temporaries live in the scratch arena).
bool font_outline(const Font& f, u16 glyph, gfx::Path* out);

inline f32 font_scale(const Font& f, f32 px) { return px / (f32)f.upem; }

// A name table string as UTF-8 (1 family, 2 subfamily, 4 full name, 16 and 17 typographic family
// and subfamily), Windows English preferred. Replaces out; false when absent.
bool font_name(const Font& f, u16 name_id, String* out);
// The typographic family (name 16), else the family (name 1).
bool font_family_name(const Font& f, String* out);

// Line metrics in font units as browsers read them on each platform (Chromium: DirectWrite on
// Windows, CoreText on macOS, FreeType on Linux). Ascent and descent are distances from the
// baseline (both positive for normal fonts).
//   Windows: USE_TYPO_METRICS ? OS/2 typo : OS/2 win ascent/descent, with the hhea line spacing
//            surplus as the line gap (what DirectWrite reports).
//   macOS:   hhea.
//   Linux:   USE_TYPO_METRICS ? OS/2 typo : hhea (Skia's FreeType port).
struct FontMetrics {
  f32 ascent = 0, descent = 0, line_gap = 0;
};
enum class MetricsRule : u8 { Windows, Mac, Linux };
#if IW_OS_WINDOWS
constexpr MetricsRule kPlatformMetrics = MetricsRule::Windows;
#elif IW_OS_MACOS
constexpr MetricsRule kPlatformMetrics = MetricsRule::Mac;
#else
constexpr MetricsRule kPlatformMetrics = MetricsRule::Linux;
#endif
FontMetrics font_metrics(const Font& f, MetricsRule rule = kPlatformMetrics);

// OpenType layout. Lookup indices of a feature in a script's default language system (the script
// falls back to 'DFLT', then 'latn'), sorted and unique. Returns the count, at most max.
u32 font_feature_lookups(const Font& f, bool gpos, u32 script, u32 feature, u16* out, u32 max);
// GSUB lookup `lookup` at glyphs[0] (n >= 1 glyphs available): single substitution (type 1)
// replaces one glyph, ligature substitution (type 4) the longest matching component sequence.
// Extension lookups (type 7) are followed. Returns the glyphs consumed (0: no match) and the
// replacement in *out.
u32 font_substitute(const Font& f, u16 lookup, const u16* glyphs, u32 n, u16* out);
// Sets the bits (one per glyph id, num_glyphs bits) of the glyphs that can start a match of a GSUB
// lookup that font_substitute applies (the coverage of its single and ligature subtables).
void font_lookup_coverage(const Font& f, u16 lookup, u64* bits);
// GPOS pair adjustment (type 2, through extension lookups type 9) of two adjacent glyphs, font
// units. Returns false when the lookup does not apply to the pair.
bool font_pair_adjust(const Font& f, u16 lookup, u16 left, u16 right, PairAdjust* out);
// Kerning of the legacy kern table (horizontal format 0 subtables, Windows and Apple headers),
// font units. 0 when absent.
i32 font_kern_pair(const Font& f, u16 left, u16 right);

}  // namespace iw::text
