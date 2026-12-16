#pragma once
// The playground's tools, as app data: an element inspector (pick by hover, the element tree, the
// computed style, the box model drawn over the page), an event log, damage flashes and a perf HUD.
// Tools outlives the runtime it watches (like the Router: declare it first). tools_attach hooks it
// into the runtime's frame (on_frame_start: the HUD's sample; on_paint: the damage flashes;
// on_frame_end: the inspector follows its element) and the document (the destroy hook, document
// listeners while picking or logging); the panels (inspector.h, event_log.h, hud.h) show what it
// gathers through Signals.
//
// Idle stays idle: the hooks only run in frames something else caused, and set state only when
// what a panel shows changed (one frame follows a change, then nothing). The HUD renders in the
// frame it samples, without asking for another one. Damage flashes show inside the damage of the
// frame that caused it, then a timer damages them again to erase them; that frame's damage over
// the erased flashes, and damage inside tool panels (they change because of the frames they
// observe), flash nothing, so the flashes never feed themselves.
#include "common.h"

namespace playground {

// What the perf HUD shows: the gallery stats panel's snapshot (the same counters as its panel and
// the perf work's: FrameStats, the backend's stats and name, the process memory), and the UI tree's
// memory (Ui::memory, a walk of the tree's pools: sampled twice a second).
struct HudSample {
  gallery::FrameSnapshot snap;
  MemoryStats ui;
};

constexpr u32 kHudHistory = 90;             // frame times in the HUD's graph
constexpr u32 kEventLogMax = 200;           // events the log keeps
constexpr u32 kFlashMax = 64;               // damage rects flashing at once
constexpr u64 kFlashNs = 400'000'000;       // how long a damage rect flashes
constexpr u64 kHudUiMemoryNs = 500'000'000; // Ui::memory at most this often
constexpr u32 kToolRootMax = 8;

struct LoggedEvent {
  EventType type = EventType::Click;
  u8 mods = 0;
  u8 clicks = 0;
  platform::MouseButton button = platform::MouseButton::None;
  platform::Key key = platform::Key::Unknown;
  V2 pos;
  u32 count = 1;   // repeats on the same target (moves, wheel notches, key repeats) coalesced
  u64 at = 0;      // the runtime clock
  u64 seq = 0;     // event number: the key of its row
  char what[48] = {};  // the target, described (describe_element); empty: none
  char text[28] = {};  // Text, Input, Change: the text
};

// A damage rect flashing (window logical px).
struct Flash {
  Rect r;
  u64 until = 0;  // the runtime clock
};

// An element's boxes in window logical px, and the used margins, borders and paddings (top, right,
// bottom, left).
struct BoxModel {
  Rect margin, border, padding, content;
  f32 m[4] = {}, b[4] = {}, p[4] = {};
  bool valid = false;
  bool operator==(const BoxModel& o) const {
    return valid == o.valid && margin == o.margin && border == o.border && padding == o.padding && content == o.content;
  }
};

enum class StageTiming { WithHud, Off, On };

struct Tools {
  Runtime* rt = nullptr;
  AppWindow* app = nullptr;  // null headless (tests): no backend, no window scale

  // ---- What is on (change with the tools_set_* functions: they notify `shell`).
  bool hud = false;
  bool damage = false;
  bool dock = false;        // the side panel (inspector and event log)
  bool dock_events = false; // the dock shows the event log (else the inspector)
  bool picking = false;     // the pointer picks an element to inspect
  f32 scale = 0;            // the DPI scale override (0: the window's)
  Signal shell;             // the header's toggles, the dock

  // ---- Inspector.
  Element* hovered = nullptr;   // under the pointer while picking
  Element* selected = nullptr;  // what the panel shows
  Element* previewed = nullptr; // the element of the tree row under the pointer
  BoxModel shown;               // what the overlay draws (tools_overlay_target)
  Signal overlay;               // the box model overlay
  Signal inspector;             // the tree and the style panel
  Array<const Element*> expanded;  // tree rows that show their children
  u64 inspector_sig = 0;        // what the panel showed (rows, the selected element's style and box)
  platform::MouseButton picked_button = platform::MouseButton::None;
  u32 pick_listeners[6] = {};

