#pragma once
// Utility class compiler. A class string ("inline-flex h-9 px-4 hover:bg-primary/90
// [&_svg]:size-4") compiles once into a ClassSet: rules (a selector compiled from the variant chain
// plus the declarations of the utility), sorted in the order the compiler's generated CSS would apply
// them. classes_compile caches every distinct string, so the steady state is a hash lookup.
// Put "typeset" on a container to style its semantic descendants without changing the reset:
// el(Tag::Article, "typeset", el(Tag::H2, "", "Assembly notes"), el(Tag::P, "", "Start here."))
// The preset contributes low-priority rules; a child's own utilities take precedence.
//
// The compiler supports dark mode, data-state shorthands and animation presets. Within one variant
// chain, a later class removes earlier classes from conflicting groups ("px-4 p-2" keeps p-2).
// The surviving declarations apply in CSS order
// ("p-2 px-4": px-4 wins on x). Across variant chains the CSS order decides, so
// "dark:hover:bg-input/50" beats "dark:bg-input/30" and "hover:bg-accent"; important wins over normal.
//
// Unknown utilities are ignored and counted (logged once per class string in debug builds).
// Accepted but ignored (no effect on Style): resize, scroll margin/padding/behavior, snap,
// touch-pinch-zoom (the other touch-* classes set Style::touch_action), will-change, overscroll,
// list images, contain, appearance, background images other than gradients, background repeat,
// origin and attachment, masks, filters other than blur, text shadows and shimmer.
// ClassSet::ignored counts them.
//
// On a scrollport, "overflow-auto scroll-fade" fades the edges with more content beyond them.
// Choose all edges (scroll-fade), one axis (-x/-y), one edge (-t/-r/-b/-l/-s/-e), or -none.
// Each band blends to the nearest solid background (canvas if none); use an opaque background
// for a specific surface color. This is a painted cue, not an alpha mask of an image backdrop.
// Unsupported selectors compile to rules that never match (ClassSet::unsupported counts them).
//
// Scrollbars (ScrollbarStyle): scrollbar-auto / -thin / -none, scrollbar-thumb-<color>,
// scrollbar-track-<color> and scrollbar-gutter-auto / -stable / -both, plus this library's:
// scrollbar-overlay (the default gutter mode), scrollbar-x-none / -y-none (one axis hidden) and
// scrollbar-x-auto / -y-auto, scrollbar-w-<n> / -h-<n> / -size-<n> (vertical, horizontal, both
// thicknesses, spacing scale or [len]), scrollbar-corner-<color>, scrollbar-thumb-rounded[-<r>] and
// scrollbar-track-rounded[-<r>], scrollbar-p[xytrbl]-<n> (thumb inset in the track) and
// scrollbar-m[xytrbl]-<n> (track inset from the edges), scrollbar-thumb-min-<n>,
// scrollbar-show-hover / -scroll / -auto / -always, scrollbar-duration-<ms> (fades) and
// scrollbar-delay-<ms> (auto hide), and no-scrollbar (scrollbar-none: hide the parts, not scrolling).
// Press a track to page by one client extent; drag a thumb from its grab point. The variants scrollbar-hover:
// and scrollbar-active: style a scrollbar while the pointer is over it and while its thumb is
// dragged (they only apply to scrollbar utilities); hover: stays the container's hover, like
// standard utilities. Scrollbar properties are not inherited (CSS inherits scrollbar-color).
//
// A compiled set lives while something references it (classes_retain: the cascade does for elements
// and its cache); classes_sweep frees the sets nothing references that no classes_compile returned
// since the previous sweep (the cascade sweeps above its memory budget). Not thread-safe: use from
// the UI thread.
#include "ui/dom.h"
#include "ui/theme.h"

