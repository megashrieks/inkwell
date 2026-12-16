CSS color parsing, utility design scales, default semantic theme tokens, and the static named-theme palette table in `namespace iw::ui`. Public signatures share `u8`, `u16`, `u32`, and `f32` (`base/core.h`); `Str` (`base/str.h`); `Slice` (`base/array.h`); `Color` (`base/math.h`, included via `base/base.h`); and `Easing` (`ui/style.h`, included via `ui/dom.h`).

All lookup functions return views or pointers into static read-only data (zero heap allocation) and expect non-null output pointers on success. Utility palette entries convert from OKLCh to sRGB lazily on first access and cache atomically so startup pays no conversion cost.

## parse_color

Parses a CSS `<color>` string after trimming leading and trailing ASCII whitespace, writing an 8-bit sRGB `Color` to `*out` and returning `true`, or returning `false` on unrecognized syntax (`out` must be non-null). Supports `#rgb`, `#rgba`, `#rrggbb`, `#rrggbbaa`, `"transparent"`, `148` CSS Color 4 named colors, `19` light-scheme CSS system colors, and functional `rgb()`, `rgba()`, `hsl()`, `hsla()`, `oklch()`, and `oklab()` (comma or space syntax, `/` or 4th-argument alpha in `0..1` or `%`, `none` as `0`, and `deg`/`rad`/`grad`/`turn` angles). Out-of-gamut OKLCh and OKLab channels clip per sRGB channel; `currentColor`, `var()`, and `color-mix()` return `false`.

## parse_color.inc

Calls `parse_color("#2563EB", out)` to parse a six-digit hexadecimal color literal into an opaque `Color` (`{37, 99, 235, 255}`), returning `true` when parsing succeeds and leaving `*out` untouched on failure.

## parse_color_oklab

Parses an `oklch()` or `oklab()` CSS color string (ignoring alpha, clamping `l` to `[0, 1]` and `c` to `>= 0`) and writes its unclipped Oklab `(l, a, b)` coordinates to `out[0..2]` only when its linear sRGB conversion falls outside `[-1e-4, 1 + 1e-4]` and `a`, `b` are finite within `1e38`. Returns `false` for in-gamut `oklch()`/`oklab()` colors and for all other color syntaxes, letting gradient interpolators preserve wide-gamut endpoints without storing Oklab coordinates for colors that sRGB already represents.

## parse_color_oklab.inc

Calls `parse_color_oklab("oklch(0.75 0.32 145)", out)` on an out-of-sRGB-gamut saturated green OKLCh literal, which returns `true` and writes the unclipped `(l, a, b)` coordinates into `out[0..2]` for gradient interpolation.

## kRemPx

Base root font size in logical pixels (`16.0f`), equal to `1rem`. Used by `theme_text_size`, `theme_breakpoint`, `theme_container`, `theme_radius`, and the style compiler to convert `rem` lengths into logical pixels.

## kRemPx.inc

Returns `kRemPx` (`16.0f`), the fixed logical-pixel size of `1rem` used when converting `rem`-based scale entries, container widths, and breakpoints into layout pixels across the style engine.

## kMdBreakpointRem

Medium responsive breakpoint in `rem` units (`48.0f`, corresponding to `768px` at `kRemPx = 16`). Matches the `"md"` entry returned in pixels by `theme_breakpoint("md", &px)` and `"--breakpoint-md"` (`"48rem"`).

## kMdBreakpointRem.inc

Returns `kMdBreakpointRem` (`48.0f`), the medium breakpoint in `rem` units (`768px` when multiplied by `kRemPx`), useful when custom layout code aligns responsive thresholds with the `md:` utility prefix.

## kSpacingPx

Base spacing unit in logical pixels (`4.0f`, equal to `0.25rem` / `"--spacing"`). Utility spacing steps (`p-1`, `gap-2`, `w-4`) multiply their numeric step by `kSpacingPx` when no custom `--spacing` token overrides it.

## kSpacingPx.inc

Returns `kSpacingPx` (`4.0f`), the default `0.25rem` spacing grid step in logical pixels used by padding, margin, gap, and sizing utilities when the active theme leaves `--spacing` at its default.

## kDefaultTransitionMs

Default CSS transition duration in milliseconds (`150.0f`), matching the static `"--default-transition-duration"` (`"150ms"`) theme variable. Applied by `transition` utilities whenever a style rule omits an explicit `duration-*` utility class.

## kDefaultTransitionMs.inc

Returns `kDefaultTransitionMs` (`150.0f`), the default `150ms` transition duration in milliseconds used by `transition` utilities and reusable by custom interactive components that want timing consistent with built-in controls.

