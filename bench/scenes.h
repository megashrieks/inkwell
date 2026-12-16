#pragma once
// Scenes of the UI benchmarks and of the overhead suite: what real apps show, mounted on a headless
// runtime (ui/runtime.h: the real frame pipeline without a window), with the interactions the
// benchmarks time, and the direct path: the same draw list emitted from precomputed quads, the
// least work any renderer has to do for that frame.
//
//   gallery  the gallery app's page (apps/gallery demos): header, buttons in every variant and
//            size, badges, a card, form controls, separators, a 200-row scroll area
//   list     10k rows in a scroll container (icon, label, trailing text; rows highlight on hover)
//   text     an article of 48 wrapped paragraphs under headings, lists with icons, and a sidebar of
//            30 links with icons
//   deep     a tree 128 levels deep: nested bordered boxes, each with an icon and a label
//
// Interactions (each one input event and one frame, alternating between two states so iterations
// repeat): hover (enter, leave), focus (Tab, Shift+Tab: the focus ring moves), scroll (a wheel notch
// down, up), text (one label changes), theme (dark, light: every element restyles and repaints),
// resize (the viewport alternates between two widths: everything lays out again).
//
// The runtime's clock is fixed (overlay scrollbars never fade, timers never fire), so the work of
// every frame is deterministic and its counters (FrameStats) repeat exactly: the budget tests
// (tests/test_ui_perf.cpp) mount these scenes too.
#include "ui/runtime.h"
#include "ui/components/components.h"
#include "../apps/gallery/badge_demo.h"
#include "../apps/gallery/button_demo.h"
#include "../apps/gallery/card_demo.h"
#include "../apps/gallery/form_demo.h"
#include "../apps/gallery/list_demo.h"

namespace iw::bench {

using namespace iw::ui;

constexpr Classes kSceneLight = "bg-background text-foreground";

// sizeof of the layout module's private per-element cache (unity_ui.inc defines it: memory reports).
usize sizeof_layout_cache();
constexpr Classes kSceneDark = "dark bg-background text-foreground";

// The label of the "one text change" interaction: a component of its own, like a status line.
inline StateHandle<u32> g_ticker;

inline Node* Ticker() {
  StateHandle<u32> n = use_state(0u);
  g_ticker = n;
  return txt("text-sm text-muted-foreground tabular-nums", fmt("Updated %u times", n.get()));
}

// ---- gallery

inline Node* GalleryScene() {
  using namespace gallery;
  return div(
      "flex h-screen flex-col",
      el(Tag::Header, "flex h-14 shrink-0 items-center gap-3 border-b px-6", icon("size-5", icons::Layers),
            txt("text-base font-semibold", "inkwell"), Badge({.variant = BadgeVariant::Secondary}, "inkwell ui gallery"),
            div("flex-1"), component(Ticker),
            Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Icon}, icon("", icons::Moon))
                ->aria("label", "Toggle theme")
                ->test_id("theme")),
      el(Tag::Main, "min-h-0 flex-1 overflow-auto",
            div("mx-auto flex max-w-5xl flex-col gap-12 px-6 py-10",
                   section("Button", "Six variants in every size, with icons.", component(ButtonDemo)),
                   section("Badge", "Labels for status and counts.", component(BadgeDemo)),
                   section("Card", "Header with an action, content and footer.", component(CardDemo)),
                   section("Input, Label, Checkbox, Switch", "Form controls with labels, disabled and invalid states.",
                           component(FormDemo)),
                   section("Separator", "Horizontal and vertical rules.", component(SeparatorDemo)),
                   section("Scroll Area", "200 rows in a scroll container.", component(ListDemo))))
          ->test_id("page"));
}

// ---- list

// Rows of the list scene (tests use fewer: the work of a frame must not depend on it).
inline u32 g_scene_list_rows = 10000;

inline Node* ListScene() {
  return div(
      "flex h-screen flex-col",
      el(Tag::Header, "flex h-12 shrink-0 items-center gap-2 border-b px-4", icon("size-4", icons::GitBranch),
            txt("text-sm font-medium", "Releases"), div("flex-1"), component(Ticker)),
      div("min-h-0 flex-1 overflow-auto p-2",
             repeat(g_scene_list_rows,
                       [&](u32 i) {
                         Node* row = div("flex h-8 items-center gap-2 rounded-sm px-2 text-sm hover:bg-accent "
                                            "hover:text-accent-foreground",
                                            icon("size-4 text-muted-foreground", icons::GitBranch),
                                            txt("", fmt("v1.%u.%u-beta.%u", i / 1000, i / 10 % 100, i % 10)),
                                            txt("ml-auto text-xs text-muted-foreground", fmt("%u days ago", i + 1)))
                                         ->key(i);
                         if (i == 4) row->test_id("row-a");
                         if (i == 5) row->test_id("row-b");
                         return row;
                       }))
          ->test_id("list"));
}

