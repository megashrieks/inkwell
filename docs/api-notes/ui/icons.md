Built-in vector icon identifiers, name lookups, and window caption glyph IDs in `namespace iw::ui` and `namespace iw::ui::icons`. Public signatures share `u32` and `f32` (`base/core.h`) and `Str` (`base/str.h`).

Icons are stored as compact static path data in a `24 x 24` viewBox (`kIconGrid`) with `1.75`-unit default strokes and rasterized on demand into the shared glyph atlas so text and icons render in one texture batch. Name lookup tables (`icon_find`, `icon_name`) initialize lazily on first use on the UI thread and return static read-only `Str` views with zero per-call allocation.

## IconId

Type alias for `u32` identifying an icon stored on `Element::icon` (`ui/dom.h`) and passed to `icon(...)` (`ui/tree.h`). `icons::None` (`0`) means no icon; canonical built-in icons occupy contiguous IDs `1..kIconCount`, and Windows caption glyphs occupy `0x3F00..0x3F07` (`icon_is_caption`).

## type_IconId.inc

Accepts an `IconId id` parameter and passes it to `icon_name(id)` to retrieve its canonical kebab-case string identifier (or an empty `Str` when `id` is `icons::None`, out of range, or a caption glyph ID).

## kIconCount

`constexpr u32` equal to `icons::Count_ - 1`, giving the number of canonical built-in icons in `namespace iw::ui::icons`. Valid canonical `IconId` values run contiguously from `1` through `kIconCount` inclusive (`0` is `icons::None`), excluding caption glyphs (`>= 0x3F00`).

## kIconCount.inc

Returns the compile-time constant `kIconCount` so callers can iterate over all canonical built-in icons (`1..kIconCount`) or size lookup tables cleanly without hardcoding a numeric total that changes when icons are added.

## kIconGrid

`constexpr f32` equal to `24`, the square viewBox dimension (`24 x 24` design units) shared by all built-in icons (drawn with `1.75`-unit default strokes and an `18%` interior duotone tint on primary silhouettes).

## kIconGrid.inc

Returns the `24.f` design-grid constant `kIconGrid`, useful when scaling icon stroke widths, aligning vector strokes to pixel boundaries, or converting custom icon metrics between viewBox units and device pixels.

## icon_find

Looks up an icon by exact case-sensitive `Str` name in kebab-case (`"chevron-down"`) or PascalCase (`"ChevronDown"`), covering both canonical icons and compatibility aliases (`"loader-2"`, `"Loader2"`). Builds the static `HashMap` once on first call (UI thread only) and returns `icons::None` (`0`) for unknown names or caption glyph names.

## icon_find.inc

Queries the lazy name table via `icon_find("notes")`, returning `icons::None` (`0`) when no canonical icon or alias matches `"notes"`. Always compare against `icons::None` before rendering dynamic icon names from configuration or user data.

## icon_name

Returns the canonical kebab-case `Str` name (such as `"chevron-down"`) for `id` in `1..kIconCount`, pointing directly into static read-only storage. Returns an empty `Str` for `icons::None` (`0`), unknown IDs, and caption glyph IDs (`>= 0x3F00`). Alias constants share their target's `IconId` and return the canonical kebab-case name.

## icon_is_caption

Inline predicate returning `true` when `id` is one of the 8 Windows caption button glyph IDs (`icons::CaptionMinimize <= id && id < icons::CaptionEnd_`, i.e., `0x3F00..0x3F07`), and `false` for `icons::None`, canonical icons (`1..kIconCount`), and unknown IDs.

## icon_is_caption.inc

Calls `icon_is_caption(id)` to branch between regular `24 x 24` viewBox icons and Windows title-bar caption button glyphs (which render filled from system icon fonts or vector stand-ins without stroke-width styling).

## None

Canonical `IconId` enum constants in `namespace iw::ui::icons`: `icons::None` (`0`) represents the absence of an icon, followed by every built-in icon in alphabetical PascalCase order (`1..kIconCount`) from `icons::Activity` through `icons::ZoomOut`.

## icon_IDs.inc

Looks up the canonical kebab-case name of `icons::ChevronDown` via `icon_name(icons::ChevronDown)`, returning `"chevron-down"` from static read-only storage without heap allocation for serialization, debugging, or icon-picker search labels.

## Verified

Compatibility alias `constexpr IconId` constants in `namespace iw::ui::icons` mapping historical or alternate PascalCase names (such as `Verified = BadgeCheck`, `Loader2 = LoaderCircle`, `Home = House`, `AlertCircle = CircleExclamationPoint`, `Edit = SquarePen`, and `Trash2 = Trash`) directly to their canonical `IconId` values with identical runtime IDs and `icon_name` results.

## icon_Aliases.inc

Passes the compatibility alias `icons::Verified` (`BadgeCheck`) to `icon_name`, returning the canonical kebab-case string `"badge-check"` because aliases evaluate to the exact same `IconId` integer as their target.

## CaptionMinimize

Windows title-bar caption button glyph IDs in `namespace iw::ui::icons` starting at `0x3F00`: `CaptionMinimize`, `CaptionMaximize`, `CaptionRestore`, and `CaptionClose` (Windows 11 style), plus `Caption10Minimize`, `Caption10Maximize`, `Caption10Restore`, and `Caption10Close` (Windows 10 style). On Windows they read glyphs from the system icon fonts on first use and fall back to matching vector paths where unavailable; stroke width and `IconPaint` do not apply.

## icon_Caption.inc

Stores `icons::CaptionClose` in a compile-time `constexpr IconId close_button`, ready to pass to `icon("size-[10px]", close_button)` inside custom window title bars (`ui/components/titlebar.h`) to render the native Windows 11 close glyph.
