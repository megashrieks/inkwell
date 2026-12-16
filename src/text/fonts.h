#pragma once
// System fonts: discovery of the families the UI uses, CSS font matching, synthetic bold and
// oblique, and the per code point fallback chain. Lazy: nothing is opened until a family is first
// matched, font files are memory mapped (pages load on first touch), and the system collection is
// created on first use. Single threaded (the UI thread).
//
// Generic families, as the compiler's default stacks resolve in Chromium on each platform:
//   Windows  sans  Segoe UI (300 segoeuil, 350 segoeuisl, 400 segoeui, 600 seguisb, 700 segoeuib,
//                  900 seguibl, each with its italic)
//            serif Georgia          mono Consolas
//            Known file names in %WINDIR%\Fonts: no directory scan, no file opened before use.
//   macOS    sans  the system font (SFNS.ttf, its default instance) when it loads, else Helvetica
//                  Neue, Helvetica, Arial
//            serif Georgia, Times   mono Menlo, Courier New
//            Known paths under /System/Library/Fonts; collections contribute their faces of the
//            family (normal width only).
//   Linux    sans  DejaVu Sans, Noto Sans, Liberation Sans
//            serif DejaVu Serif, Noto Serif, Liberation Serif
//            mono  DejaVu Sans Mono, Liberation Mono, Noto Sans Mono
//            No fontconfig library: the directories of /etc/fonts/fonts.conf (its <dir> elements,
//            xdg and ~ prefixes expanded) and the standard ones (/usr/share/fonts,
//            /usr/local/share/fonts, ~/.local/share/fonts, ~/.fonts) are scanned once for font
//            files; a family's candidates are picked by file name prefix and confirmed by the
//            family name (ASCII case, spaces and hyphens ignored). Normal width is preferred,
//            but e.g. a condensed-only symbol family is usable. Among otherwise tied discovered
//            non-normal widths the lower numeric class wins, independent of directory order.
//            Explicitly added fonts keep style and weight matching regardless of width.
// Fallback for code points the family lacks: the sans family, then per platform
//   Windows  Segoe UI Symbol, Segoe UI Emoji (COLR color layers), Segoe UI Historic, Microsoft
//            YaHei, Yu Gothic, Malgun Gothic, Nirmala UI, Leelawadee UI, Ebrima, Gadugi, Arial,
//            Cambria Math, SimSun-ExtB
//   macOS    Apple Symbols, Arial Unicode MS, PingFang, Hiragino Sans, Apple SD Gothic Neo,
//            STHeiti, Geneva, Menlo, Apple Color Emoji (sbix bitmaps)
//   Linux    DejaVu Sans, Noto Sans, Noto Sans Symbols and Symbols 2, Noto Sans CJK (CFF), Droid
//            Sans Fallback, WenQuanYi Zen Hei, FreeSans, Symbola, Noto Color Emoji (CBDT bitmaps)
// Linux first tries a covering discovered face of the requested generic family. Otherwise
// the first fallback family with a glyph for the code point wins. Linux caches the covering
// face per code point and requested style; other platforms cache the family per code point. For an
// Emoji_Presentation code point (U+1F44D, U+1F525) the first face with color glyphs (Font::color)
// covering it wins over earlier outline-only ones; bitmap-only color fonts load like others. Linux
// also has an opt-in bitmap candidate enumeration by cmap coverage (bitmap_discovery). Only a
// Devanagari or Thai fallback request adds the script-specific system families on macOS and Linux.
//
// Matching follows CSS Fonts 4 (font-style first, then the font-weight search order) and
// Chromium's synthesis: bold when the requested weight exceeds the face's by more than 200,
// oblique (skew 0.25) for italic without an italic face. Advances are unchanged by synthesis,
// as in Chromium. Variable fonts are used at their default instance.
#include "text/font.h"

namespace iw::text {

enum class Generic : u8 { Sans, Serif, Mono };  // values match ui::FontFamily

enum Synth : u8 { SynthNone = 0, SynthBold = 1, SynthOblique = 2 };

// A font to shape and draw with, the synthesis to draw it with, and its script position: a
// RunPosition (color_run.h) other than Baseline draws the glyphs at the subscript or superscript
// size (TextLayout faces of sub and superscript runs).
struct FaceRef {
  const Font* font = nullptr;
  u8 synth = SynthNone;
  u8 position = 0;
};
inline bool operator==(FaceRef a, FaceRef b) { return a.font == b.font && a.synth == b.synth && a.position == b.position; }
inline bool operator!=(FaceRef a, FaceRef b) { return !(a == b); }

struct FontStyle {
  Generic family = Generic::Sans;
  u16 weight = 400;  // CSS 1..1000
  bool italic = false;
};

struct FontCollection;

// The system fonts, created on first use. Creation opens nothing: each family is discovered
// when it is first matched.
FontCollection* fonts_system();
// A new collection of the system families (what fonts_system holds; benchmarks and tests that
// need fresh discovery). Destroy it with fonts_destroy.
FontCollection* fonts_create_system();
// An empty collection, filled with fonts_add (tests, apps that ship their fonts).
FontCollection* fonts_create();
void fonts_destroy(FontCollection* c);
// Adds a face to a generic family, or (fallback = true) to the fallback chain as a family of its
// own, after the existing ones. Weight and italic come from the font. data (memory fonts, null
// for files) must outlive the collection. Returns false when the font does not load.
bool fonts_add(FontCollection* c, Generic family, bool fallback, Str path, const u8* data = nullptr,
               usize size = 0, u32 index = 0);

// The best face of the style's family, loaded on first use. When the family has no usable face,
// the first loadable fallback face; font is null only when the collection has no font at all.
FaceRef fonts_match(FontCollection* c, FontStyle style);
// The face for code point cp when primary (fonts_match of the same style) has no glyph for it:
// the first fallback family that has one, matched to the style. Returns primary when none does
// (it draws its .notdef).
FaceRef fonts_fallback(FontCollection* c, FontStyle style, FaceRef primary, u32 cp);

// The discovered family name of a generic family ("Segoe UI"); empty before discovery or when
// none was found. Discovers the family.
Str fonts_family_name(FontCollection* c, Generic family);

struct FontStats {
  u32 faces_known = 0;   // faces discovered so far (not necessarily loaded)
  u32 faces_loaded = 0;  // faces opened and parsed
  f64 load_ms = 0;       // time spent opening and parsing faces
  f64 discover_ms = 0;   // time spent discovering families (Linux directory scan included)
  u32 fallback_chars = 0;  // code points resolved through the fallback chain
  u64 mapped_bytes = 0;    // font file bytes mapped by the loaded faces (shared with the OS page cache)
};
FontStats fonts_stats(const FontCollection* c);

}  // namespace iw::text