// ---- text

constexpr u32 kSceneSections = 12, kSceneParagraphs = 4, kSceneLinks = 30;

// Deterministic prose: words drawn from a fixed list (Lorem-like, plain English words).
inline Str scene_paragraph(u32 i) {
  static String texts[kSceneSections * kSceneParagraphs];
  String& s = texts[i];
  if (!s.len()) {
    static const char* const kWords[] = {
        "the", "editor", "renders", "every", "block", "with", "its", "own", "layout", "and", "text", "flows", "around",
        "images", "while", "the", "cursor", "moves", "between", "lines", "of", "wrapped", "paragraphs", "so", "that",
        "typing", "feels", "instant", "even", "when", "documents", "grow", "large", "styles", "cascade", "through", "nested",
        "lists", "tables", "and", "quotes", "a", "change", "touches", "only", "what", "it", "must"};
    Rng rng;
    rng.state += i * 7919;
    u32 words = 70 + rng.below(60);
    for (u32 w = 0; w < words; w++) {
      Str word = cstr(kWords[rng.below(IW_COUNT(kWords))]);
      if (w) s.append(' ');
      if (w == 0) {
        char c = (char)(word.ptr[0] - 32);
        s.append(c);
        s.append(sub(word, 1));
      } else {
        s.append(word);
      }
      if (w + 1 < words && rng.below(12) == 0) s.append(',');
    }
    s.append('.');
  }
  return s.str();
}

inline Node* TextScene() {
  static const u32 kIcons[] = {icons::Layers, icons::Mail, icons::Heart, icons::Send, icons::GitBranch, icons::ChevronRight};
  return div(
      "flex h-screen",
      el(Tag::Nav, "flex w-60 shrink-0 flex-col gap-1 overflow-auto border-r p-3",
            repeat(kSceneLinks,
                      [&](u32 i) {
                        Node* link = el(Tag::A,
                                           "flex items-center gap-2 rounded-md px-2 py-1.5 text-sm text-muted-foreground "
                                           "hover:bg-accent hover:text-accent-foreground focus-visible:ring-[3px] "
                                           "focus-visible:ring-ring/50 outline-none",
                                           icon("size-4", kIcons[i % IW_COUNT(kIcons)]), fmt("Chapter %u", i + 1))
                                         ->attr("href", "#")
                                         ->key(i);
                        if (i == 2) link->test_id("link");
                        return link;
                      })),
      el(Tag::Main, "min-w-0 flex-1 overflow-auto",
            el(Tag::Article, "mx-auto flex max-w-3xl flex-col gap-4 px-8 py-10",
                  div("flex items-center justify-between", el(Tag::H1, "text-3xl font-bold tracking-tight", "Field notes"),
                         component(Ticker)),
                  repeat(kSceneSections, [&](u32 s) {
                    return fragment(el(Tag::H2, "mt-6 border-b pb-2 text-2xl font-semibold tracking-tight",
                                        fmt("Section %u", s + 1)),
                                  repeat(kSceneParagraphs,
                                            [&](u32 p) {
                                              return el(Tag::P, "leading-7 text-foreground",
                                                           scene_paragraph(s * kSceneParagraphs + p))
                                                  ->key(p);
                                            }),
                                  el(Tag::Ul, "ml-6 flex flex-col gap-2",
                                        repeat(3,
                                                  [&](u32 k) {
                                                    return el(Tag::Li, "flex items-center gap-2 text-sm",
                                                                 icon("size-4 text-muted-foreground",
                                                                         kIcons[(s + k) % IW_COUNT(kIcons)]),
                                                                 fmt("Point %u of section %u", k + 1, s + 1))
                                                        ->key(k);
                                                  })))
                        ->key(s);
                  })))
          ->test_id("article"));
}

// ---- deep

constexpr u32 kSceneDepth = 128;

