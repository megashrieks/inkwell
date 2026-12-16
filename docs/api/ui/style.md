# `ui/style.h`

Computed CSS style structures, enums, and length helpers produced by the class compiler and cascade and consumed by layout, paint, and events in `namespace iw::ui`. Public signatures share `u8`, `u16`, `u32`, `i16`, `i32`, and `f32` (`base/core.h`); `Color` and `rgb` (`base/math.h`, via `base/base.h`); and `Direction` (`text/direction.h`, re-exported into `iw::ui`).

All lengths are resolved to logical pixels (CSS px; window DPI scaling applies at paint time), colors are sRGB with `currentColor` and theme variables already substituted, and finished `Style` objects are immutable and interned so pointer equality tests style identity (except during active animations, when an element holds an animated copy updated in place).

```cpp
enum Side : u8 {
  SideTop, SideRight, SideBottom, SideLeft
};
```

Unscoped `u8` enum indexing four-sided box arrays (`inset`, `margin`, `padding`, `border`, `border_color`, `ScrollbarStyle::padding`, `ScrollbarStyle::margin`) in CSS clockwise order: `SideTop` (`0`), `SideRight` (`1`), `SideBottom` (`2`), and `SideLeft` (`3`). Also used as bit indices (`1 << Side`) in `Style::scroll_fade`.