## kDefaultEase

Default cubic-bezier easing curve `{0.4f, 0.0f, 0.2f, 1.0f}`, matching `"--default-transition-timing-function"` and `"in-out"` in `theme_ease`. Applied automatically by CSS transition utilities whenever no explicit `ease-*` curve overrides it.

## kDefaultEase.inc

Returns `kDefaultEase` (`{0.4f, 0.0f, 0.2f, 1.0f}`), the standard ease-in-out cubic bezier applied by default to CSS property transitions whenever no explicit `ease-*` utility overrides the timing function on an element.

## kEaseLinear

Linear cubic-bezier easing curve `{0.0f, 0.0f, 1.0f, 1.0f}`, matching `"linear"` in `theme_ease`. Advances interpolation at constant velocity from `0` to `1` across the full duration with no acceleration or deceleration.

## kEaseLinear.inc

Returns `kEaseLinear` (`{0.0f, 0.0f, 1.0f, 1.0f}`), the constant-rate linear timing curve used for progress bars, spinners, and custom animations where uniform velocity from start to finish is preferred over easing.

## kEaseCss

Standard CSS `ease` keyword curve `{0.25f, 0.1f, 0.25f, 1.0f}`, used as the default timing function for keyframe animation presets when no explicit `ease-*` utility is set (distinct from `kDefaultEase` used by transitions).

## kEaseCss.inc

Returns `kEaseCss` (`{0.25f, 0.1f, 0.25f, 1.0f}`), the standard CSS `ease` cubic bezier used by built-in keyframe animation presets whenever an animation rule does not specify an explicit timing curve.

## theme_palette

Resolves a case-sensitive utility palette name (`"black"`, `"white"`, or `"<family>-<shade>"` across `26` color families and `11` shades `50`, `100`..`900`, `950`) to an opaque 8-bit sRGB `Color` in `*out` (`out` must be non-null). Converts each family-shade OKLCh definition lazily on first access and caches the packed RGBA atomically with acquire/release ordering for thread-safe reuse; returns `false` for unknown names.

## theme_palette.inc

Calls `theme_palette("red-500", out)` to resolve the `500` step of the `red` utility ramp into an opaque sRGB `Color`, lazily converting and atomically caching its OKLCh definition on first lookup.

## theme_palette_source

Returns the static unclipped CSS color definition for a case-sensitive utility palette name: `"#000"` for `"black"`, `"#fff"` for `"white"`, or the exact `"oklch(...)"` string (such as `"oklch(60% 0.14800 20)"` for `"red-500"`) for any valid family-shade pair. Returns an empty `Str` when `name` is unknown; zero heap allocation.

## theme_palette_source.inc

Calls `theme_palette_source("red-500")` to fetch the static unclipped OKLCh source string `"oklch(60% 0.14800 20)"` before display-gamut clipping, useful for inspecting raw palette definitions or feeding `parse_color_oklab` for wide-gamut gradients.

## theme_text_size

Looks up a case-sensitive `--text-*` scale entry (`"xs"`, `"sm"`, `"base"`, `"lg"`, `"xl"`, `"2xl"`..`"9xl"`, `13` steps from `12px` to `128px`) and writes its font size in logical pixels (`rem * kRemPx`) to `*size_px` and its paired unitless line-height ratio to `*line_height` (both pointers must be non-null). Returns `false` if `name` is not in the table.

## theme_text_size.inc

Calls `theme_text_size("sm", size_px, line_height)` to look up the `"sm"` type step, writing `14.0f` logical pixels (`0.875rem`) to `*size_px` and the paired ratio `1.25f / 0.875f` (about `1.4286`) to `*line_height`.

## theme_font_weight

Looks up a case-sensitive `--font-weight-*` keyword (`"thin"` `100`, `"extralight"` `200`, `"light"` `300`, `"normal"` `400`, `"medium"` `500`, `"semibold"` `600`, `"bold"` `700`, `"extrabold"` `800`, `"black"` `900`) and writes the numeric weight to `*weight` (`weight` must be non-null). Returns `false` for unrecognized names.

## theme_font_weight.inc

Calls `theme_font_weight("semibold", weight)` to resolve the `"semibold"` weight keyword into numeric font weight `600`, returning `true` on an exact case-sensitive match and leaving `*weight` unchanged for unknown keywords.

## theme_tracking

Looks up a case-sensitive `--tracking-*` letter-spacing step (`"tighter"` `-0.05`, `"tight"` `-0.025`, `"normal"` `0`, `"wide"` `0.025`, `"wider"` `0.05`, `"widest"` `0.1`) and writes the value in `em` units to `*em` (`em` must be non-null). Returns `false` if `name` is unknown.

