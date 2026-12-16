// Events: platform input to UI events, DOM dispatch, hover, active, focus, scrolling (see events.h).
#include "ui/events.h"
#include "ui/gesture_internal.h"
#include "ui/runtime.h"
#include "ui/scroll_motion_internal.h"
#include "ui/pointer_hit_internal.h"
#include "ui/file_input_internal.h"
#include "ui/events_internal.h"
#include "ui/input_dispatch_internal.h"
#include "ui/text_input.h"
#include "platform/ime_result_internal.h"
#include "ui/tree.h"

namespace iw::ui {

static bool dispatch_press(Document* doc, Event& e, events_detail::PressStep step, u32 identity = 0, bool capture = true);

namespace events_detail {

using platform::MouseButton;

u64 g_scrolls = 0;  // scroll offsets scroll_set changed (any document): content moved under pointers

EventState& state(Document* doc) {
  if (!doc->event_state) doc->event_state = heap_new<EventState>();
  return *doc->event_state;
}

IW_INLINE u8 button_bit(MouseButton b) { return (u8)(1u << (u32)b); }

bool in_disabled(const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (p->state & (StateDisabled | StateInert)) return true;
  return false;
}

bool contains(const Element* ancestor, const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (p == ancestor) return true;
  return false;
}

// What a hit element dispatches to: text nodes are never targets (their parent is, like the DOM).
IW_INLINE Element* event_target(Element* el) {
  while (el && is_text_node(el)) el = el->parent;
  return el;
}

// Where the subtree holding el paints among its siblings under stop (an ancestor of el), like CSS
// 2.2 Appendix E: the outermost positioned element or stacking context on the path from el up to
// stop decides. Negative z-indices paint first, then in-flow content, then z-index 0 and auto, then
// positive z-indices (larger ranks paint later).
i64 paint_rank(const Element* el, const Element* stop) {
  const Style* outer = nullptr;
  for (const Element* p = el; p && p != stop; p = p->parent) {
    const Style* s = p->style;
    if (s && (s->layout.position != Position::Static || s->has_transform || s->opacity < 1 || s->isolate)) outer = s;
  }
  if (!outer) return 0;
  return 2 * (i64)(outer->z_auto ? 0 : outer->z_index) + 1;
}

// hit_test for input: a hit on inert content (Document::modal) hits nothing.
HitResult hit(Document* doc, V2 pos, V2 previous) {
  HitResult h = paint_detail::pointer_hit(doc, pos, previous, doc->event_state ? doc->event_state->time : 0);
  if (doc->modal && h.el && is_inert(doc, h.el)) h = {};
  return h;
}

HitResult hit(Document* doc, V2 pos) { return hit(doc, pos, pos); }

Element* common_ancestor(Element* a, Element* b) {
  u32 da = 0, db = 0;
  for (Element* p = a; p; p = p->parent) da++;
  for (Element* p = b; p; p = p->parent) db++;
  for (; da > db; da--) a = a->parent;
  for (; db > da; db--) b = b->parent;
  while (a != b) {
    a = a->parent;
    b = b->parent;
  }
  return a;
}

// Sets or clears a state bit. The element is marked for restyling only when the bit matters to a
// style: its own rules test it (hover:, focus-visible:, ...), other elements' rules test it on this
// element (group-*, peer-*, in-*), or an ancestor's has-* rule does (StyleTrack::deps, watch,
// watch_anc, recorded by the cascade whether the rule matched or not), or it has no style yet.
// Moving the pointer over elements no rule tests for hover then restyles nothing and costs no frame.
IW_INLINE bool set_state(Element* el, u32 bit, bool on) {
  if (((el->state & bit) != 0) == on) return false;
  el->state ^= bit;
  const StyleTrack& tr = el->style_track;
  if (!el->style || ((tr.deps | tr.watch | tr.watch_anc) & bit)) mark_dirty(el, DirtyStyle);
  return true;
}

// Moves a bit that marks an element and its ancestors (active, focus-within) from old's chain to
// now's chain, touching only the elements that change.
bool move_chain(Element* old, Element* now, u32 bit) {
  Element* lca = old && now ? common_ancestor(old, now) : nullptr;
  bool changed = false;
  for (Element* e = old; e && e != lca; e = e->parent) changed |= set_state(e, bit, false);
  for (Element* e = now; e; e = e->parent) changed |= set_state(e, bit, true);
  return changed;
}

// Next element in a containing block chain: where scrolling chains to and which scroll containers
// move an element.
Element* containing_parent(const Element* el) {
  Position pos = el->style ? el->style->layout.position : Position::Static;
  Element* p = el->parent;
  if (pos == Position::Absolute) {
    while (p && p->parent && p->style && p->style->layout.position == Position::Static && !p->style->has_transform)
      p = p->parent;
  } else if (pos == Position::Fixed) {
    while (p && p->style && !p->style->has_transform) p = p->parent;
  }
  return p;
}

bool native_focusable(const Element* el) {
  switch (el->tag) {
    case Tag::Button:
    case Tag::Input:
    case Tag::TextArea:
      return true;
    case Tag::A:
      return find_attr(el, "href") != nullptr;
    default:
      return false;
  }
}

IW_INLINE bool text_input(const Element* el) {
  return (el->tag == Tag::Input && !file_input_detail::matches(el)) || el->tag == Tag::TextArea;
}

// The pixels of a scroll container's overlay scrollbars (shown or hidden with its hover state): the
// whole box when a scale, rotation or skew moves the tracks off its bounds' edges.
void damage_scrollbars(Document* doc, Element* el) {
  if (!el->paint_cache || !el->style || !scrollbar_axes(el)) return;
  ElementBox b = element_box(el, doc);
  if (b.transformed || el->style->scrollbar) {
    // A styled track may grow beyond its old bounds; its corner changes visibility too.
    paint_damage(doc, intersect(b.border, b.clip));
    return;
  }
  for (u32 axis = 0; axis < 2; axis++) {
    ScrollbarGeometry g;
    if (scrollbar_geometry(el, b.padding, axis, &g)) paint_damage(doc, intersect(g.track, b.clip));
  }
}

void bar_activity(Element* el, u64 now) {
  const ScrollbarStyle* bars = el->style->scrollbar;
  if (bars && bars->show != ScrollbarShow::Hover && bars->show != ScrollbarShow::Scroll) return;
  f64 delay = bars ? (f64)bars->delay_ms * 1e6 : (f64)kScrollbarHideNs;
  if (delay > 0) scrollbar_show(el, delay >= (f64)(UINT64_MAX - now) ? UINT64_MAX : now + (u64)delay);
}

bool set_hover_bit(Document* doc, Element* el, bool on) {
  if (!set_state(el, StateHover, on)) return false;
  if (!on && el->paint_cache && el->paint_cache->scrolled && el->style && el->style->scrollbar &&
      el->style->scrollbar->show == ScrollbarShow::Hover) bar_activity(el, doc->event_state->time);
  damage_scrollbars(doc, el);
  return true;
}

// Whether el got PointerEnter (it then gets PointerLeave): forgets it.
bool take_entered(EventState& es, Element* el) {
  for (u32 i = 0; i < es.entered.len; i++) {
    if (es.entered[i] != el) continue;
    es.entered.remove_swap(i);
    return true;
  }
  return false;
}

Event make(EventType type, Element* target, const EventState& es) {
  Event e;
  e.type = type;
  e.target = target;
  e.pos = es.pointer;
  e.pointer = es.info;
  e.time = es.time;
  return e;
}

IW_INLINE bool is_primary(const EventState& es, const PointerTrack& t) { return &t == static_cast<const PointerTrack*>(&es); }

// An event of t's pointer (at its position, with its PointerInfo).
Event make_on(EventType type, Element* target, const EventState& es, const PointerTrack& t) {
  Event e = make(type, target, es);
  if (!is_primary(es, t)) {
    e.pos = static_cast<const TouchSlot&>(t).pos;
    e.pointer = t.info;
  }
  return e;
}

TouchSlot* slot_of(EventState& es, u32 pointer) {
  if (!es.slot_count || !pointer) return nullptr;
  for (TouchSlot& s : es.contacts)
    if (s.info.id == pointer) return &s;
  return nullptr;
}

// The track an event's pointer belongs to: a touch contact's or pen's slot, else the primary one
// (its id, or the mouse's id 0 that events a component dispatches itself carry); null for an id no
// press tracks (a forwarded event of a contact that lifted ends nobody's press).
PointerTrack* track_of(EventState& es, u32 pointer) {
  // Slots first: a contact can land with the lifted primary contact's id while others are down.
  if (TouchSlot* s = slot_of(es, pointer)) return s;
  return !pointer || pointer == es.info.id ? &es : nullptr;
}

// The track whose press is id (live), or null.
PointerTrack* track_of_press(EventState& es, u32 id) {
  if (!id) return nullptr;
  if (es.primary.live == id) return &es;
  if (es.slot_count)
    for (TouchSlot& s : es.contacts)
      if (s.info.id && s.primary.live == id) return &s;
  return nullptr;
}

// Hover moves to h (null: nothing hovered): StateHover on h and its ancestors, PointerLeave on the
// elements left (innermost first), PointerEnter on the elements entered (outermost first).
bool set_hover(Document* doc, EventState& es, Element* h, u8 mods) {
  Element* old = doc->hover;
  if (old == h) return false;
  Element* lca = old && h ? common_ancestor(old, h) : nullptr;
  ArenaScope scope(scratch());
  u32 nl = 0, ne = 0;
  for (Element* e = old; e && e != lca; e = e->parent) nl++;
  for (Element* e = h; e && e != lca; e = e->parent) ne++;
  Element** left = arena_array<Element*>(scratch(), nl + ne + 2);
  Element** entered = left + nl;
  Element** related = entered + ne;
  related[0] = old;
  related[1] = h;
  EventRoute watch(doc, nullptr, {left, nl + ne + 2});
  nl = ne = 0;
  for (Element* e = old; e && e != lca; e = e->parent) left[nl++] = e;
  for (Element* e = h; e && e != lca; e = e->parent) entered[ne++] = e;
  for (u32 i = 0; i < nl; i++) set_hover_bit(doc, left[i], false);
  for (u32 i = 0; i < ne; i++) set_hover_bit(doc, entered[i], true);
  doc->hover = h;
  // Disabled elements get no PointerEnter, but whoever got one gets its PointerLeave, even after
  // becoming disabled (a tooltip on a button that disables itself still closes).
  for (u32 i = 0; i < nl; i++) {
    if (!left[i] || !take_entered(es, left[i])) continue;
    Event e = make(EventType::PointerLeave, left[i], es);
    e.related = related[1];
    e.mods = mods;
    dispatch(doc, e);
    if (!watch.doc) return true;
  }
  for (u32 i = ne; i-- > 0;) {
    if (!entered[i] || in_disabled(entered[i])) continue;
    es.entered.push(entered[i]);
    Event e = make(EventType::PointerEnter, entered[i], es);
    e.related = related[0];
    e.mods = mods;
    dispatch(doc, e);
    if (!watch.doc) return true;
  }
  return true;
}

// A hover change on a rail (scrollbar_hover_axis). Rails with scrollbar_painters repaint their
// tracks: the callbacks see ScrollbarPartPaint::state.
static bool rail_hover(Document* doc, Element* el, u8 next, u64 now) {
  if (!scrollbar_hover_axis(doc, el, next, now)) return false;
  if (paint_detail::rail_painters(el)) {
    if (el->style->scrollbar) mark_dirty(el, DirtyPaint);
    damage_scrollbars(doc, el);
  }
  return true;
}

// The rail under the pointer (HitResult::scrollbar).
bool hover_bar(Document* doc, EventState& es, HitResult h) {
  bool changed = es.bar != h.scrollbar && rail_hover(doc, es.bar, 0, es.time);
  if (changed && es.bar->style->scrollbar && es.bar->style->scrollbar->show == ScrollbarShow::Scroll)
    bar_activity(es.bar, es.time);
  es.bar = h.scrollbar;
  return rail_hover(doc, es.bar, (u8)(1 + h.axis), es.time) || changed;
}

// Re-hit tests at the pointer (content moved under it: scrolling, releases).
bool refresh_hover(Document* doc, EventState& es, u8 mods) {
  es.hit_scrolls = g_scrolls;
  if (!es.inside) return false;
  HitResult h = hit(doc, es.pointer);
  bool changed = hover_bar(doc, es, h);
  es.under = h.el;
  return set_hover(doc, es, event_target(h.el), mods) || changed;
}

bool set_active(Document* doc, Element* el) {
  Element* old = doc->active;
  if (old == el) return false;
  doc->active = el;
  return move_chain(old, el, StateActive);
}

void focus_states(Element* el, bool on, bool visible) {
  set_state(el, StateFocus, on);
  set_state(el, StateFocusVisible, on && visible);
}

// StateFocusWithin moves to el's chain (null: nowhere).
void move_within(EventState& es, Element* el) {
  move_chain(es.within, el, StateFocusWithin);
  es.within = el;
}

// The focused element can no longer have focus (disabled, hidden, not rendered anymore, inert): it
// loses it without events and without the focus moving elsewhere, like the browsers' focus fixup;
// Tab continues from where it was.
bool fixup_focus(Document* doc, EventState& es) {
  Element* f = doc->focus;
  if (!f || (is_focusable(f) && (!doc->modal || !is_inert(doc, f)))) return false;
  focus_states(f, false, false);
  move_within(es, nullptr);
  input_detail::invalidate(doc);
  doc->focus = nullptr;
  doc->focus_visible = false;
  es.nav_start = f;
  if (doc->focus_changed) doc->focus_changed(doc, nullptr);
  return true;
}

bool user_can_scroll(const Element* el, V2 d) {
  const Style* s = el->style;
  if (!s || !is_scroll_container(s)) return false;
  V2 mx = scroll_max(el);
  bool x = user_scrollable(s, 0) && ((d.x > 0 && el->scroll().x < mx.x - 0.01f) || (d.x < 0 && el->scroll().x > 0.01f));
  bool y = user_scrollable(s, 1) && ((d.y > 0 && el->scroll().y < mx.y - 0.01f) || (d.y < 0 && el->scroll().y > 0.01f));
  return x || y;
}

IW_INLINE bool snap_pass(const EventState::Motion& m, u32 axis) {
  const u8 bit = (u8)(1u << axis);
  return (m.snapped & bit) && (axis ? m.glide.y : m.glide.x) == 0 && (m.chain & bit);
}

bool wheel_opposes_motion(const EventState& es, const Element* el, V2 d) {
  const EventState::Motion& m = es.motion;
  if (m.el != el || !el->style || !is_scroll_container(el->style)) return false;
  if (m.velocity == V2{}) {
    V2 mv = m.to - el->scroll();
    return (user_scrollable(el->style, 0) && d.x * mv.x < 0) || (user_scrollable(el->style, 1) && d.y * mv.y < 0);
  }
  V2 limit = scroll_max(el);
  V2 vl = {(m.axes & 1) ? dot(m.fx, m.velocity) : 0, (m.axes & 2) ? dot(m.fy, m.velocity) : 0};
  V2 mv = {(m.snapped & 1) && !snap_pass(m, 0) ? m.glide.x : vl.x, (m.snapped & 2) && !snap_pass(m, 1) ? m.glide.y : vl.y};
  for (u32 i = 0; i < 2; i++) {
    bool active = (user_scrollable(el->style, i) && (i ? limit.y : limit.x) > 0.01f) || (m.chain & (1u << i));
    if (active && (i ? d.y * mv.y : d.x * mv.x) < 0) return true;
  }
  return false;
}

bool is_strict_containing_ancestor(const Element* ancestor, const Element* el) {
  if (!ancestor || !el) return false;
  for (Element* p = containing_parent(el); p; p = containing_parent(p))
    if (p == ancestor) return true;
  return false;
}

IW_INLINE void record_chained_snap(EventState& es, Element* el) {
  if (!el) return;
  for (Element* e : es.chained_snaps)
    if (e == el) return;
  es.chained_snaps.push(el);
}

IW_INLINE void remove_chained_snap(EventState& es, const Element* el) {
  for (u32 i = 0; i < es.chained_snaps.len;) {
    if (es.chained_snaps[i] == el) es.chained_snaps.remove_swap(i);
    else i++;
  }
}

Array<Element*> take_chained_snaps(EventState& es, const Element* skip = nullptr) {
  Array<Element*> out;
  if (IW_LIKELY(!es.chained_snaps.len)) return out;
  out = move(es.chained_snaps);
  if (skip) {
    for (u32 i = 0; i < out.len;) {
      if (out[i] == skip) out.remove_swap(i);
      else i++;
    }
  }
  return out;
}

// On a chained fling handoff to `next`, keep strict containing ancestors of `next` in
// `es.chained_snaps` so the handed-off fling can keep scrolling them without an abrupt mid-fling
// snap-back; return non-ancestors to settle immediately.
Array<Element*> take_non_ancestor_chained_snaps(EventState& es, const Element* next) {
  Array<Element*> out;
  if (IW_LIKELY(!es.chained_snaps.len)) return out;
  for (u32 i = 0; i < es.chained_snaps.len;) {
    Element* e = es.chained_snaps[i];
    if (e == next) {
      es.chained_snaps.remove_swap(i);
    } else if (is_strict_containing_ancestor(e, next)) {
      i++;
    } else {
      out.push(e);
      es.chained_snaps.remove_swap(i);
    }
  }
  return out;
}

void append_chained_snap(Array<Element*>& dst, Element* el) {
  if (!el) return;
  for (Element* e : dst)
    if (e == el) return;
  dst.push(el);
}

void append_chained_snaps(Array<Element*>& dst, Array<Element*>&& src) {
  for (Element* el : src) append_chained_snap(dst, el);
}

void erase_chained_snap(Array<Element*>& list, const Element* el) {
  for (u32 i = 0; i < list.len;) {
    if (list[i] == el) list.remove_swap(i);
    else i++;
  }
}

// Ends el's active motion and stopped_snap references. Returns any chained snapped ancestors
// displaced by el's motion unless keep_chained is set. Interactive callers settle the returned
// elements via settle_chained_snaps; teardown callers ignore it so no Scroll is dispatched.
Array<Element*> interrupt_motion(Document* doc, Element* el, bool keep_chained = false) {
  Array<Element*> chained;
  if (!doc || !doc->event_state) return chained;
  EventState& es = *doc->event_state;
  if (es.stopped_snap == el) es.stopped_snap = nullptr;
  if (es.slot_count)
    for (TouchSlot& s : es.contacts)
      if (s.info.id && s.stopped_snap == el) s.stopped_snap = nullptr;
  if (IW_UNLIKELY(es.chained_snaps.len)) remove_chained_snap(es, el);
  if (es.motion.el == el) {
    es.motion.el = nullptr;
    if (!keep_chained) chained = take_chained_snaps(es, el);
    doc->anim_deadline_valid = false;
    if (Runtime* owner = es.motion.owner) owner->arm_work_wake();
  }
  return chained;
}

bool apply_scroll(Document* doc, Element* el, V2 v, u64 now) {
  if (v == el->scroll()) return false;
  el->set_scroll(v);
  g_scrolls++;
  mark_dirty(el, DirtyPaint);
  bar_activity(el, now);
  Event e;
  e.type = EventType::Scroll;
  e.target = el;
  dispatch(doc, e);
  return true;
}

// scroll_to with the time the overlay scrollbars show from.
bool scroll_set(Document* doc, Element* el, V2 offset, u64 now) {
  if (!el->style || !is_scroll_container(el->style)) return false;
  V2 mx = scroll_max(el);
  return apply_scroll(doc, el, {clamp(offset.x, 0.0f, mx.x), clamp(offset.y, 0.0f, mx.y)}, now);
}

// ---- Scroll snapping (scroll_snap)

// el's stops, null when it has none: documents without any pay one count test.
IW_INLINE const SnapStops* snap_stops(const EventState& es, const Element* el) {
  return IW_UNLIKELY(es.snaps.len) ? es.snaps.find(el) : nullptr;
}

// Where el's directional input counts from: the stop a smooth scroll of it is heading to (quick
// wheel notches and key repeats add up), else its offset.
IW_INLINE V2 snap_heading(const EventState& es, const Element* el) {
  return es.motion.el == el && es.motion.velocity == V2{} ? es.motion.to : el->scroll();
}

V2 snap_toward(const Element* el, const SnapStops& s, V2 from, V2 proposed) {
  V2 mx = scroll_max(el);
  return {scroll_detail::snap_toward(from.x, proposed.x, mx.x, s.x()),
          scroll_detail::snap_toward(from.y, proposed.y, mx.y, s.y())};
}

V2 snap_nearest(const Element* el, const SnapStops& s) {
  return scroll_detail::snap_target(el->scroll(), scroll_max(el), s.x(), s.y());
}

bool panning(const EventState& es, const Element* el, const PointerTrack* skip = nullptr);
bool settle_to(Document* doc, Element* el, V2 to, u64 now);

void settle_chained_snaps(Document* doc, Array<Element*>& pending, u64 now, bool instant) {
  if (IW_LIKELY(!pending.len) || !doc || !doc->event_state) return;
  EventRoute watch(doc, nullptr, pending.slice());
  for (u32 i = 0; i < pending.len && watch.doc; i++) {
    Element* el = pending[i];
    if (!el || !doc->event_state) continue;
    EventState& es = *doc->event_state;
    if (panning(es, el) || es.drag == el || es.motion.el == el || es.fling.el == el) continue;
    if (const SnapStops* snap = snap_stops(es, el)) {
      V2 goal = snap_nearest(el, *snap);
      if (instant || es.motion.el || es.fling.el) scroll_set(doc, el, goal, now);
      else settle_to(doc, el, goal, now);
    }
  }
}

// A snapped container's input moves on to `to` (a stop): a smooth scroll on the frames of the
// runtime owning doc, at once without one. Returns whether it moves.
bool settle_to(Document* doc, Element* el, V2 to, u64 now) {
  if (!el->style || !is_scroll_container(el->style)) return false;
  Runtime* rt = doc->runtime;
  if (!rt || detail::element_ui(el) != &rt->ui) {
    Array<Element*> chained = interrupt_motion(doc, el);
    bool moved = false;
    if (IW_UNLIKELY(chained.len)) {
      EventRoute watch(doc, nullptr, chained.slice());
      moved = scroll_set(doc, el, to, now);
      if (watch.doc) settle_chained_snaps(doc, chained, now, true);
    } else {
      moved = scroll_set(doc, el, to, now);
    }
    return moved;
  }
  V2 mx = scroll_max(el);
  bool moves = V2{clamp(to.x, 0.0f, mx.x), clamp(to.y, 0.0f, mx.y)} != el->scroll();
  scroll_detail::smooth_to(*rt, el, to);
  return moves;
}

bool panning(const EventState& es, const Element* el, const PointerTrack* skip) {
  if (es.pan == Pan::On && static_cast<const PointerTrack*>(&es) != skip && es.pan_el == el) return true;
  if (es.slot_count)
    for (const TouchSlot& s : es.contacts)
      if (s.info.id && s.pan == Pan::On && &s != skip && s.pan_el == el) return true;
  return false;
}

// The container a touchpad scrolled settles on its nearest stop, unless a drag or a pan holds it.
void settle_pending(Document* doc) {
  EventState& s = state(doc);
  Element* target = s.settle;
  s.settle = nullptr;
  s.settle_timer = {};
  if (!target || s.drag == target || panning(s, target)) return;
  if (const SnapStops* stops = snap_stops(s, target))
    settle_to(doc, target, snap_nearest(target, *stops), doc->runtime->now());
}

// A touchpad's scrolling of a snapped container: settles on the nearest stop once its deltas
// paused kSnapSettleMs (each delta re-arms the timer). Deltas going to another container end the
// first one's: it settles at once.
void settle_after_wheel(Document* doc, EventState& es, Element* el) {
  Runtime* rt = doc->runtime;
  if (!rt || detail::element_ui(el) != &rt->ui) return;
  if (es.settle_timer.gen) rt->ui.clear_timer(es.settle_timer);
  es.settle_timer = {};
  if (IW_UNLIKELY(es.settle && es.settle != el)) settle_pending(doc);
  es.settle = el;
  es.settle_timer = rt->ui.set_timeout([doc] { settle_pending(doc); }, kSnapSettleMs);
}

void clear_settle(Document* doc, EventState& es) {
  if (es.settle_timer.gen && doc->runtime) doc->runtime->ui.clear_timer(es.settle_timer);
  es.settle = nullptr;
  es.settle_timer = {};
}

void press_bar(Document* doc, EventState& es, Element* scroller, u32 axis, u64 now) {
  ScrollbarGeometry g;
  V2 local;
  if (!element_local_point(scroller, doc, es.pointer, &local) ||
      !scrollbar_geometry(scroller, scrollport_local(scroller, scroller->style->layout), axis, &g)) return;
  const SnapStops* snap = snap_stops(es, scroller);
  const V2 heading = snap ? snap_heading(es, scroller) : V2{};
  Array<Element*> chained = interrupt_motion(doc, scroller);
  f32 p = axis ? local.y : local.x;
  f32 t0 = axis ? g.thumb.y0 : g.thumb.x0, len = axis ? g.thumb.h() : g.thumb.w();
  if (!g.thumb.contains(local)) {
    es.track_press = true;
    Rect port = scrollport_local(scroller, scroller->style->layout);
    f32 direction = p < t0 ? -1.f : p >= t0 + len ? 1.f : 0.f;
    V2 page = axis ? V2{0, port.h()} : V2{port.w(), 0};
    if (IW_UNLIKELY(chained.len)) {
      EventRoute watch(doc, nullptr, chained.slice());
      if (IW_UNLIKELY(snap)) settle_to(doc, scroller, snap_toward(scroller, *snap, heading, heading + page * direction), now);
      else scroll_set(doc, scroller, scroller->scroll() + page * direction, now);
      if (watch.doc) settle_chained_snaps(doc, chained, now, false);
    } else if (IW_UNLIKELY(snap)) {
      settle_to(doc, scroller, snap_toward(scroller, *snap, heading, heading + page * direction), now);
    } else {
      scroll_set(doc, scroller, scroller->scroll() + page * direction, now);
    }
    return;
  }
  es.drag = scroller;
  es.drag_axis = axis;
  es.drag_grab = p - t0;
  if (scroller->paint_cache) scroller->paint_cache->scrollbar_drag = (u8)(1 + axis);
  mark_dirty(scroller, DirtyPaint);
  settle_chained_snaps(doc, chained, now, false);
}

void move_drag(Document* doc, EventState& es, u64 now) {
  Element* el = es.drag;
  Array<Element*> chained = interrupt_motion(doc, el);
  u32 axis = es.drag_axis;
  ScrollbarGeometry g;
  V2 local;
  if (!element_local_point(el, doc, es.pointer, &local) ||
      !scrollbar_geometry(el, scrollport_local(el, el->style->layout), axis, &g)) {
    settle_chained_snaps(doc, chained, now, false);
    return;
  }
  f32 p = axis ? local.y : local.x;
  if (g.range <= 0) {
    settle_chained_snaps(doc, chained, now, false);
    return;
  }
  f32 frac = (p - es.drag_grab - g.start) / g.range;
  V2 mx = scroll_max(el);
  V2 to = el->scroll();
  if (axis) to.y = clamp(frac, 0.0f, 1.0f) * mx.y;
  else to.x = clamp(frac, 0.0f, 1.0f) * mx.x;
  if (IW_UNLIKELY(chained.len)) {
    EventRoute watch(doc, nullptr, chained.slice());
    scroll_set(doc, el, to, now);
    if (watch.doc) settle_chained_snaps(doc, chained, now, false);
  } else {
    scroll_set(doc, el, to, now);
  }
}

void end_drag(Document* doc, EventState& es, u64 now) {
  Element* el = es.drag;
  es.drag = nullptr;
  if (el->paint_cache) el->paint_cache->scrollbar_drag = 0;
  mark_dirty(el, DirtyPaint);
  bar_activity(el, now);
  damage_scrollbars(doc, el);
  if (const SnapStops* snap = snap_stops(es, el)) settle_to(doc, el, snap_nearest(el, *snap), now);
}

void focus_impl(Document* doc, Element* el, bool visible, MouseButton button, u8 mods);

// Default action of a focusable press target: focus it (text inputs show the focus), else blur and
// let Tab continue from the pressed node (raw: the text node itself on text), like browsers.
void focus_on_press(Document* doc, EventState& es, Element* target, Element* raw, const platform::Event& pe) {
  Element* f = target;
  while (f && !is_focusable(f)) f = f->parent;
  if (f) {
    focus_impl(doc, f, text_input(f), pe.button, pe.mods);
    return;
  }
  blur(doc);
  es.nav_start = raw ? raw : target;
}

bool is_button(const Element* el) {
  return el->tag == Tag::Button || (el->tag == Tag::A && find_attr(el, "href"));
}

// A Button that submits its form when clicked: type submit or no type, inside a Form.
bool submits(const Element* el) {
  if (el->tag != Tag::Button) return false;
  const Attr* t = find_attr(el, "type");
  return !t || t->value == Str("submit");
}

// Elements a label can name (HTML's labelable elements we have): text controls and buttons (the reference
// checkboxes, switches and radios are buttons).
bool labelable(const Element* el) { return el->tag == Tag::Input || el->tag == Tag::TextArea || el->tag == Tag::Button; }

// Interactive content (HTML): a click inside a label on one of these is its own, the label does not
// forward it.
bool interactive(const Element* el) { return labelable(el) || (el->tag == Tag::A && find_attr(el, "href")); }

Element* find_id(Element* el, Str id) {
  for (Element* p = el; p;) {
    if (const Attr* a = find_attr(p, "id"); a && a->value == id) return p;
    if (p->first) {
      p = p->first;
      continue;
    }
    while (p && p != el && !p->next) p = p->parent;
    if (!p || p == el) break;
    p = p->next;
  }
  return nullptr;
}

// The control a label names: the element its for attribute names (when labelable), else its first
// labelable descendant.
Element* label_control(Document* doc, Element* label) {
  if (const Attr* f = find_attr(label, "for")) {
    Element* el = f->value.len() && doc->root ? find_id(doc->root, f->value) : nullptr;
    return el && labelable(el) ? el : nullptr;
  }
  for (Element* p = label->first; p;) {
    if (labelable(p)) return p;
    if (p->first) {
      p = p->first;
      continue;
    }
    while (p && p != label && !p->next) p = p->parent;
    if (!p || p == label) break;
    p = p->next;
  }
  return nullptr;
}

// The default action of a click no handler prevented: a submit button submits its form; a click on
// a label (not on interactive content inside it) activates its control like browsers do: the
// control takes the focus as a press would (text controls show it) and is clicked (a checkbox
// toggles, a submit button submits).
void click_default(Document* doc, Element* el, u8 mods) {
  if (file_input_detail::matches(el)) {
    if (!in_disabled(el) && !is_inert(doc, el)) file_input_detail::activate(doc, el);
    return;
  }
  if (submits(el)) {
    if (in_disabled(el)) return;
    if (Element* form = form_of(el)) submit(doc, form, el);
    return;
  }
  for (Element* p = el; p; p = p->parent) {
    if (p->tag == Tag::Label) {
      Element* c = label_control(doc, p);
      if (!c || in_disabled(c) || is_inert(doc, c) || contains(c, el)) return;
      if (is_focusable(c)) focus(doc, c, text_input(c));
      click(doc, c, mods);
      return;
    }
    if (interactive(p)) return;
  }
}

// A click the keyboard caused (Enter, Space): detail 0, like the DOM's.
void activate(Document* doc, EventState& es, Element* el, u8 mods) {
  Event c = make(EventType::Click, el, es);
  c.button = MouseButton::Left;
  c.clicks = 0;
  c.mods = mods;
  dispatch(doc, c);
  if (!c.prevented) click_default(doc, el, mods);
}

// Context menus open on release on Windows, on press elsewhere.
#if IW_OS_WINDOWS
constexpr bool kContextMenuOnRelease = true;
#else
constexpr bool kContextMenuOnRelease = false;
#endif

// ---- Press activation (press_active), one per track

// Whether a track still refers to the press id (its latest press, its drag's, click or capture).
IW_INLINE bool press_in_use(const PointerTrack& t, u32 id) {
  return t.press_serial == id || t.press_live == id || t.primary.live == id || t.primary.delivery == id ||
         t.primary.click == id || t.capture.press == id;
}

// The document's next press id. One counter serves every pointer and button: an id names one press
// (Event::press, press_active, a drag's press), never 0. Once the counter wraps, it skips the ids
// a track still refers to, so a held press never shares its id with a new one.
u32 next_press(EventState& es) {
  for (;;) {
    u32 id = ++es.press_ids;
    if (!id) continue;
    bool used = id == es.delivering || press_in_use(es, id);
    if (es.slot_count)
      for (const TouchSlot& s : es.contacts)
        used |= s.info.id && (s.serial == id || press_in_use(s, id));
    if (!used) return id;
  }
}

// t's latest press activates nothing anymore (press_active is false for it).
IW_INLINE void end_activation(PointerTrack& t) {
  t.press_live = 0;
  t.live_target = nullptr;
}

// A press of t's pointer: its id (Event::press, and its PrimaryPress for the left button) and
// its activation, which starts before any handler runs and ends t's previous one, not another
// pointer's (a second finger's press leaves the first finger's drag and menu press alone).
IW_INLINE u32 start_press(EventState& es, PointerTrack& t, MouseButton button) {
  u32 id = next_press(es);
  t.press_serial = t.press_live = id;
  t.live_button = button;
  t.live_target = nullptr;
  return id;
}

// The primary pointer's press started with serial (pointer_down) is still the one under way: no
// handler released, cancelled or replaced it.
IW_INLINE bool press_current(const EventState& es, u32 serial, MouseButton button) {
  return es.press_serial == serial && (es.buttons & button_bit(button));
}

// The tracks whose activation holds a target inside el (or which match a predicate on it) end it.
template<typename F> void end_activations(EventState& es, F&& ends) {
  if (es.press_live && ends(es.live_target)) end_activation(es);
  if (es.slot_count)
    for (TouchSlot& s : es.contacts)
      if (s.info.id && s.press_live && ends(s.live_target)) end_activation(s);
}

// ---- Touch panning (Pan, PointerTrack)

u8 touch_axes(TouchAction a) {
  switch (a) {
    case TouchAction::None: return 0;
    case TouchAction::PanX: return 1;
    case TouchAction::PanY: return 2;
    default: return 3;
  }
}

// A position of a pending or panning contact. A repeated one (a digitizer resending a resting
// contact) keeps the time the contact got there: the release velocity stays the movement's.
IW_INLINE void push_pan_sample(PointerTrack& t, V2 pos, u64 time) {
  if (t.pan_sample_count && t.pan_samples[(t.pan_sample_count - 1) % kPanSamples].pos == pos) return;
  t.pan_samples[t.pan_sample_count % kPanSamples] = {pos, time};
  t.pan_sample_count++;
}

// Unprojects a movement from a scroller's local frame (rows fx, fy of its inverse transform) back
// to window coordinates.
IW_INLINE bool unproject(V2 fx, V2 fy, V2 local, V2* out) {
  f32 det = fx.x * fy.y - fx.y * fy.x;
  if (det == 0) return false;
  *out = {(fy.y * local.x - fx.y * local.y) / det, (fx.x * local.y - fy.x * local.x) / det};
  return true;
}

IW_INLINE void start_pan(PointerTrack& t, const platform::Event& pe, Element* target, u64 now) {
  bool touch = pe.pointer.type == platform::PointerType::Touch && pe.button == MouseButton::Left && target;
  t.pan = touch ? Pan::Pending : Pan::Off;
  t.pan_el = touch ? target : nullptr;
  t.pan_from = pe.pos;
  t.pan_self = 0;
  t.pan_chained = 0;
  t.pan_sample_count = 0;
  if (touch) push_pan_sample(t, pe.pos, now);
}

// Settles a snapped container whose fling a press stopped, if nothing else took it over.
void settle_snap_el(Document* doc, EventState& es, Element* el, u64 now) {
  if (!el || panning(es, el) || es.drag == el || es.motion.el == el || es.fling.el == el) return;
  if (const SnapStops* snap = snap_stops(es, el)) {
    V2 goal = snap_nearest(el, *snap);
    if (es.motion.el || es.fling.el) scroll_set(doc, el, goal, now);
    else settle_to(doc, el, goal, now);
  }
}

void settle_caught(Document* doc, EventState& es, PointerTrack& t, u64 now) {
  Element* el = t.stopped_snap;
  if (!el) return;
  t.stopped_snap = nullptr;
  settle_snap_el(doc, es, el, now);
}

// The press of t ends without its release (a pan took it): its capture target gets PointerCancel.
// The press state is cleared first: the handlers may free t or start another press.
void cancel_track_press(Document* doc, EventState& es, PointerTrack& t) {
  Element* c = t.capture.target;
  Event e = make_on(EventType::PointerCancel, c, es, t);
  t.capture = {};  // handlers see the press over
  end_activation(t);
  if (is_primary(es, t)) {
    es.press = nullptr;
    set_active(doc, nullptr);
  }
  if (c) dispatch(doc, e);
  else t.primary.end(t.capture, nullptr);
}

// A pending pan decides once the contact moved kPanSlop px with its press unclaimed: the nearest
// scroll container in the pressed element's containing block chain that can scroll along the
// movement's dominant axis in its own space (a transform maps the movement), the touch-action of
// the chain up to it allowing that axis, pans from then on (the press is cancelled). Else the
// contact never pans.
bool try_pan(Document* doc, EventState& es, PointerTrack& t, V2 pos) {
  if (!t.primary.live || t.primary.owner.index || !t.pan_el) {
    t.pan = Pan::Off;
    t.pan_el = nullptr;
    return false;
  }
  V2 d = pos - t.pan_from;
  push_pan_sample(t, pos, es.time);
  if (fabsf(d.x) < kPanSlop && fabsf(d.y) < kPanSlop) return false;
  u8 allowed = 3;
  Element* scroller = nullptr;
  V2 fx = {1, 0}, fy = {0, 1};
  for (Element* el = t.pan_el; el; el = containing_parent(el)) {
    if (doc->modal && is_inert(doc, el)) break;
    if (el->style) allowed &= touch_axes(el->style->touch_action);
    if (!allowed) break;
    if (!el->style || !(user_scrollable(el->style, 0) || user_scrollable(el->style, 1))) continue;
    Rect box;
    bool transformed = false;
    fx = {1, 0};
    fy = {0, 1};
    if (!gesture_detail::press_frame(el, doc, box, transformed, fx, fy)) continue;
    V2 local = {dot(fx, d), dot(fy, d)};
    u32 axis = fabsf(local.x) > fabsf(local.y) ? 0 : 1;
    if (!(allowed & (1u << axis))) continue;
    V2 step = axis ? V2{0, -local.y} : V2{-local.x, 0};  // content follows the finger: the offset goes the other way
    if (user_can_scroll(el, step)) {
      scroller = el;
      break;
    }
  }
  if (!scroller) {
    t.pan = Pan::Off;
    t.pan_el = nullptr;
    return false;
  }
  V2 mx = scroll_max(scroller);
  t.pan = Pan::On;
  t.pan_el = scroller;
  t.pan_from = pos;
  t.pan_x = fx;
  t.pan_y = fy;
  // Keep touch-action (pan_axes) distinct from scroller's own scroll-range axes (pan_self) so
  // rotated chaining preserves ancestor axes and single-axis overflow-auto does not leak wobble.
  t.pan_axes = allowed;
  t.pan_self = (u8)((user_scrollable(scroller->style, 0) && mx.x > 0.01f ? 1 : 0) |
                    (user_scrollable(scroller->style, 1) && mx.y > 0.01f ? 2 : 0));
  Element* caught = t.stopped_snap == scroller ? nullptr : t.stopped_snap;
  t.stopped_snap = nullptr;
  EventRoute watch(doc, nullptr, {&caught, 1});
  cancel_track_press(doc, es, t);
  if (watch.doc && caught) settle_snap_el(doc, es, caught, es.time);
  return true;
}

// The nearest scroll container above el that can scroll by w (a window movement of the content
// offset) along an axis the touch-action of the elements up to it leaves in allowed; fx, fy: its
// axes (rows of its inverse transform). No overscroll containment: Style has no
// overscroll-behavior (the overscroll-* classes are ignored), so movement always chains.
Element* chain_target(Document* doc, Element* el, V2 w, u8& allowed, V2& fx, V2& fy) {
  while ((el = containing_parent(el)) != nullptr) {
    if (doc->modal && is_inert(doc, el)) return nullptr;
    if (!el->style) continue;
    allowed &= touch_axes(el->style->touch_action);
    if (!allowed) return nullptr;
    if (!user_scrollable(el->style, 0) && !user_scrollable(el->style, 1)) continue;
    Rect box;
    bool transformed = false;
    fx = {1, 0};
    fy = {0, 1};
    if (gesture_detail::press_frame(el, doc, box, transformed, fx, fy) &&
        user_can_scroll(el, {(allowed & 1) ? dot(fx, w) : 0, (allowed & 2) ? dot(fy, w) : 0})) return el;
  }
  return nullptr;
}

// The contact's movement since its last event scrolls by as much (other contacts may pan the same
// container: each adds its own movement). What the container cannot take at its end moves the
// nearest scrollable ancestor (chain_target), like the wheel: a list at its top under a finger
// pulling down leaves the page to scroll up.
bool move_pan(Document* doc, PointerTrack& t, V2 pos, u64 now) {
  if (!t.pan_el) {
    t.pan = Pan::Off;
    return false;
  }
  push_pan_sample(t, pos, now);
  V2 w = t.pan_from - pos;
  t.pan_from = pos;
  Element* el = t.pan_el;
  const u32 press = t.press_serial;
  V2 fx = t.pan_x, fy = t.pan_y;
  u8 allowed = t.pan_axes;
  u8 rest_axes = 0;
  bool moved = false;
  Array<Element*> chained;
  while (el && el->style && (!doc->modal || !is_inert(doc, el))) {
    append_chained_snaps(chained, interrupt_motion(doc, el));  // the finger takes over from a glide or a smooth scroll
    V2 local = {(allowed & 1) ? dot(fx, w) : 0, (allowed & 2) ? dot(fy, w) : 0};
    const bool first = el == t.pan_el;
    V2 step = {user_scrollable(el->style, 0) && (!first || (t.pan_self & 1)) ? local.x : 0,
               user_scrollable(el->style, 1) && (!first || (t.pan_self & 2)) ? local.y : 0};
    V2 from = el->scroll(), mx = scroll_max(el);
    V2 to = {clamp(from.x + step.x, 0.f, mx.x), clamp(from.y + step.y, 0.f, mx.y)};
    V2 delta = to - from;
    if (delta != V2{} && IW_UNLIKELY(chained.len)) erase_chained_snap(chained, el);
    // On pan_el, only remainder on axes it can scroll chains; on ancestors, pass through local so
    // an orthogonal middle container still chains to a grandparent.
    V2 rest = (first ? step : local) - delta;
    if (first) {
      rest_axes = (u8)((fabsf(rest.x) >= 0.001f ? 1 : 0) | (fabsf(rest.y) >= 0.001f ? 2 : 0));
    } else if (delta != V2{}) {
      // Record chaining only on pan_el's axes whose overflow actually moved this ancestor.
      V2 dw;
      if (unproject(fx, fy, delta, &dw)) {
        V2 ds = {dot(t.pan_x, dw), dot(t.pan_y, dw)};
        u8 bits = (u8)((fabsf(ds.x) > 1e-3f ? 1 : 0) | (fabsf(ds.y) > 1e-3f ? 2 : 0));
        t.pan_chained |= (u8)(rest_axes & bits);
      }
    }
    if (fabsf(rest.x) < 0.001f && fabsf(rest.y) < 0.001f) {
      if (IW_UNLIKELY(chained.len)) {
        EventRoute watch(doc, nullptr, chained.slice());
        moved |= scroll_set(doc, el, to, now);
        if (watch.doc) settle_chained_snaps(doc, chained, now, false);
        return moved;
      }
      return scroll_set(doc, el, to, now) || moved;
    }
    EventRoute watch(doc, nullptr, {&el, 1});
    if (IW_UNLIKELY(chained.len)) {
      EventRoute chain_watch(doc, nullptr, chained.slice());
      moved |= scroll_set(doc, el, to, now);
    } else {
      moved |= scroll_set(doc, el, to, now);
    }
    if (!watch.doc) return moved;
    if (!el || t.pan != Pan::On || t.press_serial != press || t.pan_from != pos) break;
    // The remainder is in this scroller's axes. Undo its inverse frame before projecting into an
    // ancestor, which may have a different scale or rotation.
    if (!unproject(fx, fy, rest, &w)) break;
    el = chain_target(doc, el, w, allowed, fx, fy);
  }
  if (IW_UNLIKELY(chained.len)) settle_chained_snaps(doc, chained, now, false);
  return moved;
}

IW_INLINE void stop_pan(PointerTrack& t) {
  t.pan = Pan::Off;
  t.pan_el = nullptr;
}

// A press stops a fling at once (what the press lands on then sees the content at rest).
// Returns the stopped container (null when no fling was running), remembering a snapped container
// on `t` so releasing without panning settles it onto a stop. May dispatch synchronous Scroll when
// settling displaced chained snapped ancestors, so callers must guard doc and slot liveness.
IW_INLINE Element* stop_fling(Document* doc, EventState& es, PointerTrack& t) {
  if (!es.motion.el || es.motion.velocity == V2{}) return nullptr;
  Element* el = es.motion.el;
  Array<Element*> chained = interrupt_motion(doc, el);
  if (snap_stops(es, el)) {
    t.stopped_snap = el;
    settle_chained_snaps(doc, chained, es.time, false);
  } else {
    Element* keep = nullptr;
    for (u32 i = 0; i < chained.len; i++)
      if (chained[i] != el && snap_stops(es, chained[i])) {
        keep = chained[i];
        chained.remove_swap(i);
        break;
      }
    t.stopped_snap = keep;
    settle_chained_snaps(doc, chained, es.time, false);
  }
  return el;
}

// A pan lifting with speed (the content's velocity over the contact's last 100 ms) asks for a
// fling (EventState::fling), unless the contact rested before lifting or another contact still
// pans the same container: the content stays under that finger. A snapped container's pan lifting
// without a fling asks for a settle on its nearest stop instead (no velocity).
void request_fling(Document* doc, EventState& es, PointerTrack& t, V2 pos, u64 now) {
  if (!t.pan_el || !t.pan_sample_count) return;
  if (panning(es, t.pan_el, &t)) return;
  auto queue = [&](EventState::Motion next) {
    Element* prior = es.fling.el && es.fling.el != next.el && !panning(es, es.fling.el, &t) ? es.fling.el : nullptr;
    es.fling = next;
    if (IW_UNLIKELY(prior))
      if (const SnapStops* ps = snap_stops(es, prior)) scroll_set(doc, prior, snap_nearest(prior, *ps), now);
  };
  auto settle = [&] {
    if (snap_stops(es, t.pan_el)) queue({t.pan_el, nullptr, {}, {}, now, {}, t.pan_x, t.pan_y, t.pan_axes});
  };
  const detail::DragSample& last = t.pan_samples[(t.pan_sample_count - 1) % kPanSamples];
  if (last.pos == pos && now > last.time && now - last.time > kFlingRestingNs) return settle();  // rested before lifting
  push_pan_sample(t, pos, now);
  if (t.pan_sample_count < 2) return settle();
  V2 v = gesture_detail::ring_velocity(t.pan_samples, t.pan_sample_count, kPanSamples);
  if (!isfinite(v.x) || !isfinite(v.y)) return settle();
  f64 speed = sqrt((f64)v.x * (f64)v.x + (f64)v.y * (f64)v.y);
  if (!isfinite(speed) || !(speed >= (f64)kFlingMinSpeed)) return settle();
  if (speed > (f64)kFlingMaxSpeed) {
    f64 scale = (f64)kFlingMaxSpeed / speed;
    v = {(f32)((f64)v.x * scale), (f32)((f64)v.y * scale)};
  }
  queue({t.pan_el, nullptr, {}, {}, now, V2{} - v, t.pan_x, t.pan_y, t.pan_axes, t.pan_chained});
}

// ---- Touch contacts and pens besides the primary pointer (TouchSlot)

void free_slot(EventState& es, TouchSlot& s) {
  if (!s.info.id) return;
  s = TouchSlot{};
  es.slot_count--;
}

// The slot still holding the press serial (handlers may have ended it or reused its slot), or null.
TouchSlot* slot_again(EventState& es, u32 serial) {
  if (es.slot_count)
    for (TouchSlot& s : es.contacts)
      if (s.info.id && s.serial == serial) return &s;
  return nullptr;
}

// A press of a pointer while the primary one is pressed: implicit capture to the element pressed,
// its own press (drags), nothing else (no hover, active state, focus, click).
bool slot_down(Document* doc, EventState& es, const platform::Event& pe, EventResult* out) {
  TouchSlot* s = nullptr;
  for (TouchSlot& c : es.contacts)
    if (!c.info.id) {
      s = &c;
      break;
    }
  if (!s) return false;  // more contacts than slots: the extra ones do nothing
  // Initialize the slot before stop_fling so events_destroyed/events_release can see and clear
  // s->stopped_snap if settling a chained snapped ancestor destroys the caught element.
  es.slot_count++;
  s->info = pe.pointer;
  s->pos = pe.pos;
  s->buttons = button_bit(pe.button);
  const u32 id = s->serial = start_press(es, *s, pe.button);
  {
    EventRoute watch(doc, nullptr);
    stop_fling(doc, es, *s);
    if (!watch.doc) return true;
  }
  s = slot_again(es, id);
  if (!s) return true;
  Element* t = event_target(hit(doc, pe.pos).el);
  if (t && in_disabled(t)) t = nullptr;  // disabled elements block the press
  s->live_target = t;
  const bool left = pe.button == MouseButton::Left;
  if (left) s->primary.begin(false, s->capture, id);  // a fresh slot: no drag to retire, no callback
  start_pan(*s, pe, t, es.time);
  if (t) s->capture = {t};
  Event e = make_on(EventType::PointerDown, t, es, *s);
  e.button = pe.button;
  e.clicks = 1;
  e.mods = pe.mods;
  e.press = id;  // this contact's own press: press_active holds while it does
  EventRoute watch(doc, nullptr);
  dispatch_press(doc, e, left ? PressStep::Deliver : PressStep::None, left ? id : 0);
  if (!watch.doc) return true;
  out->prevented = e.prevented;
  out->target = e.target;  // null when a handler removed it
  return true;
}

bool slot_move(Document* doc, EventState& es, TouchSlot& s, const platform::Event& pe, u64 now) {
  s.pos = pe.pos;
  s.info = pe.pointer;
  if (s.pan == Pan::On) return move_pan(doc, s, pe.pos, now);
  Element* target = s.capture.target;
  if (!target) {
    Element* hit_el = event_target(hit(doc, pe.pos).el);
    target = hit_el && !in_disabled(hit_el) ? hit_el : nullptr;
  }
  const u32 serial = s.serial;
  EventRoute watch(doc, nullptr);
  if (target) {
    Event e = make_on(EventType::PointerMove, target, es, s);
    e.mods = pe.mods;
    dispatch_press(doc, e, PressStep::Deliver, s.primary.live);
  }
  if (!watch.doc) return true;
  TouchSlot* again = slot_again(es, serial);
  if (again && again->pan == Pan::Pending) try_pan(doc, es, *again, pe.pos);
  return true;
}

// The release (or cancel) of a slot's pointer frees the slot, then ends its press (drags end with
// pe's sample) and dispatches it: the handlers may press the same pointer again or close the
// document.
bool slot_end(Document* doc, EventState& es, TouchSlot& s, const platform::Event& pe, bool cancel) {
  TouchSlot c = s;
  free_slot(es, s);
  if (c.pan == Pan::On) {
    Element* refs[2] = {c.pan_el, c.stopped_snap};
    EventRoute watch(doc, nullptr, {refs, 2});
    if (!cancel) {
      request_fling(doc, es, c, pe.pos, es.time);
    } else if (refs[0] && !panning(es, refs[0])) {
      if (const SnapStops* snap = snap_stops(es, refs[0]))
        settle_to(doc, refs[0], snap_nearest(refs[0], *snap), es.time);
    }
    if (watch.doc && refs[1]) {
      c.stopped_snap = refs[1];
      settle_caught(doc, es, c, es.time);
    }
    return true;  // the pan cancelled the press: nothing to release
  }
  const bool own = (c.buttons & button_bit(pe.button)) && pe.button == c.live_button;
  c.pos = pe.pos;
  c.info = pe.pointer;
  c.buttons = 0;
  Element* target = c.capture.target;
  if (!target && !cancel) {
    Element* hit_el = event_target(hit(doc, pe.pos).el);
    target = hit_el && !in_disabled(hit_el) ? hit_el : nullptr;
  }
  V2 caught_at = c.stopped_snap ? c.stopped_snap->scroll() : V2{};
  Element* refs[2] = {target, c.stopped_snap};
  EventRoute watch(doc, nullptr, {refs, 2});
  Event e = make_on(cancel ? EventType::PointerCancel : EventType::PointerUp, refs[0], es, c);
  e.button = pe.button;
  e.mods = pe.mods;
  if (!cancel && own) e.press = c.press_serial;
  if (c.primary.live) {
    c.primary.end(c.capture, !cancel && pe.button == MouseButton::Left ? &e : nullptr);
    if (!watch.doc) return true;
    e.target = refs[0];
  }
  if (!cancel || refs[0]) dispatch_press(doc, e, PressStep::None);
  if (watch.doc && refs[1] && refs[1]->scroll() == caught_at) {
    c.stopped_snap = refs[1];
    settle_caught(doc, es, c, es.time);
  }
  return true;
}

void cancel_slots(Document* doc, EventState& es) {
  if (!es.slot_count) return;
  u32 serials[kTouchSlots];
  u32 n = 0;
  for (TouchSlot& s : es.contacts)
    if (s.info.id) serials[n++] = s.serial;
  EventRoute watch(doc, nullptr);
  for (u32 i = 0; i < n && watch.doc; i++) {
    TouchSlot* s = slot_again(es, serials[i]);
    if (!s) continue;
    platform::Event pe = {.kind = platform::EventKind::MouseCancel, .button = MouseButton::Left, .pos = s->pos};
    pe.pointer = s->info;
    slot_end(doc, es, *s, pe, true);
  }
}

bool cancel_press(Document* doc, EventState& es, u64 now);

// A release or cancel while nothing is mounted (no element hears it): it still ends the press it
// belongs to, so the pointers are up when a UI mounts again (a contact held across an unmount and
// lifted meanwhile does not stay down). The press state goes first, the drag callbacks run last.
void release_unmounted(EventState& es, const platform::Event& pe) {
  using platform::EventKind;
  bool cancel = pe.kind == EventKind::MouseCancel;
  if (!cancel && pe.kind != EventKind::MouseUp) return;
  if (TouchSlot* s = slot_of(es, pe.pointer.id)) {
    TouchSlot c = *s;
    free_slot(es, *s);
    if (c.primary.live) c.primary.end(c.capture, nullptr);
    return;
  }
  if (pe.pointer.id != es.info.id) return;
  if (cancel || pe.button == es.live_button) end_activation(es);
  es.buttons = cancel ? 0 : es.buttons & (u8)~button_bit(pe.button);
  if (!es.buttons) {
    es.capture = {};
    es.press = nullptr;
    stop_pan(es);
    es.stopped_snap = nullptr;
  }
  if (cancel || pe.button == MouseButton::Left) es.primary.end(es.capture, nullptr);
}

IW_INLINE bool press_input(platform::EventKind k) {
  using platform::EventKind;
  return k == EventKind::MouseMove || k == EventKind::MouseDown || k == EventKind::MouseUp ||
         k == EventKind::MouseCancel || k == EventKind::MouseLeave;
}

// Input of a pointer other than the primary one's last (pe.pointer.id != es.info.id). Returns
// false when the primary pointer takes it (it was idle: the new pointer becomes the primary one;
// or a mouse press cancelled the touch or pen press the primary pointer had).
bool other_pointer(Document* doc, EventState& es, const platform::Event& pe, u64 now, EventResult* r) {
  using platform::EventKind;
  if (TouchSlot* s = slot_of(es, pe.pointer.id)) {
    r->pointer_role = EventResult::PointerRole::Secondary;
    if (pe.kind == EventKind::MouseMove) r->handled = slot_move(doc, es, *s, pe, now);
    else if (pe.kind == EventKind::MouseUp) r->handled = slot_end(doc, es, *s, pe, false);
    else if (pe.kind == EventKind::MouseCancel) r->handled = slot_end(doc, es, *s, pe, true);
    return true;
  }
  bool idle = !es.buttons && !es.primary.live && !es.drag && es.pan != Pan::On;
  // The primary pointer's own (events_handle), but for a press landing with its last id while
  // other contacts are down: that one gets a slot below.
  if (pe.pointer.id == es.info.id && (!idle || pe.kind != EventKind::MouseDown)) return false;
  // A touch contact or pen becomes the primary pointer only when no other one is down: one that
  // lands while others are (the primary one lifted first) gets a slot like them (no click).
  if (idle && (pe.kind == EventKind::MouseMove || pe.kind == EventKind::MouseDown) &&
      (pe.pointer.type == platform::PointerType::Mouse || !es.slot_count)) {
    es.info = pe.pointer;
    return false;
  }
  if (pe.kind != EventKind::MouseDown) {
    // The release or leave of a pointer no press tracks, a mouse moving during a touch press.
    r->pointer_role = EventResult::PointerRole::Secondary;
    return true;
  }
  if (pe.pointer.type == platform::PointerType::Mouse) {
    EventRoute watch(doc, nullptr);
    cancel_press(doc, es, now);
    if (!watch.doc) return true;
    es.info = pe.pointer;
    r->pointer_role = EventResult::PointerRole::Takeover;
    return false;
  }
  r->pointer_role = EventResult::PointerRole::Secondary;
  r->handled = slot_down(doc, es, pe, r);
  return true;
}

bool pointer_down(Document* doc, EventState& es, const platform::Event& pe, u64 now, EventResult* out) {
  // A tap that stops a fling only stops it: it clicks nothing.
  bool stops = false;
  {
    EventRoute watch(doc, nullptr);
    stops = stop_fling(doc, es, es) != nullptr && pe.pointer.type == platform::PointerType::Touch;
    if (!watch.doc) return true;
  }
  const u32 serial = start_press(es, es, pe.button);
  if (pe.button == MouseButton::Left) es.marker_press = false;  // a release that never came
  paint_detail::anchor_pointer(doc, pe.pos);
  es.pointer = pe.pos;
  es.inside = true;
  if (!es.buttons) es.capture = {};  // no other button held: a capture left from an earlier press is stale
  es.buttons |= button_bit(pe.button);
  HitResult h = hit(doc, pe.pos);
  hover_bar(doc, es, h);
  es.under = h.el;
  Element* refs[] = {event_target(h.el), h.el, h.scrollbar};
  EventRoute watch(doc, nullptr, {refs, 3});
  Element*& t = refs[0];
  // Bound before any handler runs: what they disable or make inert ends the activation.
  es.live_target = t;
  const bool left = pe.button == MouseButton::Left;
  // A handler may have released or cancelled this press, or started a newer one. Releasing the
  // capture (e.g. a menu trigger) ends drag eligibility, not the native press.
  auto current = [&] { return watch.doc && press_current(es, serial, pe.button); };
  if (left) {
    es.track_press = false;
    // Ends the previous press's drag: its callbacks may close the document or start another press.
    es.primary.begin(!stops, es.capture, serial);
    if (!current()) return true;
  }
  start_pan(es, pe, t, now);
  set_hover(doc, es, t, pe.mods);
  if (!current()) return true;
  if (refs[2] && pe.button == MouseButton::Left && !es.drag) {
    // After the enter handlers above, which may have replaced the markers.
    f32 to;
    if (IW_UNLIKELY(paint_detail::marker_jump(doc, refs[2], h.axis, pe.pos, now, &to))) {
      Element* el = refs[2];
      V2 target = el->scroll();
      (h.axis ? target.y : target.x) = to;
      if (const SnapStops* snap = snap_stops(es, el)) target = scroll_detail::snap_target(target, scroll_max(el), snap->x(), snap->y());
      es.marker_press = true;
      stop_pan(es);  // a touch contact on the band neither pans nor flings
      Array<Element*> chained = interrupt_motion(doc, el);
      if (IW_UNLIKELY(chained.len)) {
        EventRoute chain_watch(doc, nullptr, chained.slice());
        scroll_set(doc, el, target, now);  // its Scroll listeners may end the press or the document
        if (watch.doc) settle_chained_snaps(doc, chained, now, false);
      } else {
        scroll_set(doc, el, target, now);  // its Scroll listeners may end the press or the document
      }
      return true;
    }
    stop_pan(es);
    press_bar(doc, es, refs[2], h.axis, now);
    return true;
  }
  if (!t) {
    // A press on no element (empty space): the document listeners hear it (target null).
    Event e = make(EventType::PointerDown, nullptr, es);
    e.button = pe.button;
    e.clicks = pe.clicks;
    e.mods = pe.mods;
    e.press = serial;
    dispatch_press(doc, e, left ? PressStep::Deliver : PressStep::None, left ? serial : 0);
    if (current() && !e.prevented) blur(doc);
    return true;
  }
  if (in_disabled(t)) {
    // Disabled elements block the press: no events, no capture, no click; focus still moves.
    focus_on_press(doc, es, t, refs[1], pe);
    return true;
  }
  // The implicit capture comes first: a PointerDown handler may release it (a menu opening under
  // the press lets the moves and the release reach its items) or redirect it.
  if (!es.capture.target) es.capture = {t};
  Event e = make(EventType::PointerDown, t, es);
  e.button = pe.button;
  e.clicks = pe.clicks;
  e.mods = pe.mods;
  e.press = serial;
  auto* context = input_detail::active(doc);
  bool places_caret = pe.button == platform::MouseButton::Left;
#if IW_OS_LINUX
  places_caret |= pe.button == platform::MouseButton::Middle;
#endif
  if (context) context->press_focus = places_caret ? t : nullptr;
  bool new_press_focus = places_caret && t != doc->focus;
  dispatch_press(doc, e, left ? PressStep::Deliver : PressStep::None, left ? serial : 0);
  out->prevented = e.prevented;
  if (!e.target) return true;
  // A handler may have released or cancelled this press, or started a newer one: the press state
  // (active, click synthesis, focus, the context menu) is that one's now.
  if (press_current(es, serial, pe.button)) {
    if (left) set_active(doc, t);
    es.press = t;
    es.press_button = pe.button;
    es.press_clicks = pe.clicks;
    if (!e.prevented) focus_on_press(doc, es, t, refs[1], pe);
  }
  if (context) {
    context->retained_caret = new_press_focus && e.prevented && watch.doc && t && t == doc->focus;
    context->press_focus = nullptr;
  }
  // The focus handlers may have ended the press too.
  if (watch.doc && t && press_current(es, serial, pe.button) && !kContextMenuOnRelease &&
      pe.button == MouseButton::Right) {
    Event m = make(EventType::ContextMenu, t, es);
    m.button = pe.button;
    m.mods = pe.mods;
    dispatch(doc, m);
  }
  out->target = t;
  return true;
}

bool pointer_up(Document* doc, EventState& es, const platform::Event& pe, u64 now) {
  // The release ends the press its button started: held, and the latest press of the pointer.
  const bool own = (es.buttons & button_bit(pe.button)) && pe.button == es.live_button;
  if (pe.button == es.live_button) end_activation(es);
  const u32 serial = es.press_serial;
  es.pointer = pe.pos;
  es.buttons &= (u8)~button_bit(pe.button);
  if (es.pan == Pan::On) {
    EventRoute watch(doc, nullptr);
    request_fling(doc, es, es, pe.pos, now);
    if (!watch.doc) return true;
    stop_pan(es);  // the pan cancelled the press: nothing to release
    if (es.buttons == 0) settle_caught(doc, es, es, now);
    return true;
  }
  if (es.marker_press && pe.button == MouseButton::Left) {
    // A marker jump: its press dispatched nothing, so the release dispatches nothing either.
    es.marker_press = false;
    EventRoute watch(doc, nullptr);
    es.primary.end(es.capture, nullptr);
    if (!watch.doc || es.press_serial != serial) return true;
    if (es.buttons == 0) {
      es.capture = {};
      es.press = nullptr;
      es.pan = Pan::Off;
      es.pan_el = nullptr;
      set_active(doc, nullptr);
      settle_caught(doc, es, es, now);
      if (!watch.doc) return true;
    }
    refresh_hover(doc, es, pe.mods);
    return true;
  }
  if ((es.drag || es.track_press) && pe.button == MouseButton::Left) {
    EventRoute watch(doc, nullptr);
    es.primary.end(es.capture, nullptr);
    if (!watch.doc || es.press_serial != serial) return true;
    if (es.drag) end_drag(doc, es, now);
    es.track_press = false;
    if (watch.doc && es.buttons == 0) {
      settle_caught(doc, es, es, now);
      if (!watch.doc) return true;
    }
    refresh_hover(doc, es, pe.mods);
    return true;
  }
  HitResult h = hit(doc, pe.pos);
  hover_bar(doc, es, h);
  es.under = h.el;
  Element* refs[] = {event_target(h.el), nullptr};
  EventRoute watch(doc, nullptr, {refs, 2});
  Element*& hit = refs[0];
  // The element that got the press gets the release, even when it became disabled meanwhile (a
  // press-and-hold stepper disabled at its maximum still stops); otherwise the element under the
  // pointer unless disabled.
  Element* target = es.capture.target ? es.capture.target : hit && !in_disabled(hit) ? hit : nullptr;
  bool click_release_target = false;
  {
    // No target (released over no element, or a disabled one): only the document listeners hear it.
    Event e = make(EventType::PointerUp, target, es);
    e.button = pe.button;
    e.mods = pe.mods;
    e.press = own ? serial : 0;
    dispatch(doc, e);
    click_release_target = e.click_release_target && e.target == hit;
  }
  // A PointerUp handler started a newer press: the press state (click, capture, active) is its own.
  if (!watch.doc || es.press_serial != serial) return true;
  if (pe.button == MouseButton::Left && es.primary.take_click(serial) && es.press && hit && es.press_button == pe.button) {
    Element*& c = refs[1];
    c = click_release_target ? hit : common_ancestor(es.press, hit);
    if (c && !in_disabled(c)) {
      es.clicking = true;
      Event e = make(EventType::Click, c, es);
      e.button = pe.button;
      e.clicks = es.press_clicks;
      e.mods = pe.mods;
      dispatch(doc, e);
      if (c && !e.prevented) click_default(doc, c, pe.mods);
      if (c && es.press_clicks == 2) {
        Event d = make(EventType::DoubleClick, c, es);
        d.button = pe.button;
        d.clicks = 2;
        d.mods = pe.mods;
        dispatch(doc, d);
      }
      if (!watch.doc) return true;
      es.clicking = false;
    }
  }
  if (kContextMenuOnRelease && pe.button == MouseButton::Right && hit && !in_disabled(hit)) {
    Event m = make(EventType::ContextMenu, hit, es);
    m.button = pe.button;
    m.mods = pe.mods;
    dispatch(doc, m);
  }
  if (!watch.doc) return true;
  if (es.buttons == 0) {
    es.capture = {};
    es.press = nullptr;
    es.pan = Pan::Off;
    es.pan_el = nullptr;
    set_active(doc, nullptr);
    settle_caught(doc, es, es, now);
    if (!watch.doc) return true;
  }
  set_hover(doc, es, hit ? hit : event_target(es.under), pe.mods);
  return true;
}

bool pointer_move(Document* doc, EventState& es, const platform::Event& pe, u64 now) {
  const u32 id = es.primary.live;
  V2 previous = es.inside ? es.pointer : pe.pos;
  if (!es.inside) paint_detail::anchor_pointer(doc, pe.pos);
  es.pointer = pe.pos;
  es.inside = true;
  if (es.pan == Pan::On) return move_pan(doc, es, pe.pos, now);
  if (es.drag) {
    move_drag(doc, es, now);
    return true;
  }
  HitResult h = hit(doc, pe.pos, previous);
  bool part_changed = hover_bar(doc, es, h);
  es.under = h.el;
  Element* hit = event_target(h.el);
  EventRoute watch(doc, nullptr, {&hit, 1});
  bool changed = set_hover(doc, es, hit, pe.mods) || part_changed;
  if (!watch.doc) return changed;
  Element* target = es.capture.target ? es.capture.target : hit && !in_disabled(hit) ? hit : nullptr;  // as for releases
  if (target) {
    Event e = make(EventType::PointerMove, target, es);
    e.mods = pe.mods;
    changed |= dispatch_press(doc, e, PressStep::Deliver, id);
  }
  // The handlers may have closed the document or ended the press (a newer one keeps its own pan).
  if (watch.doc && es.pan == Pan::Pending && es.primary.live == id) changed |= try_pan(doc, es, es, pe.pos);
  return changed;
}

bool wheel(Document* doc, EventState& es, const platform::Event& pe, u64 now) {
  es.pointer = pe.pos;
  es.inside = true;
  V2 d = wheel_delta(pe);
  if (d.x == 0 && d.y == 0) return false;
  HitResult h = hit(doc, pe.pos);
  hover_bar(doc, es, h);
  es.under = h.el;
  Element* t = event_target(h.el);
  set_hover(doc, es, t, pe.mods);
  if (!t) return false;
  if (!in_disabled(t)) {
    Event e = make(EventType::Wheel, t, es);
    e.delta = d;
    e.mods = pe.mods;
    dispatch(doc, e);
    if (e.prevented) return true;
  }
  Array<Element*> pending;
  for (Element* el = t; el; el = containing_parent(el)) {
    if (doc->modal && is_inert(doc, el)) break;  // the scroll lock of a modal layer: nothing below scrolls
    if (!user_can_scroll(el, d)) {
      if (wheel_opposes_motion(es, el, d)) {
        if (const SnapStops* snap = snap_stops(es, el))
          if (snap_nearest(el, *snap) != el->scroll()) append_chained_snap(pending, el);
        append_chained_snaps(pending, interrupt_motion(doc, el));
      }
      continue;
    }
    const SnapStops* snap = snap_stops(es, el);
    const V2 heading = snap ? snap_heading(es, el) : V2{};
    if (IW_UNLIKELY(pending.len)) erase_chained_snap(pending, el);
    append_chained_snaps(pending, interrupt_motion(doc, el));
    V2 to = el->scroll();
    if (user_scrollable(el->style, 0)) to.x += d.x;
    if (user_scrollable(el->style, 1)) to.y += d.y;
    if (IW_UNLIKELY(snap)) {
      // A notch goes to the next stop its way; a touchpad follows the fingers, then settles.
      if (pe.precise) {
        EventRoute watch(doc, nullptr, {&el, 1});
        if (IW_UNLIKELY(pending.len)) {
          EventRoute chain_watch(doc, nullptr, pending.slice());
          if (scroll_set(doc, el, to, now) && watch.doc) refresh_hover(doc, es, pe.mods);
          if (watch.doc) settle_chained_snaps(doc, pending, now, false);
        } else if (scroll_set(doc, el, to, now) && watch.doc) {
          refresh_hover(doc, es, pe.mods);
        }
        if (watch.doc && el && snap_stops(es, el)) settle_after_wheel(doc, es, el);
      } else {
        if (IW_UNLIKELY(pending.len)) {
          EventRoute chain_watch(doc, nullptr, pending.slice());
          settle_to(doc, el, snap_toward(el, *snap, heading, heading + (to - el->scroll())), now);
          if (chain_watch.doc) settle_chained_snaps(doc, pending, now, false);
        } else {
          settle_to(doc, el, snap_toward(el, *snap, heading, heading + (to - el->scroll())), now);
        }
      }
      return true;
    }
    if (IW_UNLIKELY(pending.len)) {
      EventRoute watch(doc, nullptr, pending.slice());
      if (scroll_set(doc, el, to, now) && watch.doc) refresh_hover(doc, es, pe.mods);
      if (watch.doc) settle_chained_snaps(doc, pending, now, false);
    } else if (scroll_set(doc, el, to, now)) {
      refresh_hover(doc, es, pe.mods);
    }
    return true;
  }
  if (IW_UNLIKELY(pending.len)) settle_chained_snaps(doc, pending, now, false);
  return true;
}

// What a KeyDown no handler prevented does (key_default): the keyboard's context menu, Tab, a
// focused button's Enter and Space, a focused scroll container's arrows and paging keys.
static void key_down_default(Document* doc, EventState& es, platform::Key key, u8 mods, bool repeat, u64 time, EventResult* out) {
  using platform::Key;
  Element* f = doc->focus;
  if (key == Key::Menu || (key == Key::F10 && mods == platform::ModShift)) {
    // The keyboard's context menu, at the middle of the focused element's visible part.
    Event m = make(EventType::ContextMenu, f ? f : doc->root, es);
    if (f) {
      ElementBox b = element_box(f, doc);
      Rect r = intersect(intersect(b.border, b.clip), {0, 0, doc->viewport.x, doc->viewport.y});
      if (r.x1 < r.x0 || r.y1 < r.y0) r = b.border;
      m.pos = {clamp((r.x0 + r.x1) * 0.5f, 0.f, doc->viewport.x), clamp((r.y0 + r.y1) * 0.5f, 0.f, doc->viewport.y)};
    }
    m.mods = mods;
    dispatch(doc, m);
    out->prevented = m.prevented;
    return;
  }
  if (key == Key::Tab && !(mods & (platform::ModCtrl | platform::ModAlt | platform::ModSuper))) {
    focus_next(doc, (mods & platform::ModShift) != 0);
  } else if (f && (is_button(f) || file_input_detail::matches(f)) && !in_disabled(f)) {
    if (key == Key::Enter || key == Key::KpEnter) {
      if (!repeat || !file_input_detail::matches(f)) activate(doc, es, f, mods);
    } else if (key == Key::Space && !repeat && f->tag != Tag::A) {
      es.space = f;
      set_active(doc, f);
    }
  } else if (f && !mods && !text_input(f) && !in_disabled(f) && f->style && is_scroll_container(f->style)) {
    V2 delta{};
    bool scroll_key = true;
    switch (key) {
      case Key::Left: delta.x = -40; break;
      case Key::Right: delta.x = 40; break;
      case Key::Up: delta.y = -40; break;
      case Key::Down: delta.y = 40; break;
      case Key::PageUp: delta.y = -f->rect.h() * 0.875f; break;
      case Key::PageDown: delta.y = f->rect.h() * 0.875f; break;
      case Key::Home: delta.y = -f->scroll().y; break;
      case Key::End: delta.y = scroll_max(f).y; break;
      default: scroll_key = false; break;
    }
    if (scroll_key) {
      const u64 now = time ? time : time_ns();
      if (const SnapStops* snap = snap_stops(es, f)) {
        // The next stop the key's way from where the container is heading; Home and End: the
        // stop nearest the start or the end.
        V2 from = snap_heading(es, f), proposed = from + delta;
        if (key == Key::Home) proposed.y = 0;
        if (key == Key::End) proposed.y = scroll_max(f).y;
        V2 to = snap_toward(f, *snap, from, proposed);
        if (!user_scrollable(f->style, 0)) to.x = f->scroll().x;
        if (!user_scrollable(f->style, 1)) to.y = f->scroll().y;
        Array<Element*> chained = interrupt_motion(doc, f);
        if (to != f->scroll()) {
          if (IW_UNLIKELY(chained.len)) {
            EventRoute watch(doc, nullptr, chained.slice());
            settle_to(doc, f, to, now);
            if (watch.doc) settle_chained_snaps(doc, chained, now, false);
          } else {
            settle_to(doc, f, to, now);
          }
          out->prevented = true;
        } else {
          settle_chained_snaps(doc, chained, now, false);
        }
        return;
      }
      Array<Element*> chained = interrupt_motion(doc, f);
      if (user_can_scroll(f, delta)) {
        if (IW_UNLIKELY(chained.len)) {
          EventRoute watch(doc, nullptr, chained.slice());
          scroll_set(doc, f, f->scroll() + delta, now);
          if (watch.doc) {
            refresh_hover(doc, es, mods);
            if (watch.doc) settle_chained_snaps(doc, chained, now, false);
          }
        } else {
          scroll_set(doc, f, f->scroll() + delta, now);
          refresh_hover(doc, es, mods);
        }
        out->prevented = true;
      } else {
        settle_chained_snaps(doc, chained, now, false);
      }
    }
  }
}

// What a KeyUp does after its handlers (key_default): the release of the Space that pressed a
// focused button ends the press, and clicks the button unless a handler prevented the release.
static void key_up_default(Document* doc, EventState& es, platform::Key key, u8 mods, bool prevented) {
  if (key != platform::Key::Space || !es.space) return;
  Element* b = es.space;
  es.space = nullptr;
  if (doc->active == b) set_active(doc, nullptr);
  if (!prevented && b == doc->focus && !in_disabled(b)) activate(doc, es, b, mods);
}

bool key(Document* doc, EventState& es, const platform::Event& pe, EventResult* out) {
  using platform::Key;
  fixup_focus(doc, es);
  Element* t = doc->focus ? doc->focus : doc->root;
  // Escape anywhere cancels what the presses (every pointer's) are still about to activate (it is
  // not consumed).
  if (pe.kind == platform::EventKind::KeyDown && pe.key == Key::Escape) end_activations(es, [](const Element*) { return true; });
  Event e = make(pe.kind == platform::EventKind::KeyDown ? EventType::KeyDown : EventType::KeyUp, t, es);
  e.key = pe.key;
  e.mods = pe.mods;
  e.repeat = pe.repeat;
  dispatch(doc, e);
  out->prevented = e.prevented;
  out->target = t;
  if (pe.kind == platform::EventKind::KeyDown) {
    if (!e.prevented) key_down_default(doc, es, pe.key, pe.mods, pe.repeat, pe.time, out);
    return true;
  }
  key_up_default(doc, es, pe.key, pe.mods, e.prevented);
  return true;
}

bool text(Document* doc, EventState& es, const platform::Event& pe, EventResult* out) {
  fixup_focus(doc, es);
  if (es.input && !input_detail::current(doc, es.input->origin)) {
    out->prevented = true;
    return true;
  }
  char buf[4];
  u32 n = utf8_encode(pe.codepoint, buf);
  Event e = make(EventType::Text, doc->focus ? doc->focus : doc->root, es);
  e.text = Str(buf, n);
  e.mods = pe.mods;
  dispatch(doc, e);
  out->prevented = e.prevented;
  out->target = e.target;
  return true;
}

// A press ends without its release (the window lost focus or the mouse capture): a scrollbar drag
// stops, the captured element gets PointerCancel, nothing clicks. All press, pan, and drag state
// is cleared first so any synchronous Scroll or PointerCancel handler sees the old press ended and
// any new press or drag it starts keeps its own state.
bool cancel_press(Document* doc, EventState& es, u64 now) {
  end_activation(es);
  bool any = es.buttons || es.drag || es.primary.live || es.pan == Pan::On;
  Element* pan_el = es.pan == Pan::On ? es.pan_el : nullptr;
  Element* caught = es.stopped_snap;
  Element* drag_el = es.drag;
  Element* c = (es.buttons || es.primary.live) ? es.capture.target : nullptr;
  V2 pan_at = pan_el ? pan_el->scroll() : V2{};
  V2 caught_at = caught ? caught->scroll() : V2{};
  Event cancel_ev = make(EventType::PointerCancel, c, es);
  const u32 serial = es.press_serial;

  stop_pan(es);
  es.stopped_snap = nullptr;
  es.marker_press = false;
  es.track_press = false;
  es.capture = {};
  es.press = nullptr;
  es.buttons = 0;
  set_active(doc, nullptr);
  if (drag_el) {
    es.drag = nullptr;
    if (drag_el->paint_cache) drag_el->paint_cache->scrollbar_drag = 0;
    mark_dirty(drag_el, DirtyPaint);
    bar_activity(drag_el, now);
    damage_scrollbars(doc, drag_el);
  }

  Element* refs[4] = {pan_el, caught, c, drag_el};
  EventRoute watch(doc, nullptr, {refs, 4});
  if (refs[3]) {
    if (const SnapStops* snap = snap_stops(es, refs[3])) {
      settle_to(doc, refs[3], snap_nearest(refs[3], *snap), now);
      if (!watch.doc) return any;
    }
    if (serial == es.press_serial) {
      // Element hover froze during the drag: it follows the pointer again, or goes when it left.
      if (es.inside) {
        refresh_hover(doc, es, 0);
      } else {
        hover_bar(doc, es, {});
        set_hover(doc, es, nullptr, 0);
      }
      if (!watch.doc) return any;
    }
  }
  if (serial == es.press_serial) {
    cancel_ev.target = refs[2];
    if (refs[2]) dispatch(doc, cancel_ev);
    else es.primary.end(es.capture, nullptr);
    if (!watch.doc) return any;
  }
  if (refs[0] && refs[0]->scroll() == pan_at && !panning(es, refs[0]) && es.drag != refs[0] && es.motion.el != refs[0])
    if (const SnapStops* snap = snap_stops(es, refs[0])) {
      settle_to(doc, refs[0], snap_nearest(refs[0], *snap), now);
      if (!watch.doc) return any;
    }
  if (refs[1] && refs[1]->scroll() == caught_at) settle_snap_el(doc, es, refs[1], now);
  return any;
}

// The window lost or regained keyboard focus: the focused element blurs and focuses again like in
// browsers (doc->focus stays), and a press in progress ends (its release may never come).
bool window_focus(Document* doc, EventState& es, bool on, u64 now) {
  if (es.window_focused == on) return false;
  es.window_focused = on;
  input_detail::invalidate(doc);
  if (!on) {
    es.space = nullptr;
    EventRoute watch(doc, nullptr);
    cancel_press(doc, es, now);
    if (watch.doc) cancel_slots(doc, es);
    if (!watch.doc) return true;
  }
  Element* f = doc->focus;  // after the cancel handlers, which may move or remove it
  if (!f) return true;
  if (on) {
    focus_states(f, true, doc->focus_visible || text_input(f));
    move_within(es, f);
  } else {
    focus_states(f, false, false);
    move_within(es, nullptr);
  }
  EventRoute watch(doc, nullptr, {&f, 1});
  Event a = make(on ? EventType::Focus : EventType::Blur, f, es);
  dispatch(doc, a);
  if (!watch.doc || !f) return true;
  Event b = make(on ? EventType::FocusIn : EventType::FocusOut, f, es);
  dispatch(doc, b);
  return true;
}

// Focusable by its own properties (is_focusable also requires rendered ancestors).
bool focusable_here(const Element* el) {
  if (!el->style || !(el->focusable || el->tab_index >= 0 || native_focusable(el))) return false;
  return !(el->state & StateDisabled) && el->style->visibility == Visibility::Visible;
}

bool tabbable_here(const Element* el) {
  if (el->tab_index < -1 || (el->tab_index == -1 && !native_focusable(el))) return false;
  return focusable_here(el);
}

// The neighbours of start in the tab order, found in one walk over the candidates in tree order
// (skipping subtrees that are not rendered): root's subtree, or with `from` (inside it) what comes
// from there on in tree order (from's subtree, then what follows it: the content after an inert
// boundary). The tab order sorts by key (positive indices ascending, then 0 and -1 natives) and
// keeps tree order within a key, so the next of start is the smallest (key, position) after start's,
// the previous the largest before it: no list of the candidates, no sort.
struct TabStep {
  Element *first = nullptr, *last = nullptr;          // of the tab order
  Element *next = nullptr, *prev = nullptr;           // of start in the tab order (start_in_order)
  Element *tree_next = nullptr, *tree_prev = nullptr;  // candidates after and before start in tree order
  bool start_reached = false, start_in_order = false;
};

u32 tab_key(const Element* el) { return el->tab_index > 0 ? (u32)el->tab_index : 0x80000000u; }

TabStep tab_step(Element* root, const Element* start, Element* from) {
  TabStep t;
  u32 ks = start ? tab_key(start) : 0, kfirst = 0, klast = 0, knext = 0, kprev = 0;
  for (Element* el = from ? from : root; el;) {
    bool skip = !el->style || el->style->layout.display == Display::None || (el->state & StateInert);
    if (el == start) t.start_reached = true;
    if (!skip && tabbable_here(el)) {
      u32 k = tab_key(el);
      if (!t.first || k < kfirst) t.first = el, kfirst = k;
      if (!t.last || k >= klast) t.last = el, klast = k;
      if (el == start) {
        t.start_in_order = true;
      } else if (t.start_reached) {
        if (!t.tree_next) t.tree_next = el;
        // After start in tree order: next when its key is not smaller, prev when smaller.
        if (k >= ks && (!t.next || k < knext)) t.next = el, knext = k;
        if (k < ks && (!t.prev || k >= kprev)) t.prev = el, kprev = k;
      } else {
        t.tree_prev = el;
        if (k > ks && (!t.next || k < knext)) t.next = el, knext = k;
        if (k <= ks && (!t.prev || k >= kprev)) t.prev = el, kprev = k;
      }
    }
    if (!skip && el->first) {
      el = el->first;
      continue;
    }
    while (el && el != root && !el->next) el = el->parent;
    if (!el || el == root) break;
    el = el->next;
  }
  return t;
}

}  // namespace events_detail

// ---------------------------------------------------------------------------------------------
// Public API

bool event_bubbles(EventType t) {
  switch (t) {
    case EventType::PointerEnter:
    case EventType::PointerLeave:
    case EventType::Focus:
    case EventType::Blur:
    case EventType::Scroll:
    case EventType::SetRange:
      return false;
    default:
      return true;
  }
}

namespace events_detail {

// Runs el's handlers for e of one pass (capture or bubbling handlers), in their order.
bool invoke(Element* el, Event& e, bool capture, const EventRoute& route, input_detail::Origin origin) {
  if (!el) return false;
  detail::BuildScope build_scope(nullptr);
  auto hs = el->handlers();
  bool ran = false;
  e.current = el;
  for (const Handler& h : hs) {
    if (h.type != e.type || h.capture != capture || !h.fn) continue;
    auto callback = h.fn;
    callback(e);
    ran = true;
    if (origin.generation && (!route.doc || !input_detail::current(route.doc, origin))) { e.stop_propagation(); return ran; }
    if (!e.current || el->handlers().data != hs.data || el->handlers().len != hs.len) break;
  }
  return ran;
}

}  // namespace events_detail

// Follows the DOM's dispatch: a capture pass from the root to the target running capture handlers,
// then a bubbling pass from the target up running the others (only at the target for types that do
// not bubble). Each element starts only if propagation was not stopped. The document listeners sit
// above the root: their capture ones run first, their bubbling ones last (bubbling types only); like
// the handlers of one element, all of a pass run once it started. Without capture, the bubbling
// pass only (dispatch_bubbling).
static bool dispatch_press(Document* doc, Event& e, events_detail::PressStep step, u32 identity, bool capture) {
  using namespace events_detail;
  Element* t = e.target;
  Document* owner = !doc && step != PressStep::None ? gesture_detail::target_document(t) : doc;
  EventState* es = owner ? owner->event_state : nullptr;
  bool listeners = doc && es && es->listeners.len;
  if (!es && owner && step == PressStep::Begin && t) es = &state(owner);
  bool pointer_event = e.type == EventType::PointerDown || e.type == EventType::PointerMove ||
                       e.type == EventType::PointerUp || e.type == EventType::PointerCancel;
  // The track of the event's pointer (the primary one's unless another contact's or pen's), and
  // its press.
  PointerTrack* of = es && (pointer_event || step != PressStep::None) ? track_of(*es, e.pointer.id) : nullptr;
  PointerTrack* track = step != PressStep::None ? of : nullptr;
  auto* press = track ? &track->primary : nullptr;
  u32 previous = press ? press->delivery : 0;
  u32 outer = es ? es->delivering : 0;
  bool outer_other = es && es->delivering_other;
  if (!t && !listeners && !press) return false;
  ArenaScope scope(scratch());
  u32 n = 0;
  for (Element* p = t; p; p = p->parent) n++;
  Element** path = arena_array<Element*>(scratch(), n ? n : 1);
  n = 0;
  for (Element* p = t; p; p = p->parent) path[n++] = p;
  EventRoute route(owner, &e, {path, n});
  bool bubbles = event_bubbles(e.type);
  // The listeners this event reaches, fixed before the first one runs (they may add and remove).
  u32 nc = 0, nb = 0;
  Fn<void(Event&)>* calls = nullptr;
  if (listeners) {
    calls = arena_array<Fn<void(Event&)>>(scratch(), es->listeners.len);
    if (capture)
      for (const EventState::Listener& l : es->listeners)
        if (l.type == e.type && l.capture) calls[nc++] = l.fn;
    if (bubbles)
      for (const EventState::Listener& l : es->listeners)
        if (l.type == e.type && !l.capture) calls[nc + nb++] = l.fn;
  }
  if (press) {
    u32 id = step == PressStep::Deliver ? identity : press->live;
    if (step == PressStep::Begin) {
      // A press dispatched by hand: a new press of its pointer, which supersedes the one under way
      // (that one's activation ends, its drag retires) but activates nothing itself (Event::press 0).
      id = next_press(*es);
      track->press_serial = id;
      end_activation(*track);
      press->begin(false, track->capture, id);
    } else if (step == PressStep::End || (step == PressStep::Transfer && !track->capture.owned_by(id))) {
      const Event* release = e.type == EventType::PointerUp ? &e : nullptr;
      // A targeted release of drag-owned capture must also retire its button, so the last
      // native release can drop the target. Leave explicitly transferred capture alone.
      if (release && track->capture.owned_by(id)) track->buttons &= (u8)~button_bit(release->button);
      press->end(track->capture, release, release && track->buttons);
    }
    if (!route.doc) return true;
    press->delivery = id;
    es->delivering = id;
  }
  // consume_press() from another contact's handler leaves the primary press's click alone.
  bool other_set = pointer_event && es && route.doc;
  if (other_set) es->delivering_other = of != es;
  bool ran = false;
  input_detail::Origin origin;
  if (e.type == EventType::Text && es && es->input) origin = es->input->origin;
  {
    detail::BuildScope build_scope(nullptr);
    if (nc && !e.stopped) {
      e.current = nullptr;
      for (u32 k = 0; k < nc; k++) {
        calls[k](e);
        if ((doc && !route.doc) || (t && !e.target)) break;
        if (origin.generation && !input_detail::current(doc, origin)) { e.stop_propagation(); break; }
      }
      ran = true;
    }
    for (u32 k = n; capture && k-- > 0 && !e.stopped;) ran |= invoke(path[k], e, true, route, origin);
    u32 end = bubbles ? n : min(n, 1u);
    for (u32 k = 0; k < end && !e.stopped; k++) ran |= invoke(path[k], e, false, route, origin);
    if (nb && !e.stopped) {
      e.current = nullptr;
      for (u32 k = 0; k < nb; k++) {
        calls[nc + k](e);
        if ((doc && !route.doc) || (t && !e.target)) break;
        if (origin.generation && !input_detail::current(doc, origin)) break;
      }
      ran = true;
    }
  }
  e.current = nullptr;
  if (press && route.doc) {
    press->delivery = previous;
    es->delivering = outer;
  }
  if (other_set && route.doc) es->delivering_other = outer_other;
  return ran;
}

// The press step dispatch gives an event: the primary button's press begins its press, its release
// ends it.
static events_detail::PressStep press_step(const Event& e) {
  using events_detail::PressStep;
  switch (e.type) {
    case EventType::PointerDown: return e.button == platform::MouseButton::Left ? PressStep::Begin : PressStep::None;
    case EventType::PointerMove: return PressStep::Move;
    case EventType::PointerUp: return e.button == platform::MouseButton::Left ? PressStep::End : PressStep::None;
    case EventType::PointerCancel: return PressStep::End;
    default: return PressStep::None;
  }
}

bool dispatch(Document* doc, Event& e) { return dispatch_press(doc, e, press_step(e)); }

bool dispatch_bubbling(Document* doc, Event& e) {
  using events_detail::PressStep;
  // dispatch began or ended the event's press already: a held one reaches it as a move does.
  const PressStep step = press_step(e);
  return dispatch_press(doc, e, step == PressStep::None ? step : PressStep::Move, 0, false);
}

void key_default(Document* doc, const Event& e) {
  if (!doc) return;
  if (e.type == EventType::KeyUp) {
    if (doc->event_state) events_detail::key_up_default(doc, *doc->event_state, e.key, e.mods, e.prevented);
    return;
  }
  if (e.type != EventType::KeyDown || e.prevented) return;
  EventResult out;
  events_detail::key_down_default(doc, events_detail::state(doc), e.key, e.mods, e.repeat, e.time, &out);
}

namespace input_detail {

Dispatch* active(Document* d) { return d && d->event_state ? d->event_state->input : nullptr; }
void invalidate(Document* d) {
  if (d && d->event_state && !++d->event_state->ime_generation) ++d->event_state->ime_generation;
}

Element* eligible(Document* doc) {
  Element* el = doc->focus;
  if (!el) return nullptr;
  if (events_detail::text_input(el))
    return !(el->state & StateReadOnly) && !events_detail::in_disabled(el) && !password(el) ? el : nullptr;
  // A custom element with use_ime (ui/text_input.h).
  TextInput* ti = doc->text_input;
  return IW_UNLIKELY(ti && ti->ime_seams) && seam_takes(ti, el) && !events_detail::in_disabled(el) ? el : nullptr;
}

Origin capture(Document* doc, const platform::Event& e) {
  auto* m = platform::ime_detail::emission;
  // Runtime may copy the event to fill in its clock. Its borrowed Text span still identifies
  // this synchronous upcall; a nested WM_CHAR has its own buffer even for the same code point.
  if (!platform::ime_detail::matches(e) || !m->batch) return {};
  EventState& es = events_detail::state(doc);
  auto& batch = *m->batch;
  if (m->first && !batch.consumer) batch = {doc, eligible(doc), es.ime_generation};
  return batch.consumer == doc ? Origin{static_cast<Element*>(batch.owner), batch.generation, m->sequence}
                               : Origin{nullptr, es.ime_generation};
}

bool current(Document* doc, Origin origin) {
  return !origin.generation || (origin.owner && platform::ime_detail::live_sequence(origin.sequence) &&
         doc->event_state && doc->event_state->ime_generation == origin.generation &&
         doc->focus == origin.owner && eligible(doc) == origin.owner && doc->text_input && doc->text_input->ime_owner == origin.owner);
}

// Reserve before DOM handlers, not when the default returns: a nested default may finish first.
static void begin_result(Document* doc, Origin origin, const platform::Event& e) {
  auto* ti = doc->text_input;
  if (!ti) return;
  if (origin.generation) {
    if (!current(doc, origin)) return;
  } else if (!doc->focus || !events_detail::text_input(doc->focus)) {
    return;
  }
  auto& es = *doc->event_state;
  auto* m = platform::ime_detail::emission;
  if (m->client || m->completed) return;
  m->client = doc;
  m->slot = es.reserve_edit(origin, e.codepoint);
  m->end = [](void* client, u32 slot) {
    // A split consumer may run only DOM handlers. Skip its default at upcall exit so valid
    // nested defaults behind it still run, even if no more platform events arrive.
    auto* d = static_cast<Document*>(client);
    auto& es = *d->event_state;
    auto& item = es.edit(slot);
    item.ready = item.prevented = true;
    if (d->text_input) drain_results(d->text_input);
  };
}

bool drain_results(TextInput* ti) {
  EventState* es = ti->doc->event_state;
  if (ti->busy || !es || es->head == EventState::none) return false;
  bool changed = false;
  FieldWatch alive(ti, nullptr);  // results run user code, which may destroy the runtime
  ti->busy = true;
  while (es->head != EventState::none) {
    auto item = es->edit(es->head);  // callbacks can append and move overflow storage
    if (!item.ready) break;
    es->pop_edit();
    if (!item.prevented && current(ti->doc, item.origin)) {
      changed |= apply_result(ti, item.origin, item.codepoint);
      if (!alive.ti) return true;
    }
  }
  ti->busy = false;
  return changed;
}

bool finish_result(TextInput* ti, Origin origin, const platform::Event& e, bool prevented) {
  auto* m = platform::ime_detail::emission;
  if (!m->client) begin_result(ti->doc, origin, e);
  if (m->client != ti->doc || m->completed) return false;
  m->completed = true;
  m->end = nullptr;
  auto& es = *ti->doc->event_state;
  auto& edit = es.edit(m->slot);
  edit.ready = true;
  edit.prevented = prevented;
  return drain_results(ti);
}

Dispatch::Dispatch(Document* d, Origin o) : watch(d, nullptr), previous(events_detail::state(d).input), origin(o) {
  d->event_state->input = this;
}
Dispatch::~Dispatch() { if (watch.doc) watch.doc->event_state->input = previous; }

}  // namespace input_detail

u32 add_document_listener(Document* doc, EventType type, Fn<void(Event&)> fn, bool capture) {
  EventState& es = events_detail::state(doc);
  u32 id = es.next_listener++;
  if (!es.next_listener) es.next_listener = 1;
  es.listeners.push(EventState::Listener{id, type, capture, fn});
  return id;
}

void remove_document_listener(Document* doc, u32 id) {
  EventState* es = doc->event_state;
  if (!es || !id) return;
  for (u32 i = 0; i < es->listeners.len; i++) {
    if (es->listeners[i].id != id) continue;
    es->listeners.remove(i);  // keeps the registration order
    return;
  }
}

EventResult events_handle(Document* doc, const platform::Event& pe) {
  using namespace events_detail;
  using platform::EventKind;
  EventResult r;
  if (!doc->root) {
    if (doc->event_state) release_unmounted(*doc->event_state, pe);
    return r;
  }
  input_detail::Dispatch context(doc, input_detail::capture(doc, pe));
  if (platform::ime_detail::matches(pe)) input_detail::begin_result(doc, context.origin, pe);
  EventState& es = state(doc);
  u64 now = pe.time ? pe.time : time_ns();
  es.time = now;
  es.fling.el = nullptr;  // asked for by this event or none
  if (pe.kind == EventKind::KeyDown) es.keyboard = true;
  else if (pe.kind == EventKind::MouseDown) es.keyboard = false;
  // Another pointer than the primary one's last (a touch contact, a pen, the mouse after them), or
  // a touch or pen while slots are held: a slot may have the primary one's last id (it lifted, a
  // contact with its id landed while the others were down).
  bool other = pe.pointer.id != es.info.id || (es.slot_count && pe.pointer.type != platform::PointerType::Mouse);
  if (other && press_input(pe.kind) && other_pointer(doc, es, pe, now, &r)) {
    if (!context.watch.doc) return r;
    r.cursor = cursor_for(es.capture.target ? es.capture.target : es.under);
    return r;
  }
  if (pe.pointer.type != platform::PointerType::Mouse) es.info = pe.pointer;  // pressure, tilt, buttons
  switch (pe.kind) {
    case EventKind::MouseMove: r.handled = pointer_move(doc, es, pe, now); break;
    case EventKind::MouseDown: r.handled = pointer_down(doc, es, pe, now, &r); break;
    case EventKind::MouseUp: r.handled = pointer_up(doc, es, pe, now); break;
    case EventKind::MouseCancel: r.handled = cancel_press(doc, es, now); break;
    case EventKind::Wheel: r.handled = wheel(doc, es, pe, now); break;
    case EventKind::MouseLeave:
      es.inside = false;
      r.handled = hover_bar(doc, es, {});
      es.under = nullptr;
      if (!es.capture.target && !es.drag) r.handled |= set_hover(doc, es, nullptr, pe.mods);
      break;
    case EventKind::KeyDown:
    case EventKind::KeyUp: r.handled = key(doc, es, pe, &r); break;
    case EventKind::Text: r.handled = text(doc, es, pe, &r); break;
    case EventKind::FocusIn: r.handled = window_focus(doc, es, true, now); break;
    case EventKind::FocusOut: r.handled = window_focus(doc, es, false, now); break;
    default: break;
  }
  if (!context.watch.doc) return r;
  if (es.pan == Pan::On) r.pointer_role = EventResult::PointerRole::Pan;
  if (es.drag || es.bar) r.cursor = platform::Cursor::Arrow;
  else r.cursor = cursor_for(es.capture.target ? es.capture.target : es.under);
  if (context.retained_caret) input_detail::reveal_retained(doc, r.target);
  return r;
}

bool is_focusable(const Element* el) {
  if (!events_detail::focusable_here(el)) return false;
  for (const Element* p = el; p; p = p->parent)
    if (!p->style || p->style->layout.display == Display::None || (p->state & StateInert)) return false;
  return true;
}

bool is_tabbable(const Element* el) { return events_detail::tabbable_here(el) && is_focusable(el); }

bool is_inert(const Document* doc, const Element* el) {
  using namespace events_detail;
  for (const Element* p = el; p; p = p->parent)
    if (p->state & StateInert) return true;
  const Element* m = doc->modal;
  if (!m || !el) return false;
  // The lowest common ancestor of el and the boundary, and its children on their paths.
  u32 de = 0, dm = 0;
  for (const Element* p = el; p; p = p->parent) de++;
  for (const Element* p = m; p; p = p->parent) dm++;
  const Element *a = el, *b = m, *ca = nullptr, *cb = nullptr;
  for (; de > dm; de--) ca = a, a = a->parent;
  for (; dm > de; dm--) cb = b, b = b->parent;
  while (a != b) {
    ca = a, a = a->parent;
    cb = b, b = b->parent;
  }
  if (!cb) return false;  // el is the boundary or inside it
  if (!ca) return true;   // el contains the boundary
  // Siblings under the common ancestor: the one that paints later is above. The top layer's later
  // layers, and those of a higher tier whenever they opened, paint above the boundary.
  i64 ra = paint_rank(el, a), rb = paint_rank(m, a);
  if (ra != rb) return ra < rb;
  for (const Element* s = cb->next; s; s = s->next)
    if (s == ca) return false;  // after the boundary in tree order
  return true;
}

void events_detail::focus_impl(Document* doc, Element* el, bool visible, MouseButton button, u8 mods) {
  if (el && (!is_focusable(el) || (doc->modal && is_inert(doc, el)))) return;
  EventState& es = state(doc);
  Element* refs[2] = {el, doc->focus};
  Element*& target = refs[0];
  Element*& old = refs[1];
  visible = target && (visible || text_input(target));
  if (old == target) {
    if (target && es.window_focused) set_state(target, StateFocusVisible, visible);
    doc->focus_visible = visible;
    return;
  }
  EventRoute watch(doc, nullptr, {refs, 2});
  input_detail::invalidate(doc);
  if (old) {
    doc->focus = nullptr;
    doc->focus_visible = false;
    focus_states(old, false, false);
    es.nav_start = old;
    Event b = make(EventType::Blur, old, es);
    b.related = target;
    dispatch(doc, b);
    if (!watch.doc) return;
    if (old) {
      Event o = make(EventType::FocusOut, old, *doc->event_state);
      o.related = target;
      dispatch(doc, o);
      if (!watch.doc) return;
    }
    if (doc->focus) return;  // a handler moved the focus elsewhere, and focus-within with it
  }
  if (!target || !is_focusable(target) || (doc->modal && is_inert(doc, target))) {
    move_within(*doc->event_state, nullptr);
    if (doc->focus_changed) doc->focus_changed(doc, nullptr);
    return;
  }
  doc->focus = target;
  doc->focus_visible = visible;
  doc->event_state->nav_start = nullptr;
  if (doc->event_state->window_focused) {
    focus_states(target, true, visible);
    move_within(*doc->event_state, target);
  }
  if (doc->focus_changed) doc->focus_changed(doc, nullptr);
  if (!watch.doc || !target || doc->focus != target) return;  // committing the previous field may redirect focus
  Event f = make(EventType::Focus, target, *doc->event_state);
  f.related = old;
  f.button = button;
  f.mods = mods;
  dispatch(doc, f);
  if (!watch.doc || !target) return;
  Event i = make(EventType::FocusIn, target, *doc->event_state);
  i.related = old;
  i.button = button;
  i.mods = mods;
  dispatch(doc, i);
}

void focus(Document* doc, Element* el, bool visible) {
  events_detail::focus_impl(doc, el, visible, platform::MouseButton::None, 0);
}

void blur(Document* doc, Element* el) {
  if (doc->focus && (!el || el == doc->focus)) focus(doc, nullptr, false);
}

Element* focus_next(Document* doc, bool backward) {
  using namespace events_detail;
  if (!doc->root) return nullptr;
  EventState& es = state(doc);
  // Sequential navigation starts at the focused element, else where the focus was last.
  const Element* start = doc->focus ? doc->focus : es.nav_start;
  // Under a modal layer only what comes from it on in tree order takes part (the rest is inert).
  TabStep t = tab_step(doc->root, start, doc->modal);
  if (!t.first) return nullptr;
  Element* el;
  if (t.start_in_order) {
    el = backward ? (t.prev ? t.prev : t.last) : (t.next ? t.next : t.first);
  } else if (t.start_reached) {
    // Outside the tab order (a focusable container, a disabled button): the next candidate after
    // it in tree order (its descendants first), or the previous one before it.
    if (backward) el = t.tree_prev ? t.tree_prev : t.last;
    else el = t.tree_next ? t.tree_next : t.first;
  } else {
    el = backward ? t.last : t.first;
  }
  // Like browsers, sequential navigation brings the focused element into view (the least scrolling).
  return focus_into_view(doc, el) ? el : nullptr;
}

bool focus_into_view(Document* doc, Element* el, Element* root) {
  Element* live[] = {el, root};
  EventRoute watch(doc, nullptr, {live, 2});
  focus(doc, el, true);
  // The route cleared what the handlers released; a closed document retired it.
  auto alive = [&] { return watch.doc && live[0] && (!root || live[1]) && doc->focus == live[0]; };
  if (!alive()) return false;
  scroll_into_view(live[0]);
  return alive();  // Scroll handlers run application code too
}

EventResult events_update(Document* doc, bool rehit, u64 now) {
  IW_ZONE("hover refresh");
  using namespace events_detail;
  EventResult r;
  if (!doc->root || !doc->event_state) return r;
  EventState& es = *doc->event_state;
  EventRoute watch(doc, nullptr);
  if (es.inside) paint_detail::anchor_pointer(doc, es.pointer);
  r.handled = fixup_focus(doc, es);
  if (!watch.doc) return r;
  if (!es.drag && rehit) {
    if (es.inside) {
      if (!now) {
        Ui* ui = doc->root ? detail::element_ui(doc->root) : nullptr;
        now = ui ? ui->now() : time_ns();
      }
      es.time = now;
    }
    r.handled |= refresh_hover(doc, es, 0);
    if (!watch.doc) return r;
  }
  if (es.drag || es.bar) r.cursor = platform::Cursor::Arrow;
  else r.cursor = cursor_for(es.capture.target ? es.capture.target : es.under);
  return r;
}

namespace detail {
u32 g_scroll_snap_misuses = 0;
}

bool scroll_to(Element* el, V2 offset, const ScrollOptions& options) {
#if IW_DEBUG
  detail::check_element_thread(el, "scroll_to");
#endif
  Ui* ui = detail::element_ui(el);
  Document* doc = ui ? ui->document() : nullptr;
  if (IW_UNLIKELY(options.snap) && doc && doc->event_state && el->style && is_scroll_container(el->style))
    if (const events_detail::SnapStops* snap = events_detail::snap_stops(*doc->event_state, el))
      offset = scroll_detail::snap_target(offset, scroll_max(el), snap->x(), snap->y());
  if (options.behavior == ScrollBehavior::Smooth && doc) return events_detail::settle_to(doc, el, offset, ui->now());
  const u64 now = ui ? ui->now() : time_ns();
  Array<Element*> chained = events_detail::interrupt_motion(doc, el);
  // With the document: a Scroll handler that removes el ends the dispatch (EventRoute).
  if (IW_UNLIKELY(chained.len)) {
    EventRoute watch(doc, nullptr, chained.slice());
    bool moved = events_detail::scroll_set(doc, el, offset, now);
    if (watch.doc) events_detail::settle_chained_snaps(doc, chained, now, false);
    return moved;
  }
  return events_detail::scroll_set(doc, el, offset, now);
}

void scroll_snap(Document* doc, Element* el, const ScrollSnap& snap) {
  IW_CHECK(doc && el);
#if IW_DEBUG
  detail::check_element_thread(el, "scroll_snap");
#endif
  using events_detail::SnapStops;
  u32 finite = 0;
  for (f32 v : snap.x) finite += isfinite(v) ? 1 : 0;
  for (f32 v : snap.y) finite += isfinite(v) ? 1 : 0;
  const char* why = nullptr;
  if (finite && el->style && !is_scroll_container(el->style))
    why = "on an element that is not a scroll container (kept; they apply once it scrolls): pass the "
          "overflow-auto or overflow-scroll element itself, not a wrapper";
  else if (finite != snap.x.len + snap.y.len) why = "with a stop that is not finite (dropped)";
  if (why && detail::g_scroll_snap_misuses++ == 0 && IW_DEBUG)
    log_info("ui: scroll_snap %s (later misuses are not logged)", why);
  EventState& es = events_detail::state(doc);
  if (!finite) {
    es.snaps.remove(el);
    if (!es.snaps.len) es.snaps.release();
    return;
  }
  SnapStops& s = es.snaps.get_or_add(el);
  s.stops.clear();
  s.stops.reserve(finite);
  for (f32 v : snap.x)
    if (isfinite(v)) s.stops.push(v);
  s.nx = s.stops.len;
  for (f32 v : snap.y)
    if (isfinite(v)) s.stops.push(v);
}

namespace scroll_detail {
void stop_motion(Document* doc, Element* el) { events_detail::interrupt_motion(doc, el); }

static constexpr u64 kSmoothDurationNs = 200000000;
using events_detail::kFlingDecayNs;
using events_detail::kFlingRestSpeed;

static V2 motion_limit(const Element* el) {
  const LayoutStyle& s = el->style->layout;
  V2 limit = scroll_max(el);
  if (s.overflow_x == Overflow::Clip || s.overflow_x == Overflow::Visible) limit.x = 0;
  if (s.overflow_y == Overflow::Clip || s.overflow_y == Overflow::Visible) limit.y = 0;
  return limit;
}

// How long (ns) a fling of velocity v glides until it slows below kFlingRestSpeed.
static u64 fling_rest_ns(V2 v) {
  f32 s = length(v);
  return s > kFlingRestSpeed ? (u64)(kFlingDecayNs * (f64)logf(s / kFlingRestSpeed)) : 0;
}

// The distance per px/s of velocity a fling of velocity v covers until it rests:
// decay * (1 - exp(-rest / decay)) = decay * (1 - kFlingRestSpeed / |v|).
static f32 fling_reach(V2 v) {
  return (f32)(kFlingDecayNs / 1e9) * (1 - expf((f32)(-(f64)fling_rest_ns(v) / kFlingDecayNs)));
}

// A fling of a snapped container (m.from set) aims at the stop its way nearest where it would
// rest, along each axis with stops it may move (snap_toward; an axis it does not move goes to the
// nearest stop), and glides there in the same time.
static void aim_fling(EventState::Motion& m, const Element* el, const events_detail::SnapStops& s) {
  V2 limit = motion_limit(el);
  f32 reach = fling_reach(m.velocity);
  for (u32 i = 0; i < 2; i++) {
    Slice<const f32> stops = i ? s.y() : s.x();
    if (stops.empty() || !(m.axes & (1u << i)) || !user_scrollable(el->style, i)) continue;
    f32 from = i ? m.from.y : m.from.x;
    f32 natural = from + dot(i ? m.fy : m.fx, m.velocity) * reach;
    (i ? m.glide.y : m.glide.x) = snap_toward(from, natural, i ? limit.y : limit.x, stops) - from;
    m.snapped |= (u8)(1u << i);
  }
}

// A snapped container whose motion another container's takes over goes at once to where it was
// heading (its stop), and any chained snapped ancestors displaced by the outgoing fling snap too,
// so nothing rests between stops.
struct Handover {
  Element* el = nullptr;
  V2 to;
  Array<Element*> chained;
};
static Handover hand_over(EventState& es, const Element* next) {
  Handover h;
  const EventState::Motion& m = es.motion;
  if (m.el && m.el != next) {
    if (const events_detail::SnapStops* s = events_detail::snap_stops(es, m.el)) {
      V2 to = m.to;
      if (m.velocity != V2{}) {  // a fling: the rest of its glide (m.to: covered so far)
        to = m.el->scroll();
        if ((m.snapped & 1) && !events_detail::snap_pass(m, 0)) to.x += m.glide.x - m.to.x;
        if ((m.snapped & 2) && !events_detail::snap_pass(m, 1)) to.y += m.glide.y - m.to.y;
      }
      h.el = m.el;
      h.to = snap_target(to, motion_limit(m.el), s->x(), s->y());
    }
  }
  if (IW_UNLIKELY(es.chained_snaps.len)) {
    h.chained = events_detail::take_chained_snaps(es, next);
    if (h.el) events_detail::erase_chained_snap(h.chained, h.el);
  }
  return h;
}

static bool apply_handover(Document* doc, Handover& prior, u64 now) {
  if (IW_LIKELY(!prior.el && !prior.chained.len)) return true;
  Element* el = prior.el;
  EventRoute watch(doc, nullptr, {&el, 1});
  EventRoute chain_watch(doc, nullptr, prior.chained.slice());
  if (el) {
    events_detail::scroll_set(doc, el, prior.to, now);
    if (!watch.doc) return false;
  }
  for (u32 i = 0; i < prior.chained.len && watch.doc; i++) {
    Element* cs = prior.chained[i];
    if (!cs || !doc->event_state) continue;
    EventState& es = *doc->event_state;
    if (events_detail::panning(es, cs) || es.drag == cs || es.motion.el == cs || es.fling.el == cs) continue;
    if (const events_detail::SnapStops* s = events_detail::snap_stops(es, cs))
      events_detail::scroll_set(doc, cs, events_detail::snap_nearest(cs, *s), now);
  }
  return watch.doc != nullptr;
}

void smooth_to(Runtime& rt, Element* el, V2 proposed, Slice<const f32> x, Slice<const f32> y) {
  IW_TREE_UI_THREAD(scroll_detail::smooth_to);
  if (!el || detail::element_ui(el) != &rt.ui || !el->style || !is_scroll_container(el->style)) return;
  V2 to = snap_target(proposed, motion_limit(el), x, y);
  if (to == el->scroll()) {
    Array<Element*> chained = events_detail::interrupt_motion(&rt.doc, el);
    events_detail::settle_chained_snaps(&rt.doc, chained, rt.now(), false);
    return;
  }
  auto& es = events_detail::state(&rt.doc);
  Handover prior = hand_over(es, el);
  es.motion = {el, &rt, el->scroll(), to, rt.now()};
  rt.doc.anim_deadline_valid = false;
  EventRoute watch(&rt.doc, nullptr, {&el, 1});
  if (!apply_handover(&rt.doc, prior, rt.now())) return;
  if (!watch.doc || !el || !rt.doc.event_state || rt.doc.event_state->motion.el != el) return;
  if (rt.absorb_requests) return;  // the current frame will evaluate fresh paint and deadlines
  if (rt.options.instant_animations || rt.options.media.reduced_motion || motion_shows(&rt.doc, el)) rt.request_work_frame();
  else rt.arm_work_wake();
}

const Element* motion_target(const Document* doc, u64* end) {
  if (!doc->event_state || !doc->event_state->motion.el) return nullptr;
  const auto& m = doc->event_state->motion;
  const auto& options = m.owner->options;
  u64 span = m.velocity == V2{} ? kSmoothDurationNs : fling_rest_ns(m.velocity);
  *end = options.instant_animations || options.media.reduced_motion ? 1 : m.start + span;
  return m.el;
}

// Carries unconsumed movement on blocked chained axes of a fling into scrollable ancestors (same
// projection as move_pan). Stops if a Scroll handler cancels or replaces the expected motion
// (motion_el / motion_start; null motion_el expects no active motion). Records any snapped
// ancestor in es.chained_snaps before dispatching Scroll. Returns whether doc survived.
static bool chain_fling_rest(Document* doc, Element* el, V2 fx, V2 fy, u8 allowed, V2 rest, u64 now, Element* motion_el,
                             u64 motion_start) {
  V2 w;
  if (!events_detail::unproject(fx, fy, rest, &w)) return true;
  auto motion_intact = [&] {
    if (!doc->event_state) return false;
    const EventState::Motion& m = doc->event_state->motion;
    return motion_el ? (m.el == motion_el && m.start == motion_start && m.velocity != V2{}) : !m.el;
  };
  Element* up = events_detail::chain_target(doc, el, w, allowed, fx, fy);
  while (up && up->style && (!doc->modal || !is_inert(doc, up))) {
    if (!motion_intact()) return true;
    V2 local = {(allowed & 1) ? dot(fx, w) : 0, (allowed & 2) ? dot(fy, w) : 0};
    V2 step = {user_scrollable(up->style, 0) ? local.x : 0, user_scrollable(up->style, 1) ? local.y : 0};
    V2 from = up->scroll(), mx = scroll_max(up);
    V2 to = {clamp(from.x + step.x, 0.f, mx.x), clamp(from.y + step.y, 0.f, mx.y)};
    V2 delta = to - from;
    V2 rem = local - delta;
    if (delta != V2{} && up != motion_el && doc->event_state && events_detail::snap_stops(*doc->event_state, up))
      events_detail::record_chained_snap(*doc->event_state, up);
    Element* ref = up;
    EventRoute watch(doc, nullptr, {&ref, 1});
    events_detail::scroll_set(doc, up, to, now);
    if (!watch.doc) return false;
    if (!ref || !motion_intact()) return true;
    if (fabsf(rem.x) < 0.001f && fabsf(rem.y) < 0.001f) return true;
    if (!events_detail::unproject(fx, fy, rem, &w)) return true;
    up = events_detail::chain_target(doc, ref, w, allowed, fx, fy);
  }
  return true;
}

// A fling glides along its velocity (window px per second, el's axes the touch-action allows),
// slowing down exponentially: after e ns it covered velocity * decay * (1 - exp(-e / decay)).
// Each tick moves el by what the glide covered since the last one (m.to: covered so far), from
// wherever el is: an offset written meanwhile (a virtual list anchoring rows that measured
// taller) stays. On a 2D fling where only one axis is blocked and its pan chained, that axis's
// unconsumed movement carries into scrollable ancestors each tick. Once every moving axis is at
// its limit, any chained speed left at the moment it got there hands off to the nearest ancestor
// that can take it and immediately advances for the remainder of the frame.
static void tick_fling(Document* doc, u64 now, bool instant) {
  for (;;) {
    if (!doc->event_state) return;
    EventState::Motion& m = doc->event_state->motion;
    Element* el = m.el;
    if (!el || !el->style || !is_scroll_container(el->style) || m.velocity == V2{}) return;
    const u64 start = m.start;
    const u64 rest = fling_rest_ns(m.velocity);
    const u64 e = instant ? rest : min(max(now, start) - start, rest);
    const bool scroll_x = user_scrollable(el->style, 0);
    const bool scroll_y = user_scrollable(el->style, 1);
    const bool snap_pass_x = events_detail::snap_pass(m, 0);
    const bool snap_pass_y = events_detail::snap_pass(m, 1);
    V2 v_raw = {(m.axes & 1) ? dot(m.fx, m.velocity) : 0, (m.axes & 2) ? dot(m.fy, m.velocity) : 0};
    V2 vl = {scroll_x ? v_raw.x : 0, scroll_y ? v_raw.y : 0};
    const f32 reach = (f32)(kFlingDecayNs / 1e9) * (1 - expf((f32)(-(f64)e / kFlingDecayNs)));
    V2 covered = {(scroll_x || (m.chain & 1)) ? v_raw.x * reach : 0,
                  (scroll_y || (m.chain & 2)) ? v_raw.y * reach : 0};
    const f32 total_reach = IW_UNLIKELY(m.snapped) ? fling_reach(m.velocity) : 0.f;
    if (IW_UNLIKELY(m.snapped)) {
      // The glide to the stop, in the shape of the natural one: reach scaled to end on it at rest.
      const f32 k = e >= rest ? 1.0f : reach / total_reach;
      if ((m.snapped & 1) && !snap_pass_x) covered.x = m.glide.x * k;
      if ((m.snapped & 2) && !snap_pass_y) covered.y = m.glide.y * k;
    }
    const V2 at = el->scroll();
    const bool move_x = scroll_x && !snap_pass_x;
    const bool move_y = scroll_y && !snap_pass_y;
    if (move_x && at.x != m.from.x + m.to.x) m.from.x = at.x - m.to.x;
    if (move_y && at.y != m.from.y + m.to.y) m.from.y = at.y - m.to.y;
    const V2 step = covered - m.to;
    V2 want = {move_x ? m.from.x + covered.x : at.x, move_y ? m.from.y + covered.y : at.y};
    V2 limit = motion_limit(el);
    const V2 pre_snap = {scroll_x ? clamp(want.x, 0.f, limit.x) : at.x, scroll_y ? clamp(want.y, 0.f, limit.y) : at.y};
    const V2 clamp_over = want - pre_snap;
    const f32 clamp_eps_x = e >= rest ? 2.5e-7f * max(1.f, fabsf(pre_snap.x)) : 0.f;
    const f32 clamp_eps_y = e >= rest ? 2.5e-7f * max(1.f, fabsf(pre_snap.y)) : 0.f;
    const bool clamped_x = fabsf(clamp_over.x) > clamp_eps_x;
    const bool clamped_y = fabsf(clamp_over.y) > clamp_eps_y;
    if (IW_UNLIKELY(m.snapped) && e >= rest)
      if (const events_detail::SnapStops* s = events_detail::snap_stops(*doc->event_state, el)) {
        // Exactly on the stop (the per-tick sums round), where an anchoring write moved it too.
        if (m.snapped & 1) want.x = snap_axis(want.x, limit.x, s->x());
        if (m.snapped & 2) want.y = snap_axis(want.y, limit.y, s->y());
      }
    V2 offset = {scroll_x ? clamp(want.x, 0.f, limit.x) : at.x, scroll_y ? clamp(want.y, 0.f, limit.y) : at.y};
    bool stuck_x = ((m.snapped & 1) ? m.glide.x == 0 : vl.x == 0) || clamped_x;
    bool stuck_y = ((m.snapped & 2) ? m.glide.y == 0 : vl.y == 0) || clamped_y;
    const V2 m_fx = m.fx, m_fy = m.fy;
    const u8 m_axes = m.axes, m_chain = m.chain, m_snapped = m.snapped;
    if (stuck_x && stuck_y) {
      EventState::Motion next;
      V2 bridge{};
      if (m_chain && m.owner) {
        // The moment the last moving axis got to its limit: d = scale * (1 - exp(-t / decay)).
        const f64 exp_rest = m_snapped ? 1.0 - (f64)expf((f32)(-(f64)rest / kFlingDecayNs)) : 0.0;
        f64 hit = 0;
        V2 cv{};
        for (u32 i = 0; i < 2; i++) {
          const bool sn = (m_snapped & (1u << i)) != 0;
          const f64 vr = i ? (f64)v_raw.y : (f64)v_raw.x;
          f64 scale = sn ? (exp_rest > 0 ? (f64)(i ? m.glide.y : m.glide.x) / exp_rest : 0.0)
                         : (f64)(i ? vl.y : vl.x) * (kFlingDecayNs / 1e9);
          if (m_chain & (1u << i)) {
            f64 gs = (sn && scale != 0.0) ? scale / (kFlingDecayNs / 1e9) : vr;
            const f64 lim = fabs(vr);
            if (gs > lim) gs = lim;
            else if (gs < -lim) gs = -lim;
            (i ? cv.y : cv.x) = (f32)gs;
          }
          if (scale == 0.0) continue;
          f64 dist = (f64)(i ? m.to.y : m.to.x) + ((f64)(i ? pre_snap.y : pre_snap.x) - (f64)(i ? at.y : at.x));
          f64 f = clamp(dist / scale, 0.0, 0.999999);
          hit = max(hit, -kFlingDecayNs * (f64)logf((f32)(1 - f)));
        }
        hit = min(hit, (f64)e);
        // Any unconsumed delta on an already-blocked axis between the prior tick and hit.
        const f32 reach_hit = (f32)(kFlingDecayNs / 1e9) * (1 - expf((f32)(-hit / kFlingDecayNs)));
        V2 cov_hit = {(scroll_x || (m_chain & 1)) ? v_raw.x * reach_hit : 0,
                      (scroll_y || (m_chain & 2)) ? v_raw.y * reach_hit : 0};
        if (IW_UNLIKELY(m_snapped)) {
          const f32 k = hit >= (f64)rest ? 1.0f : reach_hit / total_reach;
          if ((m_snapped & 1) && !snap_pass_x) cov_hit.x = m.glide.x * k;
          if ((m_snapped & 2) && !snap_pass_y) cov_hit.y = m.glide.y * k;
        }
        bridge = cov_hit - m.to - (pre_snap - at);
        const f32 dir_x = (m_snapped & 1) && !snap_pass_x ? m.glide.x : v_raw.x;
        const f32 dir_y = (m_snapped & 2) && !snap_pass_y ? m.glide.y : v_raw.y;
        if (!(m_chain & 1) || bridge.x * dir_x <= 0) bridge.x = 0;
        if (!(m_chain & 2) || bridge.y * dir_y <= 0) bridge.y = 0;
        V2 v0;
        if (hit < (f64)rest && events_detail::unproject(m_fx, m_fy, cv, &v0)) {
          V2 v = v0 * expf((f32)(-hit / kFlingDecayNs));
          u8 allowed = m_axes;
          V2 fx, fy;
          Element* up = length(v) > kFlingRestSpeed ? events_detail::chain_target(doc, el, v, allowed, fx, fy) : nullptr;
          if (up) {
            u8 up_chain = (u8)(((allowed & 1) && fabsf(dot(fx, v)) > 1e-3f ? 1 : 0) |
                               ((allowed & 2) && fabsf(dot(fy, v)) > 1e-3f ? 2 : 0));
            next = {up, m.owner, up->scroll(), {}, start + (u64)hit, v, fx, fy, allowed, up_chain};
            if (const events_detail::SnapStops* s = events_detail::snap_stops(*doc->event_state, up)) aim_fling(next, up, *s);
          }
        }
      }
      // If a snapped fling clamped early (bounds shrunk or live stops changed), finish on a live stop.
      V2 snap_goal = offset;
      bool need_settle = false;
      if (IW_UNLIKELY(m_snapped))
        if (const events_detail::SnapStops* s = events_detail::snap_stops(*doc->event_state, el)) {
          if (m_snapped & 1) snap_goal.x = snap_axis(offset.x, limit.x, s->x());
          if (m_snapped & 2) snap_goal.y = snap_axis(offset.y, limit.y, s->y());
          if (snap_goal != offset) {
            if (instant || next.el) offset = snap_goal;
            else need_settle = true;
          }
        }
      // Scroll dispatch may interrupt, retarget, or destroy this container. Hand off before delivery.
      events_detail::interrupt_motion(doc, el, true);
      if (next.el) {
        events_detail::remove_chained_snap(*doc->event_state, next.el);
        doc->event_state->motion = next;
        doc->anim_deadline_valid = false;
      }
      Element* refs[2] = {el, next.el};
      EventRoute watch(doc, nullptr, {refs, 2});
      events_detail::apply_scroll(doc, el, offset, now);
      if (!watch.doc) return;
      auto next_intact = [&] {
        return doc->event_state && refs[1] && doc->event_state->motion.el == refs[1] &&
               doc->event_state->motion.start == next.start && doc->event_state->motion.velocity == next.velocity;
      };
      if (refs[0] && (fabsf(bridge.x) >= 0.001f || fabsf(bridge.y) >= 0.001f)) {
        if (next.el ? next_intact() : (doc->event_state && !doc->event_state->motion.el)) {
          V2 next_was = refs[1] ? refs[1]->scroll() : V2{};
          if (!chain_fling_rest(doc, refs[0], m_fx, m_fy, m_axes, bridge, now, next.el ? refs[1] : nullptr,
                                next.el ? next.start : 0))
            return;
          if (next.el && next_intact() && next.snapped && refs[1]->scroll() != next_was)
            if (const events_detail::SnapStops* s = events_detail::snap_stops(*doc->event_state, refs[1])) {
              EventState::Motion& nm = doc->event_state->motion;
              nm.from = refs[1]->scroll();
              nm.snapped = 0;
              nm.glide = {};
              aim_fling(nm, refs[1], *s);
            }
        }
      }
      if (next.el) {
        if (next_intact()) {
          Array<Element*> chained = next.chain ? events_detail::take_non_ancestor_chained_snaps(*doc->event_state, refs[1])
                                               : events_detail::take_chained_snaps(*doc->event_state, refs[1]);
          events_detail::settle_chained_snaps(doc, chained, now, true);
          if (!watch.doc) return;
        }
        // Advance the handed-off ancestor for the rest of this frame (or settle when instant).
        if (next_intact() && (instant || now > next.start)) continue;
        return;
      }
      if (need_settle && refs[0] && doc->event_state && !doc->event_state->motion.el) {
        events_detail::settle_to(doc, refs[0], snap_goal, now);
        if (!watch.doc || !doc->event_state) return;
        Array<Element*> chained = events_detail::take_chained_snaps(*doc->event_state, refs[0]);
        events_detail::settle_chained_snaps(doc, chained, now, instant);
      } else if (doc->event_state && !doc->event_state->motion.el) {
        Array<Element*> chained = events_detail::take_chained_snaps(*doc->event_state);
        events_detail::settle_chained_snaps(doc, chained, now, instant);
      }
      return;
    }
    m.to = covered;
    if (e >= rest) events_detail::interrupt_motion(doc, el, true);
    EventRoute watch(doc, nullptr, {&el, 1});
    events_detail::apply_scroll(doc, el, offset, now);
    if (!watch.doc) return;
    const bool still_ours =
        doc->event_state && (e < rest ? (doc->event_state->motion.el == el && doc->event_state->motion.start == start &&
                                         doc->event_state->motion.velocity != V2{})
                                      : !doc->event_state->motion.el);
    if (!still_ours) return;
    V2 rem = {(m_chain & 1) ? (!move_x ? step.x : (clamped_x ? clamp_over.x : 0.f)) : 0.f,
              (m_chain & 2) ? (!move_y ? step.y : (clamped_y ? clamp_over.y : 0.f)) : 0.f};
    if (el && (fabsf(rem.x) >= 0.001f || fabsf(rem.y) >= 0.001f)) {
      if (!chain_fling_rest(doc, el, m_fx, m_fy, m_axes, rem, now, e < rest ? el : nullptr, e < rest ? start : 0)) return;
    }
    if (e >= rest && doc->event_state && !doc->event_state->motion.el) {
      Array<Element*> chained = events_detail::take_chained_snaps(*doc->event_state);
      events_detail::settle_chained_snaps(doc, chained, now, instant);
    }
    return;
  }
}

void tick_motion(Document* doc, u64 now, bool instant) {
  if (!doc->event_state || !doc->event_state->motion.el) return;
  auto& motion = doc->event_state->motion;
  Element* el = motion.el;
  if (!el->style || !is_scroll_container(el->style)) {
    Array<Element*> chained = events_detail::interrupt_motion(doc, el);
    events_detail::settle_chained_snaps(doc, chained, now, instant);
    return;
  }
  if (motion.velocity != V2{}) return tick_fling(doc, now, instant);
  u64 elapsed = max(now, motion.start) - motion.start;
  V2 limit = motion_limit(el);
  V2 offset = motion.to;
  if (!instant && elapsed < kSmoothDurationNs) {
    f32 t = (f32)((f64)elapsed / kSmoothDurationNs);
    offset = lerp(motion.from, motion.to, t * t * (3 - 2 * t));
  }
  // Scroll dispatch may interrupt, retarget, or destroy this container. Finish before delivery.
  offset = snap_target(offset, limit, {}, {});
  if (offset == snap_target(motion.to, limit, {}, {})) events_detail::interrupt_motion(doc, el);
  events_detail::apply_scroll(doc, el, offset, now);
}

void start_fling(Runtime& rt) {
  if (!rt.doc.event_state || !rt.doc.event_state->fling.el) return;
  auto& es = *rt.doc.event_state;
  EventState::Motion m = es.fling;
  es.fling.el = nullptr;
  Element* el = m.el;
  if (detail::element_ui(el) != &rt.ui || !el->style || !is_scroll_container(el->style)) return;
  const events_detail::SnapStops* snap = events_detail::snap_stops(es, el);
  if (m.velocity == V2{}) {
    // A snapped container's pan ended without a fling: it settles on its nearest stop.
    if (snap) smooth_to(rt, el, el->scroll(), snap->x(), snap->y());
    return;
  }
  m.owner = &rt;
  m.from = el->scroll();
  m.start = rt.now();
  if (IW_UNLIKELY(snap)) aim_fling(m, el, *snap);
  if (rt.options.media.reduced_motion) {
    // No glide: a snapped container still ends on the stop the fling aimed at.
    if (m.snapped) smooth_to(rt, el, m.from + m.glide);
    return;
  }
  Handover prior = hand_over(es, el);
  es.motion = m;
  rt.doc.anim_deadline_valid = false;
  EventRoute watch(&rt.doc, nullptr, {&el, 1});
  if (!apply_handover(&rt.doc, prior, rt.now())) return;
  if (!watch.doc || !el || !rt.doc.event_state || rt.doc.event_state->motion.el != el) return;
  if (rt.absorb_requests) return;  // the current frame will evaluate fresh paint and deadlines
  if (rt.options.instant_animations || motion_shows(&rt.doc, el)) rt.request_work_frame();
  else rt.arm_work_wake();
}
}  // namespace scroll_detail

void events_note_scroll() { events_detail::g_scrolls++; }

bool events_scrolled(const Document* doc) {
  return doc->event_state && doc->event_state->hit_scrolls != events_detail::g_scrolls;
}

bool scroll_into_view(Element* el) {
#if IW_DEBUG
  detail::check_element_thread(el, "scroll_into_view");
#endif
  using namespace events_detail;
  bool moved = false;
  // Each scroll runs the container's Scroll handlers: they may remove el or the container (live
  // clears them), and then the walk stops.
  Ui* ui = detail::element_ui(el);
  Document* doc = ui ? ui->document() : nullptr;
  Element* alive[2] = {el, nullptr};
  EventRoute live(doc, nullptr, {alive, 2});
  Array<Element*> chained;
  for (Element* s = containing_parent(el); s; s = containing_parent(s)) {
    if (!s->style || !is_scroll_container(s->style)) continue;
    append_chained_snaps(chained, interrupt_motion(doc, s));  // a focus reveal supersedes motion even when already visible
    Rect b = element_box(el).border, port = element_box(s).padding;
    V2 d;
    if (b.y0 < port.y0 || b.h() > port.h()) d.y = b.y0 - port.y0;
    else if (b.y1 > port.y1) d.y = b.y1 - port.y1;
    if (b.x0 < port.x0 || b.w() > port.w()) d.x = b.x0 - port.x0;
    else if (b.x1 > port.x1) d.x = b.x1 - port.x1;
    if (d.x == 0 && d.y == 0) continue;
    if (IW_UNLIKELY(chained.len)) erase_chained_snap(chained, s);
    alive[1] = s;
    if (IW_UNLIKELY(chained.len)) {
      EventRoute chain_watch(doc, nullptr, chained.slice());
      moved |= scroll_to(s, s->scroll() + d);
    } else {
      moved |= scroll_to(s, s->scroll() + d);
    }
    if ((doc && !live.doc) || !alive[0] || !alive[1]) break;
  }
  if (IW_UNLIKELY(chained.len) && (!doc || live.doc)) settle_chained_snaps(doc, chained, ui ? ui->now() : time_ns(), false);
  return moved;
}

bool scroll_rect_into_view(Element* el, Rect r, ScrollAlign align) {
#if IW_DEBUG
  detail::check_element_thread(el, "scroll_rect_into_view");
#endif
  using namespace events_detail;
  bool moved = false;
  Ui* ui = detail::element_ui(el);
  Document* doc = ui ? ui->document() : nullptr;
  Element* alive[2] = {el, nullptr};  // as in scroll_into_view
  EventRoute live(doc, nullptr, {alive, 2});
  Array<Element*> chained;
  for (Element* s = containing_parent(el); s; s = containing_parent(s)) {
    if (!s->style || !is_scroll_container(s->style)) continue;
    append_chained_snaps(chained, interrupt_motion(doc, s));  // a rect reveal supersedes motion even when already visible
    Rect port = element_box(s).padding;
    V2 d;
    if (align == ScrollAlign::Start) d.y = r.y0 - port.y0;
    else if (align == ScrollAlign::End) d.y = r.y1 - port.y1;
    else if (align == ScrollAlign::Center) d.y = (r.y0 + r.y1 - port.y0 - port.y1) * 0.5f;
    else if (r.y0 < port.y0 || r.h() > port.h()) d.y = r.y0 - port.y0;
    else if (r.y1 > port.y1) d.y = r.y1 - port.y1;
    if (r.x0 < port.x0 || r.w() > port.w()) d.x = r.x0 - port.x0;
    else if (r.x1 > port.x1) d.x = r.x1 - port.x1;
    V2 was = s->scroll();
    if (d.x == 0 && d.y == 0) continue;
    if (IW_UNLIKELY(chained.len)) erase_chained_snap(chained, s);
    alive[1] = s;
    bool did_scroll = false;
    if (IW_UNLIKELY(chained.len)) {
      EventRoute chain_watch(doc, nullptr, chained.slice());
      did_scroll = scroll_to(s, was + d);
    } else {
      did_scroll = scroll_to(s, was + d);
    }
    if (!did_scroll) continue;
    moved = true;
    if ((doc && !live.doc) || !alive[0] || !alive[1]) break;
    V2 by = s->scroll() - was;
    r = translate(r, V2{-by.x, -by.y});  // the rect moved with the container's content
  }
  if (IW_UNLIKELY(chained.len) && (!doc || live.doc)) settle_chained_snaps(doc, chained, ui ? ui->now() : time_ns(), false);
  return moved;
}
bool last_input_keyboard(const Document* doc) { return doc->event_state && doc->event_state->keyboard; }

u32 gesture_detail::eligible_press(const Document* doc, const Event& down) {
  EventState* es = doc->event_state;
  if (!es) return 0;
  const events_detail::PointerTrack* found = events_detail::track_of(*es, down.pointer.id);
  if (!found) return 0;
  const events_detail::PointerTrack& t = *found;
  if (!t.primary.live || t.primary.live != t.primary.delivery || t.primary.owner.index) return 0;
  if (t.buttons && t.capture.target != down.target && !events_detail::contains(down.current, t.capture.target)) return 0;
  return t.primary.live;
}

// The event being delivered is the press id's own: not another pointer's dispatched from one of
// its handlers.
bool gesture_detail::delivering_press(const Document* doc, u32 id) {
  EventState* es = doc->event_state;
  const events_detail::PointerTrack* t = es && es->delivering == id ? events_detail::track_of_press(*es, id) : nullptr;
  return t && t->primary.delivery == id;
}

bool gesture_detail::press_live(const Document* doc, u32 id) {
  return doc->event_state && events_detail::track_of_press(*doc->event_state, id);
}

bool gesture_detail::press_claimed(const Document* doc, u32 id) {
  const events_detail::PointerTrack* t = doc->event_state ? events_detail::track_of_press(*doc->event_state, id) : nullptr;
  return t && t->primary.owner.index;
}

bool gesture_detail::claim_press(Document* doc, u32 id, Ref<detail::DragState> owner) {
  if (!delivering_press(doc, id)) return false;
  events_detail::PointerTrack* t = events_detail::track_of_press(*doc->event_state, id);
  if (t->primary.owner.index) return false;
  t->primary.owner = owner;
  t->primary.click = 0;
  if (t->pan == events_detail::Pan::Pending) events_detail::stop_pan(*t);  // a drag took the contact
  return true;
}

namespace events_detail {
// Capture of t's pointer moves to el (null: released); press: the drag press adopting it.
void capture_track(Document* doc, EventState& es, PointerTrack& t, Element* el, u32 press) {
  Element* lost = t.capture.target;
  if (lost != el || press) t.capture = {el, press};  // a drag can adopt its implicit capture
  if (lost == el) return;
  if (lost && (t.buttons || t.primary.live)) {
    Event e = make_on(EventType::PointerCancel, lost, es, t);
    dispatch_press(doc, e, el ? PressStep::Transfer : PressStep::End);
  }
}
}  // namespace events_detail

void gesture_detail::set_capture(Document* doc, Element* el, u32 press) {
  EventState& es = events_detail::state(doc);
  events_detail::PointerTrack* t = press ? events_detail::track_of_press(es, press) : &es;
  if (t) events_detail::capture_track(doc, es, *t, el, press);
}

namespace detail {
u32 g_stray_pointer_capture = 0;
}

void set_pointer_capture(Document* doc, Element* el, u32 pointer) {
  EventState& es = events_detail::state(doc);
  events_detail::PointerTrack* t = &es;
  if (pointer != kPrimaryPointer) {
    // An explicit pointer must be down: the primary one's last id once it lifted is no press.
    bool primary = pointer == es.info.id && (es.buttons || es.primary.live);
    t = primary ? static_cast<events_detail::PointerTrack*>(&es) : events_detail::slot_of(es, pointer);
    if (!t) {
      if (!el) return;  // nothing to release
      if (detail::g_stray_pointer_capture++ == 0 && IW_DEBUG)
        log_info("ui: set_pointer_capture for pointer %u, which is not down (ignored; later ones are not logged): "
                 "pass Event::pointer.id of a PointerDown or PointerMove of the press, or kPrimaryPointer",
                 pointer);
      return;
    }
  }
  events_detail::capture_track(doc, es, *t, el, 0);
}

void release_pointer_capture(Document* doc, u32 pointer) {
  if (doc->event_state) set_pointer_capture(doc, nullptr, pointer);
}

namespace detail {
u32 g_stray_consume_press = 0;
}

void consume_press(Document* doc) {
  EventState* es = doc->event_state;
  if (es && (es->buttons || es->press) && !es->clicking) {
    // Another contact's or pen's handler: the primary press is not its own to consume.
    if (es->delivering_other) return;
    auto& press = es->primary;
    if (!press.delivery || press.delivery == es->press_serial) press.click = 0;
    return;
  }
  // Too late (the press's own Click handler) or no press at all: nothing to consume.
  if (detail::g_stray_consume_press++ == 0 && IW_DEBUG)
    log_info("ui: consume_press with no press under way (ignored; later ones are not logged): call it during "
             "the press (PointerDown, PointerMove, PointerUp handlers); to cancel a click from "
             "its own handler, prevent it (Event::prevent_default)");
}

Element* pointer_press(Document* doc, platform::MouseButton* button) {
  EventState* es = doc->event_state;
  Element* p = es ? es->press : nullptr;
  if (button) *button = p ? es->press_button : platform::MouseButton::None;
  return p;
}

bool press_active(const Document* doc, u32 press) {
  const EventState* es = doc->event_state;
  if (!press || !es) return false;
  if (es->press_live == press) return true;
  if (es->slot_count)
    for (const events_detail::TouchSlot& s : es->contacts)
      if (s.info.id && s.press_live == press) return true;
  return false;
}

void end_press_on(Document* doc, const Element* el) {
  using namespace events_detail;
  EventState* es = doc ? doc->event_state : nullptr;
  if (!es || !el) return;
  end_activations(*es, [el](const Element* target) { return contains(el, target); });
}

void events_press_blocked(Document* doc) {
  using namespace events_detail;
  EventState* es = doc->event_state;
  if (!es) return;
  end_activations(*es, [doc](const Element* target) { return target && (in_disabled(target) || is_inert(doc, target)); });
}

bool click(Document* doc, Element* el, u8 mods) {
  using namespace events_detail;
  if (!el || in_disabled(el)) return false;
  EventState& es = state(doc);
  Event c = make(EventType::Click, el, es);
  c.button = MouseButton::Left;
  c.clicks = 0;
  c.mods = mods;
  bool ran = dispatch(doc, c);
  if (!c.prevented) click_default(doc, el, mods);
  return ran;
}

void submit(Document* doc, Element* form, Element* submitter) {
  if (!form) return;
  Event e;
  e.type = EventType::Submit;
  e.target = form;
  e.related = submitter;
  dispatch(doc, e);
}

Element* form_of(Element* el) {
  for (Element* p = el ? el->parent : nullptr; p; p = p->parent)
    if (p->tag == Tag::Form) return p;
  return nullptr;
}

Element* default_button(Element* form) {
  for (Element* el = form ? form->first : nullptr; el;) {
    if (events_detail::submits(el)) return el;
    if (el->first) {
      el = el->first;
      continue;
    }
    while (el != form && !el->next) el = el->parent;
    if (el == form) break;
    el = el->next;
  }
  return nullptr;
}

V2 wheel_delta(const platform::Event& e) {
#if IW_OS_MACOS
  f32 k = e.precise ? 10.0f : 40.0f;
#else
  f32 k = 100.0f;
#endif
  V2 d = {e.wheel.x * k, -e.wheel.y * k};
#if !IW_OS_MACOS
  if ((e.mods & platform::ModShift) && d.x == 0) {
    d.x = d.y;
    d.y = 0;
  }
#endif
  return d;
}

platform::Cursor platform_cursor(CursorKind k) {
  using platform::Cursor;
  switch (k) {
    case CursorKind::Pointer:
    case CursorKind::Grab:
    case CursorKind::Grabbing: return Cursor::Hand;
    case CursorKind::Text: return Cursor::IBeam;
    case CursorKind::Move: return Cursor::Move;
    case CursorKind::NotAllowed: return Cursor::NotAllowed;
    case CursorKind::Wait:
    case CursorKind::Progress: return Cursor::Wait;
    case CursorKind::Crosshair: return Cursor::Crosshair;
    case CursorKind::ColResize:
    case CursorKind::EwResize:
    case CursorKind::EResize:
    case CursorKind::WResize: return Cursor::ResizeH;
    case CursorKind::RowResize:
    case CursorKind::NsResize:
    case CursorKind::NResize:
    case CursorKind::SResize: return Cursor::ResizeV;
    case CursorKind::NwseResize: return Cursor::ResizeNWSE;
    case CursorKind::NeswResize: return Cursor::ResizeNESW;
    case CursorKind::None: return Cursor::Hidden;
    default: return Cursor::Arrow;
  }
}

platform::Cursor cursor_for(const Element* el) {
  if (!el || !el->style) return platform::Cursor::Arrow;
  CursorKind k = el->style->cursor;
  if (k != CursorKind::Auto) return platform_cursor(k);
  if (events_detail::text_input(el))
    return el->style->user_select == UserSelect::None ? platform::Cursor::Arrow : platform::Cursor::IBeam;
  if (el->tag != Tag::Text) return platform::Cursor::Arrow;
  bool inherit_editable = true;
  UserSelect selection = UserSelect::Auto;
  for (const Element* p = el; p; p = p->parent) {
    if (inherit_editable) {
      if (const Attr* a = find_attr(p, "contenteditable")) {
        if (a->value != Str("false")) return platform::Cursor::IBeam;
        inherit_editable = false;
      }
    }
    if (p->style && selection != UserSelect::None && p->style->user_select != UserSelect::Auto)
      selection = p->style->user_select;
  }
  return selection == UserSelect::Text || selection == UserSelect::All ? platform::Cursor::IBeam : platform::Cursor::Arrow;
}

void events_release(Document* doc, Element* el) {
  using namespace events_detail;
  if (doc->hover && contains(el, doc->hover)) doc->hover = el->parent;
  if (doc->active && contains(el, doc->active)) {
    move_chain(doc->active, nullptr, StateActive);
    doc->active = nullptr;
  }
  EventState* es = doc->event_state;
  bool lost_focus = doc->focus && contains(el, doc->focus);
  if (lost_focus) {
    input_detail::invalidate(doc);
    focus_states(doc->focus, false, false);
    if (!es) move_chain(doc->focus, nullptr, StateFocusWithin);
    doc->focus = nullptr;
    doc->focus_visible = false;
  }
  // The presses whose capture went (their generations: TouchSlot::serial and the press's live id).
  u32 primary_press = 0;
  u32 lost[kTouchSlots], lost_press[kTouchSlots];
  u32 nl = 0;
  if (es) {
    if (es->motion.el && contains(el, es->motion.el)) interrupt_motion(doc, es->motion.el);
    for (u32 i = 0; i < es->chained_snaps.len;) {
      if (contains(el, es->chained_snaps[i])) es->chained_snaps.remove_swap(i);
      else i++;
    }
    if (es->fling.el && contains(el, es->fling.el)) es->fling.el = nullptr;
    if (es->settle && contains(el, es->settle)) clear_settle(doc, *es);
    if (es->within && contains(el, es->within)) move_within(*es, nullptr);
    if (es->nav_start && contains(el, es->nav_start)) es->nav_start = el->parent;
    for (u32 i = 0; i < es->entered.len;) {
      if (contains(el, es->entered[i])) es->entered.remove_swap(i);
      else i++;
    }
    if (es->capture.target && contains(el, es->capture.target)) {
      es->capture = {};
      primary_press = es->primary.live;
    }
    if (es->press && contains(el, es->press)) es->press = nullptr;
    if (es->live_target && contains(el, es->live_target)) es->live_target = el->parent;
    if (es->drag && contains(el, es->drag)) {
      if (es->drag->paint_cache) es->drag->paint_cache->scrollbar_drag = 0;
      es->drag = nullptr;
    }
    if (es->bar && contains(el, es->bar)) hover_bar(doc, *es, {});
    if (es->space && contains(el, es->space)) es->space = nullptr;
    if (es->under && contains(el, es->under)) es->under = el->parent;
    if (es->pan_el && contains(el, es->pan_el)) stop_pan(*es);
    if (es->stopped_snap && contains(el, es->stopped_snap)) es->stopped_snap = nullptr;
    if (es->slot_count)
      for (TouchSlot& s : es->contacts) {
        if (!s.info.id) continue;
        if (s.pan_el && contains(el, s.pan_el)) stop_pan(s);
        if (s.stopped_snap && contains(el, s.stopped_snap)) s.stopped_snap = nullptr;
        if (s.live_target && contains(el, s.live_target)) s.live_target = el->parent;
        if (s.capture.target && contains(el, s.capture.target)) {
          s.capture = {};
          if (s.primary.live) {
            lost[nl] = s.serial;
            lost_press[nl++] = s.primary.live;
          }
        }
      }
  }
  // The callbacks run last, once nothing above refers to the subtree: the focus callback, then the
  // drags the lost captures drove. They may press, release or close anything, so each drag ends
  // only while its own press is still the one under way.
  if (!(lost_focus && doc->focus_changed) && !primary_press && !nl) return;
  EventRoute watch(doc, nullptr);
  if (lost_focus && doc->focus_changed) doc->focus_changed(doc, nullptr);
  if (!watch.doc) return;
  es = doc->event_state;
  if (!es) return;
  if (primary_press && es->primary.live == primary_press) es->primary.end(es->capture, nullptr);
  for (u32 i = 0; i < nl && watch.doc; i++)
    if (TouchSlot* s = slot_again(*doc->event_state, lost[i]); s && s->primary.live == lost_press[i])
      s->primary.end(s->capture, nullptr);
}

void events_destroyed(Document* doc, Element* el) {
  using namespace events_detail;
  interrupt_motion(doc, el);
  EventState* es = doc->event_state;
  if (es && es->fling.el == el) es->fling.el = nullptr;
  if (es && IW_UNLIKELY(es->snaps.len)) {
    if (es->settle == el) clear_settle(doc, *es);
    if (es->snaps.remove(el) && !es->snaps.len) es->snaps.release();
  }
  if (doc->active == el) {
    move_chain(el, nullptr, StateActive);  // the press is cancelled
    doc->active = nullptr;
  }
  bool lost_focus = doc->focus == el;
  if (lost_focus) {
    input_detail::invalidate(doc);
    focus_states(el, false, false);
    if (es) move_within(*es, nullptr);
    else move_chain(el, nullptr, StateFocusWithin);
    doc->focus = nullptr;
    doc->focus_visible = false;
    if (es) es->nav_start = el->parent;
  }
  bool leave = false, cancel = false;
  if (doc->hover == el) {
    el->state &= ~StateHover;
    doc->hover = el->parent;
    leave = es && take_entered(*es, el);  // events come in pairs: what got PointerEnter gets its PointerLeave
  }
  // The contacts whose press loses its target (TouchSlot::serial, and the press's live id): they get
  // PointerCancel last.
  u32 cancels[kTouchSlots], cancel_press[kTouchSlots];
  u32 nc = 0;
  // The primary press that loses its target (its press id and live id): a handler may replace it.
  u32 serial = 0, live = 0;
  if (es) {
    if (es->within == el) move_within(*es, nullptr);
    take_entered(*es, el);
    if (es->nav_start == el) es->nav_start = el->parent;
    if (es->under == el) es->under = el->parent;
    if (es->capture.target == el) {
      es->capture = {};  // handlers see the press over
      cancel = es->buttons || es->primary.live;
      serial = es->press_serial;
      live = es->primary.live;
    }
    if (es->press == el) es->press = nullptr;
    if (es->live_target == el) es->live_target = el->parent;
    if (es->drag == el) es->drag = nullptr;
    if (es->bar == el) es->bar = nullptr;
    if (es->space == el) es->space = nullptr;
    if (IW_UNLIKELY(es->chained_snaps.len)) remove_chained_snap(*es, el);
    if (es->pan_el == el) stop_pan(*es);
    if (es->stopped_snap == el) es->stopped_snap = nullptr;
    if (es->slot_count)
      for (TouchSlot& s : es->contacts) {
        if (!s.info.id) continue;
        if (s.pan_el == el) stop_pan(s);
        if (s.stopped_snap == el) s.stopped_snap = nullptr;
        if (s.live_target == el) s.live_target = el->parent;
        if (s.capture.target != el) continue;
        s.capture = {};
        if (!s.buttons && !s.primary.live) continue;
        cancels[nc] = s.serial;
        cancel_press[nc++] = s.primary.live;
      }
  }
  // The callbacks run last, once nothing above refers to el: they may start a new press or hover,
  // free or reuse a slot, or close the document.
  if (!lost_focus && !leave && !cancel && !nc) return;
  EventRoute watch(doc, nullptr);
  if (lost_focus && doc->focus_changed) doc->focus_changed(doc, el);
  if (leave && watch.doc) {
    Event e = make(EventType::PointerLeave, el, *es);
    e.related = el->parent;
    dispatch(doc, e);
  }
  if (cancel && watch.doc) {
    // The press loses its target: what it drove (a drag) ends as when the window loses focus. A
    // press a handler started meanwhile (say from the PointerLeave) is not the one that lost it:
    // el still hears the cancel, the new press goes on.
    Event e = make(EventType::PointerCancel, el, *es);
    if (es->press_serial == serial && es->primary.live == live) dispatch(doc, e);
    else dispatch_press(doc, e, PressStep::None);
  }
  for (u32 i = 0; i < nc && watch.doc; i++) {
    TouchSlot* s = slot_again(*es, cancels[i]);
    if (!s) continue;  // the handlers released it meanwhile: that ended its press
    Event e = make_on(EventType::PointerCancel, el, *es, *s);
    if (s->primary.live == cancel_press[i]) dispatch(doc, e);
    else dispatch_press(doc, e, PressStep::None);
  }
}

void events_shutdown(Document* doc) {
  EventRoute::retire(doc);
  for (auto* m = platform::ime_detail::emission; m; m = m->previous)
    if (m->client == doc) { m->end = nullptr; m->completed = true; }
  heap_delete(doc->event_state);
  doc->event_state = nullptr;
}

}  // namespace iw::ui
