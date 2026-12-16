#pragma once
// The element tree (a small DOM): what the tree module (ui/tree.h) builds from component output,
// and what style (ui/cascade.h), layout (ui/layout.h), paint (ui/paint.h) and events
// (ui/events.h) read and annotate. Elements are persistent across frames; each module keeps its
// results on the element and recomputes only where the dirty bits say so.
//
// This header is the contract between those modules: change it additively only (new fields whose
// defaults keep the old behavior). Fields are grouped by the module that writes them. Element is
// split hot and cold: fields most elements use stay in Element; a field most elements leave at its
// default goes into ElementCold (allocated on first use) behind an accessor pair (x() and set_x(v)).
#include "base/base.h"
#include "platform/platform.h"
#include "text/color_run.h"
#include "ui/class_check.h"
#include "ui/style.h"

namespace iw::ui {

#if IW_DEBUG
namespace detail {
// Inline so a standalone DOM user need not link the component tree.
inline bool ui_thread_bound;
inline thread_local bool owns_ui_thread;
inline void check_ui_thread(const char* operation) {
  if (IW_UNLIKELY(!owns_ui_thread && __atomic_load_n(&ui_thread_bound, __ATOMIC_RELAXED)))
    IW_PANIC("ui: %s called off the UI thread; use platform::post only when the platform main thread owns the UI; "
             "otherwise dispatch to the owning thread", operation);
}
}  // namespace detail
#endif

// HTML-like element kinds. Tags matter to the native reset (display and text),
// to utility variants that match elements (*:[svg], [&_svg]...), to default focusability and
// to accessibility roles.
enum class Tag : u8 {
  Div, Span, Text, Icon, Img, Button, Input, TextArea, Label, A, P, H1, H2, H3, H4, H5, H6,
  Ul, Ol, Li, Nav, Header, Footer, Main, Section, Aside, Article, Form, Fieldset, Legend,
  Table, Caption, THead, TBody, TFoot, Tr, Th, Td, Code, Pre, Kbd, Hr, Strong, Em, Small,
  Blockquote, Dialog,
  Count,
};
// Tag::Text is a text leaf (an HTML text node: no classes of its own in HTML, but ours may carry
// typography classes, like a span). Tag::Icon is an SVG icon leaf (inkwell icons).

// An attribute: "data-state" = "open", "aria-invalid" = "true", "role" = "dialog",
// "disabled" = "" (boolean attributes have empty values), "id", "type", "placeholder"...
// Names starting with "--" are CSS custom properties set inline ("--sidebar-width" = "16rem").
struct Attr {
  Str name;
  Str value;
};

enum class Unit : u8 { Percent };
namespace detail {
struct NumericValue {
  f32 value;
  u16 id;
  bool operator==(const NumericValue& o) const { return id == o.id && value == o.value; }
};
struct NumericData {
  Array<NumericValue> values;
  const Style* styles[2] = {};
  u32 snapshot_bytes = 0;
};
}  // namespace detail

// Pseudo-class state. Hover, active and the focus bits are maintained by the events module; the
// tree module derives disabled, checked, read-only, required, open and inert from attributes;
// inputs maintain placeholder-shown.
enum State : u32 {
  StateHover = 1u << 0,          // the pointer is over the element or a descendant
  StateActive = 1u << 1,         // pressed: pointer down on it or a descendant, until release
  StateFocus = 1u << 2,
  StateFocusVisible = 1u << 3,   // focused, and the focus should be shown (keyboard, text inputs)
  StateFocusWithin = 1u << 4,    // the element or a descendant has focus
  StateDisabled = 1u << 5,
  StateChecked = 1u << 6,
  StateIndeterminate = 1u << 7,
  StateReadOnly = 1u << 8,
  StateRequired = 1u << 9,
  StatePlaceholderShown = 1u << 10,
  StateOpen = 1u << 11,          // <details open>, <dialog open>
  StateInvalid = 1u << 12,       // :invalid / :user-invalid
  // The inert attribute (HTML inert), on the element itself: it and its subtree take no pointer
  // events (hit testing passes through them to what paints below), cannot take focus and are not in
  // the tab order (ui/events.h).
  StateInert = 1u << 13,
};

// Work a module must redo. "Below" bits mark ancestors of dirty elements, so walks skip clean
// subtrees, and each element lists its children that have bits (Element::dirty_first), so walks
// visit those without scanning every child (each_dirty_child). Set them with mark_dirty.
enum Dirty : u16 {
  DirtyStyle = 1u << 0,   // classes, attributes, state or the parent's style changed
  DirtyStyleBelow = 1u << 1,
  DirtyLayout = 1u << 2,  // layout inputs changed (layout style, text, children added or removed)
  DirtyLayoutBelow = 1u << 3,
  DirtyPaint = 1u << 4,   // paint inputs changed (visual style, rect, scroll, content)
  DirtyPaintBelow = 1u << 5,
  DirtySnapTransitions = 1u << 6,  // with DirtyStyle: apply this resolution without a transition
  // Accessibility (ui/a11y.h), marked only while the document has an accessibility tree
  // (Document::access): the tree module marks DirtyAccess on an element whose classes, attributes
  // or text changed (and on new elements), DirtyAccessKids on one whose children were inserted,
  // removed or moved; access_frame clears them.
  DirtyAccess = 1u << 11,
  DirtyAccessBelow = 1u << 12,
  DirtyAccessKids = 1u << 13,
};

namespace detail {
// Placement of this box vs. placement inside it. Only the latter invalidates the branch's
// cached relative bounds when paint places it in its new frame.
constexpr u16 kPaintGeometry = 1u << 10;
constexpr u16 kPaintGeometryBelow = 1u << 7;
constexpr u16 kPaintInk = 1u << 8;       // own ink may no longer fit the cached range
constexpr u16 kSamePaintInk = 1u << 9;   // mark_dirty input only: the producer compared ink inputs
static_assert(((DirtyStyle | DirtyStyleBelow | DirtyLayout | DirtyLayoutBelow | DirtyPaint | DirtyPaintBelow |
                DirtySnapTransitions | DirtyAccess | DirtyAccessBelow | DirtyAccessKids) &
               (kPaintGeometry | kPaintGeometryBelow | kPaintInk | kSamePaintInk)) == 0);
static_assert(((DirtyStyle | DirtyStyleBelow | DirtyLayout | DirtyLayoutBelow | DirtyPaint | DirtyPaintBelow |
                DirtySnapTransitions) & (DirtyAccess | DirtyAccessBelow | DirtyAccessKids)) == 0);
}

struct Element;
struct ElementCold;
namespace detail {
// Element::cold_block() without a block (tree.cpp): an element of a virtual list's rows takes one
// that a row going away gave back (ui/row_pool_internal.h), any other element a new one.
ElementCold* new_cold_block(Element* el);
}
#if IW_DEBUG
namespace detail {
inline void check_element_thread(const Element* el, const char* operation);
}
#endif

// Where a scroll puts its target (a row, a line of text): scroll_to_index (ui/virtual_list.h),
// scroll_rect_into_view (ui/events.h).
enum class ScrollAlign : u8 {
  Nearest,  // the least scrolling that shows it (none when it shows whole)
  Start,    // its top at the top of the viewport
  Center,
  End,      // its bottom at the bottom of the viewport
};

enum class EventType : u8 {
  PointerDown, PointerUp, PointerMove, PointerEnter, PointerLeave, Click, DoubleClick, ContextMenu,
  Wheel, KeyDown, KeyUp, Text, Focus, Blur, FocusIn, FocusOut, Scroll,
  // Text controls and forms (ui/text_input.h). Input: the user changed the value of an Input or
  // TextArea (typing, deleting, pasting, cutting, undo, a committed composition); Event::text is the
  // new value (the element's text already). Change: the value was committed (the control lost focus,
  // or Enter in an input) and differs from the last committed one. Submit: a Form is submitted (a
  // submit button clicked, Enter in one of its inputs); Event::related is the submit button (null
  // when there is none). All three bubble.
  Input, Change, Submit,
  // The press ended without a release (the window lost focus): sent to the element that had the
  // pointer captured, then bubbles. Drags (ui/gesture.h) cancel.
  PointerCancel,
  // An assistive technology sets a range control's value (ui/a11y.h access_set_range): Event::value
  // is the requested value, within the control's limits. A control that takes it calls
  // prevent_default (one proposal, the exact value). A splitter's target handler may instead
  // refuse it; keyboard-only controls fall back to keys (ui/a11y.h). Not bubbling.
  SetRange,
  Count,
};

// A UI event. Dispatch follows the DOM: capture handlers from the root down to the target, then
// bubbling handlers from the target up (Enter, Leave, Focus, Blur, Scroll and SetRange do not bubble).
struct Event {
  EventType type = EventType::Click;
  Element* target = nullptr;   // where the event happened
  Element* current = nullptr;  // whose handler is running
  Element* related = nullptr;  // Focus/Blur: the element losing/gaining focus; Enter/Leave: the other one
  V2 pos;                      // pointer position, window logical px
  V2 delta;                    // Wheel: px to scroll, +y scrolls down (content moves up)
  platform::Key key = platform::Key::Unknown;
  u8 mods = 0;                 // platform::Mod bits
  bool repeat = false;
  // Focus/FocusIn carry the button and mods only when the press default action moved focus.
  platform::MouseButton button = platform::MouseButton::None;
  u8 clicks = 0;               // 1, 2 (double), 3 (triple)...
  // Pointer events: which pointer (the mouse: id 0; touch contacts and pens: their ids, pressure, tilt).
  platform::PointerInfo pointer;
  // PointerDown: the press, for press_active() (ui/events.h); 0 when synthesized. PointerUp: the
  // press its button started (0 when the button was not down, or a later press of another button
  // of the pointer came between).
  u32 press = 0;
  u64 time = 0;                // when the input that caused it happened (the runtime clock, time_ns units)
  Str text;                    // Text: committed UTF-8 input; Input, Change: the control's value
  f64 value = 0;               // SetRange: the requested value
  bool stopped = false;
  bool prevented = false;
  // PointerUp: use the element under the release instead of its common ancestor with the
  // press (e.g. drag from a menu trigger to an item). A consumed press still clicks nothing.
  bool click_release_target = false;
  void stop_propagation() { stopped = true; }
  // Skips the default action: focus on press, scrolling on wheel, text insertion, tab navigation...
  void prevent_default() { prevented = true; }
};

struct Handler {
  EventType type = EventType::Click;
  bool capture = false;  // runs while the event travels down to the target, before bubbling
  Fn<void(Event&)> fn;
};

// Owned by other modules (forward declared so this contract does not depend on them).
struct ClassSet;     // ui/classes.h: a compiled class string
struct LayoutCache;  // ui/layout.h
struct TextLayout;   // text: shaped and wrapped text of a Text element
struct PaintCache;   // ui/paint.h
struct Component;    // ui/tree.h: the component instance that rendered the element
struct PaintState;   // ui/paint.cpp: per document paint state
struct EventState;   // ui/events.cpp: per document input state
struct OverlayState; // ui/overlay.cpp: per document overlay state (layers, focus scopes, anchored content)
namespace transient_detail { struct Labels; }
struct WindowState;  // ui/window.cpp: per document window state (the window's frame, a title bar's areas)
struct PseudoStyles; // ui/cascade.h: ::before, ::after and ::marker styles
struct StyleScope;   // ui/cascade.h: what children inherit (text style, custom properties, dark theme)
struct AnimState;    // ui/anim.cpp: per document animation state
struct TextField;    // ui/text_input.h: an Input's or TextArea's laid out value, selection and history
struct ListMarker;   // below: a list item's ::marker box
struct AccessTree;   // ui/a11y.h: the accessibility tree of a document, while assistive technologies look
struct ImageView;    // ui/images.cpp: an Img element's source and the decoded image it shows
struct ImageState;   // ui/images.cpp: per document image cache
struct Runtime;      // ui/runtime.h: owns a document, its Ui and its frames

// Style module bookkeeping on each element: what its style depended on when it was last resolved,
// so a change re-resolves only the elements that can be affected (see ui/cascade.h).
struct StyleTrack {
  u32 state = 0;  // State bits at the last resolution
  u32 deps = 0;   // State bits the element's rules test on itself
  u32 watch = 0;  // State bits other elements' rules test on this element (group-*, peer-*)
  u32 watch_anc = 0;  // what ancestors' has-* rules test on this element (the bits of watch)
  u32 flags = 0;  // StyleFlag bits (ui/cascade.h)
  u32 attrs = 0;  // hash of the attributes selectors test (not --x) at the last resolution
  u32 pos = 0;    // sibling position at the last resolution (structural pseudo-classes)
  u32 kids = 0;   // signature of the child list at the last resolution (inserted / removed children)
  u64 vars = 0;        // bloom filter of the custom properties the element's rules read (var_bloom_bit)
  u64 vars_below = 0;  // ... of its descendants': a changed variable restyles only the subtrees reading it
  u32 has_known = 0;   // its own :has() conditions whose results are cached (bit: Cond::a - 1)...
  u32 has_bits = 0;    // ... and those results (valid while nothing below it changes)
};

// The collapsed borders of a table (Element::table_borders), owned by layout and rebuilt by every
// layout of the table: for each visible edge segment of the grid, its bounds and the border
// that wins conflict resolution (hidden, then wider, then stronger style; ties favor cells, rows,
// row groups, columns, column groups, then the table). Paint draws each edge centered on its line
// (half of it inside the cells' border boxes), after cell backgrounds. The boxes involved do not
// paint their own borders. On a partial repaint, the sparse tile index limits the walk to
// damaged portions of the grid.
struct TableEdge {
  f32 width = 0;                   // 0: no border
  const Element* owner = nullptr;  // whose border it is: paint takes its color and style on...
  u8 side = 0;                     // ... this side (Side)
};
struct TableBorders {
  struct Segment { Rect box; TableEdge edge; u32 next = 0; };
  Array<Segment> segments;
  Rect segment_ink;  // final segment boxes, in the same coordinates as the segments
  // Winners beyond the explicit grid, or on an anonymous part's perimeter: these paint
  // in the grid frame and can extend beyond the dirty owner's own painted bounds.
  HashMap<const Element*, Rect> overflow_owners;
  // Sparse tiles of grid lines. Lists use one-based segment indices in original paint order.
  static constexpr u32 tile_size = 4;
  struct Tile { u32 first = 0, last = 0; };
  HashMap<u64, Tile> tiles;
  Array<f32> tile_x, tile_y;
  f32 reach = 0;  // furthest a border extends past a grid line
  static u64 tile_key(u32 x, u32 y) { return ((u64)y << 32) | x; }
  // Element::rect is the wrapper. Its grid border box excludes the captions on either side.
  f32 caption_top = 0, caption_bottom = 0;
  // Originating-cell coverage in table coordinates. A spanning cell occurs once,
  // in its original row, even when damage touches only its far corner. Row and row group
  // layers paint `local` (its rect in `row`, or in the group without one) and add the
  // offsets in the order unindexed paint does, so both snap alike at fractional scales.
  struct BackgroundCell { Rect box, local; Element* track; const Element* row; bool column_only = false; };
  struct Range { u32 first, end; };
  Array<BackgroundCell> backgrounds;
  HashMap<const Element*, Range> row_ranges;
  static constexpr u32 background_leaf = 8;
  Array<Rect> bounds;  // binary tree over contiguous leaves; root at 1
  bool has_columns = false;
  bool has_column_span = false;
};
struct TableBoxLayout {
  struct Runs {
    struct Grid : TableBorders {
      V2 origin;
      Element* last;  // last flattened layout child; edge paint follows its in-flow content
      u32 path_begin, path_end, shared_depth;
    };
    struct Scope { u32 first, end, depth; Rect ink; };
    Array<Grid> grids;
    Array<Element*> path;  // per run, from its innermost contents wrapper towards the host
    HashMap<const Element*, Scope> scopes;  // run ends inside each wrapper, in sibling order
    u32 active = 0;
  };
  f32 collapsed_widths[4] = {};
  f32 cell_offset = 0;  // applied only by a final, row-stretched cell layout
  Runs* runs = nullptr;  // Run-local border paint positioned in the host's content coordinates.
  TableBorders* borders = nullptr;  // only the grid owner retains paint segments
  ~TableBoxLayout() {
    if (borders) heap_delete(borders);
    if (runs) heap_delete(runs);
  }
};

// The element's rarely used fields (most elements have none of them): one block, allocated by the
// first write of a value other than the default and freed with the element. Modules read and write
// them through Element's accessors (el->scroll(), el->set_scroll(v)...), which return the defaults
// while there is no block, so the common element pays 8 bytes for all of them.
struct ElementCold {
  // Tree module (Element::attrs, Element::handlers). The tree keeps its own buffers (kept for
  // reuse) apart from the slices, which set_attrs / set_handlers may point elsewhere.
  Slice<const Attr> attrs;
  Slice<const Handler> handlers;
  Attr* attr_buf = nullptr;        // tree module: attr_cap bytes
  Handler* handler_buf = nullptr;  // tree module: handler_cap handlers
  u32 attr_cap = 0;
  u32 handler_cap = 0;
  // Style module (Element::computed_style, Element::pseudo).
  const Style* computed_style = nullptr;
  const PseudoStyles* pseudo = nullptr;
  // Layout module (Element::scroll, Element::scroll_size).
  V2 scroll;
  V2 scroll_size;
  TableBoxLayout* table_layout = nullptr;
  // Independent offsets composed by Element::offset(), in logical px.
  V2 offset;
  V2 live_translate;
  detail::NumericData* numeric = nullptr;
  ~ElementCold() { if (numeric) heap_delete(numeric); }
  // Text input module (Element::text_field).
  // Input state, image view, text runs, a chart mask, a list item's ::marker box (while
  // Element::owns_list_marker) or the synthetic root Div's Ui.
  void* control = nullptr;
};
struct TextRuns {
  u32 len : 29;
  u32 layout : 1;  // a run sets a font field (text::detail::run_font)
  u32 paint : 1;   // a run sets a color, oblique or a line (text::detail::run_paints)
  u32 lines : 1;   // a run sets underline or strike: color-only runs skip the line tracking
  u32 bytes;
  text::ColorRun* data() { return (text::ColorRun*)(this + 1); }
};
// Elements nested deeper than this below the root (which is at depth 0) are not rendered: the
// style module gives each element at depth kMaxElementDepth + 1 a display: none style without
// resolving it or its subtree, so layout, paint, hit testing and focus never descend below it.
// Their recursive walks then stay within this many levels of the machine stack (debug builds
// spend up to about 21 KB per level in layout, which the 8 MB main thread stacks hold), as Gecko
// stops reflow past a depth. The deepest real UIs nest a few dozen levels. (The tree module
// mounts any depth: nested components cost it no machine stack, elements nested in one
// component's output about 4 KB per level in debug builds.)
constexpr u32 kMaxElementDepth = 256;

namespace dom_detail {
// Links and offsets can change before a paint mark (e.g. detaching a clean child). Expire
// settled hits on this UI thread without adding an owner pointer or generation to each element.
inline thread_local u64 hit_revision = 0;
// Dirty-list entries each_dirty_child looked at (every walk, any bits): tests compare the work a
// change costs.
inline thread_local u64 dirty_examined = 0;
}

struct Element {
  Element() = default;
  Element(const Element&) = delete;
  Element& operator=(const Element&) = delete;
  ~Element() {
    if (cold) heap_delete(cold);
  }

