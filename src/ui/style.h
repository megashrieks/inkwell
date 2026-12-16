#pragma once
// Computed style of a UI element: what the class compiler and the cascade (ui/classes.h,
// ui/cascade.h) produce, and what layout (ui/layout.h), paint (ui/paint.h) and events
// (ui/events.h) read. Values are CSS computed values in logical pixels (CSS px, the window's DPI
// scale applies at paint time): rem, em and viewport units are already px, colors are sRGB with
// currentColor and theme variables substituted.
//
// Styles are immutable and interned by the style system: elements with equal styles share one
// Style, so "did the style change" is a pointer compare, and a change that keeps `layout` equal
// needs no relayout. Start from Style s = {} (native box and text defaults, such as
// border-box sizing) and set fields. (While an element animates, its Element::style is an animated
// copy that the animation module updates in place: see ui/dom.h and ui/anim.h.)
//
// This header is the contract between the style, layout, paint and events modules: change it
// additively only (new fields whose defaults keep the old behavior).
#include "base/base.h"
#include "text/direction.h"

namespace iw::ui {

enum Side : u8 { SideTop, SideRight, SideBottom, SideLeft };  // CSS order: margin[SideLeft]...
enum Corner : u8 { CornerTopLeft, CornerTopRight, CornerBottomRight, CornerBottomLeft };

// A CSS length: px + pct% of the reference size (calc() of a length and a percentage), or a keyword.
enum class LenKind : u8 {
  Auto,
  Fixed,  // px + pct%
  MinContent,
  MaxContent,
  FitContent,
  None,  // max-width / max-height: none
};
struct Length {
  f32 px = 0;
  f32 pct = 0;  // 50 = 50%
  LenKind kind = LenKind::Auto;
  bool zero_pct = false;  // a percentage term is still present when its coefficient is zero
  // Named and zeroed so a copy carries no stack garbage: styles compare as bytes (the animated
  // bodies elements share, ui/anim.cpp).
  u8 pad_[2] = {};
  constexpr bool has_pct() const { return pct != 0 || zero_pct; }
};
static_assert(sizeof(Length) == 12);
constexpr Length len_auto() { return {}; }
constexpr Length len_px(f32 v) { return {v, 0, LenKind::Fixed}; }
constexpr Length len_pct(f32 v) { return {0, v, LenKind::Fixed, v == 0}; }
constexpr Length len_none() { return {0, 0, LenKind::None}; }
inline bool operator==(Length a, Length b) { return a.px == b.px && a.pct == b.pct && a.kind == b.kind && a.zero_pct == b.zero_pct; }
inline bool operator!=(Length a, Length b) { return !(a == b); }
// Value of a Fixed length against a definite reference size. What a percentage of an indefinite
// size means (auto for heights, 0 for padding...) is decided by the layout module.
inline f32 resolve(Length l, f32 ref) { return l.pct != 0 && ref != 0 ? l.px + l.pct * 0.01f * ref : l.px; }

// The table family (after None, so older values keep theirs): Table and InlineTable lay out
// their rows, row groups, cells and captions (ui/layout.h); the internal boxes outside a table
// behave as blocks. Columns and column groups supply widths to the shared tracks.
enum class Display : u8 {
  Block, Flex, Grid, Inline, InlineBlock, InlineFlex, InlineGrid, Contents, None,
  Table, InlineTable, TableRowGroup, TableHeaderGroup, TableFooterGroup, TableRow, TableCell, TableCaption,
  TableColumn, TableColumnGroup,
};
// vertical-align. Layout reads it for table cells (top, middle, bottom; the others align by the
// baseline); inline boxes still sit on the baseline.
enum class VerticalAlign : u8 { Baseline, Top, Middle, Bottom, TextTop, TextBottom, Sub, Super };
enum class Position : u8 { Static, Relative, Absolute, Fixed, Sticky };
enum class BoxSizing : u8 { BorderBox, ContentBox };
enum class FlexDirection : u8 { Row, RowReverse, Column, ColumnReverse };
enum class FlexWrap : u8 { NoWrap, Wrap, WrapReverse };
// justify-content, align-items, align-self, align-content, justify-items, justify-self.
// Auto is only meaningful for the *-self properties (use the container's *-items value).
enum class Align : u8 {
  Auto,
  Normal,
  Start,
  End,
  FlexStart,
  FlexEnd,
  Center,
  Baseline,
  LastBaseline,
  Stretch,
  SpaceBetween,
  SpaceAround,
  SpaceEvenly,
};
enum class Overflow : u8 { Visible, Hidden, Clip, Scroll, Auto };
constexpr bool overflow_scrolls(Overflow o) {
  return o == Overflow::Auto || o == Overflow::Scroll || o == Overflow::Hidden;
}

enum class GridFlow : u8 { Row, Column, RowDense, ColumnDense };
// Where a scroll container's scrollbars sit (scrollbar-overlay, scrollbar-gutter-*): over the
// content (the default, like macOS), or in a gutter layout reserves inside the border at the right
// (vertical scrollbar) and bottom (horizontal scrollbar) edges: while the axis overflows (Auto, like
// classic scrollbars), always (Stable), or always and on the opposite edges too (Both, centered).
enum class ScrollbarGutter : u8 { Overlay, Auto, Stable, Both };

// One end of a grid track sizing function.
enum class BreadthKind : u8 { Length, Fr, Auto, MinContent, MaxContent, FitContent };
struct Breadth {
  BreadthKind kind = BreadthKind::Auto;
  f32 fr = 0;  // Fr
  Length len;  // Length, and the limit of FitContent
};
// A track is minmax(min, max): "100px" is minmax(100px, 100px), "1fr" is minmax(auto, 1fr),
// "fit-content(20rem)" is minmax(auto, fit-content(20rem)).
struct Track {
  Breadth min, max;
};
// grid-template-columns/rows and grid-auto-columns/rows. Immutable, interned by the style system.
// repeat(n, ...) is expanded; repeat(auto-fill | auto-fit, ...) is kept as the group
// [repeat_at, repeat_at + repeat_count), repeated by layout to fill the container.
struct TrackList {
  const Track* tracks = nullptr;
  u16 count = 0;
  u16 repeat_at = 0xFFFF;  // 0xFFFF: no auto repeat
  u16 repeat_count = 0;
  bool repeat_fit = false;  // auto-fit (empty repeated tracks collapse) rather than auto-fill
};
// grid-{column,row}-{start,end}: a line (1-based, negative counts from the end), "span n", or
// auto (both 0).
struct GridLine {
  i16 line = 0;
  i16 span = 0;
};
inline bool operator==(GridLine a, GridLine b) { return a.line == b.line && a.span == b.span; }

// Everything layout reads. Kept in one block so "layout inputs changed" is one comparison.
struct LayoutStyle {
  Display display = Display::Block;
  Position position = Position::Static;
  BoxSizing box_sizing = BoxSizing::BorderBox;  // default reset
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
  // A definite-width fixed table uses column and first-row widths. Auto tables share the
  // intrinsic column widths across all rows:
  //   div("table table-fixed w-80", div("table-row", div("table-cell w-24", "Name"),
  //                                                        div("table-cell align-middle", "Count")))
  bool table_fixed = false;
  VerticalAlign vertical_align = VerticalAlign::Baseline;
  // display: list-item (display is Block): a block box with a ::marker (TextStyle::list_type,
  // list_inside). The user agent styles give it to li elements.
  bool list_item = false;
  Length width, height;
  Length min_width, min_height;  // Auto: the automatic minimum size of flex and grid items
  Length max_width = len_none(), max_height = len_none();
  f32 aspect_ratio = 0;  // width / height, 0 = auto
  Length inset[4];       // top right bottom left (Side)
  Length margin[4] = {len_px(0), len_px(0), len_px(0), len_px(0)};  // may be Auto
  Length padding[4] = {len_px(0), len_px(0), len_px(0), len_px(0)};
  f32 border[4] = {};  // border widths in px (0 when the border style is none or hidden)
  Length gap_row = len_px(0), gap_column = len_px(0);
  f32 flex_grow = 0;
  f32 flex_shrink = 1;
  Length flex_basis;  // Auto: use width/height; content keywords allowed
  i32 order = 0;
  const TrackList* grid_template_columns = nullptr;  // null: none
  const TrackList* grid_template_rows = nullptr;
  const TrackList* grid_auto_columns = nullptr;  // null: auto
  const TrackList* grid_auto_rows = nullptr;
  GridLine grid_column_start, grid_column_end, grid_row_start, grid_row_end;
};

enum class FontFamily : u8 { Sans, Serif, Mono };
enum class TextAlign : u8 { Start, Left, Center, Right, Justify, End };
// CSS direction, from the dir attribute (inherited). Auto (dir="auto"): an element resolves to the
// direction of the first strong character of its text, in tree order, skipping descendants with
// their own dir and text controls, and to its parent's without one (HTML's auto directionality).
// Its box, its text and its descendants then use that direction. On a text control the style keeps
// Auto: each paragraph of the value takes the direction of its first strong character (UAX #9 rules
// P2 and P3), left to right without one.
using text::Direction;
enum class TextTransform : u8 { None, Uppercase, Lowercase, Capitalize };
enum class WhiteSpace : u8 { Normal, NoWrap, Pre, PreWrap, PreLine, BreakSpaces };
enum class WordBreak : u8 { Normal, BreakAll, KeepAll };
enum class OverflowWrap : u8 { Normal, BreakWord, Anywhere };
enum class TextOverflow : u8 { Clip, Ellipsis };
// text-box-trim (not inherited): which ends of a text element's box are trimmed to the edge that
// TextBoxEdge picks, so the box hugs the glyphs instead of the line box. Start trims above the first
// line, End below the last shown line (with line-clamp, the last line kept). Trimmed text in a
// centered row has equal space above the caps and below the baseline:
//   ui.text("min-w-0 overflow-x-clip text-ellipsis whitespace-nowrap text-box-trim-both text-box-edge-cap", name)
// Only the element's own lines trim: a text element nested in a trimmed div keeps its line box,
// and text inputs ignore it.
enum class TextBoxTrim : u8 { None, Start, End, Both };
// text-box-edge (inherited): the edges a trim cuts to. Text is the font's ascent and descent (the
// trim removes the half-leading); Cap is the cap height above the baseline and the baseline below.
// Descenders and glyphs above the cap height still paint outside the trimmed box.
enum class TextBoxEdge : u8 { Text, Cap };
// list-style-type: the counter style of a list item's marker. Symbols (disc, circle, square and the
// disclosure triangles) do not count; the others show the item's ordinal with the suffix ". ".
// String values (list-style-type: "-") are not modeled.
enum class ListStyleType : u8 {
  None, Disc, Circle, Square, Decimal, DecimalLeadingZero, LowerRoman, UpperRoman, LowerAlpha, UpperAlpha,
  LowerGreek, DisclosureOpen, DisclosureClosed,
};
// border-style, outline-style, text-decoration-style.
enum class LineStyle : u8 { None, Hidden, Solid, Dashed, Dotted, Double, Wavy };
enum DecorationLine : u8 { DecorationNone = 0, DecorationUnderline = 1, DecorationOverline = 2, DecorationLineThrough = 4 };

// Inherited text, SVG, list and table properties: an element starts from its parent's values.
struct TextStyle {
  Color color = rgb(0x000000);  // also currentColor for borders, outlines, rings and icons
  u16 weight = 400;
  FontFamily family = FontFamily::Sans;
  // italic shares the bit byte so direction and the decoration fields fit before size (84 bytes).
  bool italic : 1 = false;
  bool tabular_nums : 1 = false;
  bool border_collapse : 1 = false;
  bool caption_bottom : 1 = false;
  bool list_inside : 1 = false;  // the marker is the first inline box of the item's first line
  TextBoxEdge text_box_edge : 1 = TextBoxEdge::Text;  // read where Style::text_box_trim is set
  TextAlign align = TextAlign::Start;
  TextTransform transform = TextTransform::None;
  WhiteSpace white_space = WhiteSpace::Normal;
  WordBreak word_break = WordBreak::Normal;
  OverflowWrap overflow_wrap = OverflowWrap::Normal;
  Direction direction = Direction::Ltr;  // dir attribute: text direction; flex rows and grids mirror in rtl
  u8 decoration_lines : 3 = DecorationNone;  // DecorationLine bits
  // list-style-type and list-style-position (list_inside above), inherited like in CSS; list items
  // read them. The initial type is disc; the reset sets none on ul and ol, so lists show markers only
  // with list-disc, list-decimal... list_type shares decoration_lines' byte.
  ListStyleType list_type : 4 = ListStyleType::Disc;
  LineStyle decoration_style = LineStyle::Solid;
  f32 size = 16;                 // font-size px
  f32 line_height = 24;          // px, always resolved
  f32 line_height_ratio = 1.5f;  // > 0: line-height was a number (inherits as the number), 0: a length
  f32 letter_spacing = 0;        // px
  // Text decoration propagates to descendant text in CSS, so it lives with the inherited values.
  Color decoration_color;             // resolved (currentColor substituted)
  f32 decoration_thickness = 0;       // px, 0 = from the font
  f32 underline_offset = 0;           // px, 0 = auto
  Color placeholder = rgb(0x9CA3AF);  // ::placeholder color
  Color selection_bg, selection_fg;   // ::selection, alpha 0 = the platform default
  Color fill;                         // SVG fill, alpha 0 = none (inkwell icons are stroked only)
  Color stroke;                       // SVG stroke (inkwell icons: currentColor, resolved)
  f32 stroke_width = 1.75f;           // in the icon's 24 unit viewBox
  Color caret;                        // caret-color, alpha 0 = auto (the text color)
  Color accent;                       // accent-color (checkboxes, radios, sliders), alpha 0 = auto
  f32 border_spacing_x = 0, border_spacing_y = 0;
};

// Which of the compiler's composed shadows a box-shadow layer comes from. the compiler's box-shadow is
// always the five lists inset-shadow, inset-ring, ring-offset, ring, shadow (the unset ones are
// transparent placeholders), so browsers interpolate a focus ring that appears under a shadow-xs
// against the ring's placeholder: transitions pair layers by source the same way.
enum ShadowSource : u8 {
  ShadowFromShadow,  // shadow-* and arbitrary shadows (the default)
  ShadowFromInsetShadow,
  ShadowFromInsetRing,
  ShadowFromRingOffset,
  ShadowFromRing,
};

struct Shadow {
  f32 x = 0, y = 0, blur = 0, spread = 0;
  Color color;
  bool inset = false;
  u8 source = ShadowFromShadow;  // ShadowSource
};
// box-shadow layers in CSS order: the first paints on top. The compiler composes inset-shadow,
// inset-ring, ring-offset, ring, shadow in that order. Immutable, interned by the style system.
struct ShadowList {
  const Shadow* layers = nullptr;
  u16 count = 0;
};

// background-image: a CSS gradient (the compiler's bg-linear-*, bg-radial and bg-conic with from-*,
// via-* and to-*; bg-[linear-gradient(...)]). The first image in a list paints on top.
//   div("size-24 bg-[linear-gradient(90deg,red,transparent),linear-gradient(blue,blue)] bg-size-[16px_16px]");
// Gradients repeat by default. bg-no-repeat, bg-repeat-x/y and bg-repeat-space/round change tiling.
// bg-clip-text fills descendant glyphs; transition-[background-position] moves the images without layout.
enum class GradientKind : u8 { Linear, Radial, Conic };
// The color space its colors interpolate in (CSS <color-interpolation-method>) and, in polar spaces
// (oklch, hsl), the way hues go around.
enum class ColorSpace : u8 { Srgb, SrgbLinear, Oklab, Oklch, Hsl };
enum class HueMethod : u8 { Shorter, Longer, Increasing, Decreasing };
// The size of a radial gradient's ending shape.
enum class RadialExtent : u8 { FarthestCorner, ClosestSide, ClosestCorner, FarthestSide, Explicit };
struct ColorStop {
  Color color;
  Length pos;  // LenKind::Auto: omitted (spread between its neighbors); conic: percentages of a turn
  // A color outside the sRGB gamut (most of the compiler's oklch() palette) comes clipped in color
  // and exactly here, in Oklab (l, a, b): gradients interpolate the exact color, as browsers do.
  bool exact = false;
  f32 oklab[3] = {};
};
enum class BgRepeat : u8 { Both, None, X, Y, Space, Round };
struct Gradient {
  GradientKind kind = GradientKind::Linear;
  ColorSpace space = ColorSpace::Oklab;
  HueMethod hue = HueMethod::Shorter;
  // Linear to a corner (to top right): its bits, 1 top, 2 right, 4 bottom, 8 left. The gradient line
  // then depends on the box's aspect ratio (perpendicular to the diagonal between the two other
  // corners), else angle gives it.
  u8 corner = 0;
  f32 angle = 180;      // linear: degrees, 0 up, clockwise (to bottom); conic: the start angle (from, CSS's default 0)
  bool circle = false;  // radial: a circle, else an ellipse
  RadialExtent extent = RadialExtent::FarthestCorner;
  Length radius_x, radius_y;  // RadialExtent::Explicit (a circle's in radius_x)
  Length center_x = len_pct(50), center_y = len_pct(50);  // radial and conic: at <position>
  // background-size (bg-size-[...], bg-[length:...]): the image's size, auto the padding box's
  // (a gradient has no intrinsic size).
  Length size_x, size_y;
  const Gradient* above = nullptr;  // image list in paint order, bottom first
  const ColorStop* stops = nullptr;
  u16 count = 0;
  BgRepeat repeat = BgRepeat::Both;
};

// the compiler's translate, rotate and scale properties, applied in that order around the transform
// origin: x' = origin + translate + rotate(scale(x - origin)).
struct Transform {
  Length translate_x = len_px(0), translate_y = len_px(0);  // percentages of the own border box
  f32 scale_x = 1, scale_y = 1;
  f32 rotate = 0;              // degrees, clockwise
  f32 skew_x = 0, skew_y = 0;  // degrees
  Length origin_x = len_pct(50), origin_y = len_pct(50);
};

// CSS object-fit: how an Img's image is sized in its content box (ui/images.h).
enum class ObjectFit : u8 { Fill, Contain, Cover, None, ScaleDown };
struct ObjectPosition {
  Length x, y;
};

enum class Visibility : u8 { Visible, Hidden, Collapse };
enum class PointerEvents : u8 { Auto, None };
enum class UserSelect : u8 { Auto, None, Text, All };
// touch-action: the panning a touch press on the element may start (ui/events.h). Auto: any;
// None: none (the element handles touch itself); PanX, PanY: along that axis only.
enum class TouchAction : u8 { Auto, None, PanX, PanY };
enum class CursorKind : u8 {
  Auto, Default, Pointer, Text, Move, NotAllowed, Wait, Progress, Help, Crosshair, Grab, Grabbing,
  ColResize, RowResize, EwResize, NsResize, NwseResize, NeswResize, EResize, WResize, NResize, SResize,
  ZoomIn, ZoomOut, None,
};

// cubic-bezier(x1, y1, x2, y2). Linear is {0, 0, 1, 1}.
struct Easing {
  f32 x1 = 0.4f, y1 = 0, x2 = 0.2f, y2 = 1;  // the compiler's default timing function
};

// transition-property as bits.
enum TransitionBits : u32 {
  TransitionColor = 1u << 0,  // color
  TransitionBackground = 1u << 1,  // background-color (and gradient stops)
  TransitionBorderColor = 1u << 2,
  TransitionOutlineColor = 1u << 3,
  TransitionDecorationColor = 1u << 4,
  TransitionFillStroke = 1u << 5,
  TransitionOpacity = 1u << 6,
  TransitionShadow = 1u << 7,  // box-shadow (shadows and rings)
  TransitionTransform = 1u << 8,  // transform, translate, scale, rotate
  TransitionFilter = 1u << 9,
  TransitionWidth = 1u << 10,
  TransitionHeight = 1u << 11,
  TransitionPadding = 1u << 12,
  TransitionMargin = 1u << 13,
  TransitionInset = 1u << 14,  // top right bottom left
  TransitionRadius = 1u << 15,
  TransitionBackgroundPosition = 1u << 16,
  TransitionAll = 0xFFFFFFFFu,
};

// Keyframe animations: the compiler's (spin, ping, pulse, bounce) and animation presets's (animate-in and
// animate-out with fade, zoom, slide and spin parameters, accordion and collapsible height, caret
// blink) that inkwell ui uses.
enum class AnimationName : u8 {
  None, Spin, Ping, Pulse, Bounce, Enter, Exit, AccordionDown, AccordionUp, CollapsibleDown, CollapsibleUp,
  CaretBlink,
  Shimmer,  // background-position from 100% to 0% (a band of a wide gradient sweeping across text)
};
// animation-fill-mode: whether the keyframes apply before the start (during the delay) and after
// the end.
enum class AnimationFill : u8 { None, Forwards, Backwards, Both };
// animation-direction.
enum class AnimationDirection : u8 { Normal, Reverse, Alternate, AlternateReverse };
struct Animation {
  AnimationName name = AnimationName::None;
  AnimationFill fill : 2 = AnimationFill::None;
  AnimationDirection direction : 2 = AnimationDirection::Normal;
  u16 iterations = 1;  // 0 = infinite
  f32 duration_ms = 150;
  f32 delay_ms = 0;
  Easing easing;
  // Enter: the state animated from. Exit: the state animated to.
  f32 opacity = 1, scale = 1, rotate = 0;
  Length translate_x = len_px(0), translate_y = len_px(0);
};

// When a scroll container's scrollbars show (scrollbar-show-*). Hover: while the pointer is over the
// container, while it scrolls or a thumb is dragged, and for ScrollbarStyle::delay_ms after.
// Scroll: while it scrolls or a thumb is dragged (and the
// pointer is over a shown scrollbar), then for delay_ms. Auto: whenever the content overflows.
// Always: always, also without overflow (the track without a thumb).
enum class ScrollbarShow : u8 { Hover, Scroll, Auto, Always };
// The states a scrollbar's looks have (ScrollbarStyle arrays): normal, hovered (the pointer is over
// that scrollbar: scrollbar-hover: variants), active (its thumb is dragged: scrollbar-active:).
enum ScrollbarState : u8 { ScrollbarNormal, ScrollbarHovered, ScrollbarActive };
// Thickness of scrollbar-auto (the default) and scrollbar-thin.
constexpr f32 kScrollbarAutoSize = 10, kScrollbarThinSize = 6;

// The scrollbars of a scroll container (scrollbar-* utilities; paint.h draws them, events.h drives
// them): every scroll container has them, also text areas. Overlay scrollbars by default (the component's
// ScrollArea look: a 10 px track, a rounded thumb inset 1 px, 2 px on the content side, shown on
// hover). Sides are those of the vertical scrollbar, at the right edge: top is where its track
// starts, bottom where it ends, right its outer side (the container's edge), left its inner side
// (the content). The horizontal scrollbar, at the bottom edge, uses them transposed (top and left,
// right and bottom swap), so one set of values styles both alike.
struct ScrollbarStyle {
  // Thickness per state and axis: [state][0] the horizontal scrollbar's height, [state][1] the
  // vertical scrollbar's width (scrollbar-thin, scrollbar-w-*, scrollbar-h-*). Only the normal
  // thickness reserves gutters; a hovered scrollbar grows toward the content.
  f32 size[3][2] = {{10, 10}, {10, 10}, {10, 10}};
  // Colors per state (scrollbar-thumb-*, scrollbar-track-*). A thumb whose bit in thumb_set is
  // clear has the PaintContext's default color.
  Color thumb[3];
  Color track[3];
  Color corner;  // where the two scrollbars meet (scrollbar-corner-*)
  ScrollbarGutter gutter = ScrollbarGutter::Overlay;
  f32 gutter_size(u32 axis) const {
    return hidden & (1u << axis) ? 0 : size[0][axis] + margin[SideLeft] + margin[SideRight];
  }
  u8 thumb_set = 0;  // bit per state
  u8 hidden = 0;     // bit 0: the horizontal scrollbar is hidden, bit 1: the vertical (still scrollable)
  ScrollbarShow show = ScrollbarShow::Hover;
  f32 thumb_radius = 1e9f;  // rounded-full (paint clamps)
  f32 track_radius = 0;
  f32 padding[4] = {1, 1, 1, 2};  // the thumb's inset in the track (Side order, vertical terms)
  f32 margin[4] = {};             // the track's inset from the scrollport's edges (Side order)
  f32 min_thumb = 18;             // minimum thumb length
  f32 fade_ms = 0;     // showing and hiding fade, and size and color changes between states
  f32 delay_ms = 600;  // how long scrollbars stay after scrolling or the pointer leaving
};

struct Style {
  LayoutStyle layout;
  const ShadowList* shadows = nullptr;  // null: none
  const Gradient* gradient = nullptr;   // background-image, over the background color; null: none
  TextStyle text;  // inherited