inline Node* deep_level(u32 d) {
  if (d == kSceneDepth) return txt("text-sm font-medium", "the deepest leaf")->test_id("leaf");
  return div("flex flex-col gap-0.5 border-l pl-1 hover:bg-accent/40",
                div("flex items-center gap-1 text-xs text-muted-foreground", icon("size-3", icons::ChevronRight),
                       txt("", fmt("level %u", d))),
                deep_level(d + 1));
}

inline Node* DeepScene() {
  return div("flex h-screen flex-col gap-2 overflow-auto p-4", div("flex items-center gap-2", component(Ticker)),
                deep_level(0));
}

// ---------------------------------------------------------------------------------------------
// The runtime with a scene

enum class SceneKind : u8 { Gallery, List, Text, Deep };

inline const char* scene_name(SceneKind k) {
  switch (k) {
    case SceneKind::Gallery: return "gallery";
    case SceneKind::List: return "list";
    case SceneKind::Text: return "text";
    case SceneKind::Deep: return "deep";
  }
  return "?";
}

constexpr u64 kSceneClock = 1'000'000'000;

struct Scene {
  Runtime rt;
  SceneKind kind;
  gpu::Backend* backend = nullptr;  // frames render with it when set (not owned)
  bool dark = false, hovered = false, focused_back = false, scrolled = false, wide = true, ticked = false;
  V2 viewport = {1280, 800};

  explicit Scene(SceneKind k, V2 vp = {1280, 800}) : rt(options()), kind(k), viewport(vp) {
    rt.resize(vp, 1);
    switch (k) {
      case SceneKind::Gallery: rt.mount(GalleryScene); break;
      case SceneKind::List: rt.mount(ListScene); break;
      case SceneKind::Text: rt.mount(TextScene); break;
      case SceneKind::Deep: rt.mount(DeepScene); break;
    }
    iw::ui::detail::replace_root_element_classes(rt.ui, kSceneLight);
  }
  Scene(const Scene&) = delete;
  Scene& operator=(const Scene&) = delete;

  // A frozen clock (frames are deterministic), and transitions and finite animations at their end
  // state at once, as in tests: a scene measures the frame pipeline, not animations (they have
  // benchmarks of their own: bench_anim_*), and a frozen clock would keep transitions running.
  static RuntimeOptions options() {
    RuntimeOptions o;
    o.now = [] { return kSceneClock; };
    o.instant_animations = true;
    return o;
  }

  void frame() { rt.frame(backend); }
  // Frames until nothing is pending (renders scheduled by effects, hover refreshes).
  void settle() {
    for (u32 i = 0; i < 16 && rt.pending(); i++) frame();
  }
  void send(platform::Event e) {
    e.time = kSceneClock;
    rt.input(e);
  }

  // Elements.
  Element* find(Element* el, Str name, Str value) {
    if (const Attr* a = find_attr(el, name); a && a->value == value) return el;
    for (Element* c = el->first; c; c = c->next)
      if (Element* f = find(c, name, value)) return f;
    return nullptr;
  }
  Element* by_id(Str test_id) {
    Element* el = rt.doc.root ? find(rt.doc.root, "data-testid", test_id) : nullptr;
    if (!el) IW_PANIC("scene %s: no element with data-testid=%.*s", scene_name(kind), (int)test_id.len(), test_id.ptr);
    return el;
  }
  V2 center(Element* el) {
    Rect b = element_box(el, &rt.doc).border;
    return {(b.x0 + b.x1) * 0.5f, (b.y0 + b.y1) * 0.5f};
  }
  u32 elements() { return rt.ui.memory().elements; }