## theme_tracking.inc

Calls `theme_tracking("tight", em)` to resolve the `"tight"` letter-spacing preset, writing `-0.025f` (`-0.025em`) to `*em` and returning `true` when the preset exists in the six-step tracking table.

## theme_leading

Looks up a case-sensitive `--leading-*` line-height keyword (`"tight"` `1.25`, `"snug"` `1.375`, `"normal"` `1.5`, `"relaxed"` `1.625`, `"loose"` `2.0`) and writes the unitless ratio to `*ratio` (`ratio` must be non-null). Returns `false` for unknown names.

## theme_leading.inc

Calls `theme_leading("relaxed", ratio)` to resolve the `"relaxed"` line-height preset, writing the unitless ratio `1.625f` to `*ratio` so custom typography helpers can match the `leading-relaxed` utility class without hardcoding scale numbers.

## theme_breakpoint

Looks up a case-sensitive responsive `--breakpoint-*` step (`"sm"` `640`, `"md"` `768`, `"lg"` `1024`, `"xl"` `1280`, `"2xl"` `1536`) and writes its width in logical pixels (`rem * kRemPx`) to `*px` (`px` must be non-null). Returns `false` for unrecognized names.

## theme_breakpoint.inc

Calls `theme_breakpoint("md", px)` to resolve the `"md"` breakpoint (`48rem`), writing `768.0f` logical pixels to `*px` and returning `true` when `name` matches one of the five responsive steps.

## theme_container

Looks up a case-sensitive `--container-*` width step (`"3xs"` `256px`, `"2xs"` `288px`, `"xs"` `320px`, `"sm"` `384px`, `"md"` `448px`, `"lg"` `512px`, `"xl"` `576px`, `"2xl"` `672px`, `"3xl"` `768px`, `"4xl"` `896px`, `"5xl"` `1024px`, `"6xl"` `1152px`, `"7xl"` `1280px`; `13` steps) and writes the width in logical pixels to `*px` (`px` must be non-null). Returns `false` if `name` is unknown.

## theme_container.inc

Calls `theme_container("lg", px)` to resolve the `"lg"` container width (`32rem`), writing `512.0f` logical pixels to `*px` for aligning custom container queries or max-width panels with `max-w-lg`.

## theme_blur

Looks up a case-sensitive `--blur-*` radius preset (`"xs"` `4`, `"sm"` `8`, `"md"` `12`, `"lg"` `16`, `"xl"` `24`, `"2xl"` `40`, `"3xl"` `64`; `7` steps) and writes its blur radius in logical pixels to `*px` (`px` must be non-null). Returns `false` for unknown names.

## theme_blur.inc

Calls `theme_blur("md", px)` to resolve the `"md"` blur step, writing `12.0f` logical pixels to `*px` and returning `true` when `name` matches one of the seven built-in blur presets.

## theme_ease

Looks up a case-sensitive easing keyword (`"linear"`, `"in"` `{0.4, 0, 1, 1}`, `"out"` `{0, 0, 0.2, 1}`, or `"in-out"` `{0.4, 0, 0.2, 1}`) and writes the cubic-bezier `Easing` to `*out` (`out` must be non-null). Returns `false` for any other name (including `"ease"`; use `kEaseCss` directly for that curve).

## theme_ease.inc

Calls `theme_ease("in-out", out)` to resolve the `"in-out"` easing curve `{0.4f, 0.0f, 0.2f, 1.0f}` into `*out`, returning `true` for the four recognized easing keywords (`linear`, `in`, `out`, `in-out`) and `false` otherwise.

## theme_radius

Looks up a case-sensitive `--radius-*` step (`"xs"`, `"sm"`, `"md"`, `"lg"`, `"xl"`, `"2xl"`, `"3xl"`, `"4xl"`; `8` steps) and writes both its default logical-pixel radius (`2`, `4`, `7`, `9`, `13`, `19`, `27`, `37` px) to `*px` and its multiplier relative to the theme's `--radius` token to `*radius_factor` (`0` for fixed `"xs"`, positive ratios `4/9`, `7/9`, `1`, `13/9`, `19/9`, `3`, `37/9` for `"sm"`..`"4xl"`). Both output pointers must be non-null; returns `false` if unknown.

## theme_radius.inc

Calls `theme_radius("md", px, radius_factor)` to retrieve the `"md"` corner radius preset, writing `7.0f` logical pixels to `*px` and `7.0f / 9.0f` to `*radius_factor` for scaling against custom `--radius` overrides.

## ThemeShadow