  // Tree links (tree module; tests may build trees with append_child).
  Element* parent = nullptr;
  Element* first = nullptr;  // first child
  Element* last = nullptr;   // last child
  Element* next = nullptr;   // next sibling
  Element* prev = nullptr;   // previous sibling
  // Dirty children (maintained by mark_dirty, insert_child and remove_child): the children whose
  // dirty bits (own or Below) were set since a walk last saw them clean, linked from dirty_first in
  // no particular order. Style, layout and paint follow these (each_dirty_child), so a change among
  // 10k siblings visits one child, not 10k. Entries whose bits were cleared meanwhile are dropped
  // by the next walk of the list.
  Element* dirty_first = nullptr;
  Element* dirty_prev = nullptr;  // neighbors in the parent's list
  Element* dirty_next = nullptr;
  u32 child_count = 0;
  Tag tag = Tag::Div;
  u16 dirty = 0;    // Dirty bits
  u32 state = 0;    // State bits
  // >= 0: focusable and in the tab order (positive values first); -1: the tag's default (button,
  // input, textarea and a with href are focusable and in the tab order); < -1: focusable but not in
  // the tab order (HTML tabindex="-1", what Node::tab_index(-1) stores).
  i32 tab_index = -1;
  bool focusable = false;  // receives focus on press and from focus() (tag default or tab_index)
  bool anonymous_grid : 1 = false;  // the last flow layout created an anonymous table here
  bool wraps_grid_run : 1 = false;  // this contents wrapper contains a complete retained run
  bool owns_table_layout : 1 = false;  // independent of current display or grid participation
  bool owns_list_marker : 1 = false;   // cold->control is the layout module's ListMarker
  u8 access : 3 = 0;  // the accessibility tree's bookkeeping (ui/a11y.h AccessBits), in the same byte
#if IW_DEBUG
  // In the padding before icon, so debug and release Elements have the same size.
  bool report_class_owner = false;  // cached unknown classes must be checked for a new owner
  bool debug_ui_owned = false;      // set before the tree publishes a mounted element
#endif
  u32 icon = 0;            // Icon: the icon id (ui/icons.h) (tree module)