  // ---- Event log (a ring, newest last).
  LoggedEvent log[kEventLogMax];
  u32 log_head = 0, log_count = 0;
  u64 log_seq = 0;
  u64 log_epoch = 0;  // the runtime clock when logging started (times are shown from it)
  const Element* log_last_target = nullptr;  // of the newest entry (coalescing), cleared when destroyed
  bool log_moves = false;   // PointerMove too
  bool log_hover = false;   // PointerEnter and PointerLeave too (one per element entered or left)
  bool log_paused = false;
  u32 log_listeners[(u32)EventType::Count] = {};
  Signal events;

  // ---- Damage flashes.
  Flash flashes[kFlashMax];
  u32 flash_count = 0;
  Rect erasing[kFlashMax];  // damaged to erase flashes: the frame that paints them flashes nothing there
  u32 erasing_count = 0;
  TimerId flash_timer;
  bool flash_timer_set = false;
  u32 flashed = 0;          // flashes drawn so far (tests)

  // ---- Perf HUD.
  StageTiming timing = StageTiming::WithHud;
  HudSample sample;
  Element* hud_graph = nullptr;  // where the frame time graph is drawn (the HUD's)
  u64 ui_memory_at = 0;
  f32 frame_ms[kHudHistory] = {};  // ring of total frame times, newest at frame_head - 1
  u32 frame_head = 0, frame_count = 0;
  Signal hud_signal;

  // ---- Tool panels' root elements (damage inside them flashes nothing).
  Element* tool_roots[kToolRootMax] = {};
  u32 tool_root_count = 0;

  // ---- Pages showing live state: called at the end of every frame (set state only on change).
  static constexpr u32 kWatcherMax = 4;
  struct Watcher {
    u32 id = 0;
    Fn<void()> fn;
  };
  Watcher watchers[kWatcherMax];
  u32 watcher_count = 0;
  u32 watcher_ids = 0;