Single shadow layer returned by `theme_shadow`, `theme_inset_shadow`, and `theme_drop_shadow`: horizontal and vertical offsets `f32 x, y`, Gaussian blur radius `f32 blur`, spread radius `f32 spread`, default tinted dark `Color color` (`{18, 45, 37, alpha}` on built-in presets), and `bool inset`. When a `shadow-<color>` utility is applied, replaceable layers take the specified color with its alpha scaled by any shadow opacity modifier (defaulting to `1`), ignoring the preset layer's built-in alpha.

## theme_shadow

Looks up a case-sensitive `--shadow-*` preset (`"2xs"`, `"xs"`, `"sm"`, `"md"`, `"lg"`, `"xl"`, `"2xl"`, `""` for bare `shadow` equal to `"sm"`, or `"inner"` for an inset shadow) and sets `*layers` to a pointer into static read-only `ThemeShadow` storage and `*count` to the layer count (`1` for all built-in presets; both pointers must be non-null). Returns `false` for unknown names.

## type_ThemeShadow.inc

Calls `theme_shadow("md", layers, count)` to obtain a static `const ThemeShadow*` array pointer and layer count (`1`) for the medium elevation preset (`y = 5`, `blur = 12`, `spread = -4`, `inset = false`).

## theme_inset_shadow

Looks up a case-sensitive `--inset-shadow-*` preset (`"2xs"`, `"xs"`, or `"sm"`; all with `inset = true`) and sets `*layers` to static read-only `ThemeShadow` data and `*count` to `1` (both pointers must be non-null). Returns `false` for unrecognized names.

## theme_inset_shadow.inc

Calls `theme_inset_shadow("sm", layers, count)` to retrieve the `"sm"` inset shadow layer (`y = 3`, `blur = 6`, `spread = -2`, `inset = true`) from static storage without allocating.

## theme_drop_shadow

Looks up a case-sensitive `--drop-shadow-*` filter preset (`"xs"`, `"sm"`, `"md"`, `"lg"`, `"xl"`, `"2xl"`, or `""` for bare `drop-shadow` equal to `"xs"`; all with `spread = 0`, `inset = false`) and sets `*layers` to static read-only `ThemeShadow` data and `*count` to `1` (both pointers must be non-null). Returns `false` for unknown names.

## theme_drop_shadow.inc

Calls `theme_drop_shadow("md", layers, count)` to retrieve the medium drop-shadow preset (`y = 5`, `blur = 6`, `spread = 0`, `inset = false`) as static read-only layer data for filter rendering.

## theme_variable

Looks up a case-sensitive theme custom-property name (with leading `"--"`) and returns its static CSS text value for `var(...)` resolution: covers `127` built-in scale, font-stack, radius, blur, easing, transition, and semantic `--color-*` mappings (such as `"--spacing"` -> `"0.25rem"` and `"--color-primary"` -> `"var(--primary)"`), plus dynamic `"--color-<palette>"` fallback delegating to `theme_palette_source`. Returns an empty `Str` when unknown.

## theme_variable.inc

Calls `theme_variable("--color-red-500")` to resolve a palette custom-property name into its static CSS text value `"oklch(60% 0.14800 20)"` via the `"--color-"` prefix fallback without heap allocation, or an empty `Str` when unknown.

## ThemeToken

Semantic token entry returned by `ui_tokens()`: `const char* name` (token name without leading `"--"`, e.g. `"background"`, `"primary"`, `"radius"`), `const char* light` (light-mode CSS value on `:root`), and `const char* dark` (dark-mode CSS value on `.dark`, or `nullptr` when `.dark` does not redeclare the token, as with `"radius"`).

## type_ThemeToken.inc

Reads `value.name` from a `const ThemeToken& value` entry to obtain the null-terminated semantic token name without its leading `"--"` prefix (such as `"background"`, `"primary"`, or `"radius"`) for inspection or diagnostics.

## ui_tokens

Returns a static `Slice<const ThemeToken>` of all `38` default Inkwell theme tokens: index `0` is `"radius"` (`"0.5625rem"`, `dark == nullptr`), followed by the `37` semantic color tokens in exact `theme_palette_tokens()` column order (verified by `static_assert`). During cascade resolution, document palette rows (`theme_palette(row)`) supply the active theme's color values whenever an element does not override a token.

## ui_tokens.inc

Calls `ui_tokens()` to obtain the zero-allocation static slice of `38` default semantic tokens (`radius` plus `37` light/dark color pairs) for inspecting defaults or building custom token tooling.

## ThemeGroup