Example (`type_Side.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = Side::SideTop;
```

Defines `constexpr auto example = Side::SideTop` (`0`), the top-edge index used to address four-element `Side`-ordered arrays such as `LayoutStyle::margin`, `LayoutStyle::padding`, `LayoutStyle::inset`, `LayoutStyle::border`, `Style::border_color`, and `ScrollbarStyle::padding` or `margin`.

```cpp
enum Corner : u8 {
  CornerTopLeft, CornerTopRight, CornerBottomRight, CornerBottomLeft
};
```

Unscoped `u8` enum indexing four-corner arrays such as `Style::radius` in CSS clockwise order starting at top-left: `CornerTopLeft` (`0`), `CornerTopRight` (`1`), `CornerBottomRight` (`2`), and `CornerBottomLeft` (`3`), where each entry holds a logical-pixel corner radius.

Example (`type_Corner.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = Corner::CornerTopLeft;
```

Defines `constexpr auto example = Corner::CornerTopLeft` (`0`), the top-left corner index used when reading or setting per-corner logical-pixel border radii in the four-element `Style::radius` array.

```cpp
enum class LenKind : u8 {
  Auto, Fixed, MinContent, MaxContent, FitContent, None
};
```

Scoped `u8` enum tagging the kind of a `Length`: `Auto` (default keyword), `Fixed` (concrete `px + pct%` value), `MinContent`, `MaxContent`, `FitContent`, and `None` (used for unconstrained `max_width` and `max_height`).

Example (`type_LenKind.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = LenKind::Fixed;
```

Defines `constexpr auto example = LenKind::Fixed`, the `LenKind` enumerator indicating that a `Length` carries concrete `px` and/or `pct` components rather than an intrinsic keyword (`MinContent`, `MaxContent`, `FitContent`), `Auto`, or `None`.

```cpp
struct Length {
  f32 px = 0;
  f32 pct = 0;
  LenKind kind = LenKind::Auto;
  bool zero_pct = false;
  constexpr bool has_pct() const;
};
```

`12`-byte CSS length value combining a `LenKind kind` (`LenKind::Auto` default) with `f32 px = 0`, `f32 pct = 0` (`50` means `50%`, allowing `calc()` combinations of `px + pct%`), and `bool zero_pct = false` so an explicit `0%` stays distinct from `0px`. `has_pct()` returns `pct != 0 || zero_pct`. Value representations are zero-padded for deterministic byte comparison.

Example (`type_Length.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(Length l) {
  return resolve(l, 1.f);
}
```

Evaluates `resolve(l, 1.f)` on a `Length l` against a `1.f` logical-pixel reference size, returning the combined pixel and percentage result (`l.px + l.pct * 0.01f`) when `l.pct` is non-zero or `l.px` directly when there is no percentage term.

```cpp
constexpr Length len_auto();
```

`constexpr` factory returning a default-initialized `Length` with `kind = LenKind::Auto`, `px = 0`, `pct = 0`, and `zero_pct = false` for auto-sized box dimensions, margins, insets, and flex basis.

Example (`len_auto.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return len_auto();
}
```

Calls `len_auto()` to construct an `Auto` `Length` value (`kind == LenKind::Auto`, `px == 0`, `pct == 0`, `zero_pct == false`), suitable for resetting explicit pixel or percentage overrides on `LayoutStyle` fields.

```cpp
constexpr Length len_px(f32 v);
```

`constexpr` factory returning `{v, 0, LenKind::Fixed}` for an exact logical-pixel `Length` without a percentage term (`has_pct()` returns `false` even when `v == 0`, keeping `len_px(0)` distinct from `len_pct(0)`).

Example (`len_px.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return len_px(1.f);
}
```

Calls `len_px(1.f)` to construct a fixed `1` logical-pixel `Length` (`kind == LenKind::Fixed`, `px == 1.f`, `pct == 0`, `zero_pct == false`), which `resolve(l, ref)` always returns as `1.f` regardless of `ref`.

```cpp
constexpr Length len_pct(f32 v);
```

`constexpr` factory returning `{0, v, LenKind::Fixed, v == 0}` for a percentage `Length` where `v` is in percent (`50` means `50%`). Sets `zero_pct = true` when `v == 0` so `len_pct(0)` stays distinguishable from `len_px(0)` during layout.

Example (`len_pct.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return len_pct(1.f);
}
```

Calls `len_pct(1.f)` to construct a fixed `1%` `Length` with zero pixel offset and `zero_pct` cleared, which `resolve(l, ref)` scales by one percent of any non-zero reference dimension during layout.

```cpp
constexpr Length len_none();
```

`constexpr` factory returning `{0, 0, LenKind::None}`, representing the CSS `none` keyword used as the unconstrained default for `LayoutStyle::max_width` and `LayoutStyle::max_height` so layout imposes no upper clamp.

Example (`len_none.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return len_none();
}
```

Calls `len_none()` to construct a `LenKind::None` `Length` (`px == 0`, `pct == 0`, `zero_pct == false`), matching the unconstrained default assigned to `LayoutStyle::max_width` and `LayoutStyle::max_height` so layout applies no upper bound.

```cpp
inline bool operator==(Length a, Length b);
```

Inline equality operator comparing two `Length` values field by field across `px`, `pct`, `kind`, and `zero_pct`. Because `zero_pct` participates in the comparison, `len_px(0) == len_pct(0)` evaluates to `false`.

Example (`operator.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(Length a, Length b) {
  return operator==(a, b);
}
```

Invokes `operator==(a, b)` on two `Length` values, returning `true` only when `px`, `pct`, `kind`, and `zero_pct` all match (so `len_px(0)` and `len_pct(0)` compare unequal even though both evaluate to `0`).

```cpp
inline bool operator!=(Length a, Length b);
```

Inline inequality operator returning `!(a == b)` for two `Length` values, detecting any difference in `px`, `pct`, `kind`, or the explicit zero-percentage flag `zero_pct` (`len_px(0) != len_pct(0)` is `true`).

Example (`operator2.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(Length a, Length b) {
  return operator!=(a, b);
}
```

Invokes `operator!=(a, b)` on two `Length` values to detect any mismatch across their numeric `px` or `pct` terms, their `LenKind` tag, or the explicit zero-percentage `zero_pct` flag.

```cpp
inline f32 resolve(Length l, f32 ref);
```

Inline helper evaluating a `Fixed` `Length l` against a definite reference size `ref`: returns `l.px + l.pct * 0.01f * ref` when `l.pct != 0 && ref != 0`, and `l.px` otherwise. Layout handles non-`Fixed` kinds and indefinite reference semantics separately.

Example: `type_Length.inc`, above.

```cpp
enum class Display : u8 {
  Block, Flex, Grid, Inline, InlineBlock, InlineFlex, InlineGrid, Contents, None, Table, InlineTable, TableRowGroup, TableHeaderGroup, TableFooterGroup, TableRow, TableCell, TableCaption, TableColumn, TableColumnGroup
};
```

Scoped `u8` enum for CSS `display`: `Block`, `Flex`, `Grid`, `Inline`, `InlineBlock`, `InlineFlex`, `InlineGrid`, `Contents`, `None`, plus the table family `Table`, `InlineTable`, `TableRowGroup`, `TableHeaderGroup`, `TableFooterGroup`, `TableRow`, `TableCell`, `TableCaption`, `TableColumn`, and `TableColumnGroup` (table-internal boxes behave as blocks outside a table, while column elements supply track widths).

Example (`type_Display.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = Display::Block;
```

Defines `constexpr auto example = Display::Block`, the default `LayoutStyle::display` value establishing a standard block-level container box in normal flow (paired with `LayoutStyle::list_item = true` for CSS `display: list-item`).

```cpp
enum class Position : u8 {
  Static, Relative, Absolute, Fixed, Sticky
};
```

Scoped `u8` enum for CSS `position`: `Static` (normal flow default), `Relative` (in-flow with offset), `Absolute` (out-of-flow against nearest positioned ancestor or root), `Fixed` (out-of-flow against viewport or transformed ancestor), and `Sticky` (clamped within its scrollport).

Example (`type_Position.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = Position::Static;
```

Defines `constexpr auto example = Position::Static`, the default `LayoutStyle::position` value placing an element in normal flow where `LayoutStyle::inset` offsets and `Style::z_index` do not reposition the box.

```cpp
enum class BoxSizing : u8 {
  BorderBox, ContentBox
};
```

Scoped `u8` enum for CSS `box-sizing`: `BorderBox` (default reset on `LayoutStyle`, where `width` and `height` include padding and border) and `ContentBox` (where `width` and `height` measure only the content box).

Example (`type_BoxSizing.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = BoxSizing::BorderBox;
```

Defines `constexpr auto example = BoxSizing::BorderBox`, the default `LayoutStyle::box_sizing` mode in which specified `width` and `height` include padding and border widths rather than measuring only the inner content box.

```cpp
enum class FlexDirection : u8 {
  Row, RowReverse, Column, ColumnReverse
};
```

Scoped `u8` enum for CSS `flex-direction` on flex containers: `Row` (default inline main axis), `RowReverse`, `Column` (block main axis), and `ColumnReverse`. Under right-to-left `TextStyle::direction`, horizontal rows mirror along the inline axis automatically.

Example (`type_FlexDirection.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = FlexDirection::Row;
```

Defines `constexpr auto example = FlexDirection::Row`, the default `LayoutStyle::flex_direction` laying out flex items horizontally along the container's inline axis (left-to-right in `Direction::Ltr`, right-to-left in `Direction::Rtl`).

```cpp
enum class FlexWrap : u8 {
  NoWrap, Wrap, WrapReverse
};
```

Scoped `u8` enum for CSS `flex-wrap` on flex containers: `NoWrap` (single-line default), `Wrap` (wraps overflowing items onto additional cross-axis lines), and `WrapReverse` (wraps onto lines stacked in reverse cross-axis order).

Example (`type_FlexWrap.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = FlexWrap::NoWrap;
```

Defines `constexpr auto example = FlexWrap::NoWrap`, the default `LayoutStyle::flex_wrap` keeping all flex items on one main-axis line and allowing them to shrink according to `LayoutStyle::flex_shrink`.

```cpp
enum class Align : u8 {
  Auto, Normal, Start, End, FlexStart, FlexEnd, Center, Baseline, LastBaseline, Stretch,
  SpaceBetween, SpaceAround, SpaceEvenly
};
```

Scoped `u8` enum shared by `justify_content`, `align_items`, `align_self`, `align_content`, `justify_items`, and `justify_self`: `Auto` (meaningful only on `*-self` properties to inherit the container's `*-items`), `Normal`, `Start`, `End`, `FlexStart`, `FlexEnd`, `Center`, `Baseline`, `LastBaseline`, `Stretch`, `SpaceBetween`, `SpaceAround`, and `SpaceEvenly`.

Example (`type_Align.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = Align::Normal;
```

Defines `constexpr auto example = Align::Normal`, the default `LayoutStyle` value for container alignment fields (`justify_content`, `align_items`, `align_content`, and `justify_items`), whereas `align_self` and `justify_self` default to `Align::Auto`.

```cpp
enum class Overflow : u8 {
  Visible, Hidden, Clip, Scroll, Auto
};
```

Scoped `u8` enum for CSS `overflow-x` and `overflow-y`: `Visible` (unclipped default), `Hidden` (clipped and programmatically scrollable), `Clip` (clipped without creating a scroll container), `Scroll` (always user-scrollable), and `Auto` (user-scrollable when content overflows).

Example (`type_Overflow.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = Overflow::Visible;
```

Defines `constexpr auto example = Overflow::Visible`, the default `LayoutStyle::overflow_x` and `overflow_y` setting that neither clips overflowing descendants nor establishes a scroll container (`overflow_scrolls(Overflow::Visible)` is `false`).

```cpp
enum class GridFlow : u8 {
  Row, Column, RowDense, ColumnDense
};
```

Scoped `u8` enum for CSS `grid-auto-flow` on grid containers: `Row` (default row-major auto-placement), `Column` (column-major), `RowDense` (row-major with hole backfilling), and `ColumnDense` (column-major with hole backfilling).

Example (`type_GridFlow.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = GridFlow::Row;
```

Defines `constexpr auto example = GridFlow::Row`, the default `LayoutStyle::grid_auto_flow` policy placing auto-positioned grid items left-to-right across columns before advancing to the next row without dense backfilling.

```cpp
enum class BreadthKind : u8 {
  Length, Fr, Auto, MinContent, MaxContent, FitContent
};
```

Scoped `u8` enum tagging one endpoint of a CSS Grid track sizing function (`Breadth`): `Length` (fixed `Length`), `Fr` (flexible fraction), `Auto`, `MinContent`, `MaxContent`, and `FitContent` (bounded by `Breadth::len`).

Example (`type_BreadthKind.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = BreadthKind::Length;
```

Defines `constexpr auto example = BreadthKind::Length`, indicating that a grid track `Breadth` reads its fixed or percentage size from `Breadth::len` rather than `Breadth::fr` or an intrinsic sizing keyword.

```cpp
struct Breadth {
  BreadthKind kind = BreadthKind::Auto;
  f32 fr = 0;
  Length len;
};
```

One bound (min or max) of a CSS Grid `Track`: `BreadthKind kind = BreadthKind::Auto`, `f32 fr = 0` (used when `kind == BreadthKind::Fr`), and `Length len` (used for `BreadthKind::Length` and the upper limit of `BreadthKind::FitContent`).

Example (`type_Breadth.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const Breadth& value) { return value.kind; }
```

Reads `value.kind` from a `const Breadth& value` track bound to determine whether layout should evaluate `value.len`, flexible `value.fr` shares, or an intrinsic sizing keyword (`Auto`, `MinContent`, `MaxContent`).

```cpp
struct Track {
  Breadth min, max;
};
```

Grid track sizing pair `Breadth min, max` representing CSS `minmax(min, max)`: for example `"100px"` encodes `minmax(100px, 100px)`, `"1fr"` encodes `minmax(auto, 1fr)`, and `"fit-content(20rem)"` encodes `minmax(auto, fit-content(20rem))`.

Example (`type_Track.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const Track& value) { return value.max; }
```

Reads `value.max` from a `const Track& value` grid track definition to inspect its upper `Breadth` bound (for example a `BreadthKind::Fr` share or `BreadthKind::FitContent` limit) during grid layout.

```cpp
struct TrackList {
  const Track* tracks = nullptr;
  u16 count = 0;
  u16 repeat_at = 0xFFFF;
  u16 repeat_count = 0;
  bool repeat_fit = false;
};
```

Immutable, style-interned track list for `grid_template_columns/rows` and `grid_auto_columns/rows`: `const Track* tracks = nullptr`, `u16 count = 0`, `u16 repeat_at = 0xFFFF` (`0xFFFF` means no auto-repeat), `u16 repeat_count = 0` (spanning `[repeat_at, repeat_at + repeat_count)` for `repeat(auto-fill | auto-fit, ...)`), and `bool repeat_fit = false` (`true` collapses empty auto-fit tracks; fixed `repeat(n, ...)` is pre-expanded into `tracks`).

Example (`type_TrackList.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const TrackList& value) { return value.tracks; }
```

Reads `value.tracks` from a `const TrackList& value` to obtain the pointer to its immutable interned array of `value.count` `Track` entries used for `grid_template_*` or `grid_auto_*` column and row sizing.

```cpp
struct GridLine {
  i16 line = 0;
  i16 span = 0;
};
```

Grid item placement coordinate used by `LayoutStyle::grid_column_start`, `grid_column_end`, `grid_row_start`, and `grid_row_end`: `i16 line = 0` gives a 1-based explicit line index (negative values count backward from the end of the explicit grid) and `i16 span = 0` encodes `span n`; setting both fields to `0` represents CSS `auto`.

```cpp
inline bool operator==(GridLine a, GridLine b);
```

Inline equality operator `operator==(GridLine a, GridLine b)` returning `a.line == b.line && a.span == b.span` so grid item placement lines compare equal only when both line index and span match.

Example (`type_GridLine.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(GridLine a, GridLine b) {
  return operator==(a, b);
}
```

Compares two `GridLine` placement values via `operator==(a, b)`, returning `true` when both their explicit 1-based `line` index (or `0` for auto) and `span` count are identical.

```cpp
struct LayoutStyle {
  Display display = Display::Block;
  Position position = Position::Static;
  BoxSizing box_sizing = BoxSizing::BorderBox;
  FlexDirection flex_direction = FlexDirection::Row;
  FlexWrap flex_wrap = FlexWrap::NoWrap;
  Align justify_content = Align::Normal;
  Align align_items = Align::Normal;
  Align align_self = Align::Auto;
  Align align_content = Align::Normal;
  Align justify_items = Align::Normal;
  Align justify_self = Align::Auto;
  Overflow overflow_x = Overflow::Visible;
  Overflow overflow_y = Overflow::Visible;
  GridFlow grid_auto_flow = GridFlow::Row;
  bool table_fixed = false;
  VerticalAlign vertical_align = VerticalAlign::Baseline;
  bool list_item = false;
  Length width, height;
  Length min_width, min_height;
  Length max_width = len_none(), max_height = len_none();
  f32 aspect_ratio = 0;
  Length inset[4];
  Length margin[4] = {len_px(0), len_px(0), len_px(0), len_px(0)};
  Length padding[4] = {len_px(0), len_px(0), len_px(0), len_px(0)};
  f32 border[4] = {};
  Length gap_row = len_px(0), gap_column = len_px(0);
  f32 flex_grow = 0;
  f32 flex_shrink = 1;
  Length flex_basis;
  i32 order = 0;
  const TrackList* grid_template_columns = nullptr;
  const TrackList* grid_template_rows = nullptr;
  const TrackList* grid_auto_columns = nullptr;
  const TrackList* grid_auto_rows = nullptr;
  GridLine grid_column_start, grid_column_end, grid_row_start, grid_row_end;
};
```

Contiguous block of every style input read by `ui/layout.h`, allowing incremental cascades to test whether layout inputs changed in one comparison. Defaults to `Display::Block`, `Position::Static`, `BoxSizing::BorderBox`, `FlexDirection::Row`, `FlexWrap::NoWrap`, `Align::Normal` for container alignment and `Align::Auto` for self-alignment, `Overflow::Visible`, `GridFlow::Row`, `table_fixed = false`, `VerticalAlign::Baseline`, `list_item = false` (`display: list-item` pairs `Display::Block` with `list_item = true`), `Auto` `width`/`height`/`min_*`/`inset`/`flex_basis`, `len_none()` `max_width`/`max_height`, `len_px(0)` `margin`/`padding`/`gap_*`, zero `border`/`aspect_ratio`/`flex_grow`/`order`, `flex_shrink = 1`, null `TrackList*` pointers, and auto `GridLine` placements.

Example (`type_LayoutStyle.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const LayoutStyle& value) { return value.display; }
```

Reads `value.display` from a `const LayoutStyle& value` block to inspect an element's layout formatting context (`Block`, `Flex`, `Grid`, `Table`, `Inline`, `Contents`, or `None`) without touching paint-only `Style` fields.

```cpp
enum class FontFamily : u8 {
  Sans, Serif, Mono
};
```

Scoped `u8` enum selecting one of the three generic font stacks configured on the document's font collection (`text/fonts.h`): `Sans` (default proportional sans-serif), `Serif`, and `Mono` (monospace).

Example (`type_FontFamily.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = FontFamily::Sans;
```

Defines `constexpr auto example = FontFamily::Sans`, the default inherited `TextStyle::family` selecting the document font collection's sans-serif stack rather than `FontFamily::Serif` or `FontFamily::Mono` during font resolution.

```cpp
enum class TextAlign : u8 {
  Start, Left, Center, Right, Justify, End
};
```

Scoped `u8` enum for CSS `text-align`: `Start` (default logical leading edge following `TextStyle::direction`), `Left`, `Center`, `Right`, `Justify` (distributes remaining free line width across `CharJustify` opportunities in `text/text_layout.h` on non-last, non-hard-break, non-truncated lines, falling back to start alignment on lines that do not justify or have no opportunities), and `End` (logical trailing edge).

Example (`type_TextAlign.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = TextAlign::Start;
```

Defines `constexpr auto example = TextAlign::Start`, the default `TextStyle::align` aligning wrapped lines to the logical leading edge of `TextStyle::direction` (`Left` under `Direction::Ltr`, `Right` under `Direction::Rtl`).

```cpp
enum class TextTransform : u8 {
  None, Uppercase, Lowercase, Capitalize
};
```

Scoped `u8` enum for CSS `text-transform` stored in `TextStyle::transform`: `None` (default), `Uppercase`, `Lowercase`, and `Capitalize`, applied to rendered text runs during measurement and text layout.

Example (`type_TextTransform.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = TextTransform::Uppercase;
```

Defines `constexpr auto example = TextTransform::Uppercase`, the `TextStyle::transform` enumerator that maps rendered text runs to uppercase during text layout without mutating the element's stored string.

```cpp
enum class WhiteSpace : u8 {
  Normal, NoWrap, Pre, PreWrap, PreLine, BreakSpaces
};
```

Scoped `u8` enum for CSS `white-space`: `Normal` (default collapse and wrap), `NoWrap` (collapse without soft wrap), `Pre` (preserve whitespace, wrap only at explicit breaks), `PreWrap` (preserve and wrap), `PreLine` (collapse spaces, preserve newlines, wrap), and `BreakSpaces` (preserve and allow breaks after spaces).

Example (`type_WhiteSpace.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = WhiteSpace::Normal;
```

Defines `constexpr auto example = WhiteSpace::Normal`, the default `TextStyle::white_space` mode collapsing ASCII whitespace runs into single spaces and wrapping lines to fit the available inline width.

```cpp
enum class WordBreak : u8 {
  Normal, BreakAll, KeepAll
};
```

Scoped `u8` enum for CSS `word-break` stored in `TextStyle::word_break`: `Normal` (default UAX #14 line breaking), `BreakAll` (allow breaks between arbitrary letters and digits), and `KeepAll` (suppress CJK syllable/ideograph breaks).

Example (`type_WordBreak.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = WordBreak::Normal;
```

Defines `constexpr auto example = WordBreak::Normal`, the default `TextStyle::word_break` mode applying standard UAX #14 line-breaking opportunities without forcing mid-word breaks (`BreakAll`) or suppressing CJK breaks (`KeepAll`).

```cpp
enum class OverflowWrap : u8 {
  Normal, BreakWord, Anywhere
};
```

Scoped `u8` enum for CSS `overflow-wrap`: `Normal` (default, break only at allowed opportunities), `BreakWord` (break overlong unbreakable words when they would overflow a line, without shrinking `min-content`), and `Anywhere` (also reduces `min-content` width).

Example (`type_OverflowWrap.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = OverflowWrap::Normal;
```

Defines `constexpr auto example = OverflowWrap::Normal`, the default `TextStyle::overflow_wrap` mode that keeps unbreakable words intact even when they extend past the line box instead of splitting mid-word.

```cpp
enum class TextOverflow : u8 {
  Clip, Ellipsis
};
```

Scoped `u8` enum for CSS `text-overflow`: `Clip` (default, clip overflowing inline text at the box edge) and `Ellipsis` (truncates any line wider than the available width in `TextLayout` with a trailing ellipsis, without requiring `overflow: hidden` or `white-space: nowrap`; `line_clamp > 0` independently adds an ellipsis on clamped overflow regardless of `TextOverflow`).

Example (`type_TextOverflow.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = TextOverflow::Clip;
```

Defines `constexpr auto example = TextOverflow::Clip`, the default `Style::text_overflow` policy that clips overflowing inline text at the element's edge instead of substituting a trailing ellipsis.

```cpp
enum class TextBoxTrim : u8 {
  None, Start, End, Both
};
```

Scoped `u8` enum for CSS `text-box-trim` stored in the non-inherited 4-bit `Style::text_box_trim` field (default `None`), set by the `text-box-trim-none`, `text-box-trim-start`, `text-box-trim-end`, and `text-box-trim-both` utilities (`ui/classes.h`). Selects which ends of a `txt` element's box trim to the edges chosen by `TextStyle::text_box_edge`: `None` (default, full line boxes), `Start` (trims space above the first line), `End` (trims space below the last shown line, respecting `Style::line_clamp`), and `Both` (trims both ends). Only trims the `txt` element's own lines (not nested text descendants); text inputs and text areas ignore it.

Example (`type_TextBoxTrim.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

// text-box-trim-both on a txt: no space above its first line or below its last shown line.
bool example(const Style& s) { return s.text_box_trim == TextBoxTrim::Both; }
```

Tests `s.text_box_trim == TextBoxTrim::Both` on a `const Style& s`, checking whether a `txt` element trims both the space above its first line and the space below its last shown line (set by `text-box-trim-both`).

```cpp
enum class TextBoxEdge : u8 {
  Text, Cap
};
```

Scoped `u8` enum for CSS `text-box-edge` stored in the inherited 1-bit `TextStyle::text_box_edge` field (default `Text`), set by the `text-box-edge-text` and `text-box-edge-cap` utilities (`ui/classes.h`) and consulted whenever `Style::text_box_trim != TextBoxTrim::None`. `Text` (default) cuts to the primary face's ascent above and descent below (removing only half-leading); `Cap` cuts to the primary face's device-pixel-rounded cap height above (falling back to ascent when the face reports no cap height) and the alphabetic baseline below. Fallback faces do not alter the trimmed height, and descenders or glyphs above cap height still paint outside the trimmed box.

Example (`type_TextBoxEdge.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

// text-box-edge-cap: a trim cuts to the cap height above and the baseline below.
bool example(const Style& s) { return s.text.text_box_edge == TextBoxEdge::Cap; }
```

Tests `s.text.text_box_edge == TextBoxEdge::Cap` on a `const Style& s`, checking whether a trimmed text element cuts to the primary face's cap height above and alphabetic baseline below (set by `text-box-edge-cap`).

```cpp
enum class ListStyleType : u8 {
  None, Disc, Circle, Square, Decimal, DecimalLeadingZero, LowerRoman, UpperRoman, LowerAlpha, UpperAlpha,
  LowerGreek, DisclosureOpen, DisclosureClosed,
};
```

Scoped `u8` enum for CSS `list-style-type` counters on `display: list-item` boxes: `None`, symbol markers (`Disc`, `Circle`, `Square`, `DisclosureOpen`, `DisclosureClosed`, which do not count), and ordinal counters (`Decimal`, `DecimalLeadingZero`, `LowerRoman`, `UpperRoman`, `LowerAlpha`, `UpperAlpha`, `LowerGreek`, rendered with `". "`). Arbitrary string markers are not modeled.

Example (`type_ListStyleType.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = ListStyleType::Decimal;
```

Defines `constexpr auto example = ListStyleType::Decimal`, selecting decimal ordinal markers (`"1. "`, `"2. "`, `"3. "`) rendered in `TextStyle::list_type` before `display: list-item` boxes (`LayoutStyle::list_item == true`) inside ordered lists.

```cpp
enum class LineStyle : u8 {
  None, Hidden, Solid, Dashed, Dotted, Double, Wavy
};
```

Scoped `u8` enum shared by `Style::border_style` (default `Solid`, visible once border width exceeds `0`), `Style::outline_style` (default `None`), and `TextStyle::decoration_style` (default `Solid`): `None`, `Hidden`, `Solid`, `Dashed`, `Dotted`, `Double`, and `Wavy`.

Example (`type_LineStyle.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = LineStyle::Hidden;
```

Defines `constexpr auto example = LineStyle::Hidden`, the `LineStyle` enumerator that suppresses borders, outlines, or text-decoration strokes and takes precedence over other border styles during collapsed table border-conflict resolution.

```cpp
enum DecorationLine : u8 {
  DecorationNone = 0, DecorationUnderline = 1, DecorationOverline = 2, DecorationLineThrough = 4
};
```

Unscoped `u8` bitmask enum stored in the 3-bit `TextStyle::decoration_lines` field controlling painted text-decoration lines: `DecorationNone` (`0`, default), `DecorationUnderline` (`1`), `DecorationOverline` (`2`), and `DecorationLineThrough` (`4`), combinable via bitwise OR.

Example (`type_DecorationLine.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = DecorationLine::DecorationNone;
```

Defines `constexpr auto example = DecorationLine::DecorationNone` (`0`), the default `TextStyle::decoration_lines` bitmask representing plain text with no underline, overline, or line-through decoration painted across its inline runs.

```cpp
struct TextStyle {
  Color color = rgb(0x000000);
  u16 weight = 400;
  FontFamily family = FontFamily::Sans;
  bool italic : 1 = false;
  bool tabular_nums : 1 = false;
  bool border_collapse : 1 = false;
  bool caption_bottom : 1 = false;
  bool list_inside : 1 = false;
  TextBoxEdge text_box_edge : 1 = TextBoxEdge::Text;
  TextAlign align = TextAlign::Start;
  TextTransform transform = TextTransform::None;
  WhiteSpace white_space = WhiteSpace::Normal;
  WordBreak word_break = WordBreak::Normal;
  OverflowWrap overflow_wrap = OverflowWrap::Normal;
  Direction direction = Direction::Ltr;
  u8 decoration_lines : 3 = DecorationNone;
  ListStyleType list_type : 4 = ListStyleType::Disc;
  LineStyle decoration_style = LineStyle::Solid;
  f32 size = 16;
  f32 line_height = 24;
  f32 line_height_ratio = 1.5f;
  f32 letter_spacing = 0;
  Color decoration_color;
  f32 decoration_thickness = 0;
  f32 underline_offset = 0;
  Color placeholder = rgb(0x9CA3AF);
  Color selection_bg, selection_fg;
  Color fill;
  Color stroke;
  f32 stroke_width = 1.75f;
  Color caret;
  Color accent;
  f32 border_spacing_x = 0, border_spacing_y = 0;
};
```

Inherited text, icon, list, and table style block copied from each element's parent before local declarations apply. Defaults: `color = rgb(0x000000)` (also `currentColor`), `weight = 400`, `family = FontFamily::Sans`, bit flags `italic`, `tabular_nums`, `border_collapse`, `caption_bottom`, and `list_inside` all `false`, 1-bit `text_box_edge = TextBoxEdge::Text` (read whenever `Style::text_box_trim != TextBoxTrim::None`), `align = TextAlign::Start`, `transform = TextTransform::None`, `white_space = WhiteSpace::Normal`, `word_break = WordBreak::Normal`, `overflow_wrap = OverflowWrap::Normal`, `direction = Direction::Ltr` (`text/direction.h`), `decoration_lines = DecorationNone`, `list_type = ListStyleType::Disc` (user-agent reset sets `None` on `ul`/`ol`), `decoration_style = LineStyle::Solid`, `size = 16` px, `line_height = 24` px, `line_height_ratio = 1.5f` (`> 0` inherits as a ratio; `0` means fixed length), `letter_spacing = 0`, `decoration_color` resolved, `decoration_thickness = 0` (font default), `underline_offset = 0` (auto), `placeholder = rgb(0x9CA3AF)`, `selection_bg`/`selection_fg`/`fill`/`caret`/`accent` with alpha `0` meaning default/none/auto, `stroke` resolved, `stroke_width = 1.75f` (in the 24-unit icon viewBox), and `border_spacing_x = border_spacing_y = 0`.

Example (`type_TextStyle.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const TextStyle& value) { return value.color; }
```

Reads `value.color` from a `const TextStyle& value` block to obtain the element's resolved foreground text color (`Color`, also used as `currentColor` for borders, outlines, rings, and icon strokes).

```cpp
enum ShadowSource : u8 {
  ShadowFromShadow, ShadowFromInsetShadow, ShadowFromInsetRing, ShadowFromRingOffset,
  ShadowFromRing
};
```

Unscoped `u8` enum tagging which utility slot produced a `Shadow` layer (`ShadowFromShadow`, `ShadowFromInsetShadow`, `ShadowFromInsetRing`, `ShadowFromRingOffset`, `ShadowFromRing`). Transitions pair layers by `source` so appearing rings or inset shadows interpolate against transparent placeholders instead of shifting unrelated shadows.

Example (`type_ShadowSource.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = ShadowSource::ShadowFromShadow;
```

Defines `constexpr auto example = ShadowSource::ShadowFromShadow`, the default `Shadow::source` tag assigned to standard outer box shadows so transitions pair them independently of ring or inset-shadow slots.

```cpp
struct Shadow {
  f32 x = 0, y = 0, blur = 0, spread = 0;
  Color color;
  bool inset = false;
  u8 source = ShadowFromShadow;
};
```

One CSS `box-shadow` layer: logical-pixel offsets `x = 0` and `y = 0`, Gaussian blur diameter `blur = 0` (`sigma = blur / 2`), `spread = 0`, sRGB `Color color`, `bool inset = false`, and `u8 source = ShadowFromShadow` (`ShadowSource`). Shadows with zero offset and zero blur act as crisp rings snapped like border widths.

Example (`type_Shadow.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const Shadow& value) { return value.spread; }
```

Reads `value.spread` from a `const Shadow& value` layer to inspect how many logical pixels the shadow or ring expands (or contracts when negative) relative to the element's border box.

```cpp
struct ShadowList {
  const Shadow* layers = nullptr;
  u16 count = 0;
};
```

Immutable, style-interned array of `Shadow` layers (`const Shadow* layers = nullptr`, `u16 count = 0`) stored in CSS order where index `0` paints on top. The class compiler composes `inset-shadow`, `inset-ring`, `ring-offset`, `ring`, and `shadow` in that order.

Example (`type_ShadowList.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const ShadowList& value) { return value.layers; }
```

Reads `value.layers` from a `const ShadowList& value` to access the immutable style-interned array of `value.count` `Shadow` entries attached to `Style::shadows` (painted top-first from index `0`).

```cpp
enum class GradientKind : u8 {
  Linear, Radial, Conic
};
```

Scoped `u8` enum for CSS gradient image types in `Gradient::kind`: `Linear` (default, using `angle` or `corner`), `Radial` (using `circle`, `extent`, `radius_*`, and `center_*`), and `Conic` (using `angle` and `center_*`).

Example (`type_GradientKind.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = GradientKind::Linear;
```

Defines `constexpr auto example = GradientKind::Linear`, the default `Gradient::kind` shading along a clockwise `angle` (default `180` degrees, top to bottom) or an aspect-ratio-dependent `corner` diagonal.

```cpp
enum class ColorSpace : u8 {
  Srgb, SrgbLinear, Oklab, Oklch, Hsl
};
```

Scoped `u8` enum selecting a gradient's CSS `<color-interpolation-method>` space in `Gradient::space`: `Srgb`, `SrgbLinear`, `Oklab` (default on `Gradient` for perceptual uniformity), `Oklch`, and `Hsl` (polar spaces consulting `Gradient::hue`).

Example (`type_ColorSpace.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = ColorSpace::Srgb;
```

Defines `constexpr auto example = ColorSpace::Srgb`, selecting direct sRGB channel interpolation on `Gradient::space` instead of the default perceptual `ColorSpace::Oklab`, linear `ColorSpace::SrgbLinear`, or polar `Oklch`/`Hsl` interpolation.

```cpp
enum class HueMethod : u8 {
  Shorter, Longer, Increasing, Decreasing
};
```

Scoped `u8` enum selecting polar hue interpolation direction in `Gradient::hue` for `ColorSpace::Oklch` and `ColorSpace::Hsl` gradients (`Shorter` default, `Longer`, `Increasing`, and `Decreasing`); ignored for rectangular color spaces.

Example (`type_HueMethod.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = HueMethod::Shorter;
```

Defines `constexpr auto example = HueMethod::Shorter`, the default `Gradient::hue` policy taking the shorter arc around the hue circle when interpolating polar `ColorSpace::Oklch` or `ColorSpace::Hsl` color stops.

```cpp
enum class RadialExtent : u8 {
  FarthestCorner, ClosestSide, ClosestCorner, FarthestSide, Explicit
};
```

Scoped `u8` enum sizing a `GradientKind::Radial` ending circle or ellipse from `center_x`/`center_y` in `Gradient::extent`: `FarthestCorner` (default), `ClosestSide`, `ClosestCorner`, `FarthestSide`, and `Explicit` (reading `Gradient::radius_x` and `Gradient::radius_y`).

Example (`type_RadialExtent.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = RadialExtent::FarthestCorner;
```

Defines `constexpr auto example = RadialExtent::FarthestCorner`, the default `Gradient::extent` stretching a radial gradient's ending circle or ellipse until it touches the farthest corner of the gradient area.

```cpp
struct ColorStop {
  Color color;
  Length pos;
  bool exact = false;
  f32 oklab[3] = {};
};
```

One stop in a `Gradient`: sRGB `Color color`, position `Length pos` (`LenKind::Auto` spreads evenly between neighbors; for conic gradients, percentages are fractions of a full turn), and optional wide-gamut fidelity fields `bool exact = false` and `f32 oklab[3] = {}` storing exact out-of-sRGB-gamut Oklab coordinates `(L, a, b)` so interpolation stays accurate before sRGB clipping.

Example (`type_ColorStop.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const ColorStop& value) { return value.color; }
```

Reads `value.color` from a `const ColorStop& value` to obtain the stop's sRGB color (with `value.exact` and `value.oklab` supplying unclipped Oklab coordinates whenever the stop originated outside sRGB).

```cpp
enum class BgRepeat : u8 {
  Both, None, X, Y, Space, Round
};
```

Scoped `u8` enum for CSS `background-repeat` tiling on `Gradient::repeat`: `Both` (default repeat in both axes), `None`, `X`, `Y`, `Space` (integer copies spaced evenly), and `Round` (scaled to tile seamlessly).

Example (`type_BgRepeat.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = BgRepeat::None;
```

Defines `constexpr auto example = BgRepeat::None`, disabling background tiling on `Gradient::repeat` so a sized gradient image paints only once at the position returned by `Style::bg_x()` and `Style::bg_y()`.

```cpp
struct Gradient {
  GradientKind kind = GradientKind::Linear;
  ColorSpace space = ColorSpace::Oklab;
  HueMethod hue = HueMethod::Shorter;
  u8 corner = 0;
  f32 angle = 180;
  bool circle = false;
  RadialExtent extent = RadialExtent::FarthestCorner;
  Length radius_x, radius_y;
  Length center_x = len_pct(50), center_y = len_pct(50);
  Length size_x, size_y;
  const Gradient* above = nullptr;
  const ColorStop* stops = nullptr;
  u16 count = 0;
  BgRepeat repeat = BgRepeat::Both;
};
```

CSS `background-image` gradient layer: `kind = Linear`, `space = Oklab`, `hue = Shorter`, `corner = 0` (bitmask `1` top, `2` right, `4` bottom, `8` left for aspect-ratio-dependent `to <corner>` linear gradients), `angle = 180` (degrees clockwise from up for linear, or start angle for conic), `circle = false` (radial circle vs ellipse), `extent = FarthestCorner`, explicit `radius_x`/`radius_y`, `center_x`/`center_y = 50%`, `size_x`/`size_y` (`Auto` uses the padding box), `const Gradient* above = nullptr` (links multi-layer background lists in paint order from bottom to top), `const ColorStop* stops = nullptr`, `u16 count = 0`, and `repeat = BgRepeat::Both`.

Example (`type_Gradient.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const Gradient& value) { return value.kind; }
```

Reads `value.kind` from a `const Gradient& value` background layer to dispatch between `GradientKind::Linear`, `GradientKind::Radial`, and `GradientKind::Conic` geometry before sampling its `stops` array of `value.count` stops.

```cpp
struct Transform {
  Length translate_x = len_px(0), translate_y = len_px(0);
  f32 scale_x = 1, scale_y = 1;
  f32 rotate = 0;
  f32 skew_x = 0, skew_y = 0;
  Length origin_x = len_pct(50), origin_y = len_pct(50);
};
```

2D transform parameters composed around `origin_x`/`origin_y` (`50%` default) in the order `x' = origin + translate + rotate(scale(x - origin))`: `Length translate_x = len_px(0)` and `translate_y = len_px(0)` (percentages resolve against the element's own border box), `scale_x = scale_y = 1`, clockwise `rotate = 0` degrees, and `skew_x = skew_y = 0` degrees. `Style::has_transform` flags non-identity transforms.

Example (`type_Transform.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const Transform& value) { return value.translate_y; }
```

Reads `value.translate_y` from a `const Transform& value` to inspect the vertical translation `Length` (pixels and/or element border-box percentage) applied after rotation and scaling around `origin_x`/`origin_y`.

```cpp
enum class ObjectFit : u8 {
  Fill, Contain, Cover, None, ScaleDown
};
```

Scoped `u8` enum for CSS `object-fit` on `Tag::Img` elements (`ui/images.h`): `Fill` (default stretch), `Contain` (letterbox preserving aspect ratio), `Cover` (fill preserving aspect ratio, cropping overflow), `None` (unscaled natural size), and `ScaleDown` (smaller of `None` and `Contain`).

Example (`type_ObjectFit.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = ObjectFit::Fill;
```

Defines `constexpr auto example = ObjectFit::Fill`, the default `Style::object_fit` mode scaling a `Tag::Img` bitmap to fill its entire content box without preserving its natural aspect ratio.

```cpp
struct ObjectPosition {
  Length x, y;
};
```

Two-axis `Length` pair (`x`, `y`) used as an interned pointer for both `Style::object_position` (default `50% 50%` via `Style::object_x`/`object_y` when null) and `Style::bg_position` (default `0% 0%` via `Style::bg_x`/`bg_y` when null).

Example (`type_ObjectPosition.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const ObjectPosition& value) { return value.y; }
```

Reads `value.y` from a `const ObjectPosition& value` to inspect the vertical alignment `Length` of an image inside its content box or a background gradient inside its positioning area.

```cpp
enum class Visibility : u8 {
  Visible, Hidden, Collapse
};
```

Scoped `u8` enum for inherited CSS `visibility`: `Visible` (default), `Hidden` (occupies layout space, skips painting and hit testing; visible descendants may still paint), and `Collapse` (behaves as `Hidden`, keeping its layout space).

Example (`type_Visibility.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = Visibility::Visible;
```

Defines `constexpr auto example = Visibility::Visible`, the default inherited `Style::visibility` state in which an element participates normally in both painting and pointer hit testing (unlike `Hidden` or `Collapse`).

```cpp
enum class PointerEvents : u8 {
  Auto, None
};
```

Scoped `u8` enum for inherited CSS `pointer-events`: `Auto` (default, element receives pointer hits) and `None` (element is transparent to hit testing; descendants with `Auto` can still be hit).

Example (`type_PointerEvents.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = PointerEvents::Auto;
```

Defines `constexpr auto example = PointerEvents::Auto`, the default inherited `Style::pointer_events` mode allowing an element to participate in pointer hit testing and receive mouse, wheel, and touch events.

```cpp
enum class UserSelect : u8 {
  Auto, None, Text, All
};
```

Scoped `u8` enum for CSS `user-select` stored in `Style::user_select`: `Auto` (default, plain non-selectable content unless inside an opt-in ancestor), `None` (excludes the element and its entire subtree from interactive static text selection, overriding any descendant `Text` or `All`), `Text` (opts an element's subtree into interactive static text selection unless an ancestor sets `UserSelect::None`), and `All` (currently handled identically to `Text` by static selection, with no whole-element single-click selection).

Example (`type_UserSelect.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = UserSelect::Text;
```

Defines `constexpr auto example = UserSelect::Text`, the `Style::user_select` value opting an element's subtree into interactive static text selection, subject to any ancestor styled with `UserSelect::None` excluding its entire subtree.

```cpp
enum class CursorKind : u8 {
  Auto, Default, Pointer, Text, Move, NotAllowed, Wait, Progress, Help, Crosshair, Grab,
  Grabbing, ColResize, RowResize, EwResize, NsResize, NwseResize, NeswResize, EResize, WResize,
  NResize, SResize, ZoomIn, ZoomOut, None
};
```

Scoped `u8` enum with `25` CSS cursor values inherited via `Style::cursor`: `Auto` (default), `Default`, `Pointer`, `Text`, `Move`, `NotAllowed`, `Wait`, `Progress`, `Help`, `Crosshair`, `Grab`, `Grabbing`, `ColResize`, `RowResize`, `EwResize`, `NsResize`, `NwseResize`, `NeswResize`, `EResize`, `WResize`, `NResize`, `SResize`, `ZoomIn`, `ZoomOut`, and `None`.

Example (`type_CursorKind.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = CursorKind::Pointer;
```

Defines `constexpr auto example = CursorKind::Pointer`, the standard interactive pointer cursor assigned to clickable controls through the inherited `Style::cursor` field and mapped to the platform window cursor on hover.

```cpp
struct Easing {
  f32 x1 = 0.4f, y1 = 0, x2 = 0.2f, y2 = 1;
};
```

Cubic-bezier timing curve parameters `(x1, y1, x2, y2)` used by transitions (`Style::transition_easing`) and keyframe animations (`Animation::easing`). Defaults to `{0.4f, 0, 0.2f, 1}` (the standard default timing curve); linear easing is `{0, 0, 1, 1}`.

Example (`type_Easing.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const Easing& value) { return value.y2; }
```

Reads `value.y2` from a `const Easing& value` cubic-bezier timing curve to inspect the second control point's vertical coordinate (default `1` on the standard `{0.4f, 0, 0.2f, 1}` curve).

```cpp
enum TransitionBits : u32 {
  TransitionColor = 1u << 0, TransitionBackground = 1u << 1, TransitionBorderColor = 1u << 2,
  TransitionOutlineColor = 1u << 3, TransitionDecorationColor = 1u << 4, TransitionFillStroke =
  1u << 5, TransitionOpacity = 1u << 6, TransitionShadow = 1u << 7, TransitionTransform = 1u <<
  8, TransitionFilter = 1u << 9, TransitionWidth = 1u << 10, TransitionHeight = 1u << 11,
  TransitionPadding = 1u << 12, TransitionMargin = 1u << 13, TransitionInset = 1u << 14,
  TransitionRadius = 1u << 15, TransitionBackgroundPosition = 1u << 16, TransitionAll = 0xFFFFFFFFu
};
```

Unscoped `u32` bitmask enum stored in `Style::transition_props` identifying which properties interpolate when a style changes: `TransitionColor` (bit `0`) through `TransitionBackgroundPosition` (bit `16`, covering background, border/outline/decoration colors, SVG fill/stroke, opacity, box-shadow, transform, filter, width/height, padding/margin/inset, radius, and background position), plus `TransitionAll` (`0xFFFFFFFFu`).

Example (`type_TransitionBits.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = TransitionBits::TransitionColor;
```

Defines `constexpr auto example = TransitionBits::TransitionColor` (`1u << 0`), enabling smooth foreground interpolation of `TextStyle::color` over `Style::transition_ms` using `Style::transition_easing` whenever bit `0` is set in `Style::transition_props`.

```cpp
enum class AnimationName : u8 {
  None, Spin, Ping, Pulse, Bounce, Enter, Exit, AccordionDown, AccordionUp, CollapsibleDown,
  CollapsibleUp, CaretBlink, Shimmer
};
```

Scoped `u8` enum listing built-in keyframe animations for `Animation::name`: `None` (default), `Spin`, `Ping`, `Pulse`, `Bounce`, `Enter`, `Exit`, `AccordionDown`, `AccordionUp`, `CollapsibleDown`, `CollapsibleUp`, `CaretBlink`, and `Shimmer` (sweeping `background-position` from `100%` to `0%`).

Example (`type_AnimationName.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = AnimationName::Spin;
```

Defines `constexpr auto example = AnimationName::Spin`, selecting the continuous 360-degree clockwise rotation keyframe preset on `Animation::name` (paired with `Animation::duration_ms` and `iterations = 0` for infinite spinning).

```cpp
enum class AnimationFill : u8 {
  None, Forwards, Backwards, Both
};
```

Scoped `u8` enum for CSS `animation-fill-mode` stored in the 2-bit `Animation::fill` field: `None` (default), `Forwards` (retain final keyframe after completion), `Backwards` (apply first keyframe during `delay_ms`), and `Both`.

Example (`type_AnimationFill.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = AnimationFill::Forwards;
```

Defines `constexpr auto example = AnimationFill::Forwards`, instructing an `Animation` to retain its final keyframe values after all `iterations` finish instead of snapping back to the element's base style.

```cpp
enum class AnimationDirection : u8 {
  Normal, Reverse, Alternate, AlternateReverse
};
```

Scoped `u8` enum for CSS `animation-direction` stored in the 2-bit `Animation::direction` field: `Normal` (default), `Reverse`, `Alternate` (reverses every other iteration), and `AlternateReverse` (starts reversed and alternates).

Example (`type_AnimationDirection.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = AnimationDirection::Normal;
```

Defines `constexpr auto example = AnimationDirection::Normal`, playing each keyframe iteration forward from `0%` to `100%` on `Animation::direction` without reversing (`Reverse`) or alternating across cycles (`Alternate`, `AlternateReverse`).

```cpp
struct Animation {
  AnimationName name = AnimationName::None;
  AnimationFill fill : 2 = AnimationFill::None;
  AnimationDirection direction : 2 = AnimationDirection::Normal;
  u16 iterations = 1;
  f32 duration_ms = 150;
  f32 delay_ms = 0;
  Easing easing;
  f32 opacity = 1, scale = 1, rotate = 0;
  Length translate_x = len_px(0), translate_y = len_px(0);
};
```

Keyframe animation configuration stored in `Style::animation`: `name = AnimationName::None`, 2-bit `fill = AnimationFill::None` and `direction = AnimationDirection::Normal`, `u16 iterations = 1` (`0` means infinite), `duration_ms = 150`, `delay_ms = 0`, `Easing easing`, plus parameterized start (`Enter`) or end (`Exit`) states `opacity = 1`, `scale = 1`, `rotate = 0`, and `translate_x = translate_y = len_px(0)`.

Example (`type_Animation.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

auto example(const Animation& value) { return value.name; }
```

Reads `value.name` from a `const Animation& value` struct to test whether an element runs a keyframe preset (`value.name != AnimationName::None`) and dispatch its animation curve.

```cpp
struct Style {
  LayoutStyle layout;
  const ShadowList* shadows = nullptr;
  const Gradient* gradient = nullptr;
  TextStyle text;
  CursorKind cursor = CursorKind::Auto;
  Visibility visibility = Visibility::Visible;
  PointerEvents pointer_events = PointerEvents::Auto;
  Color background;
  Color border_color[4];
  LineStyle border_style = LineStyle::Solid;
  f32 radius[4] = {};
  f32 opacity = 1;
  LineStyle outline_style : 4 = LineStyle::None;
  u8 scroll_fade : 4 = 0;
  bool z_auto : 1 = true;
  bool clip_all : 1 = false;
  bool field_sizing_content : 1 = false;
  bool bg_clip_text : 1 = false;
  TouchAction touch_action : 2 = TouchAction::Auto;
  bool isolate = false;
  ObjectFit object_fit = ObjectFit::Fill;
  f32 outline_width = 0, outline_offset = 0;
  Color outline_color;
  bool has_transform = false;
  UserSelect user_select : 4 = UserSelect::Auto;
  TextBoxTrim text_box_trim : 4 = TextBoxTrim::None;
  TextOverflow text_overflow = TextOverflow::Clip;
  u8 line_clamp = 0;
  Transform transform;
  i32 z_index = 0;
  f32 blur = 0;
  f32 backdrop_blur = 0;
  u32 transition_props = 0;
  f32 transition_ms = 150;
  f32 transition_delay_ms = 0;
  Easing transition_easing;
  Animation animation;
  const ScrollbarStyle* scrollbar = nullptr;
  const ObjectPosition* object_position = nullptr;
  const ObjectPosition* bg_position = nullptr;
  Length bg_x() const;
  Length bg_y() const;
  Length object_x() const;
  Length object_y() const;
};
```

Complete immutable, style-interned computed style of an `Element`: combines `LayoutStyle layout`, optional interned `ShadowList* shadows` and `Gradient* gradient`, inherited `TextStyle text`, inherited non-text `cursor`/`visibility`/`pointer_events`, box appearance (`background`, `border_color[4]`, `border_style = LineStyle::Solid` showing once a side has width, `radius[4]`, `opacity = 1`, `outline_*`, `scroll_fade` 4-bit `Side` mask), stacking/clipping/interaction flags (`z_auto = true`, `z_index = 0`, `clip_all`, `field_sizing_content`, `bg_clip_text`, `touch_action`, `isolate`, `object_fit`, 4-bit `user_select`, 4-bit non-inherited `text_box_trim = TextBoxTrim::None`, `text_overflow`, `line_clamp`), `has_transform` + `transform`, `blur`/`backdrop_blur`, transition settings (`transition_props`, `transition_ms = 150`, `transition_delay_ms = 0`, `transition_easing`), `animation`, and optional interned `scrollbar`, `object_position`, and `bg_position` pointers with `bg_x()`/`bg_y()` (`0%` default) and `object_x()`/`object_y()` (`50%` default) accessors.

```cpp
// Style member
Length object_x() const;
```

Returns `object_position ? object_position->x : len_pct(50)`, providing the horizontal CSS `object-position` `Length` for `Tag::Img` elements (centered by default) without requiring callers to null-check `Style::object_position` (contrast `bg_x()`, which defaults to `len_pct(0)`).

Example (`type_Style.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Style& self) {
  return self.object_x();
}
```

Calls `self.object_x()` on a `const Style& self` to read the image's horizontal CSS `object-position` `Length`, automatically returning centered `len_pct(50)` when `self.object_position` is null instead of dereferencing it.

```cpp
// Style member
Length object_y() const;
```

Returns `object_position ? object_position->y : len_pct(50)`, providing the vertical CSS `object-position` `Length` for `Tag::Img` elements with a centered `50%` fallback when `Style::object_position` is null (contrast `bg_y()`, which defaults to `len_pct(0)`).

Example (`Style_object_y.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Style& self) {
  return self.object_y();
}
```

Calls `self.object_y()` on a `const Style& self` to read the image's vertical alignment `Length`, returning centered `len_pct(50)` when no explicit `object_position` pointer was interned on the style.

```cpp
struct ScrollbarStyle {
  f32 size[3][2] = {{10, 10}, {10, 10}, {10, 10}};
  Color thumb[3];
  Color track[3];
  Color corner;
  ScrollbarGutter gutter = ScrollbarGutter::Overlay;
  f32 gutter_size(u32 axis) const;
  u8 thumb_set = 0;
  u8 hidden = 0;
  ScrollbarShow show = ScrollbarShow::Hover;
  f32 thumb_radius = 1e9f;
  f32 track_radius = 0;
  f32 padding[4] = {1, 1, 1, 2};
  f32 margin[4] = {};
  f32 min_thumb = 18;
  f32 fade_ms = 0;
  f32 delay_ms = 600;
};
```

Interned per-scroller appearance and gutter settings (`Style::scrollbar`; null uses overlay defaults). Sides are expressed for the vertical scrollbar at the right edge (`Top`/`Bottom` ends, `Right` outer edge, `Left` content edge) and transposed for the horizontal bottom scrollbar. Fields: `size[3][2]` (thickness per `ScrollbarState` and axis `0` horizontal / `1` vertical, default `10` px; only normal thickness reserves gutters while hovered grows inward), `thumb[3]` and `track[3]` colors (`thumb_set` bitmask falls back to the paint context default when clear), `corner` color, `gutter = ScrollbarGutter::Overlay`, `gutter_size(axis)` (`0` if hidden bit set, else `size[0][axis] + margin[SideLeft] + margin[SideRight]`), `hidden` axis bitmask (bit `0` horizontal, bit `1` vertical; still scrollable), `show = ScrollbarShow::Hover`, `thumb_radius = 1e9f` (pill, clamped by paint), `track_radius = 0`, `padding = {1, 1, 1, 2}`, `margin = {}`, `min_thumb = 18`, `fade_ms = 0`, and `delay_ms = 600`.

```cpp
enum class ScrollbarGutter : u8 {
  Overlay, Auto, Stable, Both
};
```

Scoped `u8` enum controlling where a scroll container's scrollbars sit (`ScrollbarStyle::gutter`): `Overlay` (default, drawn over content taking no layout space), `Auto` (reserves gutter space inside the border while the axis overflows or `overflow: scroll`), `Stable` (always reserves the right/bottom gutter), and `Both` (always reserves gutters on both opposing edges for centered symmetry).

```cpp
enum class ScrollbarShow : u8 {
  Hover, Scroll, Auto, Always
};
```

Scoped `u8` enum controlling when scrollbars are visible (`ScrollbarStyle::show`): `Hover` (default: while pointer hovers the container, during scroll/drag, and for `delay_ms` afterward), `Scroll` (during scroll/drag or while hovering a shown bar, plus `delay_ms`), `Auto` (whenever content overflows), and `Always` (always shown, rendering the track without a thumb when there is no overflow).

```cpp
enum ScrollbarState : u8 {
  ScrollbarNormal, ScrollbarHovered, ScrollbarActive
};
```

Unscoped `u8` enum indexing `ScrollbarStyle::size`, `thumb`, and `track` arrays and passed to custom scrollbar painters (`ui/paint.h`): `ScrollbarNormal` (`0`), `ScrollbarHovered` (`1`, pointer over that scrollbar), and `ScrollbarActive` (`2`, thumb being dragged).

Example (`scrollbar_style.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

ScrollbarStyle example() {
  ScrollbarStyle style;
  style.gutter = ScrollbarGutter::Stable;
  style.show = ScrollbarShow::Always;
  style.size[ScrollbarNormal][1] = 8;
  return style;
}
```

Constructs a `ScrollbarStyle` configured with `ScrollbarGutter::Stable`, `ScrollbarShow::Always`, and an `8` px normal vertical track (`style.size[ScrollbarNormal][1] = 8`), reserving a permanent `8` px gutter on the right edge (`gutter_size(1) == 8`).

```cpp
enum class TouchAction : u8 {
  Auto, None, PanX, PanY
};
```

Scoped `u8` enum for CSS `touch-action` (`Style::touch_action`, 2-bit bitfield): `Auto` (default, allow panning in any axis), `None` (element handles touch directly with no panning), `PanX` (horizontal panning only), and `PanY` (vertical panning only).

```cpp
enum class VerticalAlign : u8 {
  Baseline, Top, Middle, Bottom, TextTop, TextBottom, Sub, Super
};
```

Scoped `u8` enum for CSS `vertical-align` (`LayoutStyle::vertical_align`): `Baseline` (default), `Top`, `Middle`, `Bottom`, `TextTop`, `TextBottom`, `Sub`, and `Super`. Layout honors `Top`, `Middle`, and `Bottom` on table cells (aligning other values by baseline), while inline boxes remain baseline-aligned.

```cpp
constexpr bool overflow_scrolls(Overflow o);
```

`constexpr` predicate returning `true` when `o` is `Overflow::Auto`, `Overflow::Scroll`, or `Overflow::Hidden`, and `false` for `Overflow::Visible` and `Overflow::Clip`. Matches the CSS rule that `overflow: hidden` still creates a programmatically scrollable container while `overflow: clip` does not.

Example (`interaction.inc`):

```cpp
#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

bool example(const Style& style) {
  return style.touch_action != TouchAction::None && overflow_scrolls(style.layout.overflow_y);
}
bool centered_cell(const LayoutStyle& layout) { return layout.vertical_align == VerticalAlign::Middle; }
```

Shows `TouchAction`, `overflow_scrolls`, and `VerticalAlign` together: `example` checks whether `style` allows touch panning (`style.touch_action != TouchAction::None`) on a vertically scrollable container (`overflow_scrolls(style.layout.overflow_y)`), and `centered_cell` tests whether a table cell's `LayoutStyle` uses `VerticalAlign::Middle`.
