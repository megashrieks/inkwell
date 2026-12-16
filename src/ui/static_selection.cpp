// Static text selection: pointer gestures, Select All, Copy, highlight and damage (see
// ui/static_selection_internal.h; the model is in ui/window.cpp).
#include "ui/static_selection_internal.h"
#include "ui/editable_target_internal.h"
#include "ui/events_internal.h"
#include "ui/paint.h"
#include "ui/runtime.h"
#include "ui/text_input.h"
#include "text/boundaries.h"
#include "text/text_layout.h"
#if IW_DEBUG
#include "ui/diagnostics_internal.h"
#endif

namespace iw::ui {

namespace detail {
u32 g_static_selection_misuses = 0;
}

namespace static_selection {

namespace {

using platform::EventKind;
using platform::Key;
using platform::MouseButton;
using Role = EventResult::PointerRole;

constexpr u64 kScrollNs = 16'000'000;  // auto-scroll steps while the pointer stays past the edge
constexpr u32 kSearchBudget = 1024;    // elements a press searches for the text nearest to it
constexpr u32 kDamageWalk = 256;       // text leaves damaged one by one; more: the region's box
#if IW_OS_MACOS
constexpr u8 kShortcut = platform::ModSuper;
#else
constexpr u8 kShortcut = platform::ModCtrl;
#endif
#if IW_OS_LINUX
constexpr bool kPrimarySelection = true;  // X11 PRIMARY: what a selection drag ends with is copied
#else
constexpr bool kPrimarySelection = false;
#endif
#if IW_OS_WINDOWS
constexpr bool kWordTrailingSpaces = true;  // like text controls: a double click takes the spaces after
#else
constexpr bool kWordTrailingSpaces = false;
#endif

IW_INLINE bool same(Point a, Point b) { return a.text == b.text && a.offset == b.offset; }
IW_INLINE bool shown(const State& s) { return s.root && !same(s.first, s.last); }

// Tree order of two points of one tree: negative, zero or positive.
int cmp(Point a, Point b) {
  if (a.text == b.text) return a.offset < b.offset ? -1 : a.offset > b.offset ? 1 : 0;
  return before(a.text, b.text) ? -1 : 1;
}

bool within(const Element* e, const Element* ancestor) {
  for (; e; e = e->parent)
    if (e == ancestor) return true;
  return false;
}

void end_drag(State& s) {
  s.drag = s.capture = nullptr;
  s.from = s.to = {};
  s.scroll_at = 0;
  s.scrolled[0] = s.scrolled[1] = nullptr;
}

Rect viewport(const Document* doc) { return {0, 0, doc->viewport.x, doc->viewport.y}; }

// What an element is to a press: in an opt-in region (root: its outermost select-text or
// select-all ancestor), excluded (inside select-none, a hidden subtree or a text control or
// editor: they keep the selection), or plain content.
enum class Where : u8 { Plain, Excluded, Region };

Where where(const Document* doc, const Element* el, Element** root) {
  *root = nullptr;
  if (!el) return Where::Plain;
  if (editable_detail::editable_target(el)) return Where::Excluded;
  Element* r = nullptr;
  for (Element* e = const_cast<Element*>(el); e; e = e->parent) {
    if (omitted(e)) return Where::Excluded;
    if (e->style->user_select != UserSelect::Auto) r = e;
    if (e == doc->root) break;
  }
  *root = r;
  return r ? Where::Region : Where::Plain;
}

// The window position of a text leaf's layout (its content box) and its box.
V2 text_origin(const Element* el, const ElementBox& b) {
  const LayoutStyle& l = el->style->layout;
  f32 basis = el->parent ? el->parent->rect.w() : el->rect.w();
  return {b.border.x0 + l.border[SideLeft] + resolve(l.padding[SideLeft], basis),
          b.border.y0 + l.border[SideTop] + resolve(l.padding[SideTop], basis)};
}

// The caret of a text leaf nearest a window point.
Point caret_at(Runtime& rt, Element* leaf, V2 p) {
  V2 local;
  if (!element_local_point(leaf, &rt.doc, p, &local)) return {leaf, 0};
  ElementBox b = element_box(leaf, &rt.doc);
  V2 o = text_origin(leaf, b) - V2{b.border.x0, b.border.y0};
  text::TextLayout* t = rt.text_of(leaf);
  return {leaf, text::text_hit(t, local - o).index};
}

bool selectable_leaf(const Document* doc, Element* e, Element* root) {
  return e->tag == Tag::Text && root_of(doc, {e, 0}) == root;
}

// The text leaf of `root` nearest p in scope's subtree (spends the budget; null: none found).
Element* nearest_leaf(const Document* doc, Element* scope, Element* root, V2 p, u32* budget) {
  Element* best = nullptr;
  f32 score = 1e30f;
  for (Element* e = scope; e && *budget;) {
    --*budget;
    bool skip = omitted(e);
    if (!skip && selectable_leaf(doc, e, root)) {
      Rect r = element_box(e, doc).border;
      f32 dx = p.x < r.x0 ? r.x0 - p.x : p.x > r.x1 ? p.x - r.x1 : 0;
      f32 dy = p.y < r.y0 ? r.y0 - p.y : p.y > r.y1 ? p.y - r.y1 : 0;
      f32 sc = dy * 1e4f + dx;
      if (sc < score) {
        score = sc;
        best = e;
      }
    }
    if (!skip && e->first) {
      e = e->first;
      continue;
    }
    while (e != scope && !e->next) e = e->parent;
    if (e == scope) break;
    e = e->next;
  }
  return best;
}

void misuse(const Element* region, const char* what) {
  if (detail::g_static_selection_misuses++ != 0 || !IW_DEBUG) return;
#if IW_DEBUG
  String who;
  detail::append_element_attribution(who, region);
  log_info("ui: select-text or select-all on an element without selectable text: %s found nothing "
           "(later ones are not logged)%s%s", what, who.len() ? ": " : "", who.c_str());
#else
  (void)region;
  (void)what;
#endif
}

// The point a pointer at p over hit selects, and its region. False: nothing there to select (why:
// where the hit is).
bool locate(Runtime& rt, Element* hit, V2 p, Where* why, Element** region, Point* out) {
  Document* doc = &rt.doc;
  *why = where(doc, hit, region);
  if (*why != Where::Region) return false;
  Element* leaf = hit->tag == Tag::Text && root_of(doc, {hit, 0}) == *region ? hit : nullptr;
  u32 budget = kSearchBudget;
  for (Element* scope = hit; !leaf && budget;) {
    leaf = nearest_leaf(doc, scope, *region, p, &budget);
    if (leaf || scope == *region) break;
    scope = scope->parent;
  }
  if (!leaf) {
    if (budget) misuse(*region, "a press");
    return false;
  }
  *out = caret_at(rt, leaf, p);
  return true;
}

// The first (last: the last) selectable text leaf of a subtree in tree order.
Element* edge_leaf(const Document* doc, Element* scope, Element* root, bool last) {
  for (Element* e = scope; e;) {
    bool skip = omitted(e);
    if (!skip && selectable_leaf(doc, e, root)) return e;
    Element* down = last ? e->last : e->first;
    if (!skip && down) {
      e = down;
      continue;
    }
    while (e != scope && !(last ? e->prev : e->next)) e = e->parent;
    if (e == scope) return nullptr;
    e = last ? e->prev : e->next;
  }
  return nullptr;
}

// The word (unit 1) or line (unit 2) around a point: [*a, *b).
void unit_range(const Document* doc, Element* root, Point q, u8 unit, Point* a, Point* b) {
  Str s = q.text->text;
  u32 i = (u32)min(q.offset, s.len());
  if (unit == 1) {
    u32 x, y;
    text::word_range(s, i, &x, &y);
    if (kWordTrailingSpaces && y > x && text::word_class((u8)s[x]) != text::WordClass::Space)
      while (y < s.len() && (s[y] == ' ' || s[y] == '\t')) y++;
    *a = {q.text, x};
    *b = {q.text, y};
    return;
  }
  // A line of preformatted text, else the block the leaf is in (a Code Block row without its gutter).
  bool lines = false;
  for (usize k = 0; k < s.len() && !lines; k++) lines = s[k] == '\n';
  if (lines) {
    u32 x = i, y = i;
    while (x && s[x - 1] != '\n') x--;
    while (y < s.len() && s[y] != '\n') y++;
    *a = {q.text, x};
    *b = {q.text, y};
    return;
  }
  Element* block = q.text->parent;
  while (block && block != root && !block_boundary(block)) block = block->parent;
  if (!block) block = root;
  Element* first = edge_leaf(doc, block, root, false);
  Element* last = edge_leaf(doc, block, root, true);
  if (!first || !last) first = last = q.text;
  *a = {first, 0};
  *b = {last, last->text.len()};
}

// ---------------------------------------------------------------------------------------------
// Damage: the lines whose highlight changed

void damage_box(Document* doc, const Element* el) {
  ElementBox b = element_box(el, doc);
  Rect r = intersect(intersect(b.border, b.clip), viewport(doc));
  if (!r.empty()) paint_damage(doc, r);
}

// Window rect of a leaf's lines holding [from, to) (empty: none), its glyph overhang included.
Rect line_ink(Runtime& rt, State& s, Element* el, usize from, usize to) {
  if (from >= to) return {};
  ElementBox b = element_box(el, &rt.doc);
  Rect clip = intersect(b.clip, viewport(&rt.doc));
  if (b.transformed) return intersect(b.border, clip);
  text::TextLayout* t = rt.text_of(el);
  s.rects.clear();
  text::text_selection_rects(t, (u32)from, (u32)to, &s.rects);
  V2 o = text_origin(el, b);
  f32 over = el->style->text.size * 0.25f;
  Rect u;
  for (const Rect& r : s.rects) u = unite(u, Rect{r.x0 - over, r.y0 - over, r.x1 + over, r.y1 + over});
  if (u.empty()) return {};
  return intersect(translate(u, o), clip);
}

// Damages what [p, q) covers (p before q, both of root's region).
void damage_range(Runtime& rt, State& s, Element* root, Point p, Point q) {
  Document* doc = &rt.doc;
  if (!p.text || !q.text || same(p, q)) return;
  if (p.text == q.text) {
    Rect r = line_ink(rt, s, p.text, min(boundary(p), boundary(q)), max(boundary(p), boundary(q)));
    if (!r.empty()) paint_damage(doc, r);
    return;
  }
  Rect u = line_ink(rt, s, p.text, boundary(p), p.text->text.len());
  u32 n = 0;
  Element* e = p.text;
  for (;;) {
    // The next element in tree order (omitted subtrees show no highlight).
    if (e->first && !omitted(e)) e = e->first;
    else {
      while (e && e != root && !e->next) e = e->parent;
      if (!e || e == root) break;
      e = e->next;
    }
    if (e == q.text) break;
    if (e->tag != Tag::Text || omitted(e)) continue;
    if (++n > kDamageWalk) break;
    ElementBox b = element_box(e, doc);
    Rect ink = rt.text_ink(e);
    Rect r = b.transformed ? b.border : translate(ink, V2{b.border.x0, b.border.y0});
    u = unite(u, intersect(r, intersect(b.clip, viewport(doc))));
  }
  if (e != q.text) {
    damage_box(doc, root);  // a long range, or q moved out of reach: the region's visible box
    return;
  }
  u = unite(u, line_ink(rt, s, q.text, 0, boundary(q)));
  if (!u.empty()) paint_damage(doc, u);
}

// Damages the difference of the highlight before (o) and now (s).
void damage_change(Runtime& rt, State& s, Element* oroot, Point of, Point ol) {
  bool was = oroot && !same(of, ol), is = shown(s);
  if (!was && !is) return;
  if (!was) return damage_range(rt, s, s.root, s.first, s.last);
  // Old endpoints that left the region (or its order) are found by its box.
  if (root_of(&rt.doc, of) != oroot || root_of(&rt.doc, ol) != oroot) {
    damage_box(&rt.doc, oroot);
    if (is) damage_range(rt, s, s.root, s.first, s.last);
    return;
  }
  if (!is || oroot != s.root) {
    damage_range(rt, s, oroot, of, ol);
    if (is) damage_range(rt, s, s.root, s.first, s.last);
    return;
  }
  Point nf = s.first, nl = s.last;
  if (cmp(ol, nf) <= 0 || cmp(nl, of) <= 0) {  // apart: both whole
    damage_range(rt, s, oroot, of, ol);
    damage_range(rt, s, s.root, nf, nl);
    return;
  }
  // Overlapping: only the ends moved.
  int a = cmp(of, nf), b = cmp(ol, nl);
  if (a) damage_range(rt, s, s.root, a < 0 ? of : nf, a < 0 ? nf : of);
  if (b) damage_range(rt, s, s.root, b < 0 ? ol : nl, b < 0 ? nl : ol);
}

// set() with the damage of the change. Returns whether the selection changed.
bool apply(Runtime& rt, Point anchor, Point focus) {
  Document* doc = &rt.doc;
  State* cur = existing(doc);
  if (!cur) {
    if (!anchor.text || !set(doc, anchor, focus)) return false;
    State& s = *existing(doc);
    damage_change(rt, s, nullptr, {}, {});
    return true;
  }
  State& s = *cur;
  Point oa = s.anchor, ofc = s.focus, of = s.first, ol = s.last;
  Element* oroot = s.root;
  set(doc, anchor, focus);
  if (same(oa, s.anchor) && same(ofc, s.focus) && oroot == s.root) return false;
  damage_change(rt, s, oroot, of, ol);
  return true;
}

// ---------------------------------------------------------------------------------------------
// Pointer

// The nearest scroll container around the anchor a user scrolls in an axis (null: none).
Element* scroller(const State& s, u32 axis) {
  for (Element* e = s.from.text ? s.from.text->parent : nullptr; e; e = e->parent) {
    if (!e->style || !is_scroll_container(e->style) || !user_scrollable(e->style, axis)) continue;
    V2 m = scroll_max(e);
    if ((axis ? m.y : m.x) > 0) return e;
  }
  return nullptr;
}

Rect visible(const Document* doc, const Element* e, bool padding) {
  ElementBox b = element_box(e, doc);
  return intersect(intersect(padding ? b.padding : b.border, b.clip), viewport(doc));
}

// How far past its scroller's view the pointer is in an axis (0: inside, or no scroller).
f32 overshoot(const Document* doc, const State& s, u32 axis, Element** sc) {
  *sc = scroller(s, axis);
  if (!*sc) return 0;
  Rect v = visible(doc, *sc, true);
  if (v.empty()) return 0;
  f32 p = axis ? s.pos.y : s.pos.x, lo = axis ? v.y0 : v.x0, hi = axis ? v.y1 : v.x1;
  return p < lo ? p - lo : p > hi ? p - hi : 0;
}

// Extends the drag to its pointer position, held inside the region (and the anchor's scroller in it).
bool extend(Runtime& rt, State& s) {
  Document* doc = &rt.doc;
  Rect view = visible(doc, s.drag, is_scroll_container(s.drag->style));
  for (u32 axis = 0; axis < 2; axis++) {
    Element* sc = scroller(s, axis);
    if (sc && sc != s.drag && within(sc, s.drag)) view = intersect(view, visible(doc, sc, true));
  }
  if (view.w() < 1 || view.h() < 1) return false;
  V2 p = {clamp(s.pos.x, view.x0 + 0.5f, view.x1 - 0.5f), clamp(s.pos.y, view.y0 + 0.5f, view.y1 - 0.5f)};
  HitResult h = hit_test(doc, p);
  Where why;
  Element* region;
  Point q;
  if (!locate(rt, h.el, p, &why, &region, &q) || region != s.drag) {
    // Over select-none content of the region (a gutter): its nearest text, the line's start.
    if (why != Where::Excluded || !h.el || h.el == s.drag || !within(h.el, s.drag)) return false;
    Element* leaf = nullptr;
    u32 budget = kSearchBudget;
    for (Element* scope = h.el->parent; !leaf && budget; scope = scope->parent) {
      leaf = nearest_leaf(doc, scope, s.drag, p, &budget);
      if (scope == s.drag) break;
    }
    if (!leaf) return false;
    q = caret_at(rt, leaf, p);
    region = s.drag;
  }
  if (s.unit == 0) return apply(rt, s.from, q);
  Point a, b;
  unit_range(doc, region, q, s.unit, &a, &b);
  if (cmp(q, s.from) < 0) return apply(rt, s.to, a);
  return apply(rt, s.from, cmp(b, s.to) > 0 ? b : s.to);
}

void arm_scroll(Runtime& rt, State& s) {
  Element* sc;
  bool past = overshoot(&rt.doc, s, 0, &sc) != 0 || overshoot(&rt.doc, s, 1, &sc) != 0;
  if (!past) s.scroll_at = 0;
  else if (!s.scroll_at) s.scroll_at = rt.now() + kScrollNs;
}

// The scrollers a drag's auto-scroll moved go on to their nearest snap stop (scroll_snap).
// False: a scroll handler destroyed the runtime.
bool settle(Runtime& rt, State& s) {
  EventState* es = rt.doc.event_state;
  if (!es || !es->snaps.len) return true;
  for (u32 axis = 0; axis < 2; axis++) {
    Element* sc = s.scrolled[axis];  // read each time: forget() drops a destroyed one
    if (!sc || (axis && sc == s.scrolled[0]) || !es->snaps.find(sc)) continue;
    FieldWatch alive(&rt.text_input, nullptr);
    scroll_to(sc, sc->scroll(), {.behavior = ScrollBehavior::Smooth, .snap = true});
    if (!alive.ti) return false;
  }
  return true;
}

bool clear(Runtime& rt) { return apply(rt, {}, {}); }

bool press(Runtime& rt, const platform::Event& e, const EventResult& r, u32 presses) {
  Document* doc = &rt.doc;
  EventState* es = doc->event_state;
  bool changed = false;
  State* s = existing(doc);
  if (r.pointer_role == Role::Takeover && s && s->drag) {
    end_drag(*s);  // the cancelled contact's drag ends here
    changed = true;
  }
  if ((r.pointer_role != Role::Primary && r.pointer_role != Role::Takeover) || e.button != MouseButton::Left || !es)
    return changed;
  // A newer press handled while this one was dispatched (a handler sent one) decided already.
  u32* seen = press_seen(doc);
  if (*seen > presses) return changed;
  *seen = es->press_ids;
  if (s && s->drag) {
    end_drag(*s);
    changed = true;
  }
  // Prevented presses and the scrollbars' keep the selection.
  if (r.prevented || es->drag || es->track_press || es->marker_press) return changed;
  HitResult h = hit_test(doc, e.pos, e.time);
  if (h.scrollbar) return changed;
  // Buttons act on presses: they keep the selection, like browsers.
  for (Element* p = h.el; p; p = p->parent)
    if (p->tag == Tag::Button) return changed;
  Where why;
  Element* region;
  Point q;
  bool found = locate(rt, h.el, e.pos, &why, &region, &q);
  if (why == Where::Excluded) return changed;
  // A handler that moved the press's capture elsewhere (a slider's thumb) owns the drag.
  bool armed = r.target && es->capture.target == r.target && pointer_press(doc) == r.target;
  if (!found || !armed) return clear(rt) || changed;
  u8 unit = (u8)min(max<u32>(e.clicks, 1) - 1, 2u);
  Point from = q, to = q;
  if (unit == 0 && (e.mods & platform::ModShift) && s && s->root == region && s->anchor.text) {
    from = to = s->anchor;
    changed |= apply(rt, s->anchor, q);
  } else if (unit == 0) {
    changed |= apply(rt, q, q);
  } else {
    unit_range(doc, region, q, unit, &from, &to);
    changed |= apply(rt, from, to);
  }
  s = existing(doc);
  if (!s || s->root != region) return changed;
  s->drag = region;
  s->capture = es->capture.target;
  s->from = from;
  s->to = to;
  s->unit = unit;
  s->pos = e.pos;
  s->scroll_at = 0;
  return true;
}

void copy_primary(Runtime& rt) {
  if (!kPrimarySelection || !rt.text_input.host.clipboard_write) return;
  String text = extract(&rt.doc);
  if (text.len()) rt.text_input.host.clipboard_write(text.str(), platform::Selection::Primary);
}

// ---------------------------------------------------------------------------------------------
// Keys

bool in_text_control(const Element* focus) {
  return focus && (focus->tag == Tag::Input || focus->tag == Tag::TextArea || editable_detail::editable_target(focus));
}

// Select All in the focused element's nearest opt-in region (not the window's whole text).
bool select_all(Runtime& rt) {
  Document* doc = &rt.doc;
  Element* focus = doc->focus;
  if (!rt.text_input.window_active || in_text_control(focus)) return false;
  // Without a focused element: the region last clicked or selected in.
  const State* cur = focus ? nullptr : peek(doc);
  Element* scope = focus ? focus : cur ? cur->root : nullptr;
  if (!scope) return false;
  while (scope && (!scope->style || scope->style->user_select == UserSelect::Auto)) scope = scope->parent;
  if (!scope || omitted(scope)) return false;
  Element* region = nullptr;
  if (where(doc, scope, &region) != Where::Region) return false;
  Element* first = edge_leaf(doc, scope, region, false);
  Element* last = first ? edge_leaf(doc, scope, region, true) : nullptr;
  if (!first || !last) {
    misuse(scope, "Select All");
    return false;
  }
  if (State* s = existing(doc)) end_drag(*s);
  apply(rt, {first, 0}, {last, last->text.len()});
  return true;
}

bool copy(Runtime& rt) {
  Document* doc = &rt.doc;
  if (in_text_control(doc->focus) || !rt.text_input.host.clipboard_write) return false;
  const State* s = peek(doc);
  if (!s || !shown(*s)) return false;
  String text = extract(doc);
  if (!text.len()) return false;
  rt.text_input.host.clipboard_write(text.str(), platform::Selection::Clipboard);
  return true;
}

bool key(Runtime& rt, const platform::Event& e) {
  if (e.mods != kShortcut) return false;
  if (e.key == Key::A) return select_all(rt);
  if (e.key == Key::C) return copy(rt);
  return false;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Runtime glue

bool select(Runtime& rt, Point anchor, Point focus) {
  if (State* s = existing(&rt.doc)) end_drag(*s);
  apply(rt, anchor, focus);
  const State* s = peek(&rt.doc);
  return s && s->root;
}

u32 press_count(const Document* doc) { return doc->event_state ? doc->event_state->press_ids : 0; }

bool input(Runtime& rt, const platform::Event& e, const EventResult& r, u32 presses) {
  Document* doc = &rt.doc;
  if (!doc->root) return false;
  State* s = existing(doc);
  switch (e.kind) {
    case EventKind::MouseDown: return press(rt, e, r, presses);
    case EventKind::MouseMove:
      if (!s || !s->drag) return false;
      if (r.pointer_role == Role::Pan) {
        end_drag(*s);  // a touch pans: the selection stays as it was
        return true;
      }
      if (r.pointer_role != Role::Primary) return false;
      // The press's capture was released or moved: the drag is over.
      if (!doc->event_state || doc->event_state->capture.target != s->capture) {
        if (settle(rt, *s)) end_drag(*s);
        return true;
      }
      s->pos = e.pos;
      extend(rt, *s);
      arm_scroll(rt, *s);
      return true;
    case EventKind::MouseUp:
    case EventKind::MouseCancel:
      if (r.pointer_role == Role::Secondary || !s || !s->drag) return false;
      if (e.kind == EventKind::MouseUp) {
        if (e.button != MouseButton::Left) return false;
        s->pos = e.pos;  // a release without a move before it lands where it is
        extend(rt, *s);
      }
      if (!settle(rt, *s)) return true;
      end_drag(*s);
      copy_primary(rt);
      return true;
    case EventKind::KeyDown:
      return !r.prevented && key(rt, e);
    case EventKind::FocusIn:
    case EventKind::FocusOut:
      // Inactive selections have their own colors.
      if (!s || !shown(*s)) return false;
      damage_range(rt, *s, s->root, s->first, s->last);
      return true;
    default: return false;
  }
}

void frame(Runtime& rt) {
  Document* doc = &rt.doc;
  State* s = existing(doc);
  if (!s || !doc->root) return;
  // Keyed moves reorder the endpoints: the highlight follows tree order.
  if (s->root && s->anchor.text != s->focus.text) {
    bool forward = before(s->anchor.text, s->focus.text);
    if ((forward ? s->anchor.text : s->focus.text) != s->first.text) {
      s->first = forward ? s->anchor : s->focus;
      s->last = forward ? s->focus : s->anchor;
      damage_box(doc, s->root);
    }
  }
  u64 now = rt.now();
  if (!s->drag || !s->scroll_at || now < s->scroll_at) return;
  // One step: further past the edge, faster.
  Element* sc[2];
  f32 d[2] = {overshoot(doc, *s, 0, &sc[0]), overshoot(doc, *s, 1, &sc[1])};
  f32 lh = max(16.0f, s->from.text->style->text.size * 1.25f);
  bool moved = false;
  for (u32 axis = 0; axis < 2; axis++) {
    if (!d[axis]) continue;
    f32 step = clamp(d[axis] * 0.5f, -2 * lh, 2 * lh);
    if (step > -1 && step < 1) step = d[axis] < 0 ? -1.0f : 1.0f;
    V2 by = axis ? V2{0, step} : V2{step, 0};
    // Both axes of one scroller move at once.
    if (axis == 0 && sc[1] == sc[0] && d[1]) {
      f32 sy = clamp(d[1] * 0.5f, -2 * lh, 2 * lh);
      if (sy > -1 && sy < 1) sy = d[1] < 0 ? -1.0f : 1.0f;
      by.y = sy;
      d[1] = 0;
    }
    // Scroll handlers may end the drag, release elements or destroy the runtime.
    FieldWatch alive(&rt.text_input, nullptr);
    bool step_moved = scroll_to(sc[axis], sc[axis]->scroll() + by);
    if (!alive.ti) return;
    if (!s->drag) return;
    if (step_moved) s->scrolled[axis] = sc[axis];
    moved |= step_moved;
  }
  if (!moved) {
    s->scroll_at = 0;  // at the end: the next move tries again
    return;
  }
  extend(rt, *s);
  s->scroll_at = now + kScrollNs;
}

bool pending(const Runtime& rt) {
  const State* s = peek(&rt.doc);
  return s && s->drag && s->scroll_at && s->scroll_at <= rt.now();
}

u64 wake_at(const Runtime& rt) {
  const State* s = peek(&rt.doc);
  return s && s->drag ? s->scroll_at : 0;
}

namespace {

// The selected bytes of leaf el; between(e): whether a leaf of the region other than the ends lies
// between them.
template<typename Between>
bool range_of(const Document* doc, const State* s, const Element* el, u32* from, u32* to, Between between) {
  if (!s || !shown(*s) || el->tag != Tag::Text) return false;
  Point f = s->first, l = s->last;
  Element* e = const_cast<Element*>(el);
  usize a, b;
  if (e == f.text) {
    a = boundary(f);
    b = e == l.text ? boundary(l) : e->text.len();
  } else if (e == l.text) {
    a = 0;
    b = boundary(l);
  } else {
    if (root_of(doc, {e, 0}) != s->root || !between(e)) return false;
    a = 0;
    b = e->text.len();
  }
  if (a >= b) return false;
  *from = (u32)a;
  *to = (u32)b;
  return true;
}

// x's index among its siblings: walks both ways to an end or to a sibling whose index is known.
i64 sibling_rank(const Element* x, const Rank* known, u32 n) {
  const Element *p = x, *q = x;
  for (i64 k = 1;; k++) {
#ifdef IW_TEST_SELECTION_ORDER_STEP
    IW_TEST_SELECTION_ORDER_STEP();
#endif
    p = p->prev;
    if (!p) return k - 1;
    for (u32 i = 0; i < n; i++)
      if (known[i].el == p) return known[i].rank + k;
    q = q->next;
    if (!q) return (i64)x->parent->child_count - k;
    for (u32 i = 0; i < n; i++)
      if (known[i].el == q) return known[i].rank - k;
  }
}

// x's index (x at depth d of the tree), from and into this pass's ranks.
i64 rank_of(Order& o, const Element* x, u32 d) {
  Rank known[Order::kNear + 2];
  u32 n = 0;
  for (const Rank& r : o.near) {
    if (r.el == x) return r.rank;
    if (r.el && r.el->parent == x->parent) known[n++] = r;
  }
  for (const Array<Rank>& ch : o.chain) {
    if (d >= ch.len || ch[d].rank < 0 || ch[d].el->parent != x->parent) continue;
    if (ch[d].el == x) return ch[d].rank;
    known[n++] = ch[d];
  }
  return sibling_rank(x, known, n);
}

// Tree order of leaf e against the selection's first (side 0) or last (side 1) leaf: negative,
// before it.
int order(Order& o, u32 side, const Element* e) {
  Array<Rank>& ch = o.chain[side];
  u32 d = 0;
  for (const Element* p = e->parent; p; p = p->parent) d++;
  const Element* x = e;
  for (; d >= ch.len; d--) x = x->parent;
  // Distinct leaves: at one depth their ancestors differ until they are siblings.
  for (; ch[d].el->parent != x->parent; d--) x = x->parent;
  if (ch[d].el == x) return 0;
  if (ch[d].rank < 0) ch[d].rank = rank_of(o, ch[d].el, d);
  i64 r = rank_of(o, x, d);
  o.near[o.next++ % Order::kNear] = {x, r};
  return r < ch[d].rank ? -1 : 1;
}

// range() for a paint pass: the order of the pass's leaves is decided once.
bool painted_range(Runtime& rt, State* s, const Element* el, u32* from, u32* to) {
  return range_of(&rt.doc, s, el, from, to, [&](const Element* e) {
    Order& o = s->order;
    u64 pass = rt.atlas.paint_frame;
    if (o.pass != pass || o.ends[0] != s->first.text || o.ends[1] != s->last.text) {
      o.pass = pass;
      o.ends[0] = s->first.text;
      o.ends[1] = s->last.text;
      for (Rank& r : o.near) r = {};
      o.next = 0;
      for (u32 side = 0; side < 2; side++) {
        Array<Rank>& ch = o.chain[side];
        u32 depth = 0;
        for (const Element* p = o.ends[side]; p; p = p->parent) depth++;
        ch.resize(depth);
        for (const Element* p = o.ends[side]; p; p = p->parent) ch[--depth] = {p, -1};
      }
    }
    return order(o, 0, e) > 0 && order(o, 1, e) < 0;
  });
}

}  // namespace

bool range(const Document* doc, const Element* el, u32* from, u32* to) {
  const State* s = peek(doc);
  return range_of(doc, s, el, from, to, [&](const Element* e) { return before(s->first.text, e) && before(e, s->last.text); });
}

bool paint(Runtime& rt, const ContentPaint& cp, text::TextSpan* span) {
#ifdef IW_TEST_STATIC_SELECTION_PAINT
  IW_TEST_STATIC_SELECTION_PAINT();
#endif
  State* s = existing(&rt.doc);
  u32 a, b;
  if (!s || !painted_range(rt, s, cp.el, &a, &b)) return false;
  const Style& st = *cp.el->style;
  bool active = rt.text_input.window_active;
  auto fade = [&](Color c) {
    if (cp.opacity < 1) c.a = (u8)((f32)c.a * cp.opacity + 0.5f);
    return c;
  };
  Color bg = st.text.selection_bg.a ? st.text.selection_bg : platform_selection_background(active);
  Color fg = st.text.selection_fg.a ? st.text.selection_fg : platform_selection_foreground(st.text.color, active);
  s->rects.clear();
  text::text_selection_rects(rt.text_of(cp.el), a, b, &s->rects);
  V2 o = {cp.content.x0 / cp.scale, cp.content.y0 / cp.scale};
  for (Rect& r : s->rects) r = translate(r, o);
  paint_selection(cp.dl, s->rects.slice(), cp.scale, fade(bg));
  *span = {a, b, fade(fg)};
  return true;
}

}  // namespace static_selection
}  // namespace iw::ui