  // Inherited, not text.
  CursorKind cursor = CursorKind::Auto;
  Visibility visibility = Visibility::Visible;
  PointerEvents pointer_events = PointerEvents::Auto;

  // Not inherited.
  Color background;
  Color border_color[4];  // top right bottom left
  LineStyle border_style = LineStyle::Solid;  // no visible border until an edge has width
  f32 radius[4] = {};  // px, top-left top-right bottom-right bottom-left (rounded-full: huge, paint clamps)
  f32 opacity = 1;
  LineStyle outline_style : 4 = LineStyle::None;
  u8 scroll_fade : 4 = 0;  // 1 << Side, only on scrollable axes; drawn inside the padding box
  bool z_auto : 1 = true;
  bool clip_all : 1 = false;  // clipped to nothing (sr-only)
  bool field_sizing_content : 1 = false;  // inputs and textareas size to their content
  bool bg_clip_text : 1 = false;  // background-clip: text: the background fills the glyphs, not the box
  TouchAction touch_action : 2 = TouchAction::Auto;  // the pans a touch press may start
  bool isolate = false;  // isolation: isolate (a stacking context)
  ObjectFit object_fit = ObjectFit::Fill;
  f32 outline_width = 0, outline_offset = 0;
  Color outline_color;
  bool has_transform = false;  // transform differs from the identity
  // text_box_trim shares user_select's byte (read only by selection and the cursor), next to the
  // text_overflow and line_clamp bytes text_params reads: bytes 513 to 515 of 712. In the bit
  // fields above (byte 497) it could take a cache line of its own: for a Style that starts on a
  // line, text_params read 4 of its lines (5 to 8, with text fields at bytes 372 to 399), not 3.
  // 4 bits each, so no bit of the byte is unused: at 2 bits each, every new Style read the byte
  // back to keep the 4 unused bits, and zeroing its bytes 498 to 523 took 5 stores, not 2.
  UserSelect user_select : 4 = UserSelect::Auto;
  TextBoxTrim text_box_trim : 4 = TextBoxTrim::None;  // the ends of the element's own text box trimmed
  TextOverflow text_overflow = TextOverflow::Clip;
  u8 line_clamp = 0;  // 0 = none
  Transform transform;
  i32 z_index = 0;
  f32 blur = 0;           // filter: blur(px)
  f32 backdrop_blur = 0;  // backdrop-filter: blur(px)
  u32 transition_props = 0;  // TransitionBits
  f32 transition_ms = 150;
  f32 transition_delay_ms = 0;
  Easing transition_easing;
  Animation animation;
  const ScrollbarStyle* scrollbar = nullptr;  // interned; null uses overlay defaults
  const ObjectPosition* object_position = nullptr;  // interned; null means centered
  const ObjectPosition* bg_position = nullptr;  // independent of background-image; null: 0% 0%
  Length bg_x() const { return bg_position ? bg_position->x : len_pct(0); }
  Length bg_y() const { return bg_position ? bg_position->y : len_pct(0); }
  Length object_x() const { return object_position ? object_position->x : len_pct(50); }
  Length object_y() const { return object_position ? object_position->y : len_pct(50); }
};

}  // namespace iw::ui
