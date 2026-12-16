#pragma once
// Theme data for the UI library: the utility class default theme (palette, spacing, type scale,
// radii, shadows, blur, easings, animations, breakpoints, container sizes), the native tag reset,
// the inkwell ui reference theme (:root and .dark tokens, the @theme inline mapping,
// the base layer), and CSS colors (parsing and
// the CSS Color 4 OKLCh to sRGB conversion).
//
// Paper and leaf supplies the original utility palette, semantic inks and surfaces, radii,
// shadows, local generic font stacks and body-to-heading line spacing. Other scales and
// presets retain their source form (rem values and calc factors) from the pinned sources:
//   Tailwind CSS v4.3.5 (MIT, Copyright (c) Tailwind Labs, Inc.):
//     packages/tailwindcss/theme.css and preflight.css
//   shadcn/ui commit 28ec0d7ad085fac9a03605318684cc8faa29917b (MIT, Copyright (c) 2023 shadcn):
//     apps/v4/content/docs/installation/manual.mdx (globals.css for the neutral base color),
//     packages/shadcn/src/tailwind.css (custom variants and keyframes)
//   tw-animate-css v1.4.0 (MIT, Copyright (c) 2025 Wombosvideo): src/tw-animate.css
// Palette colors are converted to sRGB the first time they are used (no startup cost).
#include "base/base.h"
#include "ui/dom.h"