  // ---- Interactions: one input and one frame each.
  // What the pointer enters: a button, a row, a link, the deepest leaf.
  Element* hover_target() {
    if (target_) return target_;
    switch (kind) {
      case SceneKind::Gallery: target_ = by_id("hover-target"); break;
      case SceneKind::List: target_ = by_id("row-a"); break;
      case SceneKind::Text: target_ = by_id("link"); break;
      case SceneKind::Deep: target_ = by_id("leaf"); break;
    }
    return target_;
  }
  // Where the pointer goes when it leaves (the list: the next row, so one row enters as one leaves).
  V2 hover_away() {
    if (kind == SceneKind::List) return center(by_id("row-b"));
    Element* t = hover_target();
    Rect b = element_box(t, &rt.doc).border;
    return kind == SceneKind::Deep ? V2{b.x1 + 40, b.y0 - 200} : V2{(b.x0 + b.x1) * 0.5f, b.y1 + 3};
  }
  // The two pointer positions, found once (the hover benchmarks neither scroll nor resize).
  void hover() {
    if (!hover_known_) {
      Element* target = hover_target();
      if (scroll_into_view(target)) settle();  // the deep tree's leaf starts below the viewport
      hover_on_ = center(target);
      hover_off_ = hover_away();
      hover_known_ = true;
    }
    hovered = !hovered;
    send({.kind = platform::EventKind::MouseMove, .pos = hovered ? hover_on_ : hover_off_});
    frame();
  }
  void focus() {
    focused_back = !focused_back;
    u8 mods = focused_back ? 0 : platform::ModShift;
    send({.kind = platform::EventKind::KeyDown, .mods = mods, .key = platform::Key::Tab});
    send({.kind = platform::EventKind::KeyUp, .mods = mods, .key = platform::Key::Tab});
    frame();
  }
  Element* scroller() {
    if (scroller_) return scroller_;
    switch (kind) {
      case SceneKind::Gallery: scroller_ = by_id("page"); break;
      case SceneKind::List: scroller_ = by_id("list"); break;
      case SceneKind::Text: scroller_ = by_id("article"); break;
      case SceneKind::Deep: scroller_ = rt.doc.root->first; break;
    }
    return scroller_;
  }
  void scroll() {
    if (!scroll_known_) {
      scroll_at_ = center(scroller());
      scroll_known_ = true;
    }
    scrolled = !scrolled;
    send({.kind = platform::EventKind::Wheel, .pos = scroll_at_, .wheel = {0, scrolled ? -1.0f : 1.0f}});
    frame();
  }
  // The status label alternates between two texts of the same length (a steady state: no new
  // glyphs, no longer strings).
  void text() {
    ticked = !ticked;
    g_ticker.set(ticked ? 1001u : 1000u);
    frame();
  }
  void theme() {
    dark = !dark;
    iw::ui::detail::replace_root_element_classes(rt.ui, dark ? kSceneDark : kSceneLight);
    frame();
  }
  void resize() {
    wide = !wide;
    rt.resize(wide ? viewport : V2{viewport.x - 360, viewport.y}, 1);
    frame();
  }

 private:
  Element* target_ = nullptr;
  Element* scroller_ = nullptr;
  V2 hover_on_, hover_off_, scroll_at_;
  bool hover_known_ = false, scroll_known_ = false;
};

// ---------------------------------------------------------------------------------------------
// Stage benchmarks: one module of the pipeline on a mounted scene

// Clears the dirty bits a stage left for the later ones, following the dirty child lists like their
// walks do (O(what is dirty)): a stage benchmark then starts every iteration as a frame would.
inline void clear_dirty(Element* el) {
  each_dirty_child(el, 0xFFFF, [](Element* c) { clear_dirty(c); });
  el->dirty = 0;
}

// Sets or clears the hover bit of el and its ancestors up to (not including) stop, the way the events
// module does, marking each element's style dirty.
inline void set_hover(Element* el, Element* stop, bool on) {
  for (Element* e = el; e && e != stop; e = e->parent) {
    if (on) e->state |= StateHover;
    else e->state &= ~(u32)StateHover;
    mark_dirty(e, DirtyStyle);
  }
}