  Fn<void(Element*)> prev_destroy;  // the runtime's destroy hook, chained
};

// The tools, for the pages (the shell provides them; null without).
inline const Context<Tools*> kToolsContext{nullptr};

// Props of the tool panels.
struct ToolProps {
  Tools* tools = nullptr;
  bool operator==(const ToolProps&) const = default;
};

// ---------------------------------------------------------------------------------------------
// Box model

// The used value of a margin or padding: percentages of the containing block's width (the parent's
// width here), auto as 0.
inline f32 used_length(Length l, f32 ref) { return l.kind == LenKind::Fixed ? resolve(l, ref) : 0; }

inline BoxModel box_model(const Element* el, const Document* doc) {
  BoxModel bm;
  if (!el || !el->style) return bm;
  ElementBox eb = element_box(el, doc);
  const LayoutStyle& ls = el->style->layout;
  f32 ref = el->parent ? el->parent->rect.w() : doc->viewport.x;
  for (u32 i = 0; i < 4; i++) {
    bm.m[i] = used_length(ls.margin[i], ref);
    bm.p[i] = used_length(ls.padding[i], ref);
    bm.b[i] = ls.border[i];
  }
  bm.border = eb.border;
  bm.padding = eb.padding;
  bm.margin = {eb.border.x0 - bm.m[SideLeft], eb.border.y0 - bm.m[SideTop], eb.border.x1 + bm.m[SideRight],
               eb.border.y1 + bm.m[SideBottom]};
  bm.content = {eb.padding.x0 + bm.p[SideLeft], eb.padding.y0 + bm.p[SideTop], eb.padding.x1 - bm.p[SideRight],
                eb.padding.y1 - bm.p[SideBottom]};
  if (bm.content.x1 < bm.content.x0) bm.content.x1 = bm.content.x0;
  if (bm.content.y1 < bm.content.y0) bm.content.y1 = bm.content.y0;
  bm.valid = true;
  return bm;
}

// ---------------------------------------------------------------------------------------------
// Inspector

// What the overlay draws: the hovered element while picking, else the element of the tree row under
// the pointer, else the selected one.
inline Element* tools_overlay_target(const Tools* t) {
  if (t->picking && t->hovered) return t->hovered;
  return t->previewed ? t->previewed : t->selected;
}

// The tree row under the pointer shows its element on the page (null: the row was left).
inline void tools_preview(Tools* t, Element* el) {
  if (t->previewed == el) return;
  t->previewed = el;
  t->overlay.notify();
}

inline bool tools_expanded(const Tools* t, const Element* el) {
  for (const Element* e : t->expanded)
    if (e == el) return true;
  return false;
}

inline void tools_set_expanded(Tools* t, const Element* el, bool open) {
  for (u32 i = 0; i < t->expanded.len; i++)
    if (t->expanded[i] == el) {
      if (!open) t->expanded.remove_swap(i);
      t->inspector.notify();
      return;
    }
  if (open) t->expanded.push(el);
  t->inspector.notify();
}

// Selects el (null: nothing) and opens the tree down to it.
inline void tools_select(Tools* t, Element* el) {
  t->selected = el;
  for (Element* a = el ? el->parent : nullptr; a; a = a->parent)
    if (!tools_expanded(t, a)) t->expanded.push(a);
  t->inspector.notify();
  t->overlay.notify();
}

// A press while picking: what it lands on is selected; the press, its release and its click go
// no further (no focus, no button pressed, no text selection), like a browser's element picker.
inline Element* tools_pick_target(Tools* t, const Event& e) {
  Element* el = hit_test(&t->rt->doc, e.pos).el;
  if (el && is_text_node(el)) el = el->parent;
  return el && !in_tool(el) ? el : nullptr;
}

inline void tools_set_picking(Tools* t, bool on);

// The event system consumes the click for this press only. Suppress its release, not a later gesture.
inline void tools_finish_pick(Tools* t, Event& e) {
  if (e.type == EventType::PointerUp) {
    if (e.button != t->picked_button) return;
    e.stop_propagation();
    e.prevent_default();
  }
  for (u32 i = 3; i < IW_COUNT(t->pick_listeners); i++) {
    remove_document_listener(&t->rt->doc, t->pick_listeners[i]);
    t->pick_listeners[i] = 0;
  }
  t->picked_button = platform::MouseButton::None;
}

inline void tools_pick_event(Tools* t, Event& e) {
  switch (e.type) {
    case EventType::PointerMove: {
      Element* el = tools_pick_target(t, e);
      if (el != t->hovered) {
        t->hovered = el;
        t->overlay.notify();
      }
      return;
    }
    case EventType::PointerDown: {
      if (e.target && in_tool(e.target)) return;  // the tools' own buttons work while picking
      Element* el = tools_pick_target(t, e);
      e.stop_propagation();
      e.prevent_default();
      Document* doc = &t->rt->doc;
      consume_press(doc);
      t->picked_button = e.button;
      constexpr EventType end[] = {EventType::PointerUp, EventType::PointerCancel, EventType::PointerDown};
      for (u32 i = 0; i < IW_COUNT(end); ++i)
        t->pick_listeners[3 + i] = add_document_listener(doc, end[i], [t](Event& u) { tools_finish_pick(t, u); }, true);
      t->hovered = nullptr;
      tools_select(t, el);
      tools_set_picking(t, false);
      return;
    }
    case EventType::KeyDown:
      if (e.key == platform::Key::Escape) {
        e.stop_propagation();
        e.prevent_default();
        tools_set_picking(t, false);
      }
      return;
    default:
      return;
  }
}

inline void tools_set_picking(Tools* t, bool on) {
  if (t->picking == on) return;
  t->picking = on;
  Document* doc = &t->rt->doc;
  if (on) {
    t->pick_listeners[0] = add_document_listener(doc, EventType::PointerMove, [t](Event& e) { tools_pick_event(t, e); }, true);
    t->pick_listeners[1] = add_document_listener(doc, EventType::PointerDown, [t](Event& e) { tools_pick_event(t, e); }, true);
    t->pick_listeners[2] = add_document_listener(doc, EventType::KeyDown, [t](Event& e) { tools_pick_event(t, e); }, true);
  } else {
    for (u32 i = 0; i < 3; i++) {
      if (t->pick_listeners[i]) remove_document_listener(doc, t->pick_listeners[i]);
      t->pick_listeners[i] = 0;
    }
    t->hovered = nullptr;
  }
  t->shell.notify();
  t->overlay.notify();
}

// ---------------------------------------------------------------------------------------------
// Event log

inline u32 tools_log_index(const Tools* t, u32 i) {  // i-th oldest entry
  return (t->log_head + kEventLogMax - t->log_count + i) % kEventLogMax;
}

inline void tools_log_event(Tools* t, const Event& e) {
  if (t->log_paused) return;
  if (e.target && in_tool(e.target)) return;
  if (e.type == EventType::PointerMove && !t->log_moves) return;
  if ((e.type == EventType::PointerEnter || e.type == EventType::PointerLeave) && !t->log_hover) return;
  if (e.target && e.target->tag == Tag::Input) {
    const Attr* type = find_attr(e.target, "type");
    if (type && type->value == "password" &&
        (e.type == EventType::KeyDown || e.type == EventType::KeyUp || e.type == EventType::Text ||
         e.type == EventType::Input || e.type == EventType::Change)) return;  // never store password input
  }
  bool repeatable = e.type == EventType::PointerMove || e.type == EventType::Wheel ||
                    (e.type == EventType::KeyDown && e.repeat);
  if (t->log_count && repeatable && e.target && e.target == t->log_last_target) {
    LoggedEvent& last = t->log[(t->log_head + kEventLogMax - 1) % kEventLogMax];
    if (last.type == e.type && last.key == e.key) {
      last.count++;
      last.pos = e.pos;
      last.at = t->rt->now();
      t->events.notify();
      return;
    }
  }
  LoggedEvent& le = t->log[t->log_head];
  le = LoggedEvent{};
  le.type = e.type;
  le.mods = e.mods;
  le.clicks = e.clicks;
  le.button = e.button;
  le.key = e.key;
  le.pos = e.pos;
  le.at = t->rt->now();
  le.seq = ++t->log_seq;
  if (e.target) {
    TextBuf what(le.what, sizeof le.what);
    describe_element(e.target, what);
  }
  if (e.type == EventType::Text || e.type == EventType::Input || e.type == EventType::Change)
    TextBuf(le.text, sizeof le.text).put(e.text);
  t->log_head = (t->log_head + 1) % kEventLogMax;
  if (t->log_count < kEventLogMax) t->log_count++;
  t->log_last_target = e.target;
  t->events.notify();
}

inline void tools_clear_log(Tools* t) {
  t->log_count = 0;
  t->log_epoch = t->rt->now();
  t->log_last_target = nullptr;
  t->events.notify();
}

// Listens to every event type the document dispatches (Scroll is dispatched without one).
inline void tools_set_logging(Tools* t, bool on) {
  Document* doc = &t->rt->doc;
  if (on && !t->log_count) t->log_epoch = t->rt->now();
  for (u32 i = 0; i < (u32)EventType::Count; i++) {
    if ((EventType)i == EventType::Scroll) continue;
    if (on && !t->log_listeners[i]) {
      t->log_listeners[i] = add_document_listener(doc, (EventType)i, [t](Event& e) { tools_log_event(t, e); }, true);
    } else if (!on && t->log_listeners[i]) {
      remove_document_listener(doc, t->log_listeners[i]);
      t->log_listeners[i] = 0;
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Damage flashes

inline bool tools_in_tool_root(const Tools* t, Rect r) {
  for (u32 i = 0; i < t->tool_root_count; i++) {
    Rect p = t->tool_roots[i]->painted;
    if (!p.empty() && r.x0 >= p.x0 && r.y0 >= p.y0 && r.x1 <= p.x1 && r.y1 <= p.y1) return true;
  }
  return false;
}

inline void tools_erase_flashes(Tools* t, bool all);

inline void tools_arm_flash_timer(Tools* t) {
  if (t->flash_timer_set || !t->flash_count) return;
  u64 next = t->flashes[0].until;
  for (u32 i = 1; i < t->flash_count; i++) next = min(next, t->flashes[i].until);
  u64 now = t->rt->now();
  f64 ms = next > now ? (f64)(next - now) * 1e-6 : 0;
  t->flash_timer = t->rt->ui.set_timeout([t] {
    t->flash_timer_set = false;
    tools_erase_flashes(t, false);
  }, ms);
  t->flash_timer_set = true;
}

// Damages the flashes that ended (all: every one) so the next paint draws the page there again.
inline void tools_erase_flashes(Tools* t, bool all) {
  u64 now = t->rt->now();
  u32 kept = 0;
  for (u32 i = 0; i < t->flash_count; i++) {
    Flash f = t->flashes[i];
    if (all || f.until <= now) {
      Rect r = {f.r.x0 - 1, f.r.y0 - 1, f.r.x1 + 1, f.r.y1 + 1};
      paint_damage(&t->rt->doc, r);
      if (t->erasing_count < kFlashMax) t->erasing[t->erasing_count++] = r;
    } else {
      t->flashes[kept++] = f;
    }
  }
  t->flash_count = kept;
  if (all && t->flash_timer_set) {
    t->rt->ui.clear_timer(t->flash_timer);
    t->flash_timer_set = false;
  }
  tools_arm_flash_timer(t);
}

// The HUD's graph of frame times, as quads over its element (device px).
inline void tools_paint_graph(Tools* t, gpu::DrawList* dl) {
  if (!t->hud || !t->hud_graph || !t->frame_count) return;
  f32 s = t->rt->doc.scale;
  Rect g = element_box(t->hud_graph, &t->rt->doc).padding;
  if (g.empty()) return;
  g = {g.x0 * s, g.y0 * s, g.x1 * s, g.y1 * s};
  f32 bw = (g.w() - 2 * s) / (f32)kHudHistory;
  f32 h = g.h() - 2 * s;
  f32 base = g.y1 - s;
  f32 budget = base - h * (16.7f / 33.3f);
  dl->rect({g.x0 + s, floorf(budget), g.x1 - s, floorf(budget) + max(1.0f, floorf(s))}, rgba(0x8080807F));
  for (u32 i = 0; i < t->frame_count; i++) {
    f32 ms = t->frame_ms[(t->frame_head + kHudHistory - t->frame_count + i) % kHudHistory];
    f32 bar = max(s, min(1.0f, ms / 33.3f) * h);
    f32 x = g.x0 + s + (f32)(kHudHistory - t->frame_count + i) * bw;
    Color c = ms < 8 ? rgba(0x22C55ECC) : ms < 16.7f ? rgba(0xF59E0BCC) : rgba(0xEF4444CC);
    dl->rect({floorf(x), floorf(base - bar), floorf(x + bw) - (bw >= 3 ? 1 : 0), floorf(base)}, c);
  }
}

// Runtime::on_paint: the HUD's graph; new damage flashes, then every live flash drawn over the
// frame (device px).
inline void tools_paint(Tools* t, gpu::DrawList* dl) {
  u16 clip = dl->clip;
  dl->clip = 0;
  tools_paint_graph(t, dl);
  dl->clip = clip;
  if (!t->damage) return;
  Document* doc = &t->rt->doc;
  f32 s = doc->scale;
  u64 now = t->rt->now();
  Rect evicted[kFlashMax];
  u32 evicted_count = 0;
  for (const RectI& d : dl->damage) {
    Rect r = {(f32)d.x0 / s, (f32)d.y0 / s, (f32)d.x1 / s, (f32)d.y1 / s};
    bool own = false;
    for (u32 i = 0; i < t->erasing_count && !own; i++) own = overlaps(r, t->erasing[i]);
    if (own || tools_in_tool_root(t, r)) continue;
    if (t->flash_count == kFlashMax) {  // the oldest goes; its erase damage is skipped next frame
      Rect erased = {t->flashes[0].r.x0 - 1, t->flashes[0].r.y0 - 1, t->flashes[0].r.x1 + 1, t->flashes[0].r.y1 + 1};
      paint_damage(doc, erased);
      if (evicted_count < kFlashMax) evicted[evicted_count++] = erased;
      for (u32 i = 1; i < t->flash_count; i++) t->flashes[i - 1] = t->flashes[i];
      t->flash_count--;
    }
    t->flashes[t->flash_count++] = {r, now + kFlashNs};
    t->flashed++;
  }
  t->erasing_count = evicted_count;
  for (u32 i = 0; i < evicted_count; i++) t->erasing[i] = evicted[i];
  if (!t->flash_count) return;
  dl->clip = 0;
  const Color fill = rgba(0xFF2E9A2E), edge = rgba(0xFF2E9AD0);
  f32 w = max(1.0f, floorf(s));
  for (u32 i = 0; i < t->flash_count; i++) {
    Rect r = {t->flashes[i].r.x0 * s, t->flashes[i].r.y0 * s, t->flashes[i].r.x1 * s, t->flashes[i].r.y1 * s};
    dl->rect(r, fill);
    dl->rect({r.x0, r.y0, r.x1, r.y0 + w}, edge);
    dl->rect({r.x0, r.y1 - w, r.x1, r.y1}, edge);
    dl->rect({r.x0, r.y0 + w, r.x0 + w, r.y1 - w}, edge);
    dl->rect({r.x1 - w, r.y0 + w, r.x1, r.y1 - w}, edge);
  }
  dl->clip = clip;
  tools_arm_flash_timer(t);
}

// ---------------------------------------------------------------------------------------------
// Perf HUD

inline void tools_hud_sample(Tools* t) {
  HudSample& s = t->sample;
  if (t->app) {
    s.snap = gallery::take_snapshot(t->app);
  } else {
    s.snap = {};
    s.snap.frame = t->rt->stats;
    s.snap.backend = "headless";
  }
  u64 now = t->rt->now();
  if (!t->ui_memory_at || now - t->ui_memory_at >= kHudUiMemoryNs) {
    s.ui = t->rt->ui.memory();
    t->ui_memory_at = now;
  }
  if (t->timing != StageTiming::Off && s.snap.frame.frame) {
    t->frame_ms[t->frame_head] = (f32)s.snap.frame.total_ms;
    t->frame_head = (t->frame_head + 1) % kHudHistory;
    if (t->frame_count < kHudHistory) t->frame_count++;
  }
  // The graph is drawn over the panel in on_paint: its pixels change with every sample.
  if (t->hud_graph && !t->hud_graph->painted.empty()) paint_damage(&t->rt->doc, t->hud_graph->painted);
  t->hud_signal.notify();
}

// ---------------------------------------------------------------------------------------------
// Frame hooks and switches

// What the inspector panel shows, hashed: the rows of the tree (open elements and their children)
// and the selected element's style and box. A change renders the panel again.
inline u64 tools_inspector_signature(const Tools* t) {
  u64 h = 0x9E3779B97F4A7C15ull;
  auto mix = [&](u64 v) { h = (h ^ v) * 0x100000001B3ull; };
  for (const Element* e : t->expanded) {
    mix((u64)(uintptr_t)e);
    for (const Element* c = e->first; c; c = c->next) {
      mix((u64)(uintptr_t)c);
      mix(c->child_count);
    }
  }
  if (const Element* s = t->selected) {
    mix((u64)(uintptr_t)s->style);
    mix((u64)(uintptr_t)s->classes.ptr);
    mix(s->state);
    Rect r = s->rect;
    u32 bits[4];
    memcpy(bits, &r, sizeof bits);
    for (u32 b : bits) mix(b);
  }
  return h;
}

inline void tools_frame_end(Tools* t) {
  BoxModel bm = box_model(tools_overlay_target(t), &t->rt->doc);
  if (!(bm == t->shown)) {
    t->shown = bm;
    t->overlay.notify();
  }
  if (t->dock && !t->dock_events) {
    u64 sig = tools_inspector_signature(t);
    if (sig != t->inspector_sig) {
      t->inspector_sig = sig;
      t->inspector.notify();
    }
  }
  for (u32 i = 0; i < t->watcher_count; i++) t->watchers[i].fn();
}

inline void tools_element_destroyed(Tools* t, Element* el) {
  if (el == t->hovered) t->hovered = nullptr;
  if (el == t->previewed) t->previewed = nullptr;
  if (el == t->hud_graph) t->hud_graph = nullptr;
  if (el == t->selected) {
    t->selected = nullptr;
    t->inspector.notify();
  }
  if (el == t->log_last_target) t->log_last_target = nullptr;
  for (u32 i = 0; i < t->expanded.len; i++)
    if (t->expanded[i] == el) {
      t->expanded.remove_swap(i);
      break;
    }
  for (u32 i = 0; i < t->tool_root_count; i++)
    if (t->tool_roots[i] == el) {
      t->tool_roots[i] = t->tool_roots[--t->tool_root_count];
      break;
    }
}

inline void tools_set_hud(Tools* t, bool on);
inline void tools_set_damage(Tools* t, bool on);
inline void tools_set_dock(Tools* t, bool open, bool events);

// Keyboard shortcuts (a capture document listener): Ctrl+Shift+C picks an element (the inspector
// opens), Ctrl+Shift+E shows the event log, Ctrl+Shift+D the damage flashes, Ctrl+Shift+H the HUD.
inline void tools_shortcut(Tools* t, Event& e) {
  if ((e.mods & (platform::ModCtrl | platform::ModShift | platform::ModAlt)) != (platform::ModCtrl | platform::ModShift)) return;
  switch (e.key) {
    case platform::Key::C:
      tools_set_dock(t, true, false);
      tools_set_picking(t, !t->picking);
      break;
    case platform::Key::E: tools_set_dock(t, !(t->dock && t->dock_events), true); break;
    case platform::Key::D: tools_set_damage(t, !t->damage); break;
    case platform::Key::H: tools_set_hud(t, !t->hud); break;
    default: return;
  }
  e.stop_propagation();
  e.prevent_default();
}

// Hooks t into rt (and its window, when there is one). t must outlive rt.
inline void tools_attach(Tools* t, Runtime* rt, AppWindow* app = nullptr) {
  t->rt = rt;
  t->app = app;
  rt->options.stage_times = t->timing == StageTiming::On;
  rt->on_frame_start = [t] {
    if (t->hud) tools_hud_sample(t);
  };
  rt->on_paint = [t](gpu::DrawList* dl) { tools_paint(t, dl); };
  rt->on_frame_end = [t] { tools_frame_end(t); };
  t->prev_destroy = rt->doc.on_destroy;
  rt->doc.on_destroy = [t](Element* el) {
    tools_element_destroyed(t, el);
    if (t->prev_destroy) t->prev_destroy(el);
  };
  add_document_listener(&rt->doc, EventType::KeyDown, [t](Event& e) { tools_shortcut(t, e); }, true);
}

inline void tools_set_hud(Tools* t, bool on) {
  if (t->hud == on) return;
  t->hud = on;
  if (t->timing == StageTiming::WithHud) t->rt->options.stage_times = on;
  t->shell.notify();
}

inline void tools_set_damage(Tools* t, bool on) {
  if (t->damage == on) return;
  t->damage = on;
  if (!on) tools_erase_flashes(t, true);
  t->shell.notify();
}

// The dock shows the inspector (events false) or the event log; open false closes it.
inline void tools_set_dock(Tools* t, bool open, bool events) {
  if (t->dock == open && (!open || t->dock_events == events)) return;
  t->dock = open;
  if (open) t->dock_events = events;
  tools_set_logging(t, open && events);
  if (!(open && !events)) tools_set_picking(t, false);
  t->inspector_sig = 0;
  t->shell.notify();
}

// The DPI scale the UI renders at (0: the window's): the window's override, or headless the
// runtime's scale.
inline void tools_set_scale(Tools* t, f32 scale) {
  t->scale = scale;
  if (t->app) t->app->set_scale_override(scale);
  else t->rt->resize(t->rt->doc.viewport, scale > 0 ? scale : 1);
  t->shell.notify();
}

inline u32 tools_add_watcher(Tools* t, Fn<void()> fn) {
  IW_ASSERT(t->watcher_count < Tools::kWatcherMax);
  if (t->watcher_count == Tools::kWatcherMax) return 0;
  t->watchers[t->watcher_count++] = {++t->watcher_ids, fn};
  return t->watcher_ids;
}
inline void tools_remove_watcher(Tools* t, u32 id) {
  for (u32 i = 0; i < t->watcher_count; i++)
    if (t->watchers[i].id == id) {
      t->watchers[i] = t->watchers[--t->watcher_count];
      return;
    }
}

// Calls fn at the end of every frame while the calling component is mounted (fn's captures are
// those of the first render: handles and refs).
inline void use_frame_watcher(Tools* t, Fn<void()> fn, Site site = Site()) {
  HookScope scope(site);
  Fn<void()>* copy = alloc<Fn<void()>>(1);  // the effect captures a pointer to it (this render's region)
  *copy = fn;
  use_effect([t, copy] {
    u32 id = t ? tools_add_watcher(t, *copy) : 0;
    return [t, id] {
      if (t) tools_remove_watcher(t, id);
    };
  });
}

// Registers the element ref points to as a tool panel's root while the calling component shows it
// (shown: whether it renders the root now): damage inside it flashes nothing. Put the ref on the
// root (which carries kToolAttr).
inline Ref<Element*> use_tool_root(Tools* t, bool shown = true, Site site = Site()) {
  HookScope scope(site);
  Ref<Element*> ref = use_ref<Element*>(nullptr);
  use_layout_effect(
      [t, ref] {
        Element* el = ref.get();
        if (el && t->tool_root_count < kToolRootMax) t->tool_roots[t->tool_root_count++] = el;
        return [t, el] {
          for (u32 i = 0; i < t->tool_root_count; i++)
            if (t->tool_roots[i] == el) {
              t->tool_roots[i] = t->tool_roots[--t->tool_root_count];
              return;
            }
        };
      },
      shown);
  return ref;
}

}  // namespace playground