namespace iw::ui {

// ---------------------------------------------------------------------------------------------
// Colors

// CSS Color 4 OKLab and OKLCh to 8-bit sRGB. Out of gamut channels are clipped per channel, which is
// what browsers do when they draw these colors on an sRGB display. l is 0..1 (not percent), h is in
// degrees.
Color oklab_to_srgb(f64 l, f64 a, f64 b, f64 alpha = 1);
Color oklch_to_srgb(f64 l, f64 c, f64 h, f64 alpha = 1);

// color-mix(in oklab, a (1 - t), b t) with premultiplied alpha, as CSS Color 5 defines it.
Color mix_oklab(Color a, Color b, f32 t);
// color-mix(in srgb, ...).
Color mix_srgb(Color a, Color b, f32 t);

// Parses a CSS <color>: #rgb #rgba #rrggbb #rrggbbaa, rgb() rgba() hsl() hsla() (legacy comma and
// modern space syntax, percentages, alpha after / or a 4th argument), oklch() oklab(), the named
// colors and transparent. currentColor, var() and color-mix() are the caller's business (they need
// the element). Returns false for anything else.
bool parse_color(Str s, Color* out);
// The exact Oklab (l, a, b) of an oklch() or oklab() color outside the sRGB gamut (parse_color
// clips it): what gradients interpolate, as browsers do with the unclipped color. False for any
// other color.
bool parse_color_oklab(Str s, f32 out[3]);

// ---------------------------------------------------------------------------------------------
// utility class theme

constexpr f32 kRemPx = 16;     // 1rem
constexpr f32 kMdBreakpointRem = 48;
constexpr f32 kSpacingPx = 4;  // --spacing: 0.25rem
constexpr f32 kDefaultTransitionMs = 150;
constexpr Easing kDefaultEase = {0.4f, 0, 0.2f, 1};  // --default-transition-timing-function
constexpr Easing kEaseLinear = {0, 0, 1, 1};
constexpr Easing kEaseCss = {0.25f, 0.1f, 0.25f, 1};  // the CSS `ease` keyword (animation presets's default)

// Palette color by name: "red-500" (any of the 26 families, 50..950), "black", "white".
bool theme_palette(Str name, Color* out);
// The perceptual palette entry before display-gamut clipping, empty when unknown.
Str theme_palette_source(Str name);

// --text-*: font size in px and the line height as a ratio of it.
bool theme_text_size(Str name, f32* size_px, f32* line_height);
// --font-weight-*.
bool theme_font_weight(Str name, u16* weight);
// --tracking-*, in em.
bool theme_tracking(Str name, f32* em);
// --leading-*, as a ratio of the font size.
bool theme_leading(Str name, f32* ratio);
// --breakpoint-*, in px (sm 640 ... 2xl 1536).
bool theme_breakpoint(Str name, f32* px);
// --container-*, in px (3xs 256 ... 7xl 1280).
bool theme_container(Str name, f32* px);
// --blur-*, in px.
bool theme_blur(Str name, f32* px);
// --ease-* (in, out, in-out) and linear.
bool theme_ease(Str name, Easing* out);
// --radius-*: the component's @theme inline maps sm..4xl to calc(var(--radius) * factor) (factor > 0);
// xs keeps the compiler's fixed value (factor 0, px set).
bool theme_radius(Str name, f32* px, f32* radius_factor);

// A theme shadow layer. Colors are fixed (rgb(0 0 0 / a)); utilities substitute their color
// modifier (shadow-red-500/20) for every layer, keeping the layer alpha unless the modifier has one.
struct ThemeShadow {
  f32 x, y, blur, spread;
  Color color;
  bool inset;
};
// --shadow-* (2xs..2xl), --inset-shadow-* (2xs..sm), --drop-shadow-* (xs..2xl). count <= 3.
bool theme_shadow(Str name, const ThemeShadow** layers, u32* count);
bool theme_inset_shadow(Str name, const ThemeShadow** layers, u32* count);
bool theme_drop_shadow(Str name, const ThemeShadow** layers, u32* count);

// A theme variable by name ("--spacing", "--color-red-500", "--text-sm", "--radius-md",
// "--breakpoint-lg"...) as CSS text, for var() references in arbitrary values. Empty when unknown.
Str theme_variable(Str name);

// ---------------------------------------------------------------------------------------------
// Default semantic theme

// A token declared on :root and .dark ("background" is --background), with Inkwell's values: dark is
// null when .dark does not redeclare it (radius). The 37 colors are palette rows 0 and 1, and the
// cascade reads a color an element does not declare from its document's rows (Document::palette,
// which Theme::set_row picks): under Paper & Leaf light, bg-primary paints #176557, not this table's
// #2563EB. Use "selection:bg-selection selection:text-selection-foreground" to
// inherit the theme's selection colors in a region; a child's "selection:bg-primary/30"
// overrides only its selection background. Text in the primary hue, such as a link, takes
// primary-text ("text-primary-text underline"): it reaches 4.5:1 on background, card, popover and
// sidebar in every theme, where primary is a fill (Inkwell dark: #2563EB on #09090B is 3.85:1, its
// primary-text #60A5FA is 7.83:1). Code panels take code ("bg-code"), the surface every syntax
// ink reaches 4.5:1 on.
struct ThemeToken {
  const char* name;
  const char* light;
  const char* dark;
};
Slice<const ThemeToken> ui_tokens();

// Named themes: 206 themes over 240 palette rows, generated data in src/ui/themes_data.inc. A
// palette row is one mode of a theme: 37 colors (0xRRGGBB), one per theme_palette_tokens() column
// (radius is not themed). A theme has a light row, a dark row or both; Inkwell, the library
// default, is rows 0 and 1 (and Paper & Leaf is preserved as "paper-leaf", rows 57 and 58). Save
// the id, never an index: a regenerated table can move a theme, while "blue" and "paper-leaf" stay
// stable. The functions below read static data: no allocation, no copy.
//   const ThemeRow* blue = theme_find("blue");   // rows 0 and 1
//   u32 primary = theme_palette(blue->light)[6];  // 0x2563EB, the "primary" column
//   theme_find("dark");                           // null: no id is a mode word
enum class ThemeGroup : u8 { Both, DarkOnly, LightOnly };  // the table's group column: 0, 1, 2
inline constexpr u16 kNoPalette = 0xFFFF;                  // the row of a mode the theme lacks
struct ThemeRow {
  const char* id;    // "graphite-lime": settings files and --theme
  const char* name;  // "Graphite Lime": what a picker shows
  u8 group;          // a ThemeGroup, as a number so the generated table stays plain data
  u16 light, dark;   // palette rows or kNoPalette: Graphite Lime is kNoPalette and 114
  ThemeGroup modes() const { return (ThemeGroup)group; }
};
// The 206 themes in table order: Inkwell, Paper & Leaf, then by group and by the primary's hue.
Slice<const ThemeRow> themes();
// The theme with this id, or null for an unknown one ("bleu", or "Blue": ids are lowercase). A
// scan of 206 ids of at most 19 bytes, without allocating: for loading a choice, not per frame.
const ThemeRow* theme_find(Str id);
// The 37 colors of a palette row. Empty for kNoPalette and for rows past the table (240 rows), so
// theme_palette(themes()[80].light) is empty: Graphite Lime has no light row.
Slice<const u32> theme_palette(u16 row);
// The token of each palette column: "background", "foreground" ... "primary-text", "code".
Slice<const char* const> theme_palette_tokens();

namespace detail {
// A palette color as static CSS text: theme_palette_text(0, 6) is "#2563EB", Inkwell light's primary.
// Empty for kNoPalette, rows past the table and columns past 36. The cascade's token defaults; the
// texts are read-only data (240 rows of 37 texts of 8 bytes: 71,040 bytes), never allocated.
Str theme_palette_text(u16 row, u32 column);
}  // namespace detail

// The base layer: `* { @apply border-border outline-ring/50 }` and
// `body { @apply bg-background text-foreground }` (body is the document root here).
constexpr Str kBaseClassesAll = "border-border outline-ring/50";
constexpr Str kBaseClassesBody = "bg-background text-foreground";

// Native tag reset, below the theme and author classes. An empty result uses the
// inherited type and ordinary box defaults. For example, el(Tag::Pre, "", "a    b\nc")
// preserves both lines without wrapping; use "whitespace-pre-wrap" to allow wrapping.
Str tag_default_classes(Tag tag);

}  // namespace iw::ui
