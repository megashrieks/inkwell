#pragma once
// Layout: element boxes from computed styles (ui/style.h) with CSS semantics: block flow with
// margin collapsing, a simplified inline formatting context, flexbox, grid, absolute, fixed and
// sticky positioning, scroll containers and intrinsic sizes (min-content, max-content,
// fit-content). Logical px, left to right (the algorithms keep inline-start/end apart from
// left/right so right to left can be added later).
// A percentage flex-basis, including the 0% in flex-1, uses content when the container's main
// size is indefinite. A max-height alone does not make the main size of a column definite.
// A content-sized item can shrink without making its used height a percentage reference for its
// children. Its min/max height limits the final size, not the content basis used for shrinking.
// When fixed min/max width limits pin a column item's width, an aspect ratio can supply its
// definite flex basis. Percentage heights inside it then resolve against its post-flex height.
// A content-sized grid counts the percentage part of a row gap as zero when sizing itself, then
// resolves the gap against its used content height for track sizing and placement. A spanning
// item's contribution includes that gap. Rows with fixed min/max track lengths keep their
// intrinsic sizes and can overflow when flex uses the grid's content basis unchanged. A binding
// flex clamp or a specified height constrains the rows even if it equals that content height.
//
// Incremental: layout() recomputes only what the layout dirty bits (ui/dom.h) mark. Every element
// caches its results under the constraints they were computed for (LayoutCache, allocated on the
// element's first layout), so clean subtrees are skipped and unchanged siblings are reused. A
// change inside a relayout boundary is laid out again inside that box only: its siblings and
// ancestors are not visited unless its baseline or collapsed margins changed and the parent used
// them. Boundaries are boxes whose size cannot depend on their content: fixed px width and height
// (without a content-based minimum in a flex parent), absolutely positioned boxes, and boxes their
// parent sized from outside (a definite width and height under one set of constraints, intrinsic
// sizes never asked). Steady-state layout allocates no heap memory (temporaries live in the
// scratch arena).
//
// What layout writes on every laid out element:
// - rect: the border box relative to the parent's border box. Relative offsets are applied; parent
//   scroll offsets, sticky offsets (layout_sticky_offset) and transforms are not (paint applies
//   them). display: none and display: contents elements get an empty rect at the parent's origin
//   (children of a contents element are relative to that origin, so summing rects still works).
// - baseline: the first baseline from the top of the border box, or the bottom border edge when the
//   box has none.
// - scroll_size and scroll: for scroll containers (overflow hidden, scroll or auto in either axis)
//   the scrollable overflow size measured from the padding box origin (at least the padding box)
//   and the scroll offset clamped to [0, scroll_size - padding box size]. Zero for other elements.
// Elements whose rect, scroll or scroll_size changed get DirtyPaint. Layout dirty bits are cleared,
// except inside display: none subtrees (they are laid out when shown).
//
// Elements: the tree module marks the parent DirtyLayout when it inserts, removes or moves a child
// (a moved subtree keeps its caches and dirty bits), and calls layout_release on every element it
// destroys (it owns a cache). The cascade marks DirtyLayout when an element's layout inputs change;
// what a cache derives from the element's style alone (margins, fixed sizes) is refreshed when the
// style pointer or style_generation() changes (a sweep may give a freed style's address to a new
// one).
//
// Leaves: Text elements are measured with LayoutContext::measure_text; paint lays the text out at
// the content box width of the element's rect (layout's last measurement of it may be cached under
// another width). line-clamp limits lines inside measure_text (layout does not read it). Icon, Img,
// Input and TextArea are replaced elements with a natural size from LayoutContext::natural_size:
// icons default to 24x24 (like the set's width and height attributes: they do not stretch), images
// to 0x0, inputs to 20 * 0.5em by one line height (textareas: two lines); width and height
// properties override them, and a single specified size scales the other one by the aspect ratio
// (text controls have no natural one). Inputs with field-sizing: content take the max-content
// width of their measured text, text areas with it the height of their text wrapped at their used
// content width. A text area's text, measured at its content width, is its scrollable overflow
// (its scroll_size covers the text and the padding below it).
//
// Verified against Chrome: tests/layout/*.html are laid out by headless Edge
// (tools/layout_fixtures.ps1) and every border box must match to 0.01 px, except a few fixtures
// with fractional distributions, where Chrome rounds to 1/64 px (LayoutUnit). Where browsers and
// the specifications differ, layout follows Chrome: flex containers' intrinsic widths add (or take
// the largest of) their items' contributions without flex fractions or flex-basis; margins below
// a last child are dropped when min-height or max-height changes its parent's height; a grid's
// baseline falls back to its first item's border box; distributed alignment (space-around,
// space-evenly) that would overflow falls back to start.
//
// Simplifications (v1), each a known difference from CSS:
// - Inline formatting context: inline-level children flow in lines with wrapping and baseline
//   alignment (LayoutStyle has no vertical-align: everything sits on the baseline). A Text element
//   is one atomic run that wraps inside its own box (measured at the line width); a run that
//   wrapped ends its line. An item that adds no width (an empty text run, a zero-width
//   inline-block) never starts a line (neither by width nor by force) and never lets the next item
//   break before it; a pending forced break waits for the next item that adds width. Splitting
//   text across inline siblings is later work. Inline elements (display: inline) add their inline
//   margins, borders and padding at their edges and their children join the parent's lines; their
//   rect is the bounding box of the lines they span, and a relatively positioned inline element is
//   not a containing block. Block-level descendants of inline elements are laid out as atomic
//   inlines. text-align: justify is start.
// - No table layout (Display has no table values): tables are grids whose rows are display:
//   contents (the component_table_as_grid fixture).
// - Scrollbars overlay the content (take no space) unless the style asks for gutters
//   (ScrollbarStyle::gutter): a gutter is laid out like an extra border inside the border
//   at the right (vertical scrollbar) and bottom (horizontal scrollbar) edges, and the left and top
//   ones with both edges; Auto gutters (classic scrollbars) appear while their axis overflows
//   (overflow: scroll always). A first solve starts without optional gutters, except for an in-flow
//   block whose empty fixed-height rows alone overflow its fixed height: it may start with a right
//   gutter if that cannot grow its border box. A parent that measured its content is measured again.
//   Later layouts start with the last solve's gutters and change them only when overflow flips: an overflowing
//   axis adds its gutter, and gutters a layout from scratch would not add (judged by the content's
//   extent) are dropped. A newly exposed bottom gutter in block flow can be resolved in its
//   subtree alone when its height is known to stay the same, including an auto height already
//   at its unchanged cap. If the retry changes a baseline, its parent reuses the cached subtree.
//   Changed or still content-dependent heights go straight to the parent pass.
//   A gutter whose own axis overflows only without it is kept, and later layouts solve from scratch
//   so it does not flip back and forth. Speculation keeps a gutter while the content overflows with
//   it, even if it would fit without it (text that wraps to one more line beside the gutter): a
//   first layout of the same content has none, as in browsers.
//   Offsets clamp once against final geometry. Only boxed scroll containers keep a scroll-state slot
//   (extent, last committed port and solve flags); it shares the extension pool's chunks. A hidden or
//   flattened scroller releases the slot but retains its last visible gutter decision. No auto
//   scroller means no extra solve pass. Element::gutters records the result;
//   scrollport_local gives the client box.
// - Absolutely positioned boxes are placed in their containing block but rects stay relative to
//   their DOM parent: a scroll container between such a box and its containing block counts it in
//   its scroll_size, and paint must not apply that container's scroll offset to it (nor any
//   ancestor scroll offset to a fixed box). Transforms do not create containing blocks.
// - Intrinsic inline sizes are cached per element without the available block size: column-wrap
//   flex containers and percentage-height content get their intrinsic widths from an unconstrained
//   height. Grid does not remeasure items when row sizes change their min-content contribution;
//   a cyclic row gap reuses the measured contributions. Grid baselines are shared per row only.
// - visibility: collapse behaves as hidden (items keep their space).
//
// layout() is not reentrant: one call at a time, on the UI thread.

