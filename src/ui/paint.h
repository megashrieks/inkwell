#pragma once
// Paint: turns the element tree (computed styles and layout results) into the frame's draw list,
// and computes the damage, what changed on screen since the last frame. Hit testing (events) walks
// the same paint order, so what is on top on screen is what the pointer hits.
//
// Paint order is CSS 2.2 Appendix E with stacking contexts. A stacking context is the root, a
// positioned element with a z-index, a fixed or sticky element, opacity < 1, a transform,
// isolation: isolate, a filter or backdrop filter, or a flex or grid item with a z-index. It paints:
//   1. its own box (outer shadows, background, inset shadows, borders),
//   2. child contexts with a negative z-index (most negative first, then tree order),
//   3. the boxes of its in-flow, non-positioned, block-level descendants (tree order),
//   4. inline content: text, icons, images, inline elements, and atomic boxes (inline blocks, flex
//      and grid items), each atomic box painted whole as if it were a context,
//   5. positioned descendants with z-index auto (painted whole, like an atomic box) and contexts
//      with z-index 0, in tree order,
//   6. child contexts with a positive z-index,
//   7. its outline, opt-in scroll fades and overlay scrollbars.
// In a collapsed table, a relative row group, row or cell without a stacking context paints its
// grid boxes below the shared borders, but its content still paints in step 5. The shared borders
// finish the grid's in-flow painting, even when the table establishes a context; its CSS outline
// remains in step 7.
// Positioned descendants and child contexts found inside atomic boxes and positioned elements
// belong to the enclosing context (steps 2, 5 and 6), like in CSS.
// Simplifications: outlines paint right after their element's content instead of in a last pass
// over the context; flex and grid items paint in tree order (the order property is ignored);
// inline elements paint one box (layout does not fragment them across lines); floats do not exist.
//
// Geometry: each element's border box is its layout rect placed in its containing frame: the parent
// for in-flow elements, the nearest positioned or transformed ancestor (or the root) for absolute
// ones, the nearest transformed ancestor (or the viewport) for fixed ones, shifted by its
// Element::offset (the overlays module's anchored positioning; its descendants move with it, except
// those whose containing block is above it). Scroll offsets, overflow clips and transforms follow
// that chain like CSS containing blocks, so a fixed element escapes the clips and scrolling of its
// ancestors. Sticky elements shift within their scrollport. Translations move boxes (pixel snapped,
// like browsers keep 2D translations crisp); a scale, rotation or skew (element_transform()
// composes them around transform-origin) puts the element's subtree in a space of its own whose
// quads carry the transform (gpu::Clip::transform), and hit testing maps the point through its
// inverse. Clips inside such a space are the bounds of the transformed clip (exact for scales).
// Opacity is group opacity, as CSS paints it: an element with opacity below 1 paints its stacking
// context into an offscreen layer (gpu::DrawList::push_layer) composited at that opacity, so its
// overlapping pieces (a popover's text over its background) do not show through each other. A
// subtree that paints one piece (a background, a text without decorations, an icon) cannot overlap
// itself and multiplies the opacity into its colors instead: no layer, no cost. The choice is kept
// per element and recomputed when its subtree changes. A potential scroll fade counts only when
// its placed, pixel-snapped band is drawable at the current scale. An opacity-zero subtree
// contributes no pieces or fades. Layers nest up to 8 deep.
//
// Boxes: outer and inset box shadows are the renderer's shadow quads (a Gaussian blur of sigma =
// blur / 2, spread with CSS's corner radii, cut out under the box: outer shadows show only outside
// it, inset ones only inside), dashed and dotted borders and outlines its patterned rects. Rings
// (shadows without offset and blur) snap their width like borders. Solid borders with unequal
// widths use each corner's adjacent widths for the elliptical padding edge; a zero-width side
// contributes no stroke. Uniform borders still use a single rounded band.
// Table background layers paint over originating cell boxes: column group, column, row group
// and row, above the table and below the cells. Only the table shows in separate border spacing.
// Large grids index full originating-cell bounds so damage can find the far end of a span.
// Queries allow for snapping before transforms and scan short ranges directly.
//
// Device pixels: the draw list is in device px (Document::scale). Box edges snap to device pixels
// and border, outline and ring widths snap like browsers (CSS "snap as a border width": below one
// device pixel rounds up to one, above rounds down), so 1 px borders stay crisp at 1x, 1.5x and 2x.
//
// Incremental: each element keeps its ink bounds relative to itself (PaintCache), so moving or
// scrolling an ancestor invalidates nothing below it. A frame walks only the elements marked dirty
// (DirtyPaint, DirtyPaintBelow) to find the damage: the old and new painted bounds of every changed
// element (shadow, outline and ring overflow included). Without damage paint emits nothing and the
// app skips rendering. Otherwise it walks the paint order, skipping subtrees that miss the merged
// damage, and emits the quads that touch it. Containers with many children keep them sorted along
// their layout axis (a child index), so a frame binary-searches the children near the damage: a
// change in a 10k element tree or scrolling a 10k row list visits tens of elements. Children bounds
// only grow between exact recomputes (new elements, small containers, paint_invalidate), so a
// changed container costs O(1). A full invalidation collects child bounds once and rebuilds an
// expired child index on its next query instead of patching entries that will be discarded.
//
// Dirty protocol (what other modules must do so paint sees changes):
// - cascade: mark_dirty(el, DirtyPaint) when an element's style pointer changes. (Where paint keeps
//   a style pointer to notice changes, a child index, it compares style_generation() too: a sweep
//   frees styles nothing references, and a new style can get a freed one's address.)
// - layout: DirtyPaint when an element's rect, scroll, scroll_size or text layout changes.
// - tree: DirtyPaint on inserted elements (a moved element counts as inserted) and on content
//   changes (text, icon, attributes that paint reads); paint_release before destroying an element
//   (damages its last painted area).
// - events (this module's sibling): DirtyPaint on scroll changes and scrollbar visibility changes.
#include "base/base.h"
#include "gpu/gpu.h"
#include "ui/dom.h"

