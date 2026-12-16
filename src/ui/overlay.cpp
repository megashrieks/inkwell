// Overlays (ui/overlay.h): layers of the top layer, dismissal, focus scopes, anchored positioning.
#include "ui/overlay.h"
#include "ui/typeahead_internal.h"
#include "ui/classes.h"  // var_id, var_name, var_bloom_bit

#include <stdio.h>

namespace iw::ui {

namespace overlay {

// A dismissable layer (use_dismissable_layer), in its component's hooks.
struct Layer {
  Ref<Layer> self;
  Document* doc = nullptr;
  Ref<Element*> el;
  Layer* parent = nullptr;  // the layer it was opened from (kLayerContext)
  LayerOptions o;           // the latest render's
  u32 dismissed = 0;        // OverlayState::interaction of its last on_dismiss (once per interaction)
};

}  // namespace overlay

namespace overlay_detail {

using namespace overlay;

// A focus scope (use_focus_scope), in its component's hooks.
struct FocusScope {
  Document* doc = nullptr;
  Ref<Element*> container;
  FocusScopeOptions o;
  Element* return_to = nullptr;    // had the focus when it activated (overlays_destroyed forgets it)
  Element* last_inside = nullptr;  // the last element focused inside it (likewise)
};

// What AnchoredContent renders from a placement: it renders again only when this changes.
struct AnchoredShown {
  Side side = SideBottom;
  AnchoredAlign align = AnchoredAlign::Center;
  bool arrow_hidden = true;
  bool detached = false;
  u8 published = 0;  // AnchoredVar bits: the variables the content reads (the values of the others stay 0)
  bool origin_x_pct = false, origin_y_pct = false;
  f32 origin_x = 0, origin_y = 0;
  f32 available_width = 0, available_height = 0;
  f32 anchor_width = 0, anchor_height = 0;
  bool operator==(const AnchoredShown&) const = default;
};

// What a placement depends on, compared bytewise (f32 only: no padding).
struct AnchoredInputs {
  f32 anchor[4], clip[4], boundary[4], base[2], floating[2], arrow[2], arrow_client[2], dpr, rtl;
};

// Anchored content (AnchoredContent), in its component's hooks.
struct Anchored {
  Document* doc = nullptr;
  Ref<Element*> wrapper, arrow;
  StateHandle<AnchoredShown> shown;
  AnchoredProps o;  // the latest render's, without the name (the variable ids stand for it)
  u16 vars[AnchoredVarCount][2] = {};  // ids: the default --ui-anchored-* name, the component's name
  u64 var_bits[AnchoredVarCount] = {}; // their bits in the read bloom filters (var_bloom_bit)
  char name[48] = {};                // the name the ids come from
  bool named = false;
  bool names_ready = false;
  bool dirty = true;   // rendered again (options) or the arrow changed: place even with equal inputs
  bool placed = false;
  bool nested = false; // the anchor is inside other anchored content (it moves when that does)
  u8 reads = 0;        // AnchoredVar bits the content read at the last placement
  V2 viewport;         // the document's viewport and scale at the last placement
  f32 scale = 0;
  AnchoredInputs last = {};
};

}  // namespace overlay_detail

struct OverlayState {
  Document* doc = nullptr;
  Array<overlay::Layer*> layers;   // open dismissable layers, bottom to top
  Array<Ref<Element*>> branches;   // use_dismissable_branch elements
  Array<overlay_detail::FocusScope*> scopes;  // active focus scopes, oldest first (the last one traps)
  Array<overlay_detail::Anchored*> anchored_overlays;     // mounted anchored content
  // The element of the topmost open modal layer that Document::modal was computed from (null:
  // none): overlays_frame computes it again when it differs (the element was replaced, or mounted
  // after the layer opened); overlays_destroyed forgets it.
  Element* modal_from = nullptr;
  // Focus moves the scopes asked for, done in overlays_frame (after the render pass).
  enum PendingKind : u8 { PendingAuto, PendingReturn, PendingRefocus };
  struct Pending {
    PendingKind kind;
    overlay_detail::FocusScope* scope;  // auto, refocus
    Element* target;          // return (overlays_destroyed forgets it)
    Ref<Element*> container;  // return: it returns when the focus is inside it, or nowhere
  };
  struct ActivePending {
    ActivePending* prev = nullptr;
    Pending* items = nullptr;
    u32 len = 0;
  };
  Array<Pending> pending;
  ActivePending* active_pending = nullptr;
  u32 delivering = 0;
  bool destroyed = false;
  u32 listeners[4] = {};
  u32 interaction = 1;  // counts presses and key presses: a layer is dismissed once per interaction
  u64 placements = 0;   // compute_placement runs (overlay_stats)
  bool moved = false;   // an overlays_frame placement changed an Element::offset
  // menu_key's typeahead.
  Element* typed_root = nullptr;
  u64 typed_at = 0;
  u32 typed_len = 0;
  char typed[32] = {};
};

namespace overlay_detail {

using namespace overlay;
using platform::Key;

constexpr u64 kTypeaheadNs = 1000000000;  // the reference: the search resets after a second

bool contains(const Element* ancestor, const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (p == ancestor) return true;
  return false;
}

IW_INLINE bool same_ref(Ref<Element*> a, Ref<Element*> b) { return a.index == b.index && a.gen == b.gen; }

template<typename T> bool remove_value(Array<T>& a, T v) {
  for (u32 i = 0; i < a.len; i++) {
    if (!(a[i] == v)) continue;
    a.remove(i);  // keeps the order
    return true;
  }
  return false;
}

void pointer_down_capture(Document* doc, Event& e);
void key_down_capture(Document* doc, Event& e);
void key_down_bubble(Document* doc, Event& e);
void focus_in_capture(Document* doc, Event& e);

OverlayState& state(Document* doc) {
  if (OverlayState* os = doc->overlay_state) return *os;
  OverlayState* os = heap_new<OverlayState>();
  os->doc = doc;
  doc->overlay_state = os;
  os->listeners[0] = add_document_listener(doc, EventType::PointerDown, [doc](Event& e) { pointer_down_capture(doc, e); }, true);
  os->listeners[1] = add_document_listener(doc, EventType::KeyDown, [doc](Event& e) { key_down_capture(doc, e); }, true);
  os->listeners[2] = add_document_listener(doc, EventType::KeyDown, [doc](Event& e) { key_down_bubble(doc, e); }, false);
  os->listeners[3] = add_document_listener(doc, EventType::FocusIn, [doc](Event& e) { focus_in_capture(doc, e); }, true);
  return *os;
}

// ---------------------------------------------------------------------------------------------
// Layers

bool descends(const Layer* c, const Layer* l) {
  for (const Layer* p = c->parent; p; p = p->parent)
    if (p == l) return true;
  return false;
}

// The element of the top layer holding el (a Portal's layer), else el itself.
Element* layer_boundary(Element* el) {
  for (Element* p = el; p; p = p->parent)
    if (find_attr(p, "data-overlay-layer")) return p;
  return el;
}

// The inert boundary follows the element of the topmost open modal layer that has one. Computed
// again only when that element changes: a layer opening or closing, its element replaced (a keyed
// remount) or mounted after the layer opened (overlays_frame checks every pass: O(layers)). While
// the open modal layers have no element (between a remount's removal and its insertion), the
// boundary stays, as long as it lives (overlays_destroyed).
void update_modal(OverlayState& os) {
  Element* from = nullptr;
  bool any = false;
  for (u32 i = os.layers.len; i-- > 0 && !from;)
    if (os.layers[i]->o.modal) {
      any = true;
      from = os.layers[i]->el.get();
    }
  if (!any) {
    os.modal_from = nullptr;
    os.doc->modal = nullptr;
    return;
  }
  if (!from || from == os.modal_from) return;
  os.modal_from = from;
  os.doc->modal = layer_boundary(from);
  events_press_blocked(os.doc);
}

void layer_register(Layer* l) {
  OverlayState& os = state(l->doc);
  // Above its parent: below the first layer opened from it (effects run children first, so a
  // parent mounting with its child registers after it), else on top.
  u32 at = os.layers.len;
  for (u32 i = 0; i < os.layers.len; i++)
    if (descends(os.layers[i], l)) {
      at = i;
      break;
    }
  os.layers.insert(at, l);
  l->dismissed = 0;  // opened again: dismissable in the current interaction too
  update_modal(os);
}

void layer_unregister(Layer* l) {
  OverlayState* os = l->doc->overlay_state;
  if (!os || !remove_value(os->layers, l)) return;
  update_modal(*os);
}

void dismiss(OverlayState& os, Layer* l) {
  if (l->dismissed == os.interaction) return;
  l->dismissed = os.interaction;
  if (auto callback = l->o.on_dismiss) callback();
}

// The topmost of the first n layers whose element holds t.
Layer* layer_holding(Layer* const* layers, u32 n, const Element* t) {
  if (!t) return nullptr;
  for (u32 i = n; i-- > 0;)
    if (Element* el = layers[i]->el.get(); el && contains(el, t))
      return layers[i];
  return nullptr;
}

// The layer t belongs to: the one it was rendered in (the nearest layer_scope above it in the
// component tree, through portals, like React's context), else the topmost of the first n layers
// whose element holds it. The component tree decides whatever order layers registered in (layout
// effects run children first: a child's content may take the focus before its layer registers)
// and for closed layers still mounted (an exit animation).
Layer* layer_of(Layer* const* layers, u32 n, const Element* t) {
  if (!t) return nullptr;
  if (Layer* const* l = context_at(t, kLayerContext); l && *l) return *l;
  return layer_holding(layers, n, t);
}

// t is inside l: in its element, or in a layer opened from it (held: the layer t belongs to).
bool inside(const Layer* l, const Layer* held, const Element* t) {
  if (!t) return false;
  if (Element* el = l->el.get(); el && contains(el, t)) return true;
  return held && (held == l || descends(held, l));
}

bool in_branch(OverlayState& os, const Element* t) {
  if (!t) return false;
  for (Ref<Element*> b : os.branches)
    if (Element* el = b.get(); el && contains(el, t)) return true;
  return false;
}

// Whether t is where a focus scope's layer reaches: in its container, or in a layer opened from the
// layer the container belongs to (held: the layer t belongs to).
bool scope_reaches(Layer* const* layers, u32 n, Layer* held, Element* c, const Element* t) {
  if (contains(c, t)) return true;
  Layer* own = layer_of(layers, n, c);
  return own && held && (held == own || descends(held, own));
}

// Freeze membership before the first callback. It may remove the target, close a layer or
// mount another layer in the same storage. A dead target cancels the rest of the interaction.
void notify_outside(Document* doc, Event base, Layer* const* layers, u32 n, u32 floor, Layer* held) {
  if (n == floor) return;
  ArenaScope scope(scratch());
  EventRoute original(doc, &base);
  const bool had_target = base.target != nullptr;
  auto* outside = arena_array<Ref<Layer>>(scratch(), n - floor);
  u32 count = 0;
  for (u32 i = n; i-- > floor;)
    if (!inside(layers[i], held, base.target)) outside[count++] = layers[i]->self;
  for (u32 i = 0; i < count; ++i) {
    auto ref = outside[i];
    Layer* l = ref.ptr();
    if (!l || !l->o.open) continue;
    Event ev = base;
    EventRoute route(doc, &ev);
    auto first = ev.type == EventType::PointerDown ? l->o.on_pointer_down_outside : l->o.on_focus_outside;
    if (first) first(ev);
    if (!route.doc || (had_target && !base.target)) return;
    if (!(l = ref.ptr()) || !l->o.open) continue;
    if (auto interact = l->o.on_interact_outside) interact(ev);
    if (!route.doc || (had_target && !base.target)) return;
    if (!ev.prevented && (l = ref.ptr()) && l->o.open) dismiss(*doc->overlay_state, l);
    if (!route.doc || (had_target && !base.target)) return;
  }
}

void pointer_down_capture(Document* doc, Event& e) {
  OverlayState& os = *doc->overlay_state;
  os.interaction++;
  Element* t = e.target;
  Event base = e;  // what each layer's callbacks get (each may prevent its own dismissal)
  u32 n = os.layers.len;
  bool branch = in_branch(os, t);
  Layer* const* layers = os.layers.data;
  Layer* held = layer_of(layers, n, t);
  // A press on nothing (inert content hits nothing) keeps the focus in the modal layer, and so does
  // a press outside a trapping scope (a dialog's backdrop).
  bool keep_focus = !t && doc->modal;
  if (!branch && os.scopes.len) {
    FocusScope* s = os.scopes.last();
    Element* c = s->container.get();
    if (s->o.trapped && c && (!t || !scope_reaches(layers, n, held, c, t))) keep_focus = true;
  }
  if (keep_focus) e.prevent_default();
  if (!n || branch) return;
  // Layers below the topmost modal one are inert: no press reaches them.
  u32 floor = 0;
  for (u32 i = n; i-- > 0;)
    if (layers[i]->o.modal) {
      floor = i;
      break;
    }
  notify_outside(doc, base, layers, n, floor, held);
}

void key_down_capture(Document* doc, Event& e) {
  OverlayState& os = *doc->overlay_state;
  os.interaction++;
  if (e.key != Key::Escape || !os.layers.len) return;
  Layer* top = os.layers.last();
  Event ev = e;
  auto ref = top->self;
  EventRoute route(doc, &ev);
  if (auto callback = top->o.on_escape_key_down) callback(ev);
  if (ev.prevented || !route.doc || !(top = ref.ptr()) || !top->o.open) return;
  e.prevent_default();
  dismiss(os, top);
}

// ---------------------------------------------------------------------------------------------
// Focus scopes

bool native_focusable(const Element* el) {
  switch (el->tag) {
    case Tag::Button:
    case Tag::Input:
    case Tag::TextArea: return true;
    case Tag::A: return find_attr(el, "href") != nullptr;
    default: return false;
  }
}

// In the tab order by its own properties (the walks skip what is not rendered).
bool tabbable_self(const Element* el) {
  if (el->tab_index < -1 || (el->tab_index == -1 && !native_focusable(el))) return false;
  const Style* s = el->style;
  return s && s->visibility == Visibility::Visible && !(el->state & StateDisabled);
}

// The first tabbable of root's subtree (root excluded) that f accepts, in tree order.
template<typename F> Element* first_tabbable(Element* root, F&& f) {
  for (Element* el = root; el;) {
    bool skip = !el->style || el->style->layout.display == Display::None;
    if (!skip && el != root && tabbable_self(el) && f(el)) return el;
    if (!skip && el->first) {
      el = el->first;
      continue;
    }
    while (el && el != root && !el->next) el = el->parent;
    if (!el || el == root) break;
    el = el->next;
  }
  return nullptr;
}

void cancel_pending(OverlayState& os, const FocusScope* s) {
  for (u32 i = 0; i < os.pending.len;) {
    if (os.pending[i].scope == s) os.pending.remove(i);
    else i++;
  }
  for (auto* ap = os.active_pending; ap; ap = ap->prev)
    for (u32 i = 0; i < ap->len; i++)
      if (ap->items[i].scope == s) ap->items[i].scope = nullptr;
}

void queue(OverlayState& os, OverlayState::PendingKind kind, FocusScope* s, Element* target = nullptr,
           Ref<Element*> container = {}) {
  for (const OverlayState::Pending& p : os.pending)
    if (p.kind == kind && kind != OverlayState::PendingReturn && p.scope == s) return;
  os.pending.push({kind, s, target, container});
}

void scope_activate(FocusScope* s) {
  OverlayState& os = state(s->doc);
  Element* c = s->container.get();
  Element* f = s->doc->focus;
  s->return_to = f && !(c && contains(c, f)) ? f : nullptr;
  s->last_inside = nullptr;
  os.scopes.push(s);
  queue(os, OverlayState::PendingAuto, s);
}

void scope_deactivate(FocusScope* s) {
  OverlayState* os = s->doc->overlay_state;
  if (!os || !remove_value(os->scopes, s)) return;
  cancel_pending(*os, s);
  Event ev;
  ev.type = EventType::Focus;
  ev.target = s->container.get();
  auto container = s->container, return_focus = s->o.return_focus;
  Element* fallback = s->return_to;
  s->return_to = s->last_inside = nullptr;
  EventRoute route(os->doc, &ev, {&fallback, 1});
  if (auto callback = s->o.on_unmount_auto_focus) callback(ev);
  if (route.doc && !ev.prevented) {
    Element* to = return_focus.get();
    queue(*os, OverlayState::PendingReturn, nullptr, to ? to : fallback, container);
  }
}

// The tabbable that Tab reaches after `from` in tree order (wrapping around), skipping skip's
// subtree and what is inert or not rendered; null when none. Positive tab_index values are not
// ordered first (it serves the guards of portalled content).
Element* tab_after(Document* doc, Element* from, const Element* skip) {
  Element* root = doc->root;
  if (!root || !from) return nullptr;
  bool wrapped = false;
  for (Element* el = from;;) {
    bool rendered = el->style && el->style->layout.display != Display::None;
    if (el->first && el != skip && rendered) {
      el = el->first;
    } else {
      while (el != root && !el->next) el = el->parent;
      if (el == root) {
        if (wrapped) return nullptr;
        wrapped = true;
        continue;  // on from the root's first child
      }
      el = el->next;
    }
    if (el == from) return nullptr;
    rendered = el->style && el->style->layout.display != Display::None;
    if (rendered && el != skip && tabbable_self(el) && !is_inert(doc, el)) return el;
  }
}

void key_down_bubble(Document* doc, Event& e) {
  OverlayState& os = *doc->overlay_state;
  if (e.key != Key::Tab || e.prevented || (e.mods & (platform::ModCtrl | platform::ModAlt | platform::ModSuper)) ||
      !os.scopes.len)
    return;
  FocusScope* s = os.scopes.last();
  Element* c = s->container.get();
  Element* f = doc->focus;
  if (!c || !f) return;
  bool back = (e.mods & platform::ModShift) != 0;
  // Portalled content that neither loops nor traps tabs as if it came right after its anchor.
  Element* anchor = !s->o.loop && !s->o.trapped ? s->o.anchor.get() : nullptr;
  Element* first = nullptr;
  Element* last = nullptr;
  if (anchor && f == anchor && !back) {
    tabbable_edges(c, &first, &last);
    Element* to = first ? first : is_focusable(c) ? c : nullptr;
    if (!to) return;
    e.prevent_default();
    focus_into_view(doc, to);
    return;
  }
  if (!contains(c, f) || (!s->o.loop && !s->o.trapped && !anchor)) return;
  bool seen_f = false, has_before = false, has_after = false;
  for (Element* el = c; el;) {
    bool skip = !el->style || el->style->layout.display == Display::None || (el->state & StateInert);
    if (el == f) seen_f = true;
    if (!skip && el != c && tabbable_self(el)) {
      if (!first) first = el;
      last = el;
      if (el != f) {
        if (seen_f) has_after = true;
        else has_before = true;
      }
    }
    if (!skip && el->first) {
      el = el->first;
      continue;
    }
    while (el && el != c && !el->next) el = el->parent;
    if (!el || el == c) break;
    el = el->next;
  }
  // The edges: Tab with no tabbable after focus inside the scope, or Shift+Tab with none before it
  // (including focus on the container or any non-tabbable descendant). Inside, the next tabbable
  // in the document's order is inside too.
  bool at_end = !back && (!seen_f || !has_after);
  bool at_start = back && (!seen_f || !has_before);
  if (!at_end && !at_start) return;
  e.prevent_default();
  Element* to = nullptr;
  if (s->o.loop) to = back ? last : first;          // null when nothing is tabbable: it stays
  else if (anchor) to = back ? anchor : tab_after(doc, anchor, c);
  if (!to) return;                                   // trapped: it stays at the edge
  focus_into_view(doc, to);
}

void focus_in_capture(Document* doc, Event& e) {
  OverlayState& os = *doc->overlay_state;
  Element* t = e.target;
  if (!t) return;
  u32 n = os.layers.len;
  Layer* const* layers = os.layers.data;
  Layer* held = layer_of(layers, n, t);
  bool branch = in_branch(os, t);
  // The trapping scope: the focus comes back when it leaves (layers opened from inside it and
  // branches are inside).
  if (os.scopes.len) {
    FocusScope* s = os.scopes.last();
    if (Element* c = s->container.get()) {
      if (contains(c, t)) s->last_inside = t;
      else if (s->o.trapped && !branch && !scope_reaches(layers, n, held, c, t)) queue(os, OverlayState::PendingRefocus, s);
    }
  }
  if (branch) return;
  notify_outside(doc, e, layers, n, 0, held);
}

void run_pending(OverlayState& os) {
  Document* doc = os.doc;
  u32 n = os.pending.len;
  if (!n) return;
  ArenaScope scope(scratch());
  OverlayState::Pending* list = arena_array<OverlayState::Pending>(scratch(), n);
  memcpy((void*)list, (const void*)os.pending.data, sizeof(OverlayState::Pending) * n);
  os.pending.clear();  // focus changes may queue more (the next frame pass runs them)
  OverlayState::ActivePending active{os.active_pending, list, n};
  os.active_pending = &active;
  // Whether the focus is where a scope with container c reaches (inside, or a layer opened from it).
  auto focus_within = [&](Element* c) {
    Element* f = doc->focus;
    return f && scope_reaches(os.layers.data, os.layers.len, layer_of(os.layers.data, os.layers.len, f), c, f);
  };
  for (u32 i = 0; i < n && !os.destroyed; i++) {
    OverlayState::Pending& p = list[i];
    switch (p.kind) {
      case OverlayState::PendingAuto: {
        FocusScope* s = p.scope;  // (deactivating it cancels this)
        if (!s) break;
        Element* c = s->container.get();
        // Something inside has it already, or inside a layer opened from it (mounting together).
        if (!c || focus_within(c)) break;
        Event ev;
        ev.type = EventType::Focus;
        ev.target = c;
        if (auto callback = s->o.on_mount_auto_focus) callback(ev);
        if (os.destroyed || !p.scope || ev.prevented) break;
        c = s->container.get();
        if (!c) break;
        Element* to = s->o.initial_focus.get();
        if (!to || !is_focusable(to)) to = first_tabbable(c, [](Element* el) { return el->tag != Tag::A; });
        if (!to) to = c;
        focus(doc, to, last_input_keyboard(doc));
        break;
      }
      case OverlayState::PendingReturn: {
        Element* f = doc->focus;
        Element* c = p.container.get();
        // The user moved the focus elsewhere: it stays. Focus inside the scope, or in a layer opened
        // from it that closes with it (a submenu), returns.
        if (f && !(c && focus_within(c))) break;
        if (p.target) focus(doc, p.target, last_input_keyboard(doc));
        break;
      }
      case OverlayState::PendingRefocus: {
        FocusScope* s = p.scope;
        if (!s) break;
        Element* c = s->container.get();
        // Back inside, or in a layer opened from it meanwhile: nothing to pull back.
        if (!c || focus_within(c)) break;
        Element* to = s->last_inside && contains(c, s->last_inside) && is_focusable(s->last_inside) ? s->last_inside : nullptr;
        if (!to) to = first_tabbable(c, [](Element*) { return true; });
        if (!to) to = c;
        focus(doc, to, doc->focus_visible || last_input_keyboard(doc));
        break;
      }
    }
  }
  os.active_pending = active.prev;
}

// ---------------------------------------------------------------------------------------------
// Placement of floating content relative to its anchor

IW_INLINE bool vertical(Side s) { return s == SideTop || s == SideBottom; }  // the side axis is y
IW_INLINE Side opposite(Side s) { return (Side)((s + 2) & 3); }
IW_INLINE AnchoredAlign opposite(AnchoredAlign a) {
  return a == AnchoredAlign::Start ? AnchoredAlign::End : a == AnchoredAlign::End ? AnchoredAlign::Start : AnchoredAlign::Center;
}
// Clamp to the interval, preferring start when the bounds cross.
IW_INLINE f32 fclamp(f32 lo, f32 v, f32 hi) { return max(lo, min(v, hi)); }
// Math.round.
IW_INLINE f32 round_half_up(f32 v) { return floorf(v + 0.5f); }

// How far r overflows clip shrunk by the padding, per Side (positive: overflowing).
struct PlaceOverflow {
  f32 v[4];
};
PlaceOverflow overflow_of(Rect r, Rect clip, const Insets& p) {
  return {{clip.y0 - r.y0 + p.top, r.x1 - clip.x1 + p.right, r.y1 - clip.y1 + p.bottom, clip.x0 - r.x0 + p.left}};
}

V2 coords_for(Rect ref, V2 fl, Side side, AnchoredAlign align) {
  f32 cx = ref.x0 + ref.w() / 2 - fl.x / 2, cy = ref.y0 + ref.h() / 2 - fl.y / 2;
  V2 c;
  switch (side) {
    case SideTop: c = {cx, ref.y0 - fl.y}; break;
    case SideBottom: c = {cx, ref.y1}; break;
    case SideRight: c = {ref.x1, cy}; break;
    case SideLeft: c = {ref.x0 - fl.x, cy}; break;
  }
  f32 common = vertical(side) ? ref.w() / 2 - fl.x / 2 : ref.h() / 2 - fl.y / 2;
  f32& along = vertical(side) ? c.x : c.y;
  if (align == AnchoredAlign::Start) along -= common;
  else if (align == AnchoredAlign::End) along += common;
  return c;
}

// The side the content overflows first along its alignment axis,
// then the opposite one.
void alignment_sides(Side side, AnchoredAlign align, Rect ref, V2 fl, Side out[2]) {
  bool x = vertical(side);
  Side main = x ? (align == AnchoredAlign::Start ? SideRight : SideLeft) : (align == AnchoredAlign::Start ? SideBottom : SideTop);
  if ((x ? ref.w() : ref.h()) > (x ? fl.x : fl.y)) main = opposite(main);
  out[0] = main;
  out[1] = opposite(main);
}

struct FlipTry {
  Side side;
  AnchoredAlign align;
  f32 o[3];  // overflow on the side, then on the alignment sides
};

}  // namespace overlay_detail

namespace overlay {

Str side_name(Side s) {
  switch (s) {
    case SideTop: return "top";
    case SideRight: return "right";
    case SideBottom: return "bottom";
    case SideLeft: return "left";
  }
  return "bottom";
}

Str align_name(AnchoredAlign a) { return a == AnchoredAlign::Start ? Str("start") : a == AnchoredAlign::End ? Str("end") : Str("center"); }

Placement compute_placement(const PlacementInput& in) {
  using namespace overlay_detail;
  Rect ref = in.anchor;
  V2 fl = in.floating;
  Rect clip = in.boundary;
  Side side = in.side;
  // Right to left the start of the top and bottom sides is their right end: placed with the
  // physical alignment (an involution), reported as given.
  auto physical = [&](Side s, AnchoredAlign a) {
    return in.rtl && vertical(s) && a != AnchoredAlign::Center ? opposite(a) : a;
  };
  AnchoredAlign start_align = physical(in.side, in.align);
  AnchoredAlign align = start_align;
  f32 arrow_h = in.arrow ? in.arrow_size.y : 0;
  // The fallback placements (flip): the other side, and the other alignment when aligned.
  FlipTry places[4];
  u32 nplaces = 0;
  places[nplaces++] = {in.side, start_align, {}};
  if (start_align == AnchoredAlign::Center) {
    places[nplaces++] = {opposite(in.side), AnchoredAlign::Center, {}};
  } else {
    places[nplaces++] = {in.side, opposite(start_align), {}};
    places[nplaces++] = {opposite(in.side), start_align, {}};
    places[nplaces++] = {opposite(in.side), opposite(start_align), {}};
  }
  // Placement state persists across retries.
  bool offset_done = false;
  Side offset_side = side;
  AnchoredAlign offset_align = align;
  V2 offset_diff;
  bool shifted = false;
  u32 flip_index = 0;
  FlipTry tried[4];
  u32 ntried = 0;
  bool arrow_done = false;
  f32 arrow_off = 0, center_offset = 0, alignment_offset = 0;
  f32 avail_w = fl.x, avail_h = fl.y;

  V2 c = coords_for(ref, fl, side, align);
  f32 x = c.x, y = c.y;
  u32 resets = 0;
  for (u32 step = 0; step < 5; step++) {
    bool reset = false, recompute = false;
    switch (step) {
      case 0: {  // offset: the side offset (and the arrow's height) away, the align offset along
        if (offset_done && offset_side == side && offset_align == align && alignment_offset != 0) break;
        f32 main = in.side_offset + arrow_h;
        if (side == SideLeft || side == SideTop) main = -main;
        f32 cross = align == AnchoredAlign::Center ? 0 : align == AnchoredAlign::End ? -in.align_offset : in.align_offset;
        V2 d = vertical(side) ? V2{cross, main} : V2{main, cross};
        x += d.x;
        y += d.y;
        offset_done = true;
        offset_side = side;
        offset_align = align;
        offset_diff = d;
        break;
      }
      case 1: {  // shift along the side to stay in view, not past the anchor (limitShift) unless sticky
        if (!in.avoid_collisions) break;
        PlaceOverflow o = overflow_of(rect_xywh(x, y, fl.x, fl.y), clip, in.padding);
        if (vertical(side)) x = fclamp(x + o.v[SideLeft], x, x - o.v[SideRight]);
        else y = fclamp(y + o.v[SideTop], y, y - o.v[SideBottom]);
        if (!in.sticky_always) {
          bool origin = side == SideTop || side == SideLeft;
          if (vertical(side)) {
            x = clamp(x, ref.x0 - fl.x, ref.x1);
            f32 lo = ref.y0 - fl.y + (origin ? offset_diff.y : 0), hi = ref.y1 + (origin ? 0 : offset_diff.y);
            if (y < lo) y = lo;
            else if (y > hi) y = hi;
          } else {
            y = clamp(y, ref.y0 - fl.y, ref.y1);
            f32 lo = ref.x0 - fl.x + (origin ? offset_diff.x : 0), hi = ref.x1 + (origin ? 0 : offset_diff.x);
            if (x < lo) x = lo;
            else if (x > hi) x = hi;
          }
        }
        shifted = true;
        break;
      }
      case 2: {  // flip to the next placement that fits, else the best one tried
        if (!in.avoid_collisions || (arrow_done && alignment_offset != 0)) break;
        PlaceOverflow o = overflow_of(rect_xywh(x, y, fl.x, fl.y), clip, in.padding);
        Side as[2];
        alignment_sides(side, align, ref, fl, as);
        FlipTry cur = {side, align, {o.v[side], o.v[as[0]], o.v[as[1]]}};
        if (cur.o[0] <= 0 && cur.o[1] <= 0 && cur.o[2] <= 0) break;
        if (flip_index + 1 < nplaces) {
          tried[ntried++] = cur;
          flip_index++;
          side = places[flip_index].side;
          align = places[flip_index].align;
          reset = recompute = true;
          break;
        }
        // Every placement overflows: the first one fitting on its side with the least overflow
        // along it, else the least total overflow.
        FlipTry all[5];
        u32 nall = 0;
        for (u32 i = 0; i < ntried; i++) all[nall++] = tried[i];
        all[nall++] = cur;
        i32 best = -1;
        for (u32 i = 0; i < nall; i++)
          if (all[i].o[0] <= 0 && (best < 0 || all[i].o[1] < all[best].o[1])) best = (i32)i;
        if (best < 0) {
          f32 least = 0;
          for (u32 i = 0; i < nall; i++) {
            f32 sum = 0;
            for (f32 v : all[i].o) sum += v > 0 ? v : 0;
            if (best < 0 || sum < least) best = (i32)i, least = sum;
          }
        }
        if (all[best].side != side || all[best].align != align) {
          side = all[best].side;
          align = all[best].align;
          reset = recompute = true;
        }
        break;
      }
      case 3: {  // size: the room left for the content (the default available width and height)
        PlaceOverflow o = overflow_of(rect_xywh(x, y, fl.x, fl.y), clip, in.padding);
        Side hs, ws;
        if (vertical(side)) {
          hs = side;
          ws = align == AnchoredAlign::End ? SideLeft : SideRight;
        } else {
          ws = side;
          hs = align == AnchoredAlign::End ? SideTop : SideBottom;
        }
        f32 max_h = fl.y - o.v[SideTop] - o.v[SideBottom], max_w = fl.x - o.v[SideLeft] - o.v[SideRight];
        avail_h = min(fl.y - o.v[hs], max_h);
        avail_w = min(fl.x - o.v[ws], max_w);
        if (shifted) {
          if (vertical(side)) avail_w = max_w;
          else avail_h = max_h;
        } else if (align == AnchoredAlign::Center) {
          f32 x0 = max(o.v[SideLeft], 0.0f), x1 = max(o.v[SideRight], 0.0f);
          f32 y0 = max(o.v[SideTop], 0.0f), y1 = max(o.v[SideBottom], 0.0f);
          if (vertical(side)) avail_w = fl.x - 2 * (x0 != 0 || x1 != 0 ? x0 + x1 : max(o.v[SideLeft], o.v[SideRight]));
          else avail_h = fl.y - 2 * (y0 != 0 || y1 != 0 ? y0 + y1 : max(o.v[SideTop], o.v[SideBottom]));
        }
        break;
      }
      case 4: {  // arrow: centered on the anchor within the content (minus padding)
        if (!in.arrow) break;
        bool xa = vertical(side);
        f32 rl = xa ? ref.w() : ref.h(), rp = xa ? ref.x0 : ref.y0, coord = xa ? x : y, fll = xa ? fl.x : fl.y;
        f32 al = xa ? in.arrow_size.x : in.arrow_size.y;
        f32 client = xa ? in.arrow_client.x : in.arrow_client.y;
        if (!(client > 0)) client = fll;
        f32 to_ref = (rl + rp - coord - fll) / 2 - (coord - rp) / 2;
        f32 pad = min(in.arrow_padding, client / 2 - al / 2 - 1);
        f32 lo = pad, hi = client - al - pad;
        f32 center = client / 2 - al / 2 + to_ref;
        f32 off = fclamp(lo, center, hi);
        // An aligned placement against an anchor too small for the arrow moves the content once.
        bool add = !arrow_done && align != AnchoredAlign::Center && center != off && rl / 2 - pad - al / 2 < 0;
        f32 aoff = add ? (center < lo ? center - lo : center - hi) : 0;
        if (xa) x += aoff;
        else y += aoff;
        arrow_done = true;
        arrow_off = off;
        center_offset = center - off - aoff;
        if (add) {
          alignment_offset = aoff;
          reset = true;
        }
        break;
      }
    }
    if (reset && resets < 50) {
      resets++;
      if (recompute) {
        V2 cc = coords_for(ref, fl, side, align);
        x = cc.x;
        y = cc.y;
      }
      step = (u32)-1;
    }
  }

  Placement p;
  p.pos = {round_half_up(x * in.dpr) / in.dpr, round_half_up(y * in.dpr) / in.dpr};
  p.side = side;
  p.align = physical(side, align);
  p.arrow_offset = arrow_off;
  p.arrow_hidden = !arrow_done || center_offset != 0;
  p.available_width = avail_w;
  p.available_height = avail_h;
  // the default transformOrigin middleware: the arrow's tip, else the aligned edge on the anchor's side.
  f32 aw = p.arrow_hidden ? 0 : in.arrow_size.x, ah = p.arrow_hidden ? 0 : in.arrow_size.y;
  f32 no_arrow = align == AnchoredAlign::Start ? 0 : align == AnchoredAlign::End ? 100 : 50;
  f32 along = p.arrow_hidden ? no_arrow : arrow_off + (vertical(side) ? aw : ah) / 2;
  if (vertical(side)) {
    p.origin_x = along;
    p.origin_x_pct = p.arrow_hidden;
    p.origin_y = side == SideBottom ? 0 - ah : fl.y + ah;  // (0 - 0 is +0: no "-0px")
  } else {
    p.origin_y = along;
    p.origin_y_pct = p.arrow_hidden;
    p.origin_x = side == SideRight ? 0 - ah : fl.x + ah;
  }
  if (in.hide_when_detached) {
    PlaceOverflow o = overflow_of(ref, intersect(in.anchor_clip, clip), in.padding);
    p.anchor_hidden = o.v[SideTop] - ref.h() >= 0 || o.v[SideRight] - ref.w() >= 0 || o.v[SideBottom] - ref.h() >= 0 ||
                      o.v[SideLeft] - ref.w() >= 0;
  }
  return p;
}

}  // namespace overlay

namespace overlay_detail {

// ---------------------------------------------------------------------------------------------
// Anchored content

constexpr Str kAnchoredWrapper =
    "fixed top-0 left-0 min-w-max data-[detached]:invisible data-[detached]:pointer-events-none";
constexpr Str kAnchoredArrowSpan =
    "absolute top-0 left-0 block data-[side=bottom]:origin-top data-[side=bottom]:rotate-180 "
    "data-[side=right]:origin-top-left data-[side=right]:rotate-90 data-[side=left]:origin-top-right "
    "data-[side=left]:-rotate-90 data-[hidden]:invisible";
// the default default arrow is a 10 x 5 triangle (an SVG polygon): the lower half of a square turned
// 45 degrees, filled with the text color.
constexpr Str kAnchoredArrowDefault = "relative block h-[5px] w-[10px] overflow-hidden";
constexpr Str kAnchoredArrowTriangle = "absolute top-[-3.5355px] left-[1.4645px] size-[7.0711px] rotate-45 bg-current";

// What AnchoredArrow reads: the placement's side, whether the arrow can point at the anchor, and the
// record it reports its element to.
struct AnchoredArrowContext {
  Anchored* anchored = nullptr;
  Side side = SideBottom;
  bool hidden = true;
  bool operator==(const AnchoredArrowContext&) const = default;
};
const Context<AnchoredArrowContext> kAnchoredArrowContext{};

void anchored_register(Anchored* r) { state(r->doc).anchored_overlays.push(r); }

void anchored_unregister(Anchored* r) {
  if (OverlayState* os = r->doc->overlay_state) remove_value(os->anchored_overlays, r);
}

IW_INLINE bool set_offset(Element* el, V2 v) {
  if ((el->cold ? el->cold->offset : V2{}) == v) return false;
  el->set_offset(v);
  return true;
}

// The variable names for AnchoredProps::name (ids interned for the process).
void anchored_names(Anchored* r, Str name) {
  if (name.len() >= sizeof r->name) name = {name.ptr, sizeof r->name - 1};
  if (r->names_ready && Str(r->name, strlen(r->name)) == name) return;
  r->names_ready = true;
  if (name.len()) memcpy(r->name, name.ptr, name.len());
  r->name[name.len()] = 0;
  r->named = name.len() > 0;
  static const char* const generic[AnchoredVarCount] = {"--ui-anchored-transform-origin", "--ui-anchored-available-width",
                                                      "--ui-anchored-available-height", "--ui-anchored-anchor-width",
                                                      "--ui-anchored-anchor-height"};
  static const char* const named[AnchoredVarCount] = {"content-transform-origin", "content-available-width",
                                                    "content-available-height", "trigger-width", "trigger-height"};
  for (u32 q = 0; q < AnchoredVarCount; q++) {
    r->vars[q][0] = var_id(cstr(generic[q]));
    char buf[96];
    int len = snprintf(buf, sizeof buf, "--ui-%s-%s", r->name, named[q]);
    r->vars[q][1] = r->named ? var_id(Str(buf, (usize)len)) : r->vars[q][0];
    r->var_bits[q] = var_bloom_bit(r->vars[q][0]) | var_bloom_bit(r->vars[q][1]);
  }
}

// The AnchoredVar bits of the variables the content reads (its rules and its descendants', through
// the cascade's read bloom filters on the wrapper; false positives publish a variable for nothing).
u8 anchored_reads(const Anchored* r, const Element* w) {
  u64 bloom = w->style_track.vars | w->style_track.vars_below;
  u8 reads = 0;
  for (u32 q = 0; q < AnchoredVarCount; q++)
    if (bloom & r->var_bits[q]) reads |= (u8)(1u << q);
  return reads;
}

// The containing block of an absolutely positioned element (layout's: the nearest positioned
// ancestor) and its padding box size.
V2 padding_size(const Element* el) {
  const LayoutStyle& L = el->style->layout;
  return {el->rect.w() - L.border[SideLeft] - L.border[SideRight], el->rect.h() - L.border[SideTop] - L.border[SideBottom]};
}

// Where the arrow's span goes in its containing block's padding box (the reference AnchoredArrow: on the
// edge facing the anchor, its translations; the rotation is the span's data-side classes).
V2 arrow_position(Side side, f32 off, V2 a, V2 cb) {
  switch (side) {
    case SideTop: return {off, cb.y};
    case SideBottom: return {off, 0};
    case SideRight: return {0, off + a.y / 2 - a.x / 2};
    case SideLeft: return {cb.x - a.x, off + a.y / 2 - a.x / 2};
  }
  return {};
}

// Whether what a placement reads may have changed this frame from el up to stop (exclusive): the
// paint dirty bits of a changed rect, scroll offset, transform or Element::offset stay set until the
// frame's paint, so frames that moved nothing near the anchor, the content, the arrow and the
// boundary skip measuring them.
bool moved_up(const Element* el, const Element* stop = nullptr) {
  for (const Element* p = el; p && p != stop; p = p->parent)
    if (p->dirty & DirtyPaint) return true;
  return false;
}

// Places r's content when what the placement depends on changed: something moved near it, new
// options, or the content reads other variables (a reader mounted, a rule started reading one).
// Returns whether the wrapper moved (anchored_overlays anchored inside it follow in another round); sets
// OverlayState::moved when an offset changed (what is under a resting pointer may be too).
bool anchored_update(OverlayState& os, Anchored* r) {
  Document* doc = os.doc;
  Element* w = r->wrapper.get();
  if (!w || !w->style || w->style->layout.display == Display::None) return false;
  const AnchoredProps& o = r->o;
  Element* a = o.virtual_anchor ? nullptr : o.anchor.get();
  if (!o.virtual_anchor && (!a || !a->style)) return false;  // no anchor (yet): the content stays where it is
  Element* arrow = r->arrow.get();
  if (arrow && (!arrow->style || arrow->style->layout.display == Display::None)) arrow = nullptr;
  Element* be = o.collision_boundary.get();
  if (be && !be->style) be = nullptr;
  u8 reads = anchored_reads(r, w);
  if (reads != r->reads) r->dirty = true;
  if (r->placed && !r->dirty && r->viewport == doc->viewport && r->scale == doc->scale && !moved_up(w) &&
      !(a && moved_up(a)) && !(arrow && moved_up(arrow, w)) && !(be && moved_up(be)))
    return false;
  r->viewport = doc->viewport;
  r->scale = doc->scale;
  // Anchored inside other anchored content (a submenu's trigger in its menu): placed again in the
  // rounds after the one that moves that content (overlays_frame).
  r->nested = false;
  for (const Element* p = a ? a->parent : nullptr; p && !r->nested; p = p->parent)
    r->nested = p->style && p->style->layout.position == Position::Fixed && find_attr(p, "data-ui-anchored-content-wrapper");
  PlacementInput in;
  Rect vp = {0, 0, doc->viewport.x, doc->viewport.y};
  if (a) {
    ElementBox b = element_box(a, doc);
    in.anchor = b.border;
    in.anchor_clip = b.clip;
  } else {
    in.anchor = o.anchor_rect;
    in.anchor_clip = vp;
  }
  in.boundary = be ? intersect(vp, element_box(be, doc).border) : vp;
  in.floating = {w->rect.w(), w->rect.h()};
  in.side = o.side;
  in.align = o.align;
  in.side_offset = o.side_offset;
  in.align_offset = o.align_offset;
  in.avoid_collisions = o.avoid_collisions;
  in.padding = o.collision_padding;
  in.sticky_always = o.sticky_always;
  in.hide_when_detached = o.hide_when_detached;
  in.arrow_padding = o.arrow_padding;
  in.dpr = doc->scale > 0 ? doc->scale : 1;
  in.rtl = w->style && w->style->text.direction == Direction::Rtl;
  if (arrow) {
    in.arrow = true;
    in.arrow_size = {arrow->rect.w(), arrow->rect.h()};
    const Element* cb = arrow->parent;
    while (cb && cb != w && cb->style && cb->style->layout.position == Position::Static) cb = cb->parent;
    in.arrow_client = cb && cb->style ? padding_size(cb) : in.floating;
  }
  // Where the wrapper is without its offset (the viewport's origin, unless an ancestor moves it).
  Rect wb = element_box(w, doc).border;
  V2 base = {wb.x0 - w->offset().x, wb.y0 - w->offset().y};
  AnchoredInputs key = {{in.anchor.x0, in.anchor.y0, in.anchor.x1, in.anchor.y1},
                      {in.anchor_clip.x0, in.anchor_clip.y0, in.anchor_clip.x1, in.anchor_clip.y1},
                      {in.boundary.x0, in.boundary.y0, in.boundary.x1, in.boundary.y1},
                      {base.x, base.y},
                      {in.floating.x, in.floating.y},
                      {in.arrow_size.x, in.arrow_size.y},
                      {in.arrow_client.x, in.arrow_client.y},
                      in.dpr,
                      in.rtl ? 1.0f : 0.0f};
  if (r->placed && !r->dirty && memcmp(&key, &r->last, sizeof key) == 0) return false;
  r->last = key;
  r->placed = true;
  r->dirty = false;
  r->reads = reads;
  os.placements++;
  Placement p = compute_placement(in);
  bool moved = set_offset(w, {p.pos.x - base.x, p.pos.y - base.y});
  bool arrow_moved = arrow && set_offset(arrow, arrow_position(p.side, p.arrow_offset, in.arrow_size, in.arrow_client));
  if (moved || arrow_moved) os.moved = true;
  // Render again only for what the content shows: the variables nothing reads are not published.
  AnchoredShown s;
  s.side = p.side;
  s.align = p.align;
  s.arrow_hidden = p.arrow_hidden;
  s.detached = p.anchor_hidden;
  s.published = reads;
  if (s.published & (1u << AnchoredVarOrigin)) {
    s.origin_x = p.origin_x;
    s.origin_y = p.origin_y;
    s.origin_x_pct = p.origin_x_pct;
    s.origin_y_pct = p.origin_y_pct;
  }
  if (s.published & (1u << AnchoredVarAvailableWidth)) s.available_width = p.available_width;
  if (s.published & (1u << AnchoredVarAvailableHeight)) s.available_height = p.available_height;
  if (s.published & (1u << AnchoredVarAnchorWidth)) s.anchor_width = in.anchor.w();
  if (s.published & (1u << AnchoredVarAnchorHeight)) s.anchor_height = in.anchor.h();
  r->shown.set(s);
  return moved;
}

// Whether two renders' options place the content the same way (the variables' name aside).
bool same_options(const AnchoredProps& a, const AnchoredProps& b) {
  return same_ref(a.anchor, b.anchor) && a.virtual_anchor == b.virtual_anchor && a.anchor_rect == b.anchor_rect &&
         a.side == b.side && a.align == b.align && a.side_offset == b.side_offset && a.align_offset == b.align_offset &&
         a.avoid_collisions == b.avoid_collisions && a.collision_padding == b.collision_padding &&
         same_ref(a.collision_boundary, b.collision_boundary) && a.sticky_always == b.sticky_always &&
         a.hide_when_detached == b.hide_when_detached && a.arrow_padding == b.arrow_padding;
}

// A node to annotate: a copy of an element node, or a div around another kind of node.
Node* own_element(const Node* n) {
  if (n && n->kind == NodeKind::Element) return clone(n);
  return div("", n);
}

// The first child given to the rendering component (null: none).
const Node* first_child() {
  for (const Node* n : children())
    if (n) return n;
  return nullptr;
}

// The ref of an element node (empty: none).
Ref<Element*> node_ref(const Node* n) {
  if (n && n->kind == NodeKind::Element) return ((const ElementNode*)n)->ref_handle;
  return {};
}

}  // namespace overlay_detail

namespace overlay {

Layer* use_dismissable_layer(Ref<Element*> el, const LayerOptions& o, Site site) {
  using namespace overlay_detail;
  HookScope scope(site);
  Layer* parent = use_context(kLayerContext);
  Ref<Layer> rec = use_ref(Layer{});
  Layer* l = rec.ptr();
  if (!l) return nullptr;
  l->self = rec;
  l->doc = document();
  l->el = el;
  l->parent = parent;
  l->o = o;
  bool open = o.open;
  // (Turning modal on or off moves the inert boundary, not the layer: overlays_frame follows o.modal.)
  use_layout_effect(
      [l, open]() -> Fn<void()> {
        if (!open) return nullptr;
        layer_register(l);
        return [l] { layer_unregister(l); };
      },
      open);
  return l;
}

void use_dismissable_branch(Ref<Element*> el, Site site) {
  using namespace overlay_detail;
  HookScope scope(site);
  Document* doc = document();
  use_layout_effect([doc, el] {
    state(doc).branches.push(el);
    return [doc, el] {
      if (OverlayState* os = doc->overlay_state)
        for (u32 i = 0; i < os->branches.len; i++)
          if (same_ref(os->branches[i], el)) {
            os->branches.remove(i);
            break;
          }
    };
  });
}

void use_focus_scope(Ref<Element*> container, const FocusScopeOptions& o, Site site) {
  using namespace overlay_detail;
  HookScope scope(site);
  Ref<FocusScope> rec = use_ref(FocusScope{});
  FocusScope* s = rec.ptr();
  if (!s) return;
  s->doc = document();
  s->container = container;
  s->o = o;
  bool active = o.active;
  use_layout_effect(
      [s, active]() -> Fn<void()> {
        if (!active) return nullptr;
        scope_activate(s);
        return [s] { scope_deactivate(s); };
      },
      active);
}

void tabbable_edges(Element* root, Element** first, Element** last) {
  using namespace overlay_detail;
  *first = *last = nullptr;
  if (!root) return;
  first_tabbable(root, [&](Element* el) {
    if (!*first) *first = el;
    *last = el;
    return false;  // walk on
  });
}

Node* detail::Modal(const ModalProps& p) {
  using namespace overlay_detail;
  const Node* child = first_child();
  Ref<Element*> own = use_ref<Element*>(nullptr);
  Ref<Element*> given = node_ref(child);
  Ref<Element*> el = given.index ? given : own;
  LayerOptions lo = p.layer;
  lo.open = p.open;
  lo.modal = true;
  Layer* layer = use_dismissable_layer(el, lo);
  FocusScopeOptions fo = p.focus;
  fo.active = p.open;
  fo.trapped = true;
  fo.loop = true;
  use_focus_scope(el, fo);
  Node* content = own_element(child)->data("state", data_state(p.open));
  if (!given.index) content->ref(own);
  if (!(content->flags & NodeTabIndex)) content->tab_index(-1);  // the scope can focus the box itself
  PortalProps pp = p.portal;
  pp.open = p.open;
  Node* backdrop = nullptr;
  if (p.backdrop.len()) {
    backdrop = div(p.backdrop)->data("slot", p.backdrop_slot)->data("state", data_state(p.open));
    if (p.backdrop_ref.index) backdrop->ref(p.backdrop_ref);
  }
  return Portal(pp, backdrop, layer_scope(layer, content));
}

Node* detail::AnchoredContent(const AnchoredProps& p) {
  using namespace overlay_detail;
  Ref<Anchored> rec = use_ref(Anchored{});
  StateHandle<AnchoredShown> shown = use_state(AnchoredShown{.side = p.side, .align = p.align});
  Ref<Element*> wrapper = use_ref<Element*>(nullptr);
  u8 provided = use_context(kDirectionContext);
  Anchored* r = rec.ptr();
  if (!r) return nullptr;
  r->doc = document();
  r->wrapper = wrapper;
  r->shown = shown;
  // New options place again (a render for what the placement shows does not).
  if (!same_options(r->o, p)) r->dirty = true;
  r->o = p;
  r->o.name = Str();
  r->o.dir = Str();  // only the render reads it (the wrapper's attribute)
  anchored_names(r, p.name);
  use_layout_effect([r] {
    anchored_register(r);
    return [r] { anchored_unregister(r); };
  });
  const AnchoredShown& s = shown.get();
  Node* content = own_element(first_child())->data("side", side_name(s.side))->data("align", align_name(s.align));
  Node* w = div(kAnchoredWrapper, content)->ref(wrapper)->attr("data-ui-anchored-content-wrapper", Str());
  if (p.dir.len()) w->attr("dir", p.dir);
  else if (provided) w->attr("dir", direction_name((Direction)(provided - 1)));
  if (s.detached) w->data("detached", Str());
  for (u32 q = 0; q < AnchoredVarCount; q++) {
    if (!(s.published & (1u << q))) continue;
    Str v;
    switch (q) {
      case AnchoredVarOrigin:
        v = fmt(s.origin_x_pct ? "%g%% " : "%gpx ", (f64)s.origin_x);
        v = fmt(s.origin_y_pct ? "%.*s%g%%" : "%.*s%gpx", (int)v.len(), v.ptr, (f64)s.origin_y);
        break;
      case AnchoredVarAvailableWidth: v = fmt("%gpx", (f64)s.available_width); break;
      case AnchoredVarAvailableHeight: v = fmt("%gpx", (f64)s.available_height); break;
      case AnchoredVarAnchorWidth: v = fmt("%gpx", (f64)s.anchor_width); break;
      case AnchoredVarAnchorHeight: v = fmt("%gpx", (f64)s.anchor_height); break;
    }
    w->attr(var_name(r->vars[q][0]), v);
    if (r->named) w->attr(var_name(r->vars[q][1]), v);
  }
  return provide(kAnchoredArrowContext, AnchoredArrowContext{r, s.side, s.arrow_hidden}, w);
}

Node* detail::AnchoredArrow(const AnchoredArrowProps& p) {
  using namespace overlay_detail;
  const AnchoredArrowContext& c = use_context(kAnchoredArrowContext);
  Ref<Element*> span = use_ref<Element*>(nullptr);
  Anchored* r = c.anchored;
  use_layout_effect(
      [r, span]() -> Fn<void()> {
        if (!r) return nullptr;
        r->arrow = span;
        r->dirty = true;
        return [r, span] {
          if (same_ref(r->arrow, span)) r->arrow = {};
        };
      },
      r);
  Node* arrow = p.classes.len() ? div(p.classes) : div(kAnchoredArrowDefault, div(kAnchoredArrowTriangle));
  Node* n = el(Tag::Span, kAnchoredArrowSpan, arrow)->ref(span)->data("side", side_name(c.side));
  if (c.hidden) n->data("hidden", Str());
  return n;
}

}  // namespace overlay

namespace overlay_detail {

bool menu_item_disabled(const Element* el) {
  if (el->state & StateDisabled) return true;
  if (find_attr(el, "data-disabled")) return true;
  const Attr* a = find_attr(el, "aria-disabled");
  return a && a->value == Str("true");
}

bool menu_item(const Element* el, Str role) {
  if (role.len()) {
    const Attr* a = find_attr(el, "role");
    if (!a || a->value != role) return false;
  }
  return is_focusable(el) && !menu_item_disabled(el);
}

// The items of root's subtree in tree order (into the scratch arena).
u32 menu_items(Element* root, Str role, Element*** out) {
  u32 n = 0;
  for (u32 pass = 0; pass < 2; pass++) {
    u32 k = 0;
    for (Element* el = root; el;) {
      bool skip = !el->style || el->style->layout.display == Display::None;
      if (!skip && el != root && menu_item(el, role)) {
        if (pass) (*out)[k] = el;
        k++;
      }
      if (!skip && el->first) {
        el = el->first;
        continue;
      }
      while (el && el != root && !el->next) el = el->parent;
      if (!el || el == root) break;
      el = el->next;
    }
    if (!pass) {
      n = k;
      *out = arena_array<Element*>(scratch(), n ? n : 1);
    }
  }
  return n;
}

IW_INLINE char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

// Whether the text of el's subtree (text elements, leading whitespace skipped) starts with prefix,
// ASCII case-insensitively.
bool text_starts_with(const Element* el, Str prefix) {
  usize k = 0;
  bool started = false;
  bool decided = false, result = false;
  auto feed = [&](Str s) {
    for (char ch : s) {
      if (decided) return;
      if (!started && (ch == ' ' || ch == '\t' || ch == '\n')) continue;
      started = true;
      if (lower(ch) != lower(prefix[k])) {
        decided = true;
        return;
      }
      if (++k == prefix.len()) {
        decided = result = true;
        return;
      }
    }
  };
  for (const Element* e = el; e && !decided;) {
    if (e->tag == Tag::Text) feed(e->text);
    if (e->first && e->tag != Tag::Text) {
      e = e->first;
      continue;
    }
    while (e && e != el && !e->next) e = e->parent;
    if (!e || e == el) break;
    e = e->next;
  }
  return result;
}

}  // namespace overlay_detail

namespace overlay {

bool menu_key(Document* doc, Element* root, Event& e, u64 now, const MenuNavOptions& o) {
  using namespace overlay_detail;
  if (!root || e.prevented) return false;
  OverlayState& os = state(doc);
  ArenaScope scope(scratch());
  Element** items = nullptr;
  u32 n = menu_items(root, o.role, &items);
  i32 cur = -1;
  for (u32 i = 0; i < n; i++)
    if (doc->focus && contains(items[i], doc->focus)) cur = (i32)i;
  bool typing = os.typed_root == root && os.typed_len && now - os.typed_at < kTypeaheadNs;
  if (e.type == EventType::KeyDown) {
    if (e.mods & (platform::ModCtrl | platform::ModAlt | platform::ModSuper)) return false;
    i32 next = menu_destination(e.key, cur, (i32)n, o.horizontal, o.loop, o.rtl);
    if (next != -2) {
      e.prevent_default();
      os.typed_len = 0;
      // The focus handlers may release the caller's options with the menu: o is not read after.
      if (n && next >= 0) focus_into_view(doc, items[next], root);
      return true;
    }
    if ((e.key == Key::Enter || e.key == Key::KpEnter || (e.key == Key::Space && !typing)) && cur >= 0) {
      Element* item = items[cur];
      bool native = item->tag == Tag::Button || (item->tag == Tag::A && find_attr(item, "href"));
      if (native) return false;  // the events module clicks it
      e.prevent_default();
      Event c;
      c.type = EventType::Click;
      c.target = item;
      c.button = platform::MouseButton::Left;
      c.mods = e.mods;
      dispatch(doc, c);
      return true;
    }
    return false;
  }
  if (e.type != EventType::Text || !o.typeahead || !e.text.len()) return false;
  if (!typing) os.typed_len = 0;
  for (char ch : e.text)
    if (os.typed_len < sizeof os.typed) os.typed[os.typed_len++] = ch;
  os.typed_at = now;
  os.typed_root = root;
  e.prevent_default();
  // A repeated character cycles through the items starting with it; a single one skips the
  // current item.
  Str search(os.typed, os.typed_len);
  Str cycle = typeahead_detail::cycling_prefix(search);
  if (cycle.len()) search = cycle;
  for (u32 k = 0; k < n; k++) {
    u32 i = (u32)((cur < 0 ? 0 : cur) + (i32)k) % n;
    if (cycle.len() && (i32)i == cur) continue;
    if (!text_starts_with(items[i], search)) continue;
    if ((i32)i != cur) focus(doc, items[i], true);
    break;
  }
  return true;
}

OverlayStats overlay_stats(const Document* doc) {
  OverlayStats s;
  if (const OverlayState* os = doc->overlay_state) {
    s.layers = os->layers.len;
    s.scopes = os->scopes.len;
    s.anchored_overlays = os->anchored_overlays.len;
    s.placements = os->placements;
  }
  return s;
}

}  // namespace overlay

// ---------------------------------------------------------------------------------------------
// Runtime integration

bool overlays_frame(Document* doc) {
  using namespace overlay_detail;
  OverlayState* os = doc->overlay_state;
  if (!os) return false;
  // The inert boundary follows the topmost modal layer's element (replaced, mounted late, modal
  // turned on or off).
  update_modal(*os);
  // Newest first: content mounted in one commit registers children first, so its outermost level
  // is placed first and the levels anchored inside it follow in the same round. Content anchored
  // inside other anchored content that moved later in a round follows in another round, until
  // nothing moves; each round settles one more level at least: bounded by the count.
  os->moved = false;
  bool moved = false;
  for (u32 i = os->anchored_overlays.len; i-- > 0;) moved |= anchored_update(*os, os->anchored_overlays[i]);
  for (u32 round = 1; moved && round <= os->anchored_overlays.len; round++) {
    moved = false;
    for (u32 i = os->anchored_overlays.len; i-- > 0;)
      if (os->anchored_overlays[i]->nested) moved |= anchored_update(*os, os->anchored_overlays[i]);
  }
  os->delivering++;
  run_pending(*os);
  bool outer = --os->delivering == 0;
  if (os->destroyed) {
    if (outer) heap_delete(os);
    return false;
  }
  return os->moved;
}

void overlays_destroyed(Document* doc, Element* el) {
  OverlayState* os = doc->overlay_state;
  // The boundary, or the element it came from: overlays_frame computes it again (a layer whose
  // element is replaced stays modal; one that closes unregisters).
  if (doc->modal == el) doc->modal = nullptr;
  if (!os) return;
  if (os->modal_from == el) os->modal_from = nullptr;
  for (overlay_detail::FocusScope* s : os->scopes) {
    if (s->return_to == el) s->return_to = nullptr;
    if (s->last_inside == el) s->last_inside = nullptr;
  }
  for (OverlayState::Pending& p : os->pending)
    if (p.target == el) p.target = nullptr;
  for (auto* ap = os->active_pending; ap; ap = ap->prev)
    for (u32 i = 0; i < ap->len; i++)
      if (ap->items[i].target == el) ap->items[i].target = nullptr;
  if (os->typed_root == el) os->typed_root = nullptr;
}

void overlays_shutdown(Document* doc) {
  OverlayState* os = doc->overlay_state;
  if (!os) return;
  for (u32 id : os->listeners) remove_document_listener(doc, id);
  os->layers.clear();
  os->scopes.clear();
  os->pending.clear();
  os->anchored_overlays.clear();
  os->doc = nullptr;
  doc->overlay_state = nullptr;
  doc->modal = nullptr;
  if (os->delivering) os->destroyed = true;
  else heap_delete(os);
}

}  // namespace iw::ui