  // Content (tree module). Strings stay valid until the tree changes them or destroys the element.
  Classes classes;          // the class string as written (a literal's, or a copy the tree owns)
  // attrs(): attributes and inline custom properties; handlers() (cold, see the accessors below).
  Str text;                 // Text: the text; Input/TextArea: the value
  Component* owner = nullptr;

  // Style module.
  const ClassSet* class_set = nullptr;
  // What layout, paint and events read: the computed style (interned, never null after style
  // resolution, but below a cut: kMaxElementDepth), or while a transition or keyframe animation
  // runs on the element, its animated style (ui/anim.h): the computed style with the animated
  // values written over it, owned by the animation module and updated in place every frame.
  const Style* style = nullptr;
  // computed_style(), pseudo() (cold, see the accessors below).
  const StyleScope* style_scope = nullptr;  // what the children inherit (interned)
  StyleTrack style_track;

  // Layout module, logical px.
  Rect rect;          // parent-relative border box before parent scroll; tests use Screen::box for window coordinates
  // scroll(), scroll_size() (cold, see the accessors below).
  f32 baseline = 0;   // first baseline, from the top of the border box
  // Scrollbar gutters reserved inside the border (Gutter bits, ScrollbarStyle::gutter): the
  // scrollport (CSS's padding box: what clips and scrolls the content) excludes them.
  u8 gutters = 0;
  LayoutCache* layout_cache = nullptr;
  TextLayout* text_layout = nullptr;