namespace iw::ui {

// Memory the class compiler and the CSS value parsers allocate into: a list of chunks freed at once.
// Each class set owns one; the cascade gives each custom property value it parses one.
struct ClassMemory {
  void* chunks = nullptr;
  usize used = 0, cap = 0;  // in the newest chunk
  usize bytes = 0;          // all chunks
};
// Makes the parsers allocate into m (null: memory that lives as long as the process). Returns the
// previous target.
ClassMemory* classes_memory_target(ClassMemory* m);
void classes_memory_free(ClassMemory* m);

// ---------------------------------------------------------------------------------------------
// Properties

// Everything a declaration can set. Each property cascades on its own: the last declaration in
// cascade order wins (the compiler's --iw-* variables are properties too, they feed the composed
// box-shadow, translate, scale, transform, filter, line-height and animation values).
enum class Prop : u8 {
  // Layout (not inherited)
  Display, Position, BoxSizing, FlexDirection, FlexWrap, JustifyContent, AlignItems, AlignSelf, AlignContent,
  JustifyItems, JustifySelf, OverflowX, OverflowY, GridAutoFlow, Width, Height, MinWidth, MinHeight, MaxWidth,
  MaxHeight, AspectRatio, InsetTop, InsetRight, InsetBottom, InsetLeft, MarginTop, MarginRight, MarginBottom,
  MarginLeft, PaddingTop, PaddingRight, PaddingBottom, PaddingLeft, BorderTopWidth, BorderRightWidth,
  BorderBottomWidth, BorderLeftWidth, RowGap, ColumnGap, FlexGrow, FlexShrink, FlexBasis, Order,
  GridTemplateColumns, GridTemplateRows, GridAutoColumns, GridAutoRows, GridColumnStart, GridColumnEnd,
  GridRowStart, GridRowEnd,
  // Inherited
  Color, FontFamily, FontWeight, FontStyle, FontVariantNumeric, TextAlign, TextTransform, WhiteSpaceCollapse,
  TextWrapMode, WordBreak, OverflowWrap, FontSize, LineHeight, LetterSpacing, TextDecorationThickness,
  TextUnderlineOffset, Fill, Stroke, StrokeWidth, CaretColor, AccentColor, SelectionBackground, SelectionColor,
  ListStyleType, ListStylePosition, BorderCollapse, BorderSpacingX, BorderSpacingY, CaptionSide, TextBoxEdge, Cursor,
  Visibility, PointerEvents,
  // Not inherited
  TextDecorationLine, TextDecorationStyle, TextDecorationColor, PlaceholderColor, BackgroundColor, BackgroundImage,
  BackgroundClip, BackgroundRepeat, BackgroundSizeX, BackgroundSizeY, BackgroundPositionX, BackgroundPositionY, BorderTopColor,
  BorderRightColor, BorderBottomColor, BorderLeftColor, BorderStyle, RadiusTopLeft, RadiusTopRight,
  RadiusBottomRight, RadiusBottomLeft, BoxShadow, Opacity, OutlineStyle, ScrollFade, OutlineWidth, OutlineOffset, OutlineColor,
  Translate, Scale, Rotate, Transform, TransformOriginX, TransformOriginY, ZIndex, Isolation, ClipPath,
  UserSelect, TouchAction, TextOverflow, LineClamp, TextBoxTrim, FieldSizing, ObjectFit, ObjectPositionX, ObjectPositionY,
  Filter, BackdropFilter,
  TransitionProperty,
  TransitionDuration, TransitionDelay, TransitionTiming, Animation, AnimationDuration, AnimationDelay,
  AnimationTiming, AnimationIterations, AnimationFill, AnimationDirection, ContainerType, Content,
  VerticalAlign, TableLayout,
  // Scrollbars (ScrollbarStyle, not inherited). The *Hover and *Active properties are what the
  // scrollbar-hover: and scrollbar-active: variants make of the others.
  ScrollbarWidth, ScrollbarWidthHover, ScrollbarWidthActive, ScrollbarSizeX, ScrollbarSizeY, ScrollbarSizeXHover,
  ScrollbarSizeYHover, ScrollbarSizeXActive, ScrollbarSizeYActive, ScrollbarThumb, ScrollbarThumbHover,
  ScrollbarThumbActive, ScrollbarTrack, ScrollbarTrackHover, ScrollbarTrackActive, ScrollbarCorner,
  ScrollbarThumbRadius, ScrollbarTrackRadius, ScrollbarPaddingTop, ScrollbarPaddingRight, ScrollbarPaddingBottom,
  ScrollbarPaddingLeft, ScrollbarMarginTop, ScrollbarMarginRight, ScrollbarMarginBottom, ScrollbarMarginLeft,
  ScrollbarThumbMin, ScrollbarShow, ScrollbarDuration, ScrollbarDelay, ScrollbarHideX, ScrollbarHideY,
  ScrollbarGutter,
  // the compiler's registered custom properties (not inherited)
  UtilityBorderStyle, UtilityOutlineStyle, UtilityShadow, UtilityShadowColor, UtilityShadowAlpha, UtilityInsetShadow, UtilityInsetShadowColor,
  UtilityInsetShadowAlpha, UtilityRingShadow, UtilityRingColor, UtilityRingInset, UtilityRingOffsetWidth, UtilityRingOffsetColor,
  UtilityRingOffsetShadow, UtilityInsetRingShadow, UtilityInsetRingColor, UtilityTranslateX, UtilityTranslateY, UtilityScaleX, UtilityScaleY,
  UtilitySkewX, UtilitySkewY, UtilityDuration, UtilityEase, UtilityLeading, UtilitySpaceXReverse, UtilitySpaceYReverse, UtilityDivideXReverse,
  UtilityDivideYReverse, UtilityEnterOpacity, UtilityEnterScale, UtilityEnterRotate, UtilityEnterTranslateX, UtilityEnterTranslateY,
  UtilityExitOpacity, UtilityExitScale, UtilityExitRotate, UtilityExitTranslateX, UtilityExitTranslateY, UtilityAnimationDuration,
  UtilityAnimationDelay, UtilityAnimationIterations, UtilityAnimationFill, UtilityAnimationDirection, UtilityBlur, UtilityBackdropBlur,
  UtilityGradientPosition, UtilityGradientFrom, UtilityGradientVia, UtilityGradientTo, UtilityGradientFromPosition, UtilityGradientViaPosition,
  UtilityGradientToPosition, UtilityGradientStops, UtilityGradientViaStops,
  // A custom property (--name, inherited): Decl::var is its id, Decl::text its CSS text.
  Custom,
  Count,
};
constexpr u32 kPropCount = (u32)Prop::Count;
constexpr bool prop_inherited(Prop p) { return p >= Prop::Color && p <= Prop::PointerEvents; }

// ScrollFade keywords: physical sides use 1 << Side; resolve the logical sides in the cascade.
constexpr u8 kFadeStart = 16, kFadeEnd = 32;

// ---------------------------------------------------------------------------------------------
// Values

// A length as a linear combination of units (calc() of sums and scalar products folds into one),
// resolved by the cascade: em against the font size, vw/vh against Document::viewport. pct stays a
// percentage for layout. Plain numbers use px.
struct LinLen {
  f32 px = 0, pct = 0, em = 0, vw = 0, vh = 0;
  bool percent_term = false;  // preserve the unit through folding and var() even for 0%
};
inline bool operator==(LinLen a, LinLen b) {
  return a.px == b.px && a.pct == b.pct && a.em == b.em && a.vw == b.vw && a.vh == b.vh &&
         (a.pct != 0 || a.percent_term == b.percent_term);
}
inline LinLen lin_add(LinLen a, LinLen b, f32 s = 1) {
  return {a.px + s * b.px, a.pct + s * b.pct, a.em + s * b.em, a.vw + s * b.vw, a.vh + s * b.vh,
          a.percent_term || b.percent_term || a.pct != 0 || b.pct != 0};
}
inline LinLen lin_scale(LinLen a, f32 s) {
  return {a.px * s, a.pct * s, a.em * s, a.vw * s, a.vh * s, a.percent_term || a.pct != 0};
}

// Custom property names are interned to small ids (var_id("--sidebar-width")).
u16 var_id(Str name);
Str var_name(u16 id);
// The inkwell ui theme token a custom property names (its index in ui_tokens()), or -1.
i32 var_token(u16 id);
// The bit of a custom property in the read bloom filters (ClassSet::var_bloom): 0 for theme tokens
// (nearly every element reads them, so their changes are handled apart). The the reference anchored variables
// have bits no other variable shares (ui/overlay.cpp anchored_reads).
u64 var_bloom_bit(u16 id);
// The default value of a custom property: the token's light and dark values, or the utility theme
// variable. Returns the count (0 to 2).
u32 var_default_texts(u16 id, Str out[2]);

enum class ColorKind : u8 {
  Fixed,    // `fixed`
  Current,  // currentColor
  Var,      // var(--name[, fallback])
  Inherit,  // the parent's value of the same property
  Unset,    // nothing (invalid at computed value time): the property's initial or inherited value
  Mix,      // color-mix(in oklab, fallback[0], fallback[1] mix%): `var` is the space (0 oklab, 1 srgb)
  VarAlpha, // fallback[0] at the opacity in variable `var` (bg-primary/(--x)): a CSS percentage;
            // `mix` is the var() fallback as a factor, < 0 when there is none
};
// A color value with an alpha factor (opacity modifiers: bg-primary/90 is var(--primary) at 0.9).
struct ColorVal {
  ColorKind kind = ColorKind::Fixed;
  u8 utility_alpha = 0;  // also multiply by --iw-shadow-alpha (1) or --iw-inset-shadow-alpha (2)
  u16 var = 0;      // Var, VarAlpha: the variable; Mix: 1 in sRGB; Fixed: its exact color (color_exact), 0 none
  Color fixed;
  f32 alpha = 1;
  f32 mix = 0;  // Mix: the weight of the second color
  const ColorVal* fallback = nullptr;  // Var: used when the variable is missing or not a color; Mix: the two colors
};

// The exact Oklab (l, a, b) of fixed colors outside the sRGB gamut (the compiler's oklch() palette is
// mostly Display P3), which ColorVal::fixed clips: gradients interpolate them, as browsers do.
// Interned: color_exact_id returns the same id (from 1) for the same color, 0 when the table is
// full; color_exact(id) its components.
u16 color_exact_id(const f32 (&lab)[3]);
const f32* color_exact(u16 id);

// calc() / min() / max() / clamp() / var() of lengths and numbers that cannot fold at compile time.
enum class ExprOp : u8 { Const, Var, Add, Sub, Mul, Div, Min, Max, Clamp };
struct Expr {
  ExprOp op = ExprOp::Const;
  bool number = false;  // Const: a plain number
  u16 var = 0;          // Var: the custom property (a: the fallback, may be null)
  LinLen len;           // Const
  const Expr* a = nullptr;
  const Expr* b = nullptr;
  const Expr* c = nullptr;
};

// A box-shadow layer list (the value of --iw-shadow, --iw-inset-shadow or an arbitrary shadow).
struct ShadowLayer {
  f32 x = 0, y = 0, blur = 0, spread = 0;
  ColorVal color;
  bool inset = false;
  bool replaceable = false;  // the color is var(--iw-shadow-color, color): shadow-<color> replaces it
};
struct ShadowValue {
  const ShadowLayer* layers = nullptr;
  u16 count = 0;
};

enum class DeclKind : u8 {
  Keyword,   // kw: the property's enum value (Display, Align, LineStyle...) or a Prop-specific code
  Number,    // num
  Length,    // len, LenKind in kw (Fixed, Auto, MinContent, MaxContent, FitContent, None)
  Color,     // color
  Expr,      // expr: a length or number computed by the cascade
  Shadows,   // shadows
  Tracks,    // tracks (interned)
  Line,      // line
  Easing,    // easing
  Text,      // text: custom property values, content
  Composed,  // the compiler's composition of --iw-* variables (box-shadow, translate, scale, transform, filter,
             // background-image)
  VarOr,     // a --iw-* variable with a fallback: line-height var(--iw-leading, num), durations, easings
  Inherit,   // the CSS-wide keyword inherit
  Initial,   // the CSS-wide keyword initial
  CssVar,    // var(--x) parsed where it is used (times, easings): `var` is the custom property, `text`
             // its fallback (empty when none)
};

// Keyword codes for properties without a Style enum.
// background-image: the kind of a Composed declaration (the compiler's gradients: Decl::text holds the
// fallback of var(--iw-gradient-stops, ...)), or KwNone for none. --iw-gradient-stops: which value
// it holds; --iw-gradient-via-stops: set or initial.
enum : u8 { KwImageLinear = 1, KwImageRadial = 2, KwImageConic = 3 };
enum : u8 { KwStopsOrDefault = 1, KwStopsVia = 2 };

enum : u8 {
  KwNone = 0,
  KwBolder = 1,   // font-weight: bolder (strong)
  KwLighter = 2,
  KwInset = 1,    // --iw-ring-inset: inset
  KwComposed = 1, // container-type: inline-size / size
  KwSize = 2,
  KwListItem = 0x80,  // display: list-item is (u8)Display::Block | KwListItem (LayoutStyle::list_item)
};
// scrollbar-width (Prop::ScrollbarWidth*).
enum : u8 { KwScrollbarAuto = 0, KwScrollbarThin = 1, KwScrollbarNone = 2 };

struct Decl {
  Prop prop = Prop::Display;
  DeclKind kind = DeclKind::Keyword;
  u8 kw = 0;
  u8 flags = 0;  // DeclFlag bits
  u16 var = 0;   // Custom: the property id
  union {
    f32 num;
    LinLen len;
    ColorVal color;
    const Expr* expr;
    ShadowValue shadows;
    const TrackList* tracks;
    GridLine line;
    Easing easing;
    Str text;
  };
  Decl() : len() {}
  bool inherits() const { return kind == DeclKind::Inherit || (kind == DeclKind::Color && color.kind == ColorKind::Inherit); }
};
enum DeclFlag : u8 {
  DeclSpaceStart = 1,  // space-x/y: margin = value * --iw-space-*-reverse
  DeclSpaceEnd = 2,    // margin = value * (1 - --iw-space-*-reverse)
  DeclDivideStart = 4, // divide-x/y widths, same pattern with --iw-divide-*-reverse
  DeclDivideEnd = 8,
  // A logical (inline-start or inline-end) property compiled for left to right: in a right to left
  // element the cascade applies it to the other side (left and right, and the corners, swap):
  // ps, pe, ms, me, start-*, end-*, inset-s/e, border-s/e, rounded-s/e/ss/se/es/ee, space-x, divide-x.
  DeclInline = 16,
};

// ---------------------------------------------------------------------------------------------
// Selectors

enum class Combinator : u8 { Descendant, Child, Next, Subsequent };
enum class AttrOp : u8 { Exists, Equals, Includes, DashMatch, Prefix, Suffix, Substring };
enum class MediaFeature : u8 {
  MinWidth,       // viewport width >= value
  MaxWidth,       // viewport width < value
  ReducedMotion,  // prefers-reduced-motion: reduce (value 1) / no-preference (value 0)
  Portrait,       // value 1: portrait, 0: landscape
  CoarsePointer,  // pointer: coarse (value 1) / fine (value 0)
  Never,          // print, forced colors...: false on screen
};

struct SelList;

enum class CondKind : u8 {
  State,      // (el->state & bits) == bits
  NotState,   // (el->state & bits) == 0 (enabled, optional, read-write...)
  Attr,       // attribute test (attr name "class" tests the class string)
  Class,      // has the class token
  Tag,        // el->tag == tag
  Nth,        // structural: an+b among siblings (of the same tag), from the start or the end
  Empty,      // no children
  Self,       // `&` inside a nested selector: true (it is the element being matched)
  Not,        // matches none of list
  Is,         // matches one of list (:is, :where and relations like `.group:hover &`)
  Has,        // an element related by the relative selectors in list matches
  Dark,       // the element or an ancestor has the class `dark` (the component's dark variant)
  Dir,        // direction: value 1 = rtl, 0 = ltr (dir attributes up the tree, default ltr)
  Media,      // a media query
  Container,  // a container query against the nearest container (named: text) from the last layout
  Never,      // an unsupported selector: never matches
};
struct Cond {
  CondKind kind = CondKind::Never;
  u8 op = 0;     // AttrOp, MediaFeature; Nth: bit 0 from the end, bit 1 of type; Container: 0 min, 1 max
  u8 flags = 0;  // Attr: 1 = case-insensitive value
  Tag tag = Tag::Div;
  u32 bits = 0;  // State bits
  i32 a = 0, b = 0;  // Nth; Has: a = 1 + its index among the :has() of the set's own rules (32 at most), else <= 0
  f32 num = 0;       // Media / Container value (px)
  Str name, value;   // Attr name and value, Class token, Container name
  const SelList* list = nullptr;
};
// A compound selector: conditions on one element.
struct Compound {
  const Cond* conds = nullptr;
  u16 count = 0;
};
// A complex selector: compounds joined by combinators, the subject last. A relative selector
// (inside :has) has `lead`: the combinator from the anchor element to parts[0].
struct Complex {
  const Compound* parts = nullptr;
  const Combinator* combs = nullptr;  // count - 1 combinators: combs[i] joins parts[i] and parts[i + 1]
  u16 count = 0;
  bool relative = false;
  Combinator lead = Combinator::Descendant;
};
struct SelList {
  const Complex* items = nullptr;
  u16 count = 0;
};

// ---------------------------------------------------------------------------------------------
// Rules and class sets

// The pseudo-element a rule styles. ::marker rules (marker:) style list items' markers.
enum class Pseudo : u8 { None, Before, After, Marker };

// Sort key for a variant in the generated stylesheet.
struct VariantKey {
  u16 order = 0;   // registration order of the variant root (0xFFFF: arbitrary variant)
  u8 kind = 0;     // 0 static, 1 functional, 2 compound, 3 arbitrary
  bool arbitrary_value = false;
  f32 breakpoint = 0;  // breakpoint and container groups compare by value
  bool by_value = false;
  i8 value_dir = 1;    // +1 ascending, -1 descending (max-*)
  Str value;           // functional value, arbitrary selector
  Str modifier;        // compound modifier (group/name)
  const VariantKey* inner = nullptr;
};
// the compiler's order of two variants: < 0, 0, > 0.
i32 compare_variants(const VariantKey& a, const VariantKey& b);

// One rule: the declarations of one or more classes with the same selector, in cascade order.
struct Rule {
  // Conditions on the element that has the class (the owner).
  Compound owner;
  // Hops from the owner to the element the rule styles: none for most rules, one descendant hop
  // for [&_svg], one child hop for *: and space-x...
  const Combinator* path_combs = nullptr;
  const Compound* path = nullptr;
  u8 path_len = 0;
  Pseudo pseudo = Pseudo::None;
  bool important = false;
  bool viewport_units = false;  // a declaration's value uses vw / vh (directly or in an expression)
  u32 specificity = 0;  // a << 20 | b << 10 | c
  // the compiler's order (for merging with other class sets' rules): the distinct variants of the chain
  // sorted descending, then the property sort of the first class.
  const VariantKey* const* variants = nullptr;
  u8 variant_count = 0;
  u8 prop_count = 0;     // declarations counted by the compiler's sort (most first)
  const u16* prop_order = nullptr;  // indices in the compiler's property order list, ascending
  u8 prop_order_count = 0;
  Str name;  // the first class (the last tie breaker)
  const Decl* decls = nullptr;
  u16 decl_count = 0;
};

// Dependencies of a class set, for incremental restyling (cascade.h).
enum ClassDep : u32 {
  DepSelfState = 1u << 0,    // rules test the element's own State bits (self_state)
  DepSelfAttrs = 1u << 1,    // rules test the element's attributes or class string
  DepPosition = 1u << 2,     // first/last/only/nth/of-type/empty
  DepAncestors = 1u << 3,    // group-*, in-*, [.x_&], ancestors' attributes or state
  DepSiblings = 1u << 4,     // peer-*, [.x+&]
  DepDescendants = 1u << 5,  // has-*, :has()
  DepDark = 1u << 6,         // dark:
  DepViewport = 1u << 7,     // breakpoints, orientation
  DepContainer = 1u << 8,    // @container queries
  DepMedia = 1u << 9,        // motion, pointer preferences
  DepDir = 1u << 10,         // ltr: / rtl:
  DepViewportUnits = 1u << 11,  // values in vw / vh
  DepContributes = 1u << 12,    // rules style descendants ([&_svg], *:, space-x, divide-y...)
  DepParentStyle = 1u << 13,    // `inherit` on a property that does not inherit (rounded-[inherit])
};

// Hash of a class token: ClassSet::token_bloom has bit (hash & 63) of each token, and Class
// conditions keep the hash of their name in Cond::bits (a fast "has no such class").
inline u32 class_token_hash(Str token) {
  u64 h = hash_bytes(token.ptr, token.len());
  return (u32)(h ^ (h >> 32));
}

struct ClassSet {
  Str source;  // the class string (owned copy)
  const Str* tokens = nullptr;  // every class token, utilities or not (group, peer, dark, markers)
  u16 token_count = 0;
  u64 token_bloom = 0;  // bit (class_token_hash(token) & 63) of each token
  // Rules styling the element itself (owner == target), and rules styling other elements
  // (descendants, children), each in cascade order: normal before important, then specificity,
  // then the compiler's CSS order. The optional fixed Typeset defaults follow the author contributions.
  const Rule* rules = nullptr;
  u16 rule_count = 0;
  const Rule* contrib = nullptr;
  u16 contrib_count = 0;
  u16 author_contrib_count = 0;  // [0, author_contrib_count) is the author rule range
  u32 deps = 0;        // ClassDep bits
  u32 self_state = 0;  // State bits the rules test on the element itself
  u32 other_state = 0; // State bits the rules test on other elements (group, peer, has...)
  bool dark = false;   // has the class `dark` (starts the dark theme tokens)
  bool container = false;  // @container: a query container
  Str container_name;
  // Custom properties the declarations read (var() in values, including the values of the
  // custom properties the set declares, and what the defaults of those read in turn), sorted, for
  // the rules styling the element itself and for the contributed rules; the bloom filters have
  // var_bloom_bit() of each.
  const u16* var_reads = nullptr;
  u16 var_read_count = 0;
  const u16* contrib_var_reads = nullptr;
  u16 contrib_var_read_count = 0;
  u64 var_bloom = 0, contrib_var_bloom = 0;
  u16 utilities = 0;   // classes that compiled to declarations
  u16 unknown = 0;     // classes that are neither utilities nor known markers
  u16 ignored = 0;     // accepted utilities without effect on Style (see the list above)
  u16 unsupported = 0; // classes whose variant chain has an unsupported selector (never match)
  u16 merged = 0;      // classes removed by class merge conflict resolution
  // Lifetime (classes_retain / classes_release / classes_sweep).
  mutable u32 refs = 0;
  mutable u32 used = 0;  // sweep epoch of the last classes_compile that returned it
  ClassMemory memory;    // everything the set points to (the ClassSet itself included)
};

// Compiles a class string (cached: the same string returns the same ClassSet, a hash lookup after
// the first call; a literal (checked, hashed at compile time: ui/class_check.h) skips the hash and,
// once seen, the comparison). Never null; an empty string has no rules.
const ClassSet* classes_compile(Classes class_string);

// Every static utility name (`items-center`, `hidden`...): the compile-time check's tests.
void classes_static_names(Array<Str>* out);

// References keeping a set alive across sweeps.
void classes_retain(const ClassSet* set);
void classes_release(const ClassSet* set);
// Frees the sets nothing references that no classes_compile returned since the previous sweep.
// Returns the bytes freed.
usize classes_sweep();

// The unknown classes of a set (for diagnostics and tests): writes up to max tokens, returns the count.
u32 classes_unknown(const ClassSet* set, Str* out, u32 max);

// Totals over the live sets.
struct ClassStats {
  u32 strings = 0;   // distinct class strings compiled (and not freed)
  u32 rules = 0;
  u32 decls = 0;
  usize bytes = 0;   // memory held by compiled sets
  u32 unknown = 0, ignored = 0, unsupported = 0;
  u32 freed = 0;     // sets freed by sweeps
};
ClassStats classes_stats();

// Debug logs each unknown class string once per component instance, including cache hits.
// Standalone compilation logs when creating the cached set. Tests can turn logging off.
void classes_set_log_unknown(bool on);

// Index of a CSS property in the compiler's property order (property-order.ts), or 0xFFFF.
u16 utility_property_order(Str css_property);

// the compiler's order of two rules (compared when merging rules of different class sets: contributed
// rules with an element's own). Specificity and importance are not part of it.
i32 compare_rules(const Rule& a, const Rule& z);

// CSS value parsing shared with the cascade, which parses custom property values when they are
// used. Results live in the memory target (classes_memory_target).
bool css_parse_color(Str css, ColorVal* out);
// A length, a number or a calc() / min() / max() / clamp() / var() of them; null when invalid.
const Expr* css_parse_length(Str css);
// A <time> ("150ms", "0.2s") in milliseconds.
bool css_parse_time(Str css, f32* ms);
// An <easing-function>: linear, ease, ease-in, ease-out, ease-in-out, cubic-bezier().
bool css_parse_easing(Str css, Easing* out);
// An <angle> in degrees.
bool css_parse_angle(Str css, f32* deg);
// The custom properties a CSS text reads through var() (up to max ids, without duplicates).
void css_text_var_refs(Str text, u16* ids, u32* count, u32 max);
// A <ratio> ("16 / 9", "1.5") as width / height.
bool css_parse_ratio(Str css, f32* ratio);

}  // namespace iw::ui