#include "ui/dom.h"

namespace iw::ui {

// Width arguments of LayoutContext::measure_text besides a definite width (>= 0).
constexpr f32 kMinContent = -1;  // the narrowest width without overflow (the longest unbreakable run)
constexpr f32 kMaxContent = -2;  // the width without soft wrapping

struct MeasuredText {
  V2 size;           // the text's content box
  f32 baseline = 0;  // first line's baseline from the top
  u32 lines = 0;     // lines shown (a line clamp's hidden lines not counted)
};

// Font metrics of a text style: line struts and the content area of inline elements.
struct StrutMetrics {
  f32 ascent = 0, descent = 0;  // px above and below the baseline, both >= 0
};

// Work counters, accumulated over layout() calls (reset them to measure one call).
struct LayoutStats {
  u64 visits = 0;      // layout requests for an element (cache hits included)
  u64 runs = 0;        // layout algorithm runs (cache misses), each positioning the element's children
  u64 hits = 0;        // requests answered from a cache
  u64 intrinsic_hits = 0, intrinsic_misses = 0;  // min/max-content width queries
  u64 text_measures = 0;  // measure_text calls
  u64 table_models = 0;  // complete table grid builds (intrinsic sizing and placement)
  u64 caches = 0;      // LayoutCache blocks allocated (once per element, never in steady state)
  u64 markers = 0;          // list marker boxes built (display: list-item children showing a marker)
  u64 list_numberings = 0;  // parents numbering their list items (only parents of list items)
  u64 list_item_scans = 0;  // children visited to number list items (linear in the lists' lengths)
  u64 query_width_changes = 0;  // query containers whose settled content width changed
};

struct LayoutContext {
  // Text element: its content size wrapped at `width` (>= 0), or at kMinContent / kMaxContent.
  // Results must be deterministic (layout caches them). The baseline is the same at every width:
  // 3 lines at 80 px and 1 line at kMaxContent report one baseline. A trimmed text (text-box-trim)
  // of more than 65,535 lines places its last baseline as if it had 65,535: at 70,000 lines and a
  // 20 px line height, 65,534 x 20 px below the first.
  Fn<MeasuredText(Element* el, f32 width)> measure_text;
  // Natural content size of an Icon, Img, Input or TextArea element; a zero axis means the default.
  // Optional.
  Fn<V2(Element* el)> natural_size;
  // Metrics of a text style's font: line boxes get a strut of the block's font and line height,
  // inline elements get their content area. Optional: without it lines fit their items exactly.
  Fn<StrutMetrics(const TextStyle& text)> font_metrics;
  // Called for a changed border box size or a changed query-container scrollport. Optional.
  Fn<void(Element* el)> resized;
  LayoutStats* stats = nullptr;  // optional
};

// Lays out the document: everything dirty, against the viewport (doc->viewport is the initial
// containing block and the containing block of fixed boxes). The root element is block-level: auto
// width fills the viewport, auto height fits the content.
void layout(Document* doc, const LayoutContext& ctx);

// Frees the element's layout cache. The tree module calls it for every element it destroys.
void layout_release(Element* el);
// layout_release on every element of the subtree.
void layout_release_tree(Element* root);
// Marks every element of the subtree for layout, for changes that bypass the dirty bits (fonts
// loaded, a new measure_text). layout() then recomputes the subtree.
void layout_invalidate(Element* root);
// The element's Style object changed in place (an animated style, ui/anim.h: layout caches what it
// derives from a style by its address): what the cache derived is recomputed when layout next
// visits the element. Mark it DirtyLayout too when its layout inputs changed.
void layout_style_updated(Element* el);

// Resize observation (what a ResizeObserver does): fn(el) runs at the end of every layout() that
// changed el's border size, effective scrollport or percentage-padding basis since fn last ran (or observation started:
// an element observed before its first layout reports its first box), once per layout, when every
// box is final. It may set state (the frame renders again) but must not change the element tree,
// styles or layout. One observer per element: another fn replaces it (keeping what it saw), a null
// fn stops observing; destroying the element (layout_release) stops it too. Observing costs nothing
// while sizes stay the same; a resize looks its observer up among all of them (keep them few: a
// container, not each of its children).
void layout_observe(Element* el, Fn<void(Element*)> fn);

namespace detail {
struct QueryWidthChange {
  Element* el;
  f32 width;
};
// Frame pipeline only. The caller's scratch scope owns the settled changes and, from new_solve
// on, each container's consumed widths: a change is left out (still committed) when its container
// already consumed that width in this solve with the same outside inputs, or consumed 8 widths.
Slice<const QueryWidthChange> layout_for_queries(Document* doc, const LayoutContext& ctx, bool new_solve);

// Inline-size basis used by layout for this element's percentage padding (zero before layout).
f32 layout_padding_basis(const Element* el);
// Content width from the last settled layout, including the padding used during transitions.
f32 layout_query_width(Element* el);
// Drop the old role's width on removal; a newly active role starts from current geometry.
void layout_query_role_changed(Element* el, bool active);

// Internal controls with non-DOM content can contribute its width on intrinsic cache misses.
// Register after mount or a data change. The element owns the registration until destruction.
void layout_intrinsic_width(Element* el, Fn<f32(Element*)> measure);
}

// Offset to add to a position: sticky element's rect for the current scroll offsets of its
// ancestors (zero for other elements). Paint calls it; layout leaves sticky boxes in place.
V2 layout_sticky_offset(const Element* el);

// True when the element clips its content and can scroll (overflow hidden, scroll or auto).
bool is_scroll_container(const LayoutStyle& s);

}  // namespace iw::ui