namespace iw::ui {

// What a content callback draws: a text, icon or image element. Quads pushed with dl->rect,
// dl->glyph... take dl->clip, which paint sets to the element's clip before the call. Under a
// scale, rotation or skew the rects are in the element's space, untransformed: the clip entry
// carries the transform.
struct ContentPaint {
  gpu::DrawList* dl = nullptr;
  Element* el = nullptr;
  Rect box;            // border box, device px, snapped
  Rect content;        // content box (inside borders and padding), device px
  f32 scale = 1;       // device px per logical px
  f32 opacity = 1;     // multiply into colors: the element's opacity times its ancestors', up to the
                       // nearest one composited through a layer (group opacity)
  // Bounds of this frame's damage, device px (in the element's space under a transform: then the
  // whole window): only quads touching it are drawn, so content outside may be skipped (a caret
  // blink repaints one line of a text area, not all of it).
  Rect damage = {-1e30f, -1e30f, 1e30f, 1e30f};
  // The nearest background-clip: text owner's color and consecutive gradient entries (first + 1,
  // 0: none), in paint order. These are unfaded: apply opacity to their composite, not to each layer.
  Color text_background;
  u16 text_gradient = 0;
  u16 gradient_count = 0;
};

struct PaintContext {
  u64 now = 0;                    // time_ns of the frame (overlay scrollbar visibility); 0: time_ns()
  bool stage_times = true;        // PaintStats::update_ms and emit_ms (two clock reads); false: 0
  Color clear = rgb(0xFFFFFF);    // window background behind the root
  // The clear color is the root's background (CSS propagates the root's background to the canvas):
  // the root then paints no background quad of its own, which would cover the window a second time.
  bool clear_is_root_background = false;
  Color scrollbar = rgba(0x8080808C);  // overlay scrollbar thumb (inkwell ui ScrollArea: the theme's border color)
  // The backend moves pixels (gpu::Backend::moves_pixels): a scroll container that only scrolled
  // can move its content's pixels (gpu::DrawList::move) and draw just the strip it uncovers, when
  // nothing else paints there (see paint()).
  bool move_pixels = false;
  // Changed subtrees off screen may stay out of date until a walk reaches them (PaintStats::deferred),
  // judged by their last paint bounds. Geometry changes open their dirty paths. Disable for
  // placement restyles that may change stacking or containing blocks (ResolveStats::place_changed).
  bool defer = true;
  // Content callbacks (null: the element's content is not drawn). draw_text gets Text, Input and
  // TextArea elements (their el->text_layout), draw_icon Icon elements (el->icon, the inherited
  // stroke and fill in el->style->text), draw_image Img elements.
  Fn<void(const ContentPaint&)> draw_text;
  Fn<void(const ContentPaint&)> draw_icon;
  Fn<void(const ContentPaint&)> draw_image;
  // Ink of a text element relative to its border box origin, logical px (glyphs overhang their line
  // boxes, unwrappable text overflows). Null: the border box grown by a quarter of the font size.
  Fn<Rect(const Element*)> text_ink;
};

struct PaintStats {
  u32 damage_rects = 0;  // rects in dl->damage; 0 when nothing changed (skip rendering)
  u64 damage_px = 0;     // device px covered by them
  u64 moved_px = 0;      // device px of dl->move: a scrolled container's pixels moved, not drawn
  bool full = false;     // the whole viewport was damaged
  u32 updated = 0;       // elements whose paint data was recomputed
  u32 deferred = 0;      // changed subtrees left out of date off screen (updated when walked)
  u32 visited = 0;       // elements the emission walk looked at
  u32 quads = 0;
  f64 update_ms = 0;     // dirty walk and damage
  f64 emit_ms = 0;       // paint order walk and quad emission
  u64 wake_at = 0;       // time_ns when a frame is needed again (an overlay scrollbar hides), 0: none
};

// Emits the frame into dl (reset first) and fills dl->damage with merged rects (device px). Clears
// the paint dirty bits it consumed. Run after the cascade and layout of the frame.
//
// With PaintContext::move_pixels, a scroll container that only scrolled (one per frame, its style
// and box as last painted, the scroll a whole number of device px) moves its content's pixels
// instead (dl->move): the damage is then the strip it uncovers, its rounded corners and fixed fade bands,
// its scrollbar tracks and what changed inside it. It does so only where its pixels are its
// content's and the solid backgrounds' under it: not under a transform, opacity or layer, with no
// gradient, inset shadow or positioned descendant, and nothing else painting over or under that
// area (a walk of the paint order over it checks).
PaintStats paint(Document* doc, gpu::DrawList* dl, const PaintContext& ctx);

// The next paint recomputes every element's paint data and damages the whole viewport (the
// backend lost its canvas, a theme switch that bypassed the dirty bits...). Viewport and scale
// changes are detected by paint itself.
void paint_invalidate(Document* doc);

// Internal: after menu renders and before paint, reserve compact slots for mounted popup content.
// live_elements is only an upper bound for the fast path.
void paint_prepare_menu(Document* doc, u32 live_elements);

// Damages a window rect (logical px) in the next paint, for pixels paint cannot know changed.
void paint_damage(Document* doc, Rect r);

// Damage queued independently of dirty elements, e.g. a scrollbar track from paint_damage.
bool paint_damage_pending(const Document* doc);

// For content callbacks: a clip entry that is the current one (dl->clip) intersected with r with
// rounded corners radius (tl, tr, br, bl; device px, r in the element's space under a transform,
// where the clip is the bounds of the transformed r). Returns its index: set dl->clip to it for the
// quads it clips, and back afterwards. For a general transform local_mask receives the additional
// local-space mask index for the image quad's border field (otherwise zero).
u16 paint_content_clip(gpu::DrawList* dl, Rect r, const f32 radius[4], u16* local_mask);

// Call for every element before it is destroyed, while it is still in the tree (children before
// parents works, like Document::on_destroy): damages its last painted area and frees its paint
// data. Releasing a detached element is safe but makes every container rebuild its child index.
// Removing an element without it leaves its pixels on screen until something repaints them
// (marking the parent DirtyPaint repaints the whole parent).
void paint_release(Document* doc, Element* el);

// The element's Style object was replaced by another at an address paint may have seen before, or
// changed in place (animated styles, ui/anim.h): what paint derived from the old one by its address
// (a large container's child index) is rebuilt. Mark the element DirtyPaint as for any change.
void paint_style_updated(Element* el);

// Frees the document's paint state and every element's paint data (elements keep a null cache).
void paint_shutdown(Document* doc);

// The element or an ancestor holds paint data left out of date off screen (PaintStats::deferred):
// its Element::painted is where it was, not where it is. O(depth).
bool paint_stale(const Element* el);

struct ChildIndex;  // paint.cpp: children of a large container sorted along an axis

// A scroll container when its paint data was last computed: the scroll offset and size (what the
// canvas shows of it), the style and style_generation() (a scroll alone moves pixels).
struct ScrollPainted {
  V2 scroll, scroll_size;
  const Style* style = nullptr;
  u32 gen = 0;
  u8 hover_axis = 0;  // 1 + axis of the hovered part, supplied by scrollbar input
  bool has_parts = false;
  u8 hooks = 0;  // ScrollHook bits: scrollbar_markers or scrollbar_painters set for this element
};
static_assert(sizeof(ScrollPainted) == 32, "the hook bits use padding: plain scroll records stay 32 bytes");
struct ScrollbarPainted : ScrollPainted {
  V2 part_weights[2];  // hovered, active; the remaining weight is normal
  u8 part_target[2] = {};
};
inline usize scroll_painted_bytes(const ScrollPainted* p) {
  return !p ? 0 : p->has_parts ? sizeof(ScrollbarPainted) : sizeof(ScrollPainted);
}

// Per element paint data, owned by paint (allocated on first paint, freed by paint_release).
// Bounds are relative to the element's border box origin, logical px.
struct PaintCache {
  Rect sub;        // ink of the element and of the descendants whose containing frames pass through
                   // it (clipped by its overflow clip), conservative
  Rect kids;       // those descendants' ink before its scroll offset and overflow clip; grows
                   // between exact recomputes (new elements, few children, paint_invalidate)
  Rect esc_abs;    // absolutely positioned descendants whose containing block is above the element
  Rect esc_fixed;  // fixed descendants whose containing block is above the element
  Rect esc_painted;  // window px covered by those escaping descendants when last painted: their
                     // old pixels when they move with the element (static-position absolutes)
  u64 scrollbar_until = 0;  // overlay scrollbars stay visible until this time_ns (scrolling)
  ScrollPainted* scrolled = nullptr;  // scroll containers (allocated on their first paint)
  ChildIndex* index = nullptr;  // large containers: walks visit only the children in range
  u32 slot = 0xFFFFFFFF;       // position in the parent's index
  u8 flags = 0;
  u8 scrollbar_drag : 2 = 0;  // 1 + axis of a scrollbar being dragged (events), 0: none
  u8 bars_below : 1 = 0;      // a descendant may paint scrollbar parts (hit tests seek them past a logical clip)
  u8 bars_timed : 1 = 0;      // the last paint showed its overlay scrollbars on a timer (until scrollbar_until)
  u8 group = 0;             // opacity policy: one piece, a layer, or decided by registered fades
  u8 fade_scan = 0;         // rendered preorder prefix ending at the last candidate (conditional groups only)
};

// ---------------------------------------------------------------------------------------------
// Geometry shared with events

// Window geometry of an element (logical px): its border box with ancestor scroll offsets,
// transforms and sticky offsets applied, following containing frames like paint.
struct ElementBox {
  Rect border;   // border box
  Rect padding;  // padding box: the scrollport of a scroll container
  Rect clip;     // intersection of the overflow clips that apply to it (rectangular; huge when none)
  bool transformed = false;  // a scale, rotation or skew applies: border and padding are the bounds
                             // of the transformed boxes
};
// doc (optional) provides the viewport, the scrollport of sticky elements outside scroll containers.
ElementBox element_box(const Element* el, const Document* doc = nullptr);

namespace paint_detail {
// Painted descendant border bounds in the scroller's local border-box space (before clipping).
Rect border_in_scrollport(const Element* el, const Element* scroller);
}

// Signed mapping between the element's border-box origin and window logical px, including scroll
// and ancestor transforms. Check ok before using either matrix (false for a singular transform or
// unresolved style). Use gfx::apply for points and gfx::apply_vector for displacement or velocity:
// auto space = element_space(el, doc); if (space.ok) dx = gfx::apply_vector(space.to_local, delta).x;
struct ElementSpace {
  gfx::Xform to_window, to_local;
  bool ok = false;
};
ElementSpace element_space(const Element* el, const Document* doc = nullptr);

// Map a window point to the untransformed border box; leave local unchanged if there is no inverse.
inline bool element_local_point(const Element* el, const Document* doc, V2 window, V2* local) {
  const ElementSpace space = element_space(el, doc);
  if (!space.ok) return false;
  *local = gfx::apply(space.to_local, window);
  return true;
}

// The element scrolls (overflow hidden, scroll or auto in some axis). Users scroll it with the
// wheel and scrollbars only in axes with overflow scroll or auto.
bool is_scroll_container(const Style* s);
bool user_scrollable(const Style* s, u32 axis);  // axis 0: x, 1: y
// Axes eligible to display a rail, regardless of transient hover/drag visibility.
u8 scrollbar_axes(const Element* el);
// Largest scroll offset: scroll_size minus the padding box size, never negative.
V2 scroll_max(const Element* el);

// Scrollbar of a scroll container in an axis (default: 10 px track along the
// right or bottom padding edge, a rounded thumb of at least 18 px). Rects in window logical px.
struct ScrollbarGeometry {
  Rect track;
  Rect thumb;
  f32 start = 0;  // where the thumb starts at scroll offset 0 (x or y by axis)
  f32 range = 0;  // px the thumb can travel
};
// False when the element has no scrollbar in that axis (not user scrollable, nothing to scroll).
bool scrollbar_geometry(const Element* el, Rect padding_box, u32 axis, ScrollbarGeometry* out);
// Record the hovered part (0: none, else 1 + axis) of a styled rail or one with scrollbar_painters.
// Dirty a styled scroller only for a visual change.
bool scrollbar_hover_axis(Document* doc, Element* el, u8 part, u64 now);
// Shows the element's overlay scrollbars until time t (scrolling) and requests the repaint, unless
// they show on a timer already: then only their hide moves (the frame waking for it).
void scrollbar_show(Element* el, u64 until);
constexpr u64 kScrollbarHideNs = 600'000'000;  // the reference ScrollArea scrollHideDelay

// Overview markers on a scroll container's track (an editor's diagnostics, search hits, a list's
// selection): one band across the track per marker, at its place in the content. offset and
// length are logical px into the scrolled content along the axis; the track maps the content
// size (scroll_size, at least the scrollport) to its painted length, so bands follow the content
// as it grows or shrinks. A band is at least 2 logical px long (and at least 1 device px).
// Markers paint over the track and under the thumb, inside the track's rounded shape, while the
// rail is visible.
struct ScrollbarMarker {
  f32 offset = 0;
  f32 length = 0;
  Color color;  // transparent markers draw nothing and take no presses
};
enum class ScrollbarMarkerPress : u8 {
  Track,  // a press on a band is an ordinary track press (the thumb jumps there and drags)
  Jump,   // a primary press on a visible band outside the thumb scrolls the band's range to the
          // middle of the scrollport once: no drag, no PointerDown, PointerUp or Click
};
// Replaces the markers of el's rail in axis (0: horizontal, 1: vertical) with a copy of markers;
// empty clears them. Where bands overlap, the later marker draws on top and takes the press.
// el must be a scroll container in the document; release happens in paint_release. Scrollers
// without markers or painters do no extra work and keep their paint data size.
//   ScrollbarMarker errors[] = {{.offset = 1200, .length = 18, .color = rgb(0xE5484D)}};
//   scrollbar_markers(doc, list, 1, {errors, IW_COUNT(errors)}, ScrollbarMarkerPress::Jump);
// Misuse (from a ScrollbarPainters callback: ignored; on an element that is not a scroll
// container: kept) is counted in detail::g_scrollbar_hook_misuses and logged once in debug builds.
void scrollbar_markers(Document* doc, Element* el, u32 axis, Slice<const ScrollbarMarker> markers,
                       ScrollbarMarkerPress press = ScrollbarMarkerPress::Track);
namespace detail {
extern u32 g_scrollbar_hook_misuses;
}

// A track or thumb about to paint (scrollbar_painters). Rects and radius are device px, snapped
// like the default paint; color is the default color for the current state, faded by the
// element's opacity (possibly transparent): dl->rounded(p.rect, p.color, p.radius) is the default.
struct ScrollbarPartPaint {
  gpu::DrawList* dl;
  Element* el;
  u32 axis;  // 0: horizontal, 1: vertical
  Rect rect;   // this part
  Rect track;  // the axis's track (rect itself for the track)
  Color color;
  f32 radius;
  f32 scale;    // device px per logical px
  f32 opacity;  // the element's inherited opacity, already in color
  ScrollbarState state;  // Active while this axis's thumb drags, Hovered while the pointer is on this rail
};
// Custom paint for a scroll container's track or thumb: a set callback replaces the default
// quad of that part (null keeps it) and runs whenever the part repaints, even when its default
// color is transparent. dl->clip is the part's clip (overflow clips and rounded corners); draw
// only inside rect and only into dl: no DOM or style changes, no scrollbar_* calls. Captures
// follow Fn's rules (ids and values). Hit testing keeps the default geometry.
struct ScrollbarPainters {
  Fn<void(const ScrollbarPartPaint&)> track;
  Fn<void(const ScrollbarPartPaint&)> thumb;
};
// Sets el's painters (both null clears them). Same lifetime rules as scrollbar_markers.
//   scrollbar_painters(doc, list, {.thumb = [](const ScrollbarPartPaint& p) {
//     p.dl->rounded(p.rect, p.state == ScrollbarActive ? rgb(0x3E63DD) : p.color, p.radius);
//   }});
void scrollbar_painters(Document* doc, Element* el, ScrollbarPainters painters);

// ---------------------------------------------------------------------------------------------
// Hit testing

struct HitResult {
  Element* el = nullptr;        // topmost element under the point (null: none)
  Element* scrollbar = nullptr; // the point is on this scroll container's overlay scrollbar
  u32 axis = 0;                 // its axis (0: horizontal, 1: vertical)
};
// Topmost element at a window point (logical px), in reverse paint order: honors pointer-events
// none, inert subtrees (StateInert: like pointer-events none on the whole subtree), visibility,
// clip_all, overflow clips with rounded corners (approximately: circular arcs), scroll offsets and
// transforms (the point maps through their inverse into each box). Elements with opacity 0 are hit,
// like in CSS. Uses the last paint's bounds to skip subtrees (all subtrees are walked before the
// first paint). Scrollbar candidates use the painted, device-snapped track and inherited clip
// geometry. A scroller just outside its logical clip can contribute its track, not the ordinary
// boxes of its culled subtree. Ordinary element boxes retain logical hit geometry. After a
// completed runtime paint, clean paint and layout allow reuse at the exact resting pointer and its
// alternating point. Other points walk normally without updating either entry. A scroll-only rail uses the input timestamp, or the last paint
// timestamp when zero, so an expired rail is not hit before its hide frame.
HitResult hit_test(Document* doc, V2 pos, u64 now = 0);

}  // namespace iw::ui
