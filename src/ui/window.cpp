// The window around a UI: its state for components and a title bar's areas (ui/window.h).
#include "ui/window.h"
#include "ui/editable_target_internal.h"
#include "ui/static_selection_internal.h"
#include "ui/paint.h"
#include "ui/theme.h"

namespace iw::ui {

struct WindowState {
  static_selection::State* selection = nullptr;  // allocated on first static selection or drag
  platform::WindowFrame frame;
  u32 version = 0;                    // bumped by every frame change: what watchers last rendered
  Array<StateHandle<u32>> watchers;   // use_window_frame
  Array<StateHandle<bool>> visible_watchers;  // use_window_visible
  Array<StateHandle<bool>> below_md;
  bool visible = true;
  u64 hidden_ns = 0;  // time spent hidden before hidden_at (window_shown_time)
  u64 hidden_at = 0;  // when it last went hidden
  Array<Ref<Element*>> roots;         // use_window_areas
  bool roots_changed = false;
  bool reported = false;              // regions went out once
  u32 selection_press = 0;            // newest primary press handled by static selection (nested wins)
  Array<platform::HitRegion> regions; // the last ones window_regions_update returned
  Array<platform::HitRegion> next;    // collected
  Fn<void(WindowCommand, V2)> command;

  ~WindowState() { heap_delete(selection); }
};
static_assert(sizeof(WindowState) <= 232);

namespace window_detail {

constexpr Str kAreaNames[] = {"client", "caption", "minimize", "maximize", "close", "system-menu"};

WindowState* state(Document* doc) {
  if (!doc->window_state) doc->window_state = heap_new<WindowState>();
  return doc->window_state;
}

IW_INLINE bool native_input(const Element* el) {
  switch (el->tag) {
    case Tag::Button:
    case Tag::Input:
    case Tag::TextArea: return true;
    case Tag::A: return find_attr(el, "href") != nullptr;
    default: return false;
  }
}

// The element takes input: focusable, or a handler of the pointer (the wheel reaches a window
// whatever the area under it).
bool takes_input(const Element* el) {
  if (el->focusable || el->tab_index >= 0 || native_input(el)) return true;
  for (const Handler& h : el->handlers()) {
    switch (h.type) {
      case EventType::PointerDown:
      case EventType::PointerUp:
      case EventType::PointerMove:
      case EventType::PointerEnter:
      case EventType::PointerLeave:
      case EventType::Click:
      case EventType::DoubleClick:
      case EventType::ContextMenu: return true;
      default: break;
    }
  }
  return false;
}

// Regions of el's subtree, in tree order. area: the area the parent is in (an element declaring
// nothing is in its parent's).
void collect(Document* doc, Element* el, platform::HitArea area, Array<platform::HitRegion>& out) {
  const Style* s = el->style;
  if (!s || s->layout.display == Display::None || is_text_node(el)) return;
  const Attr* a = find_attr(el, "data-window-area");
  bool declares = a || (area == platform::HitArea::Caption && takes_input(el));
  if (declares) {
    area = a ? window_area_parse(a->value) : platform::HitArea::Client;
    if (s->layout.display != Display::Contents && s->visibility == Visibility::Visible &&
        s->pointer_events == PointerEvents::Auto) {
      ElementBox b = element_box(el, doc);
      Rect r = intersect(b.border, b.clip);
      if (!r.empty()) out.push({r, area});
    }
  }
  for (Element* c = el->first; c; c = c->next) collect(doc, c, area, out);
}

// Not displayed: el or an ancestor has display none (or no style yet).
bool hidden(const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (!p->style || p->style->layout.display == Display::None) return true;
  return false;
}

}  // namespace window_detail

using namespace window_detail;

namespace static_selection {

State* state(Document* doc) {
  WindowState* ws = window_detail::state(doc);
  if (!ws->selection) ws->selection = heap_new<State>();
  return ws->selection;
}
State* existing(Document* doc) { return doc->window_state ? doc->window_state->selection : nullptr; }
const State* peek(const Document* doc) { return doc->window_state ? doc->window_state->selection : nullptr; }
u32* press_seen(Document* doc) { return &window_detail::state(doc)->selection_press; }

bool omitted(const Element* e) {
  return !e->style || e->style->layout.display == Display::None ||
         e->style->user_select == UserSelect::None || e->tag == Tag::Input || e->tag == Tag::TextArea;
}

Element* root_of(const Document* doc, Point p) {
  if (!p.text || p.text->tag != Tag::Text || !p.text->style ||
      p.text->style->visibility != Visibility::Visible || editable_detail::editable_target(p.text)) return nullptr;
  Element* root = nullptr;
  for (Element* e = p.text; e; e = e->parent) {
    if (omitted(e)) break;
    if (e->style->user_select != UserSelect::Auto) root = e;
    if (e == doc->root) return root;
  }
  return nullptr;
}

// Retained elements may receive shorter or different UTF-8 between selection and copy.
usize boundary(Point p) {
  Str s = p.text->text;
  usize i = min(p.offset, s.len());
  while (i && i < s.len() && ((u8)s[i] & 0xc0) == 0x80) --i;
  return i;
}

static void reset_range(Document* doc, State& s) {
  s.anchor = s.focus = s.first = s.last = {};
  s.root = nullptr;
  doc->has_static_selection = false;
}

static void stop_drag(State& s) {
  s.drag = s.capture = nullptr;
  s.from = s.to = {};
  s.scroll_at = 0;
  s.scrolled[0] = s.scrolled[1] = nullptr;
}

// Ends the range and the drag, with the damage of the highlight they showed: the region's last
// painted area.
static void drop(Document* doc, State& s) {
  bool shown = s.anchor.text != s.focus.text || s.anchor.offset != s.focus.offset;
  if (shown && doc->paint_state && s.root) {
    Rect r = s.root->painted;
    paint_damage(doc, r.empty() ? Rect{0, 0, doc->viewport.x, doc->viewport.y} : r);
  }
  reset_range(doc, s);
  stop_drag(s);
}

bool set(Document* doc, Point anchor, Point focus) {
  Element* root = root_of(doc, anchor);
  if (!root || root != root_of(doc, focus) ||
      boundary(anchor) != anchor.offset || boundary(focus) != focus.offset) {
    if (State* sp = existing(doc)) reset_range(doc, *sp);
    else doc->has_static_selection = false;
    return false;
  }
  State& s = *state(doc);
  s.anchor = anchor;
  s.focus = focus;
  s.root = root;
  bool forward = anchor.text == focus.text ? anchor.offset <= focus.offset : before(anchor.text, focus.text);
  s.first = forward ? anchor : focus;
  s.last = forward ? focus : anchor;
  doc->has_static_selection = s.first.text != s.last.text || s.first.offset != s.last.offset;
  return true;
}

void forget(Document* doc, const Element* destroyed) {
  State* sp = existing(doc);
  if (!sp) return;
  State& s = *sp;
  s.order.pass = 0;
  if (s.scrolled[0] == destroyed) s.scrolled[0] = nullptr;
  if (s.scrolled[1] == destroyed) s.scrolled[1] = nullptr;
  if (s.drag == destroyed || s.capture == destroyed || s.from.text == destroyed || s.to.text == destroyed)
    stop_drag(s);
  if (s.anchor.text != destroyed && s.focus.text != destroyed && s.root != destroyed) return;
  drop(doc, s);  // the highlight of what remains goes with it
}

void forget_subtree(Document* doc, const Element* sub) {
  State* sp = existing(doc);
  if (!sp) return;
  State& s = *sp;
  if (!s.root && !s.drag) return;
  auto in = [sub](const Element* e) {
    for (; e; e = e->parent)
      if (e == sub) return true;
    return false;
  };
  if (in(s.anchor.text) || in(s.focus.text) || in(s.root) || in(s.drag) || in(s.capture) || in(s.from.text) ||
      in(s.to.text))
    drop(doc, s);
}

bool block_boundary(const Element* e) {
  if (!e->style) return false;
  Position position = e->style->layout.position;
  if (position == Position::Absolute || position == Position::Fixed) return false;
  Display d = e->style->layout.display;
  return d == Display::Block || d == Display::Flex || d == Display::Grid;
}

// Distinct text leaves in one tree. Find the two branches under their common ancestor,
// then advance together. Nearby siblings need not scan from the beginning of a long list.
bool before(const Element* a, const Element* b) {
  int delta = 0;
  for (auto* p = a; p; p = p->parent) ++delta;
  for (auto* p = b; p; p = p->parent) --delta;
  while (delta > 0) { a = a->parent; --delta; }
  while (delta < 0) { b = b->parent; ++delta; }
  while (a->parent != b->parent) { a = a->parent; b = b->parent; }
  for (auto *x = a, *y = b;;) {
#ifdef IW_TEST_SELECTION_ORDER_STEP
    IW_TEST_SELECTION_ORDER_STEP();
#endif
    x = x->next;
    y = y->next;
    if (x == b || !y) return true;
    if (y == a || !x) return false;
  }
}

String extract(const Document* doc) {
  String out;
  const State* s = peek(doc);
  if (!s || !s->anchor.text) return out;
  Point a = s->anchor, b = s->focus;
  Element* root = root_of(doc, a);
  if (!root || root != root_of(doc, b)) return out;
  if (a.text == b.text) {
    usize x = boundary(a), y = boundary(b);
    if (x != y) out.append(sub(a.text->text, min(x, y), max(x, y) - min(x, y)));
    return out;
  }

  // Use current tree order, not the order at set(): keyed siblings may have moved.
  // A block transition separates text even when the intervening block is select-none.
  // Nested block edges at one text boundary contribute only one newline.
  if (!before(a.text, b.text)) { Point tmp = a; a = b; b = tmp; }
  using editable_detail::Setting;
  // The range can start inside a read-only island in an editor. Seed its enclosing
  // overrides outermost first; ordinary wrappers need no stack entry.
  Array<Setting> overrides;
  for (Element* p = a.text->parent; p; p = p->parent) {
    Setting s = editable_detail::setting(p);
    if (s != Setting::Inherit) overrides.push(s);
  }
  for (u32 i = 0; i < overrides.len / 2; ++i) swap(overrides[i], overrides[overrides.len - 1 - i]);
  auto editing = [&] { return !overrides.empty() && overrides.last() == Setting::Editable; };
  bool separator = false;
  for (Element* e = a.text;;) {
    Setting setting = editable_detail::setting(e);
    bool outside = editing();
    if (setting != Setting::Inherit) overrides.push(setting);
    bool editable = editing();
    if (e != a.text && (!outside || !editable)) separator |= block_boundary(e);
    if (!omitted(e)) {
      if (!editable && e->tag == Tag::Text && e->style->visibility == Visibility::Visible) {
        if (separator) out.append('\n');
        usize start = e == a.text ? boundary(a) : 0;
        usize end = e == b.text ? boundary(b) : e->text.len();
        if (end > start) out.append(sub(e->text, start, end - start));
        if (e == b.text) return out;
        separator = false;
      }
      if (e->first) { e = e->first; continue; }
    }
    for (;;) {
      if (e == root) return {};
      if (setting != Setting::Inherit) overrides.pop();
      outside = editing();
      if (!editable || !outside) separator |= block_boundary(e);
      editable = outside;
      if (e->next) { e = e->next; break; }
      e = e->parent;
      setting = editable_detail::setting(e);
    }
  }
}

}  // namespace static_selection

Node* Node::window_area(platform::HitArea a) { return element_only("window_area")->data("window-area", window_area_name(a)); }

Str window_area_name(platform::HitArea a) { return (u32)a < IW_COUNT(kAreaNames) ? kAreaNames[(u32)a] : kAreaNames[0]; }

platform::HitArea window_area_parse(Str s) {
  for (u32 i = 0; i < IW_COUNT(kAreaNames); i++)
    if (s == kAreaNames[i]) return (platform::HitArea)i;
  return platform::HitArea::Client;
}

const platform::WindowFrame& use_window_frame(Site site) {
  HookScope scope(site);
  Document* doc = document();
  WindowState* ws = state(doc);
  StateHandle<u32> seen = use_state(ws->version);
  use_effect([doc, seen] {
    WindowState* w = state(doc);
    w->watchers.push(seen);
    if (seen.get() != w->version) seen.set(w->version);  // changed between the render and now
    return [doc, seen] {
      WindowState* x = doc->window_state;
      if (!x) return;
      for (u32 i = 0; i < x->watchers.len; i++) {
        if (x->watchers[i].index != seen.index || x->watchers[i].gen != seen.gen) continue;
        x->watchers.remove_swap(i);
        break;
      }
    };
  });
  return ws->frame;
}

namespace detail {
static constexpr f32 kMdWidth = kMdBreakpointRem * kRemPx;

bool use_below_md() {
  Document* doc = document();
  auto seen = use_state(doc->viewport.x < kMdWidth);
  use_layout_effect([doc, seen] {
    window_detail::state(doc)->below_md.push(seen);
    seen.set(doc->viewport.x < kMdWidth);
    return [doc, seen] {
      WindowState* x = doc->window_state;
      if (!x) return;
      auto& watchers = x->below_md;
      for (u32 i = 0; i < watchers.len; ++i)
        if (watchers[i].index == seen.index && watchers[i].gen == seen.gen) {
          watchers.remove_swap(i);
          break;
        }
    };
  }, seen);
  return seen.get();
}

void viewport_width_changed(Document* doc, f32 before, f32 after) {
  bool narrow = after < kMdWidth;
  if ((before < kMdWidth) != narrow && doc->window_state)
    for (auto h : doc->window_state->below_md) h.set(narrow);
}
}  // namespace detail

bool use_window_visible(Site site) {
  HookScope scope(site);
  Document* doc = document();
  WindowState* ws = state(doc);
  StateHandle<bool> seen = use_state(ws->visible);
  use_effect([doc, seen] {
    WindowState* w = state(doc);
    w->visible_watchers.push(seen);
    seen.set(w->visible);  // changed between the render and now
    return [doc, seen] {
      WindowState* x = doc->window_state;
      if (!x) return;
      for (u32 i = 0; i < x->visible_watchers.len; i++) {
        if (x->visible_watchers[i].index != seen.index || x->visible_watchers[i].gen != seen.gen) continue;
        x->visible_watchers.remove_swap(i);
        break;
      }
    };
  });
  return ws->visible;
}

Ref<Element*> use_window_areas(Site site) {
  HookScope scope(site);
  Document* doc = document();
  Ref<Element*> r = use_ref<Element*>(nullptr);
  use_effect([doc, r] {
    WindowState* w = state(doc);
    w->roots.push(r);
    w->roots_changed = true;
    return [doc, r] {
      WindowState* x = doc->window_state;
      if (!x) return;
      for (u32 i = 0; i < x->roots.len; i++) {
        if (x->roots[i].index != r.index || x->roots[i].gen != r.gen) continue;
        x->roots.remove(i);  // keeps the order of the others
        x->roots_changed = true;
        break;
      }
    };
  });
  return r;
}

void window_command(Document* doc, WindowCommand c, V2 at) {
  WindowState* ws = doc->window_state;
  if (ws && ws->command) ws->command(c, at);
}

void window_set_command_handler(Document* doc, Fn<void(WindowCommand, V2)> fn) { state(doc)->command = fn; }

void window_set_frame(Document* doc, const platform::WindowFrame& f) {
  WindowState* ws = state(doc);
  if (ws->frame == f) return;
  ws->frame = f;
  ws->version++;
  for (const StateHandle<u32>& h : ws->watchers) h.set(ws->version);  // their components render again
}

namespace detail {
u32 g_window_clock_misuses = 0;
}

// now went back before the window last hid: the caller mixed clocks (milliseconds, a test's own
// counter) with Runtime::now(). The hidden time then stops adding up; say so once.
static void check_clock(const WindowState* ws, u64 now, const char* fn) {
  if (now >= ws->hidden_at) return;
  if (detail::g_window_clock_misuses++ == 0 && IW_DEBUG)
    log_info("ui: %s: now (%llu) is before the window last hid (%llu): pass the same clock to "
             "window_set_visible and window_shown_time (Runtime::now(), time_ns) (later ones are not logged)",
             fn, (unsigned long long)now, (unsigned long long)ws->hidden_at);
}

void window_set_visible(Document* doc, bool visible, u64 now) {
  WindowState* ws = doc->window_state;
  if (!ws) {
    if (visible) return;  // the default: nothing to tell
    ws = state(doc);
  }
  if (ws->visible == visible) return;
  check_clock(ws, now, "window_set_visible");
  ws->visible = visible;
  if (!visible) ws->hidden_at = now;
  else if (now > ws->hidden_at) ws->hidden_ns += now - ws->hidden_at;
  for (const StateHandle<bool>& h : ws->visible_watchers) h.set(visible);
}

u64 window_shown_time(const Document* doc, u64 now) {
  const WindowState* ws = doc->window_state;
  if (!ws) return now;
  check_clock(ws, now, "window_shown_time");
  u64 hidden = ws->hidden_ns + (!ws->visible && now > ws->hidden_at ? now - ws->hidden_at : 0);
  return now > hidden ? now - hidden : 0;
}

bool window_visibility_watched(const Document* doc) {
  return doc->window_state && doc->window_state->visible_watchers.len;
}

const platform::WindowFrame& window_frame(const Document* doc) {
  static const platform::WindowFrame none;
  return doc->window_state ? doc->window_state->frame : none;
}

bool window_regions_update(Document* doc, bool painted) {
  WindowState* ws = doc->window_state;
  if (!ws || !(painted || ws->roots_changed)) return false;
  ws->roots_changed = false;
  ws->next.clear();
  for (const Ref<Element*>& r : ws->roots) {
    Element* root = r.get();
    if (root && !hidden(root)) collect(doc, root, platform::HitArea::Client, ws->next);
  }
  bool same = ws->next.len == ws->regions.len;
  for (u32 i = 0; same && i < ws->next.len; i++) same = ws->next[i] == ws->regions[i];
  if (same && (ws->reported || !ws->next.len)) return false;
  swap(ws->regions, ws->next);
  ws->reported = true;
  return true;
}

Slice<const platform::HitRegion> window_regions(const Document* doc) {
  const WindowState* ws = doc->window_state;
  if (!ws) return {};
  return {ws->regions.data, ws->regions.len};
}

void window_shutdown(Document* doc) {
  heap_delete(doc->window_state);
  doc->window_state = nullptr;
  doc->has_static_selection = false;
}

}  // namespace iw::ui