  // Paint module.
  Rect painted;       // window logical px covered by the element's last paint (damage on change)
  PaintCache* paint_cache = nullptr;

  // Rarely used fields (null until one of them is set to something other than its default).
  ElementCold* cold = nullptr;

  // Accessors of the cold fields: a read without a cold block returns the default; a write of the
  // default without a block allocates nothing. Pointer fields freed by their module are set to null
  // before the element is destroyed; the element frees the block itself.
  ElementCold* cold_block() {
    if (IW_UNLIKELY(!cold)) cold = detail::new_cold_block(this);
    return cold;
  }
  // Tree module: attributes and inline custom properties; event handlers.
  const Slice<const Attr> attrs() const { return cold ? cold->attrs : Slice<const Attr>(); }
  void set_attrs(Slice<const Attr> a) {
    if (cold || a.len) cold_block()->attrs = a;
  }
  const Slice<const Handler> handlers() const { return cold ? cold->handlers : Slice<const Handler>(); }
  void set_handlers(Slice<const Handler> h) {
    if (cold || h.len) cold_block()->handlers = h;
  }
  // Style module. While el->style is an animated style: the computed style (the cascade's result,
  // interned); null otherwise. The cascade reads and replaces the computed style through
  // computed_style(el) (below) and computed_style_ref().
  const Style* computed_style() const { return cold ? cold->computed_style : nullptr; }
  void set_computed_style(const Style* s) {
    if (cold || s) cold_block()->computed_style = s;
  }
  // The pointer the cascade's result lives in: computed_style while animated, else style.
  const Style*& computed_style_ref() { return cold && cold->computed_style ? cold->computed_style : style; }
  // ::before / ::after (before:, after: utilities), null when none.
  const PseudoStyles* pseudo() const { return cold ? cold->pseudo : nullptr; }
  void set_pseudo(const PseudoStyles* p) {
    if (cold || p) cold_block()->pseudo = p;
  }
  // Layout module: a list item's ::marker box (see ListMarker), null when it shows none. It shares
  // the cold control slot (list items are never inputs, images, icons, text or the root), so it
  // costs elements no memory.
  ListMarker* list_marker() const { return owns_list_marker ? (ListMarker*)cold->control : nullptr; }
  void set_list_marker(ListMarker* m) {
    if (!m && !owns_list_marker) return;
    cold_block()->control = m;
    owns_list_marker = m != nullptr;
  }
  TableBoxLayout* table_layout() const {
#ifdef IW_TEST_TABLE_LAYOUT_PATH
    IW_TEST_TABLE_LAYOUT_PATH();
#endif
    return owns_table_layout ? cold->table_layout : nullptr;
  }
  TableBoxLayout* ensure_table_layout() {
    auto& t = cold_block()->table_layout;
    if (!t) {
      t = heap_new<TableBoxLayout>();
      owns_table_layout = true;
    }
    return t;
  }
  void release_table_layout() {
    if (!owns_table_layout) return;
    heap_delete(table_layout());
    cold->table_layout = nullptr;
    owns_table_layout = false;
  }
  TableBorders* table_borders() const { auto* t = table_layout(); return t ? t->borders : nullptr; }
  // Layout module: the scroll offset when the element is a scroll container, and the scrollable
  // overflow extent (the content area that scrolling can reach).
  const V2 scroll() const { return cold ? cold->scroll : V2{}; }
  void set_scroll(V2 v) {
#if IW_DEBUG
    detail::check_element_thread(this, "Element::set_scroll");
#endif
    if (v == scroll()) return;
    cold_block()->scroll = v;
    dom_detail::hit_revision++;
  }
  const V2 scroll_size() const { return cold ? cold->scroll_size : V2{}; }
  void set_scroll_size(V2 v) {
    if (v == scroll_size()) return;
    cold_block()->scroll_size = v;
    dom_detail::hit_revision++;
  }
  // Overlays module (ui/overlay.h): a shift of the element's box that code sets rather than style.
  // Paint, hit testing and element_box add it to the element's position (before its own transform,
  // like a relative offset; its descendants move with it); layout ignores it. Anchored overlay
  // content follows its anchor with it, without a render, a restyle or a relayout. Changing
  // the offset marks paint dirty and invalidates placement on its ancestor path.
  const V2 offset() const { return cold ? cold->offset + cold->live_translate : V2{}; }
  void set_offset(V2 v);
  // Text input module (Input and TextArea): what the control shows, its selection, undo history and
  // input method composition. Created when the control is first measured, painted or used, freed
  // by the module when the element is destroyed.
  TextField* text_field() const { return cold && (tag == Tag::Input || tag == Tag::TextArea) ? (TextField*)cold->control : nullptr; }
  TextRuns* text_runs() const { return cold && tag == Tag::Text ? (TextRuns*)cold->control : nullptr; }
  void set_text_field(TextField* f) {
    if (cold || f) cold_block()->control = f;
  }
  ImageView* image() const { return cold && tag == Tag::Img ? (ImageView*)cold->control : nullptr; }
  void set_image(ImageView* v) {
    if (cold || v) cold_block()->control = v;
  }
};

static_assert(sizeof(Element) == 280, "Element must retain its release size");
static_assert(__builtin_offsetof(Element, dirty) == 70, "keep dirty at its release offset");
static_assert(__builtin_offsetof(Element, icon) == 84, "debug flags must fit in the padding before icon");

#if IW_DEBUG
inline void detail::check_element_thread(const Element* el, const char* operation) {
  if (el->debug_ui_owned) check_ui_thread(operation);
}
#endif

// The root of a UI: one per window (or per headless test harness).
struct TextInput;
struct Document;
void paint_shutdown(Document* doc);
// A synchronous render can remove nodes while an event bubbles. The tree clears
// their entries in active routes before giving the element storage back.
struct EventRoute {
  Document* doc;
  Event* event;
  Slice<Element*> path;
  EventRoute* outer;
  EventRoute(Document* doc, Event* event, Slice<Element*> path = {});
  ~EventRoute();
  EventRoute(const EventRoute&) = delete;
  EventRoute& operator=(const EventRoute&) = delete;
  static void forget(Document* doc, Element* el);
  static void retire(Document* doc);
};
struct Document {
  Document() = default;
  Document(const Document&) = delete;
  Document& operator=(const Document&) = delete;
  Document(Document&&) = delete;
  Document& operator=(Document&&) = delete;
  Element* root = nullptr;
  V2 viewport;                // logical px
  f32 scale = 1;              // device px per logical px
  Element* hover = nullptr;   // innermost element under the pointer
  Element* active = nullptr;  // pressed element (keeps pointer events until release)
  Element* focus = nullptr;
  bool focus_visible = false;  // the focus came from the keyboard
  bool manual_images = false;  // the testing Screen applies worker completions explicitly
  bool live_offset_moved = false;  // until paint updates subtree bounds and child indexes
  bool has_static_selection = false;  // non-empty static selection range exists (ui/static_selection.cpp)
  // The inert boundary, set by the overlays module to its topmost open modal layer (ui/overlay.h):
  // while set, the element, its descendants and what paints above it (the overlay layers opened
  // after it, higher tiers) are interactive, and everything else is inert, like the content behind
  // an HTML modal dialog: pointer events do not reach it (a press on it hits nothing), it cannot
  // take focus, Tab skips it and its scroll containers do not scroll from user input (is_inert in
  // ui/events.h). Null: nothing is inert.
  Element* modal = nullptr;
  u64 frame = 0;
  // Module state, created on first use, freed by paint_shutdown, events_shutdown, anim_shutdown,
  // overlays_shutdown and window_shutdown.
  PaintState* paint_state = nullptr;
  EventState* event_state = nullptr;
  EventRoute* dispatching = nullptr;
  AnimState* anim_state = nullptr;
  mutable bool anim_deadline_valid = false;  // an animation edit invalidates Runtime's deadline
  OverlayState* overlay_state = nullptr;
  transient_detail::Labels* transient_labels = nullptr;
  // The accessibility tree (ui/a11y.h): created when an assistive technology first asks (a platform
  // bridge calls access_enable), freed by access_disable. Null: no accessibility work at all.
  AccessTree* access = nullptr;
  ImageState* image_state = nullptr;  // ui/images.h, freed by images_shutdown
  const Fn<void()>* image_request_frame = nullptr;  // points into the owning Runtime
  Runtime* runtime = nullptr;  // the owning Runtime (smooth scrolling runs on its frames); null: none
  WindowState* window_state = nullptr;
  TextInput* text_input = nullptr;  // selection and editing services for this document
  void (*focus_changed)(Document*, Element* removed) = nullptr;  // removed: cancel, do not commit its preedit
  // Style module: the media inputs of the last style resolution (a change restyles only the
  // elements whose rules use them).
  V2 style_viewport;
  u32 style_media = 0;
  // The palette rows the theme token colors come from (theme_palette in ui/theme.h): the light row
  // outside elements with the class `dark`, the dark row below them. Theme::set_row writes them:
  // {0, 1} is Inkwell, rt.theme.set_row(*theme_find("blue")) gives {57, 58}. A change restyles every
  // element at the next resolution; a row past the table panics there.
  u16 palette[2] = {0, 1};
  u16 style_palette[2] = {0, 1};  // the rows of the last style resolution
  // An element with dir="auto" was resolved: each resolution first checks the style-marked paths
  // for changes below such elements (detail::dir_auto). Without one it costs nothing. While it is
  // set, a change to a Text element's text marks the element DirtyStyle (the tree module does; a
  // hand-built tree that changes text must too).
  mutable bool style_dir_auto = false;
  // Called by the tree module for each element it is about to destroy. A removed subtree is
  // reported children before parents, while every element is still attached (parent links and
  // ancestors intact), before anything is detached or freed. Modules free what they keep on the
  // element (layout_cache, text_layout, paint_cache, its styles: style_release) and drop their
  // pointers to it; the owner of hover, active and focus fixes them up here (move hover to the
  // parent, which is the surviving ancestor once the subtree root is reported; clear focus-within
  // on the ancestors when the focus goes; send the leave events). After the hook returns, the tree
  // module clears hover, active and focus if they still point at the element (with no hook, that
  // is all that happens).
  Fn<void(Element*)> on_destroy;
  ~Document() {
    EventRoute::retire(this);
    if (paint_state) paint_shutdown(this);
  }
};

inline EventRoute::EventRoute(Document* d, Event* e, Slice<Element*> p)
    : doc(d), event(e), path(p), outer(d ? d->dispatching : nullptr) {
  if (doc) doc->dispatching = this;
}
inline EventRoute::~EventRoute() {
  if (doc) doc->dispatching = outer;
}

// The owner can close its document inside a callback. Cancel every suspended dispatch
// before storage is released; a new document at the same address owns a different chain.
inline void EventRoute::retire(Document* doc) {
  for (auto* r = doc->dispatching; r; r = r->outer) {
    r->doc = nullptr;
    for (auto& p : r->path) p = nullptr;
    if (Event* e = r->event) {
      e->target = e->current = e->related = nullptr;
      e->prevent_default();
      e->stop_propagation();
    }
  }
  doc->dispatching = nullptr;
}

inline void EventRoute::forget(Document* doc, Element* el) {
  for (auto* r = doc->dispatching; r; r = r->outer) {
    if (Event* e = r->event) {
      if (e->target == el) {
        e->target = nullptr;
        e->prevent_default();
        e->stop_propagation();
      }
      if (e->current == el) e->current = nullptr;
      if (e->related == el) e->related = nullptr;
    }
    for (auto& p : r->path) if (p == el) p = nullptr;
  }
}

// A list item's ::marker box (Element::list_marker). Layout creates it for an element with
// display: list-item whose marker shows (a list-style-type other than none, or ::marker content)
// and owns it (layout_release frees it; the owner of text layouts frees box.text_layout first),
// in the cold block's control slot (Element::owns_list_marker): no element pays for it.
// `box` is a Text element whose parent is the item but which is not one of its children: the
// style, tree, event and paint walks never visit it; paint draws it with the item's content and
// counts it in the item's ink. Layout sets box.text (the counter with its suffix: "1. ", "iv. ",
// "\u2022 "), box.rect (relative to the item's border box: outside markers sit before its start
// edge) and box.style (the item's ::marker style, PseudoStyles::marker, which the cascade keeps
// current), and marks the item DirtyPaint when the marker changes. Example: the second item of
// <ol start="3" reversed> gets box.text "2. ".
enum class MarkerShape : u8 { None, Disc, Circle, Square };
struct ListMarker {
  Element box;
  // disc, circle and square are painted as shapes in this rect (relative to box.rect), like
  // browsers do; None: the text is drawn.
  MarkerShape shape = MarkerShape::None;
  Rect symbol;
  bool shown = false;  // false: nothing to paint (the element shows no marker now)
};

// The style the cascade computed for el: el->style, or el->computed_style() while an animation
// writes its animated style into el->style (ui/anim.h). Null before the first style resolution.
IW_INLINE const Style* computed_style(const Element* el) {
  const Style* c = el->computed_style();
  return c ? c : el->style;
}

// Element::gutters: the sides of a scroll container where layout reserved a scrollbar gutter.
enum Gutter : u8 {
  GutterTop = 1u << SideTop,
  GutterRight = 1u << SideRight,
  GutterBottom = 1u << SideBottom,
  GutterLeft = 1u << SideLeft,
};

// What lies between a scroll container's border box and its scrollport per side (Side order): its
// borders and the scrollbar gutters layout reserved. Other elements: their borders.
IW_INLINE void scrollport_insets(const Element* el, const LayoutStyle& l, u8 sides, f32 out[4]) {
  for (u32 i = 0; i < 4; i++) out[i] = l.border[i];
  if (sides && el->style && el->style->scrollbar) {
    const ScrollbarStyle& sb = *el->style->scrollbar;
    // Right and left gutters hold the vertical scrollbar, bottom and top the horizontal one.
    if (sides & GutterRight) out[SideRight] += sb.gutter_size(1);
    if (sides & GutterLeft) out[SideLeft] += sb.gutter_size(1);
    if (sides & GutterBottom) out[SideBottom] += sb.gutter_size(0);
    if (sides & GutterTop) out[SideTop] += sb.gutter_size(0);
  }
}

IW_INLINE void scrollport_insets(const Element* el, const LayoutStyle& l, f32 out[4]) {
  scrollport_insets(el, l, el->gutters, out);
}

IW_INLINE Rect scrollport_local(const Element* el, const LayoutStyle& l) {
  f32 b[4];
  scrollport_insets(el, l, b);
  return {b[SideLeft], b[SideTop], max(b[SideLeft], el->rect.w() - b[SideRight]),
          max(b[SideTop], el->rect.h() - b[SideBottom])};
}

// Whether child is in its parent's dirty list.
IW_INLINE bool dirty_listed(const Element* child) {
  return child->dirty_prev || (child->parent && child->parent->dirty_first == child);
}
// Adds child (not listed) to the front of parent's dirty list.
IW_INLINE void dirty_link(Element* parent, Element* child) {
  child->dirty_prev = nullptr;
  child->dirty_next = parent->dirty_first;
  if (parent->dirty_first) parent->dirty_first->dirty_prev = child;
  parent->dirty_first = child;
}
// Takes child (listed) out of parent's dirty list.
IW_INLINE void dirty_unlink(Element* parent, Element* child) {
  (child->dirty_prev ? child->dirty_prev->dirty_next : parent->dirty_first) = child->dirty_next;
  if (child->dirty_next) child->dirty_next->dirty_prev = child->dirty_prev;
  child->dirty_prev = child->dirty_next = nullptr;
}

// Sets bits on el and the matching Below bits on its ancestors, listing each element on the way in
// its parent's dirty children (stops where the bits are set already: O(1) on a marked path).
inline void mark_dirty(Element* el, u16 bits) {
  if (!bits) return;
  // Hand-built elements can change StateInert directly in either direction. Their
  // style mark is the mutation signal; component-owned elements track inert in reconciliation.
  if ((bits & DirtyStyle) && !el->owner) dom_detail::hit_revision++;
  if ((bits & (DirtyPaint | detail::kSamePaintInk)) == DirtyPaint) {
    // An unclassified paint change (including a hand-built DOM) may change overhang.
    // Ordinary boxes draw inside their placed rect; layout marks changes to that rect.
    const Style* s = el->style;
    if (s && (!el->paint_cache || (bits & DirtyLayout) || el->tag == Tag::Text ||
              s->shadows || (s->outline_style != LineStyle::None && s->outline_width > 0)))
      bits |= detail::kPaintInk;
  }
  bits &= (u16)~detail::kSamePaintInk;
  el->dirty |= bits;
  u16 below = bits & (DirtyStyleBelow | DirtyLayoutBelow | DirtyPaintBelow | DirtyAccessBelow | detail::kPaintGeometryBelow);
  if (bits & (detail::kPaintGeometry | detail::kPaintInk)) below |= detail::kPaintGeometryBelow;
  if (bits & DirtyStyle) below |= DirtyStyleBelow;
  if (bits & DirtyLayout) below |= DirtyLayoutBelow;
  if (bits & DirtyPaint) below |= DirtyPaintBelow;
  if (bits & (DirtyAccess | DirtyAccessKids)) below |= DirtyAccessBelow;
  for (Element *c = el, *p = el->parent; p; c = p, p = p->parent) {
    if (!dirty_listed(c)) dirty_link(p, c);
    if ((p->dirty & below) == below) break;
    p->dirty |= below;
  }
}

inline void Element::set_offset(V2 v) {
  if ((cold ? cold->offset : V2{}) == v) return;
  cold_block()->offset = v;
  dom_detail::hit_revision++;
  mark_dirty(this, DirtyPaint | detail::kPaintGeometry | detail::kSamePaintInk);
}

// Visits the children of el in its dirty list that have any of `bits` (f(child), in no particular
// order), then drops the entries left without dirty bits. f may mark elements dirty; children it
// adds to this list are not visited by this walk (their marks reach the next one).
template<typename F> IW_INLINE void each_dirty_child(Element* el, u16 bits, F&& f) {
  u64 n = 0;
  for (Element* c = el->dirty_first; c; n++) {
    Element* next = c->dirty_next;
    if (c->dirty & bits) f(c);
    if (!c->dirty) dirty_unlink(el, c);
    c = next;
  }
  dom_detail::dirty_examined += n;
}

// Inserts child (detached) into parent before `before` (null: append). A child carrying dirty
// bits (a moved subtree, one changed while detached) is marked on its new ancestors.
inline void insert_child(Element* parent, Element* child, Element* before = nullptr) {
  IW_ASSERT(!child->parent && !child->prev && !child->next);
  IW_ASSERT(!before || before->parent == parent);
  dom_detail::hit_revision++;
  child->parent = parent;
  child->next = before;
  child->prev = before ? before->prev : parent->last;
  (child->prev ? child->prev->next : parent->first) = child;
  (before ? before->prev : parent->last) = child;
  parent->child_count++;
  mark_dirty(child, child->dirty);
}
inline void append_child(Element* parent, Element* child) { insert_child(parent, child, nullptr); }

// Detaches child from its parent (and from its dirty list; the child keeps its own list).
inline void remove_child(Element* child) {
  Element* p = child->parent;
  IW_ASSERT(p);
  dom_detail::hit_revision++;
  if (dirty_listed(child)) dirty_unlink(p, child);
  (child->prev ? child->prev->next : p->first) = child->next;
  (child->next ? child->next->prev : p->last) = child->prev;
  child->parent = child->prev = child->next = nullptr;
  p->child_count--;
}

// Attribute lookup. Returns null when absent (a present boolean attribute has an empty value).
inline const Attr* find_attr(const Element* el, Str name) {
  for (const Attr& a : el->attrs())
    if (a.name == name) return &a;
  return nullptr;
}

namespace detail {
IW_INLINE bool is_oof(const LayoutStyle& s) { return s.position == Position::Absolute || s.position == Position::Fixed; }

// A positioned table still owns its grid. Its parts, however, must reach the grid in flow.
inline const Element* table_grid_owner(const Element* el, const Style& s, const Element* sizing_host = nullptr) {
  Display d = s.layout.display;
  if (d == Display::Table || d == Display::InlineTable) return el;
  if (d < Display::TableRowGroup || d == Display::TableCaption) return nullptr;
  const Style* part = &s;
  for (const Element* p = el->parent; p && p->style; p = p->parent) {
    Display parent = p->style->layout.display;
    if (parent == Display::Contents) continue;
    if (is_oof(part->layout)) return nullptr;
    if (parent == Display::Table || parent == Display::InlineTable || p == sizing_host) return p;
    if (p->anonymous_grid && parent != Display::None && parent != Display::Flex && parent != Display::InlineFlex &&
        parent != Display::Grid && parent != Display::InlineGrid) return p;
    if (parent == Display::TableColumnGroup) {
      if (d != Display::TableColumn) return nullptr;
    } else if (parent == Display::TableRow) {
      if (d != Display::TableCell) return nullptr;
    } else if (parent == Display::TableRowGroup || parent == Display::TableHeaderGroup || parent == Display::TableFooterGroup) {
      if (d != Display::TableRow && d != Display::TableCell) return nullptr;
    } else return nullptr;
    part = p->style;
    d = parent;
  }
  return nullptr;
}

inline bool in_collapsed_grid(const Element* el, const Style& s, const Element* sizing_host = nullptr) {
  const Element* owner = table_grid_owner(el, s, sizing_host);
  return owner && (owner == el ? s.text.border_collapse : owner->style->text.border_collapse);
}

// dir="auto" (HTML's auto directionality): the direction of the first strong character (bidi class
// L, R or AL) of the element's text in tree order, skipping descendants with their own dir attribute
// and text controls. Without one the element takes its parent's direction (DirAutoNeutral). A text
// control's value is not tree text: its paragraphs resolve themselves (DirAutoNeutral). The style
// module caches the result and finds it again when text, attributes or children below change.
enum DirAuto : u8 { DirAutoUnknown, DirAutoLtr, DirAutoRtl, DirAutoNeutral };
u8 dir_auto(const Element* el);

inline bool is_rtl(const Element* el) {
  for (const Element* e = el; e; e = e->parent)
    if (const Attr* a = find_attr(e, "dir")) {
      if (a->value != "auto") return a->value == "rtl";
      if (u8 d = dir_auto(e); d != DirAutoNeutral) return d == DirAutoRtl;
    }
  return false;
}
}  // namespace detail

// A text node: a Text element without classes of its own (a string child, div("...", "Hi")).
// Like DOM text nodes they are part of their parent's text and never event targets: events that
// hit them target their parent. Text elements with classes (txt("text-sm", ...)) are spans.
inline bool is_text_node(const Element* el) { return el->tag == Tag::Text && el->classes.empty(); }

}  // namespace iw::ui