Scoped `u8` enum classifying which color schemes a `ThemeRow` provides: `Both` (`0`, both `light` and `dark` palette rows are valid), `DarkOnly` (`1`, `light == kNoPalette`), and `LightOnly` (`2`, `dark == kNoPalette`). Matches the table's grouping order in `themes()`.

## type_ThemeGroup.inc

Compares `theme.modes() == ThemeGroup::DarkOnly` on a `const ThemeRow& theme` to test whether the theme supplies only a dark palette row (`theme.light == kNoPalette`) before showing a mode toggle.

## kNoPalette

Sentinel palette row index `0xFFFF` stored in `ThemeRow::light` or `ThemeRow::dark` when a named theme does not define that color scheme (for example `DarkOnly` themes set `light = kNoPalette`). Passing `kNoPalette` to `theme_palette(u16)` safely returns an empty `Slice<const u32>`.

## kNoPalette.inc

Tests `theme.light != kNoPalette` on a `const ThemeRow& theme` to check whether the theme includes a light-mode palette row before passing `theme.light` to `theme_palette` or enabling light mode.

## ThemeRow

Static metadata entry for one named theme in `themes()`: lowercase persistent identifier `const char* id` (e.g. `"blue"`, `"graphite-lime"`; persist `id`, never table index), display label `const char* name` (e.g. `"Blue"`, `"Graphite Lime"`), raw `u8 group` (cast via `modes()`), and palette row indices `u16 light, dark` (each either a valid row in `0..239` or `kNoPalette`).

## type_ThemeRow.inc

Reads `value.name` from a `const ThemeRow& value` entry to display the human-readable theme label (such as `"Blue"` or `"Graphite Lime"`) in a settings menu or theme picker.

## ThemeRow::modes

Returns `static_cast<ThemeGroup>(group)`, decoding the plain-data `u8 group` column stored in the static table into a typed `ThemeGroup` (`Both`, `DarkOnly`, or `LightOnly`) indicating which mode rows (`light`, `dark`) are populated.

## ThemeRow_modes.inc

Calls `theme.modes()` on a `const ThemeRow& theme` to decode its `group` byte into a `ThemeGroup` enum value so callers can switch on `Both`, `DarkOnly`, or `LightOnly`.

## themes

Returns a static `Slice<const ThemeRow>` of all `206` built-in named themes in table order: `"inkwell"` first (the default zinc-and-blue theme, palette rows `0` and `1`), followed by `"paper-leaf"` (`"Paper & Leaf"`, palette rows `57` and `58`) and the remaining themes ordered by `ThemeGroup` and primary hue. Zero allocation and zero copy; persist `ThemeRow::id` rather than slice indices because regenerated tables may reorder rows.

## themes.inc

Calls `themes()` to retrieve the static slice of all `206` built-in `ThemeRow` descriptors in display order for populating a theme picker or iterating available presets without allocating memory.

## theme_find

Linearly scans the `206` built-in `ThemeRow` entries (ids at most `19` bytes, case-sensitive lowercase match) and returns a pointer to the matching static `ThemeRow`, or `nullptr` if `id` is unknown (for example `"Blue"` or mode words like `"dark"`). Zero allocation; intended for loading a saved preference or command-line option rather than per-frame polling.

## theme_find.inc

Calls `theme_find("blue")` to look up the built-in `"blue"` theme descriptor (`id = "blue"`, `name = "Blue"`, light row `0`, dark row `1`), returning `nullptr` for unknown or non-lowercase identifiers.

## theme_palette-1

Returns a static `Slice<const u32>` of the `37` packed `0xRRGGBB` colors for palette `row` (indexed by `theme_palette_tokens()`, e.g. column `6` is `"primary"`). Returns an empty slice when `row` is `kNoPalette` or `>= 240` (out of range), so calling `theme_palette(theme.light)` on a `DarkOnly` theme safely yields an empty slice without bounds checks.

## theme_palette2.inc

Calls `theme_palette(theme.dark)` on a `const ThemeRow& theme` to fetch the static `37`-color `0xRRGGBB` palette slice for the theme's dark mode, or an empty slice if `theme.dark == kNoPalette`.

## theme_palette_tokens

Returns the static `Slice<const char* const>` of `37` semantic color token names (`"background"`, `"foreground"`, ..., `"primary-text"`, `"code"`) defining the column layout of every slice returned by `theme_palette(u16)`. Column `i` matches `ui_tokens()[i + 1].name` (after `"radius"` at index `0`).

## theme_palette_tokens.inc

Calls `theme_palette_tokens()` to retrieve the static `37`-element column name list matching `theme_palette(u16)` indices, letting callers map palette entries back to CSS token names without hardcoding offsets.