// Every element of a subtree, in tree order.
inline void collect_elements(Element* el, Array<Element*>* out) {
  out->push(el);
  for (Element* c = el->first; c; c = c->next) collect_elements(c, out);
}
// The FrameStats of a frame as per iteration counters of a benchmark (bench/harness.h: Bench::count;
// the stage times in ns, with RuntimeOptions::stage_times).
template<typename B> void count_frame(B& b, const FrameStats& f) {
  b.require_work(f.style.changed || f.layout.runs || f.paint.updated, "the scene should restyle, lay out or repaint");
  b.count("total_ns", f.total_ms * 1e6);
  if (f.timed) {  // RuntimeOptions::stage_times
    b.count("render_ns", f.render_ms * 1e6);
    b.count("style_ns", f.style_ms * 1e6);
    b.count("layout_ns", f.layout_ms * 1e6);
    b.count("paint_ns", f.paint_ms * 1e6);
    b.count("gpu_ns", f.gpu_ms * 1e6);
    b.count("effects_ns", f.effects_ms * 1e6);
  }
  b.count("components", f.render.rendered);
  b.count("reconciled", f.render.touched);
  b.count("style_visited", f.style.visited);
  b.count("style_resolved", f.style.resolved);
  b.count("style_computed", f.style.computed);
  b.count("restyled", f.style.changed);
  b.count("layout_visits", (f64)f.layout.visits);
  b.count("layout_runs", (f64)f.layout.runs);
  b.count("text_measures", (f64)f.layout.text_measures);
  b.count("text_sets", f.text_sets);
  b.count("paint_updated", f.paint.updated);
  b.count("paint_visited", f.paint.visited);
  b.count("quads", f.paint.quads);
  b.count("damage_kpx", (f64)f.paint.damage_px * 1e-3);
  b.count("glyph_rasters", f.glyph_rasters);
  b.count("glyph_lookups", f.glyph_lookups);
  b.count("text_shapes", f.text_shapes);
  b.count("text_lines", f.text_lines);
  b.count("allocs", (f64)f.allocs);
}

// ---------------------------------------------------------------------------------------------
// The direct path

// A frame's draw list, kept so the direct path can emit it again.
struct RecordedFrame {
  Array<gpu::Quad> quads;
  Array<gpu::Batch> batches;
  Array<gpu::Clip> clips;
  Array<gpu::Gradient> gradients;
  Array<RectI> damage;
  Color clear;
  bool transforms = false;
};

inline void record_frame(RecordedFrame* r, const gpu::DrawList& dl) {
  r->quads.clear();
  r->quads.append(dl.quads.data, dl.quads.len);
  r->batches.clear();
  r->batches.append(dl.batches.data, dl.batches.len);
  r->clips.clear();
  r->clips.append(dl.clips.data, dl.clips.len);
  r->gradients.clear();
  r->gradients.append(dl.gradients.data, dl.gradients.len);
  r->damage.clear();
  r->damage.append(dl.damage.data, dl.damage.len);
  r->clear = dl.clear;
  r->transforms = dl.transforms;
}

// The theoretical minimum of a frame: an app that knows every quad of its frame in advance (positions,
// colors, glyph texels, clips and damage precomputed) and emits the same draw list, batch by batch.
inline void emit_direct(gpu::DrawList& dl, const RecordedFrame& r) {
  dl.reset();
  dl.clear = r.clear;
  dl.damage.append(r.damage.data, r.damage.len);
  if (r.clips.len > 1) dl.clips.append(r.clips.data + 1, r.clips.len - 1);  // entry 0 comes with reset
  dl.gradients.append(r.gradients.data, r.gradients.len);
  dl.transforms = r.transforms;
  dl.batches.clear();
  for (u32 k = 0; k < r.batches.len; k++) {
    gpu::Batch b = r.batches[k];
    u32 end = k + 1 < r.batches.len ? r.batches[k + 1].first : r.quads.len;
    b.first = dl.quads.len;
    dl.batches.push(b);
    gpu::Quad* out = dl.quads.push_uninit(end - r.batches[k].first);
    for (u32 i = r.batches[k].first; i < end; i++) *out++ = r.quads[i];
  }
}

inline bool same_frame(const gpu::DrawList& dl, const RecordedFrame& r) {
  auto eq = [](const void* a, const void* b, usize n) { return n == 0 || memcmp(a, b, n) == 0; };
  if (dl.batches.len != r.batches.len) return false;
  for (u32 i = 0; i < dl.batches.len; ++i) {
    const gpu::Batch& a = dl.batches[i];
    const gpu::Batch& b = r.batches[i];
    if (a.first != b.first || a.gray != b.gray || a.image != b.image || a.needs != b.needs) return false;
  }
  return dl.quads.len == r.quads.len && dl.clips.len == r.clips.len &&
         dl.gradients.len == r.gradients.len && dl.damage.len == r.damage.len && dl.clear == r.clear &&
         eq(dl.quads.data, r.quads.data, dl.quads.len * sizeof(gpu::Quad)) &&
         eq(dl.clips.data, r.clips.data, dl.clips.len * sizeof(gpu::Clip)) &&
         eq(dl.gradients.data, r.gradients.data, dl.gradients.len * sizeof(gpu::Gradient)) &&
         eq(dl.damage.data, r.damage.data, dl.damage.len * sizeof(RectI));
}

}  // namespace iw::bench
