// ui runtime: the frame pipeline (render, style, layout with real text, paint, CPU rendering),
// input through the events module, the destroy hook, idle behavior, container query rechecks and
// the window chrome before the first frame.
#include "test.h"
#include "ui/runtime.h"
#include "ui/a11y.h"
#include "ui/overlay.h"
#include "ui/footprint.h"
#include "ui/icons.h"
#include "platform/platform_util.h"
#include "text/text_layout.h"
#include "text/label_store.h"
#include "codec/png.h"
#include "text/positioned_glyph_cache.h"
#include "platform/platform.h"

namespace iw::test_platform {
bool platform_ready(bool skip_without_display);
}

namespace iw::ui::test_runtime {

// A runtime with an offscreen CPU canvas.
struct Rig {
  Runtime rt;
  gpu::Backend* cpu;
  V2i size;
  Array<u8> px;
  explicit Rig(V2 viewport = {400, 300}, f32 scale = 1) {
    cpu = gpu::create_cpu_backend(nullptr);
    rt.resize(viewport, scale);
    size = {(i32)ceilf(viewport.x * scale), (i32)ceilf(viewport.y * scale)};
    cpu->resize(size);
  }
  ~Rig() {
    rt.ui.unmount();  // before the backend: the atlas texture belongs to it
    rt.detach_backend(cpu);
    heap_delete(cpu);
  }
  Rig(const Rig&) = delete;
  Rig& operator=(const Rig&) = delete;
  // Frames until nothing is pending (renders scheduled by effects, hover refreshes).
  u32 settle() {
    u32 n = 0;
    while (rt.pending() && n < 16) {
      rt.frame(cpu);
      n++;
    }
    return n;
  }
  Color pixel(i32 x, i32 y) {
    px.resize((u32)(size.x * size.y * 4));
    IW_CHECK(cpu->read_pixels({0, 0, size.x, size.y}, px.data));
    const u8* p = &px[(u32)((y * size.x + x) * 4)];
    return {p[0], p[1], p[2], p[3]};
  }
  EventResult send(platform::Event e) { return rt.input(e); }
  void click(V2 p) {
    send({.kind = platform::EventKind::MouseMove, .pos = p});
    send({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = p});
    send({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = p});
  }
};

// Elements of a tag in tree order.
void collect(Element* el, Tag tag, Array<Element*>* out) {
  if (el->tag == tag) out->push(el);
  for (Element* c = el->first; c; c = c->next) collect(c, tag, out);
}

Rect window_rect(Element* el) { return element_box(el).border; }
V2 center(Element* el) {
  Rect r = window_rect(el);
  return {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
}

bool near(Color a, Color b, i32 tol = 3) {
  return abs((i32)a.r - (i32)b.r) <= tol && abs((i32)a.g - (i32)b.g) <= tol && abs((i32)a.b - (i32)b.b) <= tol;
}

// ---------------------------------------------------------------------------------------------

static StateHandle<i32> g_count;

TEST(ui_runtime_removed_scroll_record_storage) {
  constexpr u32 count = 10000;
  static StateHandle<u32> phase;
  Rig r;
  r.rt.mount([]() {
    phase = use_state(0u);
    if (phase.get() & 1) return div("");
    Node** nodes = alloc<Node*>(count);
    Str classes = phase.get() == 2 ? Str("overflow-auto") : Str();
    for (u32 i = 0; i < count; ++i) nodes[i] = div(classes)->key(i + 1);
    return div("", Slice<Node*>{nodes, count});
  });
  u64 ordinary_idle = 0;
  for (u32 i = 0; i < 4; ++i) {
    if (i) phase.set(i);
    r.settle();
    u32 records = 0;
    Element* group = r.rt.doc.root->first;
    REQUIRE(group);
    for (Element* e = group->first; e; e = e->next)
      if (e->paint_cache && e->paint_cache->scrolled) ++records;
    REQUIRE_EQ(records, i == 2 ? count : 0u);
    if ((i & 1) == 0) continue;
    REQUIRE(!group->first);
    Footprint f;
    footprint(&r.rt, &f);
    if (i == 1) ordinary_idle = f.paint;
    else {
      if (test::verbose()) printf("  %u removed: ordinary/scroll idle paint bytes %llu/%llu\n", count,
                                  (unsigned long long)ordinary_idle, (unsigned long long)f.paint);
      EXPECT_EQ(f.paint, ordinary_idle);
    }
  }
}

TEST(ui_runtime_table_common_extension_budget) {
  Footprint samples[2];
  for (int pass = 0; pass < 2; ++pass) {
    Rig r({64, 64});
    r.rt.mount(+[](const bool& absolute) -> Node* {
      return div("relative", repeat(1000, [&](u32) {
        return div(absolute ? Str("absolute size-px") : Str("size-px"));
      }));
    }, pass != 0);
    r.settle();
    footprint(&r.rt, &samples[pass]);
  }
  REQUIRE_EQ(samples[1].layout_caches, samples[0].layout_caches);
  u32 extra = samples[1].layout_exts - samples[0].layout_exts;
  REQUIRE(extra >= 1000);  // the absolute boxes and their containing block
  EXPECT_EQ((samples[1].layout - samples[0].layout) / extra, 192u);
}

TEST(ui_runtime_icon_explicit_fill) {
  Rig r({64, 32});
  r.rt.mount([]() -> Node* {
    return div("flex bg-black", icon("size-[24px] text-[#ff0000]", icons::Circle),
                  icon("size-[24px] text-[#ff0000] fill-[#0000ff]", icons::Circle));
  });
  r.settle();
  Array<Element*> leaves;
  collect(r.rt.doc.root, Tag::Icon, &leaves);
  REQUIRE_EQ(leaves.len, 2u);
  REQUIRE_EQ(leaves[1]->style->text.fill, rgb(0x0000ff));
  REQUIRE_EQ(leaves[1]->style->text.stroke, rgb(0xff0000));
  V2 a = center(leaves[0]), b = center(leaves[1]);
  EXPECT_EQ(r.pixel((i32)a.x, (i32)a.y), rgb(0x2e0000));
  EXPECT_EQ(r.pixel((i32)b.x, (i32)b.y), rgb(0x0000ff));
  EXPECT_EQ(r.pixel((i32)b.x, (i32)b.y - 9), rgb(0xff0000));
}

static Str deferred_lines_text;
static StateHandle<u32> deferred_lines_step;

static Node* DeferredLines() {
  deferred_lines_step = use_state(0u);
  const u32 step = deferred_lines_step.get();
  const char* classes = step == 5 ? "block whitespace-pre text-[24px] leading-[32px] text-blue-500" :
                        step == 1 ? "block whitespace-pre text-red-500" : "block whitespace-pre text-blue-500";
  const text::ColorRun run = {0, 1, step == 3 ? rgb(0xFF0000) : rgb(0x0000FF), {}};
  return div("", div("h-[2040px]"), txt(cstr(classes), deferred_lines_text, {&run, 1}));
}

TEST(ui_runtime_deferred_multiline_recolor_reuses_ink) {
  String lines;
  for (u32 i = 1; i < 10000; ++i) lines.append("x\n");
  lines.append("x");
  deferred_lines_text = lines.str();
  Rig r({100, 100});
  r.rt.mount(DeferredLines);
  r.settle();
  Array<Element*> leaves;
  collect(r.rt.doc.root, Tag::Text, &leaves);
  REQUIRE_EQ(leaves.len, 1u);
  Element* leaf = leaves[0];
  REQUIRE(leaf->text_layout);
  REQUIRE_EQ(leaf->text_layout->lines.len, 10000u);
  f32 height = leaf->rect.h();
  for (u32 step = 1; step <= 5; ++step) {
    auto before = iw_test_ink_lines;
    deferred_lines_step.set(step);
    r.settle();
    if (step == 3 || step == 4) {
      REQUIRE(leaf->text_runs() && leaf->text_runs()->len == 1);
      EXPECT_EQ(leaf->text_runs()->data()[0].light, step == 3 ? rgb(0xFF0000) : rgb(0x0000FF));
    }
    if (step < 5) EXPECT_EQ(iw_test_ink_lines - before, 0u);
    else {
      EXPECT(leaf->rect.h() > height);
      EXPECT(iw_test_ink_lines - before >= 10000u);
    }
  }
  deferred_lines_text = {};
}

// One paragraph, bold through runs that change color (steps 1 and 2) or weight (step 3). It sits
// below a 100 px viewport, so paint recomputes its ink lines only when its ink may have changed.
static StateHandle<u32> font_run_step;

static Node* FontRunSteps() {
  font_run_step = use_state(0u);
  const Color red = rgb(0xFF0000), blue = rgb(0x0000FF);
  text::ColorRun runs[3] = {{.from = 0, .to = 15, .light = red, .weight = 700}};
  usize count = 1;
  switch (font_run_step.get()) {
    case 1: runs[0].light = blue; break;
    case 2:  // split by color: bold still covers [0, 15)
      runs[0].to = 4;
      runs[1] = {.from = 4, .to = 9, .light = blue, .weight = 700};
      runs[2] = {.from = 9, .to = 15, .light = red, .weight = 700};
      count = 3;
      break;
    case 3: runs[0].weight = 400; break;
    case 4:  // lines draw over the glyphs
      runs[0].underline = 1;
      runs[0].strike = 1;
      break;
    default: break;
  }
  return div("", div("h-[2040px]"), txt("block whitespace-pre", "Hello\nnew\nworld", {runs, count}));
}

// The text work of the frames a change takes.
struct RunWork {
  u64 ink_lines = 0, sets = 0, shapes = 0, measures = 0;
};
static RunWork font_run_work(Rig& r, u32 step) {
  RunWork w;
  u64 ink = iw_test_ink_lines;
  font_run_step.set(step);
  for (u32 n = 0; r.rt.pending() && n < 16; n++) {
    r.rt.frame(r.cpu);
    w.sets += r.rt.stats.text_sets;
    w.shapes += r.rt.stats.text_shapes;
    w.measures += r.rt.stats.layout.text_measures;
  }
  w.ink_lines = iw_test_ink_lines - ink;
  if (test::verbose())
    printf("  step %u: %llu ink lines, %llu text sets, %llu shapes, %llu measures\n", step, (unsigned long long)w.ink_lines,
           (unsigned long long)w.sets, (unsigned long long)w.shapes, (unsigned long long)w.measures);
  return w;
}

TEST(ui_runtime_run_recolor_stays_paint_only) {
  Rig r({100, 100});
  r.rt.mount(FontRunSteps);
  r.settle();
  RunWork w = font_run_work(r, 1);
  EXPECT_EQ(w.ink_lines, 0u);
  EXPECT_EQ(w.sets, 0u);
  EXPECT_EQ(w.shapes, 0u);
  EXPECT_EQ(w.measures, 0u);
}

TEST(ui_runtime_run_split_by_color_keeps_shaping) {
  Rig r({100, 100});
  r.rt.mount(FontRunSteps);
  r.settle();
  font_run_work(r, 1);
  RunWork w = font_run_work(r, 2);
  Array<Element*> texts;
  collect(r.rt.doc.root, Tag::Text, &texts);
  REQUIRE(texts.len == 1 && texts[0]->text_runs());
  EXPECT_EQ(texts[0]->text_runs()->len, 3u);
  EXPECT_EQ(w.ink_lines, 0u);
  EXPECT_EQ(w.sets, 0u);
  EXPECT_EQ(w.shapes, 0u);
  EXPECT_EQ(w.measures, 0u);
}

TEST(ui_runtime_run_weight_relayouts) {
  Rig r({100, 100});
  r.rt.mount(FontRunSteps);
  r.settle();
  font_run_work(r, 2);
  RunWork w = font_run_work(r, 3);
  EXPECT(w.measures >= 1);
  EXPECT_EQ(w.ink_lines, 3u);  // a weight changes the line extents
  EXPECT_EQ(w.sets, 1u);       // the layout takes the new fonts
  EXPECT_EQ(w.shapes, 1u);
}

// Underline and strike only paint: adding them keeps the lines, the shaping and the ink bounds.
TEST(ui_runtime_run_lines_stay_paint_only) {
  Rig r({100, 100});
  r.rt.mount(FontRunSteps);
  r.settle();
  RunWork w = font_run_work(r, 4);
  EXPECT_EQ(w.ink_lines, 0u);
  EXPECT_EQ(w.sets, 0u);
  EXPECT_EQ(w.shapes, 0u);
  EXPECT_EQ(w.measures, 0u);
}

// The pixel of an area farthest from its background: the glyphs' full-coverage ink.
static Color strongest_ink(Rig& r, Rect area, Color background) {
  r.pixel(0, 0);  // reads the canvas into r.px
  Color best = background;
  i32 best_distance = -1;
  for (i32 y = max(0, (i32)area.y0); y < min(r.size.y, (i32)ceilf(area.y1)); y++)
    for (i32 x = max(0, (i32)area.x0); x < min(r.size.x, (i32)ceilf(area.x1)); x++) {
      const u8* p = &r.px[(u32)((y * r.size.x + x) * 4)];
      i32 distance = abs(p[0] - background.r) + abs(p[1] - background.g) + abs(p[2] - background.b);
      if (distance > best_distance) {
        best_distance = distance;
        best = {p[0], p[1], p[2], p[3]};
      }
    }
  return best;
}

// A run without colors (font fields only) draws in the element's color, alone and next to a
// colored run, in both modes.
TEST(ui_runtime_font_only_run_draws_element_color) {
  for (u32 mode = 0; mode < 2; mode++) {
    bool dark = mode == 1;
    Rig r({200, 80});
    if (dark) r.rt.theme.set_mode(ThemeMode::Dark);
    r.rt.mount([]() -> Node* {
      static constexpr text::ColorRun bold[] = {{.from = 6, .to = 11, .weight = 700}};
      static constexpr text::ColorRun mixed[] = {{.from = 0, .to = 5, .light = rgb(0xFF0000)},
                                                 {.from = 6, .to = 11, .weight = 700}};
      return div("bg-white p-2", txt("block text-[#808080]", "Hello world", {bold, 1}),
                    txt("block text-[#808080]", "Hello world", {mixed, 2}));
    });
    r.settle();
    Array<Element*> texts;
    collect(r.rt.doc.root, Tag::Text, &texts);
    REQUIRE_EQ(texts.len, 2u);
    for (u32 i = 0; i < 2; i++) {
      Rect box = window_rect(texts[i]);
      TextLayout* t = r.rt.text_of(texts[i]);
      auto part = [&](u32 from, u32 to) {
        return Rect{box.x0 + text::text_caret_rect(t, {from}).x0, box.y0, box.x0 + text::text_caret_rect(t, {to}).x0, box.y1};
      };
      Color world = strongest_ink(r, part(6, 11), rgb(0xFFFFFF));
      EXPECTF(near(world, rgb(0x808080), 24), "%s text %u: 'world' ink %02x%02x%02x", dark ? "dark" : "light", i,
              world.r, world.g, world.b);
      if (i == 1) {
        Color hello = strongest_ink(r, part(0, 5), rgb(0xFFFFFF));
        EXPECTF(near(hello, rgb(0xFF0000), 24), "%s: 'Hello' ink %02x%02x%02x", dark ? "dark" : "light", hello.r,
                hello.g, hello.b);
      }
    }
  }
}

// A run's strike and underline reach the screen in the run's color: in "x x" the middle of the
// space, where no glyph draws, has red ink above the baseline and below it.
TEST(ui_runtime_run_lines_draw) {
  Rig r({200, 80});
  r.rt.mount([]() -> Node* {
    static constexpr text::ColorRun lined[] = {{.from = 0, .to = 3, .light = rgb(0xFF0000), .underline = 1, .strike = 1}};
    return div("bg-white p-2", txt("block text-[32px] text-[#808080]", "x x", {lined, 1}));
  });
  r.settle();
  Array<Element*> texts;
  collect(r.rt.doc.root, Tag::Text, &texts);
  REQUIRE_EQ(texts.len, 1u);
  Rect box = window_rect(texts[0]);
  TextLayout* t = r.rt.text_of(texts[0]);
  REQUIRE_EQ(t->lines.len, 1u);
  f32 x0 = box.x0 + text::text_caret_rect(t, {1}).x0, x1 = box.x0 + text::text_caret_rect(t, {2}).x0;
  f32 third = (x1 - x0) / 3, base = roundf(box.y0 + t->lines[0].baseline);
  Color strike = strongest_ink(r, {x0 + third, box.y0, x1 - third, base - 1}, rgb(0xFFFFFF));
  Color under = strongest_ink(r, {x0 + third, base, x1 - third, box.y1}, rgb(0xFFFFFF));
  EXPECTF(near(strike, rgb(0xFF0000), 24), "strike ink %02x%02x%02x", strike.r, strike.g, strike.b);
  EXPECTF(near(under, rgb(0xFF0000), 24), "underline ink %02x%02x%02x", under.r, under.g, under.b);
}

// Labels with the same text, style and font runs share one shaping (the label cache); other font
// runs, or none, never take it. Colors are not in the key.
TEST(text_runs_label_cache_keys_font_runs) {
  Rig r;
  u64 shapes = text::text_work().shapes;
  r.rt.mount([]() -> Node* {
    static constexpr text::ColorRun bold[] = {{.from = 0, .to = 4, .weight = 700}};
    static constexpr text::ColorRun blue_bold[] = {{.from = 0, .to = 4, .light = rgb(0x0000FF), .weight = 700}};
    static constexpr text::ColorRun italic[] = {{.from = 0, .to = 4, .italic = 1}};
    return div("flex flex-col", txt("", "Save", {bold, 1}), txt("", "Save", {blue_bold, 1}), txt("", "Save"),
                  txt("", "Save", {italic, 1}));
  });
  r.settle();
  u64 shaped = text::text_work().shapes - shapes;
  EXPECT_EQ(shaped, 3u);  // bold, plain and italic; blue bold takes the bold shaping
  Array<Element*> texts;
  collect(r.rt.doc.root, Tag::Text, &texts);
  REQUIRE_EQ(texts.len, 4u);
  const u16 weight[] = {700, 700, 0, 0};  // 0: the element's
  for (u32 i = 0; i < 4; i++) {
    TextLayout* t = r.rt.text_of(texts[i]);
    REQUIRE(t && t->glyphs.len == 4);
    const text::TextParams& p = t->params;
    text::FontStyle want = {(text::Generic)p.family, weight[i] ? weight[i] : p.weight, i == 3};
    for (u32 g = 0; g < 4; g++)
      EXPECTF(t->faces[t->glyphs[g].face] == text::fonts_match(t->fonts, want), "label %u glyph %u", i, g);
  }
  if (test::verbose()) printf("  4 Save labels (bold, blue bold, plain, italic): %llu shapes\n", (unsigned long long)shaped);
}

#if IW_DEBUG
// Font fields out of range log the run and render the text without runs, like an invalid range.
TEST(ui_text_runs_invalid_font_fields) {
  static u32 seen;
  seen = 0;
  auto previous = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "run 0 [0,2) for 'ab' has weight 1010; use 0 (the element's), 1..1000 or text::kRunBolder")) seen |= 1;
    if (strstr(msg, "run 0 [0,2) for 'cd' has position 3; use text::RunPosition::Baseline, Sub or Super")) seen |= 2;
    if (strstr(msg, "run 0 [0,2) for 'ef' sets reserved bits; leave ColorRun::reserved at 0")) seen |= 4;
  };
  Rig r;
  r.rt.mount([]() -> Node* {
    text::ColorRun weight{.from = 0, .to = 2, .weight = 1010};
    text::ColorRun position{.from = 0, .to = 2};
    position.position = (text::RunPosition)3;
    text::ColorRun reserved{.from = 0, .to = 2, .reserved = 1};
    return div("", txt("", "ab", {&weight, 1}), txt("", "cd", {&position, 1}),
                  txt("", "ef", {&reserved, 1}));
  });
  r.settle();
  iw_test_log_observer = previous;
  EXPECT_EQ(seen, 7u);
  Array<Element*> texts;
  collect(r.rt.doc.root, Tag::Text, &texts);
  REQUIRE_EQ(texts.len, 3u);
  for (Element* el : texts) EXPECT(!el->text_runs());
}
#endif

TEST(ui_runtime_list_text_first_measure_allocations) {
  Runtime rt;
  Style style;
  constexpr u32 count = 256;
  Element labels[count];
  char names[count][20];
  for (u32 i = 0; i < count; ++i) {
    snprintf(names[i], sizeof names[i], "Row %03u", i);
    labels[i].text = cstr(names[i]);
    labels[i].tag = Tag::Text;
    labels[i].style = &style;
    labels[i].rect = {0, 0, 200, 30};
  }
  rt.measure_text(labels, kMaxContent);  // warm fonts and shaping scratch
  u64 before = heap_alloc_count();
  for (u32 i = 1; i < count; ++i) {
    rt.measure_text(labels + i, kMaxContent);
    rt.text_ink(labels + i);
  }
  u64 allocations = heap_alloc_count() - before;
  EXPECTF(allocations <= count + 32, "%llu allocations for 255 measured labels", (unsigned long long)allocations);
  if (test::verbose()) printf("  first measure + ink: %llu allocations for 255 labels\n", (unsigned long long)allocations);
  for (Element& el : labels) text::text_layout_free(el.text_layout);
}

TEST(ui_runtime_list_text_reuses_shaping_not_lines) {
  Runtime rt;
  Style style;
  Element labels[3];
  for (Element& el : labels) {
    el.text = "Edit this label";
    el.tag = Tag::Text;
    el.style = &style;
  }
  u64 before = text::text_work().shapes;
  auto wide = rt.measure_text(labels, kMaxContent);
  rt.measure_text(labels + 1, 8);
  EXPECT_EQ(text::text_work().shapes - before, 1u);
  labels[0].text = "Changed";  // invalidates the run before the owner is shaped again
  rt.text_of(labels);
  auto again = rt.measure_text(labels + 2, kMaxContent);
  EXPECT_EQ(again.size.x, wide.size.x);
  EXPECT_EQ(labels[1].text_layout->text.str(), labels[2].text_layout->text.str());
  text::text_layout(labels[1].text_layout, 8);
  text::text_layout(labels[2].text_layout, 200);
  EXPECT(labels[1].text_layout->lines.len > labels[2].text_layout->lines.len);
  for (Element& el : labels) text::text_layout_free(el.text_layout);
}

TEST(ui_runtime_list_text_external_elements_outlive_runtime) {
  Style style;
  Element labels[2];
  {
    Runtime rt;
    for (Element& el : labels) {
      el.text = "Ready";
      el.tag = Tag::Text;
      el.style = &style;
      rt.measure_text(&el, kMaxContent);
    }
  }
  text::text_layout_free(labels[0].text_layout);
  text::text_layout(labels[1].text_layout, 80);
  EXPECT_EQ(labels[1].text_layout->lines.len, 1u);
  text::text_layout_free(labels[1].text_layout);
}

Node* CounterApp() {
  g_count = use_state(0);
  return div("flex flex-col items-start gap-4 p-6",
                el(Tag::Button, "inline-flex h-9 items-center rounded-md bg-primary px-4 text-sm font-medium text-primary-foreground",
                      fmt("Clicked %d", g_count.get()))
                    ->on_click([] { g_count.set(g_count.get() + 1); }),
                txt("text-sm text-muted-foreground", "Some text"));
}

TEST(ui_runtime_hit_cache_follows_inert_without_repaint) {
  static StateHandle<bool> inert;
  Rig r;
  r.rt.mount([]() {
    inert = use_state(false);
    Node* group = div("h-16 w-16", el(Tag::Button, "h-12 w-12"));
    if (inert.get()) group->attr("inert", "");
    return div("h-24 w-24", group);
  });
  r.settle();
  Array<Element*> buttons;
  collect(r.rt.doc.root, Tag::Button, &buttons);
  REQUIRE_EQ(buttons.len, 1u);
  Element* button = buttons[0];
  V2 p = center(button);
  r.send({.kind = platform::EventKind::MouseMove, .pos = p});
  EXPECT(hit_test(&r.rt.doc, p).el == button);
  inert.set(true);
  r.rt.ui.render();
  EXPECT(hit_test(&r.rt.doc, p).el == button->parent->parent);
  inert.set(false);
  r.rt.ui.render();
  EXPECT(hit_test(&r.rt.doc, p).el == button);
}

TEST(ui_runtime_frame_lays_out_and_paints_text) {
  Rig r;
  r.rt.mount(CounterApp);
  EXPECT(r.rt.pending());
  r.rt.frame(r.cpu);
  EXPECT(r.rt.stats.rendered);
  EXPECT(r.rt.stats.paint.full);
  Array<Element*> buttons;
  collect(r.rt.doc.root, Tag::Button, &buttons);
  REQUIRE_EQ(buttons.len, 1);
  Element* b = buttons[0];
  // h-9, padding 16 on each side around text measured by the real font: the text node's width.
  Element* label = b->first;
  REQUIRE(label && label->tag == Tag::Text && label->text_layout);
  EXPECT_EQ(b->rect.h(), 36);
  EXPECT_NEAR(b->rect.w(), 32 + text::text_max_content(label->text_layout), 0.01);
  EXPECT_NEAR(label->rect.w(), text::text_max_content(label->text_layout), 0.01);
  EXPECT_EQ(window_rect(b).x0, 24);  // p-6
  // The button's background is the primary color; its text drew lighter pixels inside it.
  Color primary = b->style->background;
  EXPECT(near(r.pixel((i32)window_rect(b).x0 + 3, (i32)window_rect(b).y0 + 3), primary));
  u32 light = 0;
  Rect lr = window_rect(label);
  for (i32 y = (i32)lr.y0; y < (i32)lr.y1; y++)
    for (i32 x = (i32)lr.x0; x < (i32)lr.x1; x++) light += r.pixel(x, y).r > primary.r + 60;
  EXPECT(light > 20);
  // Settled: nothing pending, no timer, and a frame now draws nothing.
  r.settle();
  EXPECT(!r.rt.pending());
  EXPECT_EQ(r.rt.wake_at(), 0);
  r.rt.frame(r.cpu);
  EXPECT(!r.rt.stats.rendered);
  EXPECT_EQ(r.rt.stats.style.visited, 0);
  EXPECT_EQ(r.rt.stats.layout.visits, 0);
}

TEST(ui_runtime_backend_handoff_reemits_without_rebuilding_geometry) {
  Rig r;
  r.rt.mount(CounterApp);
  r.settle();
  r.pixel(0, 0);
  Array<u8> before;
  before.append(r.px.data, r.px.len);
  heap_delete(r.cpu);
  r.cpu = gpu::create_cpu_backend(nullptr);
  r.cpu->resize(r.size);
  r.rt.backend_changed();
  r.rt.frame(r.cpu);
  EXPECT(r.rt.stats.paint.full);
  EXPECT_EQ(r.rt.stats.paint.updated, 0u);
  r.pixel(0, 0);
  EXPECT(memcmp(before.data, r.px.data, before.len) == 0);
}

TEST(ui_runtime_click_renders_the_change) {
  Rig r;
  r.rt.mount(CounterApp);
  r.settle();
  Array<Element*> buttons;
  collect(r.rt.doc.root, Tag::Button, &buttons);
  Element* b = buttons[0];
  u32 requests = 0;
  u32* rq = &requests;
  r.rt.request_frame = [rq] { (*rq)++; };
  r.click(center(b));
  EXPECT_EQ(g_count.get(), 1);
  EXPECT(r.rt.pending());
  EXPECT_EQ(requests, 1);  // the handler's state set (the host also requests from EventResult::handled)
  EXPECT(b->state & StateHover);
  EXPECT(r.rt.doc.focus == b);
  r.rt.frame(r.cpu);
  EXPECT_EQ(b->first->text, "Clicked 1");
  EXPECT(r.rt.stats.text_sets > 0 && r.rt.stats.layout.runs > 0);  // the new label measured and laid out
  EXPECT(r.rt.stats.render.rendered == 1);
  EXPECT(r.rt.stats.paint.damage_rects > 0 && !r.rt.stats.paint.full);
  // A state set outside input (a timer, an effect, a task) asks the host for a frame.
  g_count.set(5);
  EXPECT_EQ(requests, 2);
  r.settle();
  EXPECT_EQ(b->first->text, "Clicked 5");
}

// Text nodes are never targets: a click on the button's text clicks the button, whose handler
// sees itself as the target.
static Element* g_target = nullptr;

Node* TargetApp() {
  return div("p-4", el(Tag::Button, "h-10 px-6", "Press me")->on_click([](Event& e) { g_target = e.target; }));
}

TEST(ui_runtime_text_nodes_are_not_targets) {
  Rig r;
  r.rt.mount(TargetApp);
  r.settle();
  Array<Element*> buttons;
  collect(r.rt.doc.root, Tag::Button, &buttons);
  Element* b = buttons[0];
  g_target = nullptr;
  r.click(center(b->first));  // on the text
  EXPECT(g_target == b);
  EXPECT(r.rt.doc.hover == b);
  EXPECT(r.rt.cursor == platform::Cursor::Arrow);  // text inside a button keeps the arrow
}

static StateHandle<bool> g_shown;
static u32 g_leaves = 0;

Node* RemovableApp() {
  g_shown = use_state(true);
  return div("h-40 p-4",
                g_shown.get() ? el(Tag::Button, "h-10 px-4", "Remove me")
                                    ->on_click([] { g_shown.set(false); })
                                    ->on_pointer_leave([] { g_leaves++; })
                              : nullptr);
}

TEST(ui_runtime_destroy_hook_releases_and_moves_hover) {
  Rig r;
  r.rt.mount(RemovableApp);
  r.settle();
  Array<Element*> buttons;
  collect(r.rt.doc.root, Tag::Button, &buttons);
  Element* b = buttons[0];
  Element* box = b->parent;
  REQUIRE(b->first->text_layout);
  g_leaves = 0;
  r.click(center(b));
  EXPECT(r.rt.doc.focus == b);
  r.settle();
  EXPECT(!g_shown.get());
  EXPECT_EQ(g_leaves, 1);  // what got PointerEnter got its PointerLeave
  EXPECT(r.rt.doc.hover == box && (box->state & StateHover));
  EXPECT(!r.rt.doc.focus && !(box->state & StateFocusWithin));
  // Its pixels were repainted: the background shows where the button was.
  Color bg = r.rt.doc.root->style->background;
  EXPECT(near(r.pixel(30, 30), bg));
}

TEST(ui_runtime_ordinary_labels_release_all_non_slab_storage) {
  static StateHandle<bool> shown;
  Rig r;
  r.rt.mount(+[]() {
    shown = use_state(true);
    if (!shown.get()) return div("");
    return div("", txt("", "Profile"), txt("", "Billing"), txt("", "Settings"),
                  txt("", "Share"), txt("", "Help"), txt("", "Log out"));
  });
  r.settle();
  Footprint f;
  footprint(&r.rt, &f);
  REQUIRE_EQ(f.text_layouts, 6u);
  shown.set(false);
  r.settle();
  footprint(&r.rt, &f);
  EXPECT_EQ(f.text_layouts, 0u);
  const auto& store = *r.rt.label_store;
  EXPECT_EQ(store.pool.in_use, 0u);
  EXPECT_EQ(f.text, sizeof(store) + store.pool.reserved + store.pool.chunks.cap * sizeof(*store.pool.chunks.data));
}

TEST(ui_runtime_root_classes_switch_the_theme) {
  Rig r;
  r.rt.mount(CounterApp);
  r.settle();
  Color light = r.pixel(5, 5);
  r.rt.theme.set_mode(ThemeMode::Dark);
  EXPECT(r.rt.pending());
  r.rt.frame(r.cpu);
  EXPECT(r.rt.stats.paint.full);  // the canvas color changed
  Color dark = r.pixel(5, 5);
  EXPECT(dark.r < 40 && light.r > 200);
  Array<Element*> buttons;
  collect(r.rt.doc.root, Tag::Button, &buttons);
  EXPECT(near(buttons[0]->style->background, rgb(0x3b82f6), 8));  // dark primary
}

// A window about to appear: update_chrome resolves the root alone (nothing is rendered before the
// first frame) and reports the chrome, which the first frame then has no reason to report again.
TEST(ui_runtime_chrome_before_the_first_frame) {
  Rig r;
  u32 reports = 0;
  platform::WindowChrome seen;
  u32* rp = &reports;
  platform::WindowChrome* sp = &seen;
  r.rt.on_chrome = [rp, sp](const platform::WindowChrome& c) {
    (*rp)++;
    *sp = c;
  };
  r.rt.mount(CounterApp);
  r.rt.theme.set_mode(ThemeMode::System);
  r.rt.set_system_theme({.dark = true});
  r.rt.update_chrome();
  EXPECT_EQ(reports, 1);
  EXPECT(seen.dark && seen == r.rt.chrome);
  EXPECT_EQ(seen.caption, rgb(0x09090b));
  EXPECT_EQ(seen.text, rgb(0xfafafa));
  EXPECT(r.rt.doc.root->style && !r.rt.doc.root->first);
  r.settle();
  EXPECT_EQ(reports, 1);
  EXPECT(near(r.pixel(5, 5), rgb(0x09090b)));
}

// A root resolved by update_chrome before the first frame still starts its own keyframe animation
// in that frame, as a root resolved by the frame does.
TEST(ui_runtime_root_animation_after_an_early_chrome) {
  Rig r;
  r.rt.mount(CounterApp);
  r.rt.theme.set_root_classes("animate-pulse");
  r.rt.update_chrome();
  EXPECT(r.rt.chrome_reported);
  r.settle();
  EXPECT_EQ(r.rt.stats.anim.animations, 1);
}

// A query container resized by layout restyles its dependents in the same frame.
Node* ContainerApp() {
  return div("@container w-full", div("h-4 bg-red-500 @md:bg-blue-500")->test_id("probe"));
}

TEST(ui_runtime_container_queries_follow_the_layout) {
  Rig r({300, 100});
  r.rt.mount(ContainerApp);
  r.settle();
  Element* probe = r.rt.doc.root->first->first;
  Color red = probe->style->background;
  r.rt.resize({600, 100}, 1);  // @md: the container is 448 px or wider
  r.rt.frame(r.cpu);
  EXPECT(!(probe->style->background == red));
  EXPECT(near(r.pixel(10, 2), probe->style->background));
  r.rt.resize({300, 100}, 1);
  r.rt.frame(r.cpu);
  EXPECT(probe->style->background == red);
}

TEST(ui_scrollbar_query_percentage_padding) {
  Rig r({100, 100});
  r.rt.mount([]() {
    return div("@container w-[100px] overflow-auto scrollbar-gutter-stable px-[10%]",
                  div("h-px @[70px]:h-[2px] @[71px]:w-[1px]"));
  });
  r.settle();
  Element* probe = r.rt.doc.root->first->first;
  EXPECT_EQ(probe->rect.w(), 70.f);
  EXPECT_EQ(probe->rect.h(), 2.f);
  r.rt.resize({150, 100}, 1);
  r.settle();
  EXPECT_EQ(probe->rect.w(), 60.f);
  EXPECT_EQ(probe->rect.h(), 1.f);
}

TEST(ui_runtime_inline_query_percentage_padding) {
  Rig r({100, 100});
  r.rt.mount([]() {
    return div("", div("inline @container px-[10%]",
                             div("inline-block w-[calc(100px-20%)] h-px bg-black @[90px]:bg-white")));
  });
  r.settle();
  Element* box = r.rt.doc.root->first->first;
  Element* probe = box->first;
  EXPECT_EQ(box->rect.w(), 100.f);
  EXPECT_EQ(probe->rect.w(), 80.f);
  EXPECT_EQ(probe->style->background, rgb(0x000000));
  // Only the padding basis changes the query width: the inline border box stays 100 px.
  r.rt.resize({50, 100}, 1);
  r.settle();
  EXPECT_EQ(box->rect.w(), 100.f);
  EXPECT_EQ(probe->rect.w(), 90.f);
  EXPECT_EQ(probe->style->background, rgb(0xffffff));
}

static StateHandle<bool> query_padding;

TEST(ui_runtime_query_width_horizontal_padding) {
  Rig r;
  r.rt.mount([]() {
    query_padding = use_state(false);
    return div(query_padding.get() ? Str("@container w-[100px] pl-[20px]") : Str("@container w-[100px]"),
                  div("h-px bg-black @[90px]:bg-white"));
  });
  r.settle();
  Element* box = r.rt.doc.root->first;
  EXPECT_EQ(box->first->style->background, rgb(0xffffff));
  iw_test_query_width_settlements = 0;
  query_padding.set(true);
  r.rt.frame(r.cpu);
  EXPECT_EQ(box->rect.w(), 100.f);
  EXPECT_EQ(detail::layout_query_width(box), 80.f);
  EXPECT_EQ(iw_test_query_width_settlements, 1u);
  EXPECT_EQ(box->first->style->background, rgb(0x000000));
}

static StateHandle<bool> query_inline;

template<bool BothEdges> static void check_block_inline_block_width() {
  Rig r({120, 100});
  // Match the inline font box plus gutters: a resize would incidentally refresh the scrollport.
  r.rt.layout_ctx.font_metrics = [](const TextStyle&) { return StrutMetrics{8, 2}; };
  r.rt.mount([]() {
    query_inline = use_state(BothEdges);
    Str classes = BothEdges ? Str("block @container w-[100px] h-[30px] overflow-auto scrollbar-gutter-stable")
                            : Str("block @container w-[100px] h-[20px] overflow-auto scrollbar-gutter-stable");
    if (query_inline.get())
      classes = BothEdges ? Str("inline @container overflow-auto scrollbar-gutter-both")
                          : Str("inline @container overflow-auto scrollbar-gutter-stable scrollbar-w-5");
    return div("", div(classes, div("inline-block w-[80px] h-px bg-black @[85px]:bg-white")));
  });
  r.rt.frame(r.cpu);
  Element* box = r.rt.doc.root->first->first;
  auto check = [&](f32 width, Color color) {
    EXPECT_EQ(box->rect.w(), 100.f);
    EXPECT_EQ(box->rect.h(), BothEdges ? 30.f : 20.f);
    EXPECT_EQ(detail::layout_query_width(box), width);
    EXPECT_EQ(box->first->style->background, color);
  };
  if constexpr (BothEdges) {
    check(80, rgb(0x000000));  // first inline placement, without a previous block's scroll state
    query_inline.set(false);
    r.rt.frame(r.cpu);
  }
  check(90, rgb(0xffffff));
  query_inline.set(true);
  r.rt.frame(r.cpu);
  check(80, rgb(0x000000));
  query_inline.set(false);
  r.rt.frame(r.cpu);
  check(90, rgb(0xffffff));
}

TEST(ui_runtime_query_width_block_inline_block) { check_block_inline_block_width<false>(); }

TEST(ui_runtime_query_width_inline_both_edges) { check_block_inline_block_width<true>(); }

TEST(ui_runtime_query_width_inline_overflow_visible) {
  Rig r({120, 100});
  r.rt.layout_ctx.font_metrics = [](const TextStyle&) { return StrutMetrics{8, 2}; };
  r.rt.mount([]() {
    query_inline = use_state(false);
    Str classes = query_inline.get() ? Str("inline @container overflow-visible scrollbar-gutter-stable")
                                     : Str("block @container w-[100px] h-[10px] overflow-auto scrollbar-gutter-stable");
    return div("", div(classes, div("inline-block w-[100px] h-px bg-black @[95px]:bg-white")));
  });
  auto check = [&](bool visible) {
    r.rt.frame(r.cpu);
    Element* box = r.rt.doc.root->first->first;
    EXPECT_EQ(box->rect.w(), 100.f);
    EXPECT_EQ(box->rect.h(), 10.f);
    EXPECT_EQ(box->gutters, visible ? 0 : (GutterRight | GutterBottom));
    EXPECT_EQ(detail::layout_query_width(box), visible ? 100.f : 90.f);
    EXPECT_EQ(box->first->style->background, visible ? rgb(0xffffff) : rgb(0x000000));
  };
  check(false);
  query_inline.set(true);
  check(true);
  query_inline.set(false);
  check(false);
}

TEST(ui_runtime_nested_query_reaches_last_dependent) {
  Rig r({100, 100});
  r.rt.mount([]() {
    return div("@container w-[100px]",
                  div("@container w-[100px] @[80px]:px-[20px]",
                         div("@container w-[100px] @[80px]:px-[20px]", div("h-px bg-black @[80px]:bg-white"))));
  });
  r.rt.frame(r.cpu);
  Element* probe = r.rt.doc.root->first->first->first->first;
  EXPECT_EQ(probe->rect.w(), 100.f);
  EXPECT_EQ(probe->style->background, rgb(0xffffff));
}

TEST(ui_runtime_query_feedback_remains_bounded) {
  Rig r({100, 100});
  r.rt.mount([]() {
    return div("", div("@container inline", div("inline-block h-px w-[100px] @[80px]:w-[40px]")));
  });
  r.rt.frame(r.cpu);
  EXPECT_EQ(r.rt.stats.style.passes, 3u);  // ordinary cascade, then two attempts at this single-container cycle
  EXPECT(!r.rt.pending());
}

TEST(ui_runtime_query_feedback_ignores_unrelated_nesting) {
  Rig r({100, 100});
  r.rt.mount([]() {
    return div("", div("@container inline", div("inline-block h-px w-[100px] @[80px]:w-[40px]")),
                  div("@container", div("@container", div("@container", div("h-px @[80px]:bg-white")))));
  });
  r.rt.frame(r.cpu);
  EXPECT_EQ(r.rt.stats.style.passes, 3u);
  EXPECT(!r.rt.pending());
}

// The 100/40px loop stops at the same width whether or not an unrelated branch settles beside it
// (the branch takes rounds (O=100, I=100), (I=60) while the loop alternates).
TEST(ui_runtime_query_feedback_isolated_from_settling_branch) {
  f32 alone;
  {
    Rig r({100, 100});
    r.rt.mount([]() {
      return div("", div("@container inline", div("inline-block h-px w-[100px] @[80px]:w-[40px]")));
    });
    r.rt.frame(r.cpu);
    alone = r.rt.doc.root->first->first->rect.w();
  }
  Rig r({100, 100});
  r.rt.mount([]() {
    return div("", div("@container inline", div("inline-block h-px w-[100px] @[80px]:w-[40px]")),
                  div("@container w-[100px]",
                         div("@container w-[100px] @[80px]:px-[20px]", div("h-px bg-black @[80px]:bg-white"))));
  });
  r.rt.frame(r.cpu);
  Element* loop = r.rt.doc.root->first->first;
  EXPECT_EQ(alone, 100.f);
  EXPECT_EQ(loop->rect.w(), alone);
  EXPECT_EQ(loop->next->first->first->style->background, rgb(0x000000));  // the branch settled: I is 60px
  EXPECT(!r.rt.pending());
}

// A returns to 100px with the same outside inputs, but B below it moved meanwhile (10, 50, 100px):
// that is progress, not a cycle. The fixed point: P is 60px under the 100px A, beside Q at 100px.
TEST(ui_runtime_query_cycle_sees_nested_changes) {
  Rig r({300, 100});
  r.rt.mount([]() {
    return div("", div("@container inline-block", div("h-px w-[100px] @[80px]:w-[60px]"),
                             div("@container inline-block", div("h-px w-[10px] @[10px]:w-[50px] @[50px]:w-[100px]"))));
  });
  r.rt.frame(r.cpu);
  Element* a = r.rt.doc.root->first->first;
  EXPECT_EQ(a->rect.w(), 100.f);
  EXPECT_EQ(a->first->rect.w(), 60.f);
  EXPECT_EQ(a->first->next->first->rect.w(), 100.f);
  EXPECT(!r.rt.pending());
}

TEST(ui_runtime_query_converges_through_gutter) {
  Rig r({100, 100});
  r.rt.mount([]() {
    return div("@container w-[100px] h-[100px] overflow-auto scrollbar-gutter-auto",
                  div("@container w-[100px] @[95px]:px-[20px]",
                         div("h-px @[50px]:h-[120px] bg-black @[80px]:bg-white")));
  });
  r.rt.frame(r.cpu);
  Element* leaf = r.rt.doc.root->first->first->first;
  EXPECT_EQ(leaf->rect.w(), 100.f);
  EXPECT_EQ(leaf->rect.h(), 120.f);
  EXPECT_EQ(leaf->style->background, rgb(0xffffff));
}

static StateHandle<bool> query_widen_sibling;

TEST(ui_runtime_query_propagates_through_sibling_gutter) {
  Rig r({100, 100});
  r.rt.mount([]() {
    query_widen_sibling = use_state(false);
    return div("w-[100px] h-[100px] overflow-auto scrollbar-gutter-auto",
                  div(query_widen_sibling.get() ? Str("@container w-[80px]") : Str("@container w-[70px]"),
                         div("@container w-[80px] @[80px]:px-[10px]", div("h-[120px] @[70px]:h-px"))),
                  div("@container w-full", div("h-px bg-black @[95px]:bg-white")));
  });
  r.settle();
  Element* probe = r.rt.doc.root->first->first->next->first;
  EXPECT_EQ(probe->style->background, rgb(0xffffff));
  query_widen_sibling.set(true);
  r.rt.frame(r.cpu);
  EXPECT_EQ(probe->rect.w(), 90.f);
  EXPECT_EQ(probe->style->background, rgb(0x000000));
}

static StateHandle<u32> query_role_step;

TEST(ui_runtime_query_role_reactivation_uses_current_width) {
  Rig r;
  r.rt.mount([]() {
    query_role_step = use_state(0u);
    u32 step = query_role_step.get();
    const Str classes[] = {"@container w-[100px]", "w-[100px]", "w-[160px]", "@container w-[160px]"};
    return div(classes[step], div(step == 3 ? Str("h-px bg-black @[120px]:bg-white") : Str("h-px bg-black")),
                  div("h-px bg-black @[80px]:bg-white"));
  });
  r.settle();
  Element* box = r.rt.doc.root->first;
  EXPECT_EQ(box->first->next->style->background, rgb(0xffffff));
  query_role_step.set(1);
  r.settle();
  EXPECT_EQ(box->first->next->style->background, rgb(0x000000));
  query_role_step.set(2);
  r.settle();
  EXPECT_EQ(box->rect.w(), 160.f);
  query_role_step.set(3);
  r.settle();
  EXPECT_EQ(box->first->style->background, rgb(0xffffff));
  EXPECT_EQ(box->first->next->style->background, rgb(0xffffff));
}

TEST(ui_runtime_query_first_settled_zero) {
  Rig r;
  r.rt.mount([]() {
    query_role_step = use_state(0u);
    bool active = query_role_step.get() != 0;
    return div(active ? Str("@container w-0") : Str("w-[100px]"),
                  div(active ? Str("h-px bg-black @[50px]:bg-white") : Str("h-px bg-black")));
  });
  r.settle();
  Element* box = r.rt.doc.root->first;
  EXPECT_EQ(box->rect.w(), 100.f);
  query_role_step.set(1);
  r.settle();
  EXPECT_EQ(box->rect.w(), 0.f);
  EXPECT_EQ(box->first->style->background, rgb(0x000000));
}

// Renaming an active container at the same width rebinds its descendants' named queries.
TEST(ui_runtime_query_container_rename) {
  Rig r({100, 100});
  r.rt.mount([]() {
    query_role_step = use_state(0u);
    return div(query_role_step.get() ? Str("@container/panel w-[100px]") : Str("@container/card w-[100px]"),
                  div("h-px bg-black @[80px]/card:bg-white"), div("h-px bg-black @[85px]/panel:bg-white"));
  });
  r.settle();
  Element* box = r.rt.doc.root->first;
  EXPECT_EQ(box->first->style->background, rgb(0xffffff));
  EXPECT_EQ(box->first->next->style->background, rgb(0x000000));
  query_role_step.set(1);
  r.rt.frame(r.cpu);
  EXPECT_EQ(box->rect.w(), 100.f);
  EXPECT_EQ(box->first->style->background, rgb(0x000000));
  EXPECT_EQ(box->first->next->style->background, rgb(0xffffff));
}

// Renaming the nearer of two same-named containers binds the query to the outer one.
TEST(ui_runtime_query_nested_container_rename) {
  Rig r({700, 100});
  r.rt.mount([]() {
    query_role_step = use_state(0u);
    return div("@container/card w-[600px]",
                  div(query_role_step.get() ? Str("@container/panel w-[200px]") : Str("@container/card w-[200px]"),
                         div("h-px bg-black @[400px]/card:bg-white")));
  });
  r.settle();
  Element* probe = r.rt.doc.root->first->first->first;
  EXPECT_EQ(probe->style->background, rgb(0x000000));
  query_role_step.set(1);
  r.rt.frame(r.cpu);
  EXPECT_EQ(probe->style->background, rgb(0xffffff));
}

static StateHandle<bool> grow_gutter_sibling;

TEST(ui_runtime_query_ignores_provisional_gutter_width) {
  Rig r({100, 100});
  r.rt.mount([]() {
    grow_gutter_sibling = use_state(false);
    return div("w-[100px] h-[100px] overflow-auto scrollbar-gutter-auto",
                  div("@container w-[60px] px-[10%]", div("h-px @[42px]:bg-white @[43px]:h-[2px]")),
                  div(grow_gutter_sibling.get() ? Str("h-[201px]") : Str("h-[200px]")));
  });
  r.settle();
  Element* box = r.rt.doc.root->first->first;
  EXPECT_EQ(box->first->rect.w(), 42.f);
  EXPECT_EQ(box->first->rect.h(), 1.f);  // 10% of the 90 px containing block, not of the 60 px box
  grow_gutter_sibling.set(true);
  r.rt.frame(r.cpu);
  EXPECT_EQ(box->next->rect.h(), 201.f);
  EXPECT_EQ(box->first->rect.w(), 42.f);
  EXPECT_EQ(box->first->rect.h(), 1.f);
  // The sibling class edit takes one ordinary cascade walk. All additional walks are query rechecks.
  EXPECT_EQ(r.rt.stats.style.passes - 1, 0u);
}

// Rows whose class strings change with g_sweep_variant (every change makes new styles and drops
// the old ones) and a list that comes and goes with new classes (its elements are destroyed).
static u32 g_sweep_variant = 0;
static StateHandle<u32> g_sweep_render;

Node* SweepApp() {
  StateHandle<u32> render = use_state(0u);
  if (!g_sweep_render.alive()) g_sweep_render = render;  // the first runtime's (fresh ones compare)
  u32 v = g_sweep_variant;
  return div("flex flex-col items-start gap-2 p-4",
                repeat(6,
                          [&](u32 i) {
                            return div(fmt("h-[%upx] w-[%upx] rounded-md bg-primary", 10 + (v + i) % 7,
                                                 40 + 3 * ((v * 5 + i) % 11)))
                                ->key(i);
                          }),
                v % 2 ? div("flex flex-col gap-1",
                               repeat(4, [&](u32 i) { return txt(fmt("pl-[%upx] text-sm", 2 + i + v), "row")->key(i); }))
                      : nullptr);
}

void snapshot(Element* el, Array<Rect>* rects) {
  rects->push(el->rect);
  for (Element* c = el->first; c; c = c->next) snapshot(c, rects);
}

// Sweeps between frames free the styles nothing uses anymore, and a later style can get a freed
// one's address: frames after each sweep must lay out and paint what a fresh runtime does with the
// same state (layout and paint compare style pointers with style_generation()), and destroyed
// elements must release their styles (the destroy hook calls style_release) so sweeps free them.
TEST(ui_runtime_style_sweeps_between_frames) {
  g_sweep_variant = 0;
  StyleMemoryStats m0;
  {
    Rig r;
    r.rt.mount(SweepApp);
    r.settle();
    m0 = style_memory_stats();
    u32 g0 = style_generation();
    for (u32 step = 1; step <= 10; step++) {
      g_sweep_variant = step;
      g_sweep_render.set(step);
      for (u32 k = 0; k < 3; k++) style_sweep();  // cache entries age out, then the styles only they held
      r.settle();
      Rig fresh;
      fresh.rt.mount(SweepApp);
      fresh.settle();
      Array<Rect> a, b;
      snapshot(r.rt.doc.root, &a);
      snapshot(fresh.rt.doc.root, &b);
      REQUIRE_EQ(a.len, b.len);
      bool same = true;
      for (u32 i = 0; i < a.len; i++) same &= a[i] == b[i];
      EXPECTF(same, "step %u: the layout differs from a fresh runtime's", step);
      r.pixel(0, 0);
      fresh.pixel(0, 0);
      EXPECTF(memcmp(r.px.data, fresh.px.data, r.px.len) == 0, "step %u: the pixels differ from a fresh runtime's", step);
    }
    EXPECT(style_generation() != g0);
  }
  // Unmounted: what its elements held goes with the next sweeps.
  for (u32 k = 0; k < 3; k++) style_sweep();
  EXPECT(style_memory_stats().styles <= m0.styles);
}

struct DeepProps {
  u32 left;
};

// Nested components (the tree module mounts any depth of those): boxes, flex columns and padded
// blocks at least 8 px tall, around a text.
Node* DeepLevel(const DeepProps& p) {
  if (!p.left) return txt("text-sm", "deep");
  return div(p.left % 2 ? Str("pl-px min-h-2") : Str("flex flex-col min-h-2"), component(DeepLevel, DeepProps{p.left - 1}));
}

static StateHandle<u32> g_deep_depth;

Node* DeepApp() {
  g_deep_depth = use_state(3000u);
  return component(DeepLevel, DeepProps{g_deep_depth.get()});
}

// A tree deeper than kMaxElementDepth renders down to that depth. Below it an element gets
// display: none, its subtree unresolved, so style, layout, paint and hit testing never recurse
// deeper (debug builds would overflow the stack), while the tree module and Tab navigation walk
// any depth.
TEST(ui_runtime_deep_trees_are_cut) {
  Rig r;
  r.rt.mount(DeepApp);
  r.settle();
  auto at_depth = [&](u32 d) {
    Element* el = r.rt.doc.root;
    for (u32 i = 0; i < d && el; i++) el = el->first;
    return el;
  };
  Element* deepest = at_depth(kMaxElementDepth);
  Element* cut = at_depth(kMaxElementDepth + 1);
  REQUIRE(deepest && cut);
  EXPECT(deepest->style->layout.display != Display::None);
  EXPECT(deepest->rect.h() == 8 && deepest->rect.w() > 0);
  EXPECT(cut->style->layout.display == Display::None);
  EXPECT(cut->first && !cut->first->style);  // left alone
  // The deepest rendered box is the one under the pointer; Tab navigation walks past it.
  Rect box = window_rect(deepest);
  r.send({.kind = platform::EventKind::MouseMove, .pos = {box.x0 + 0.5f, (box.y0 + box.y1) * 0.5f}});
  r.settle();
  EXPECT(r.rt.doc.hover == deepest);
  r.send({.kind = platform::EventKind::KeyDown, .key = platform::Key::Tab});
  r.settle();
  // Shallower: the text renders at the bottom, inside the limit.
  g_deep_depth.set(kMaxElementDepth - 1);
  r.settle();
  Element* text = at_depth(kMaxElementDepth);
  REQUIRE(text);
  EXPECT(text->tag == Tag::Text && text->style && text->style->layout.display != Display::None);
  EXPECT(text->rect.w() > 0 && text->text == Str("deep"));
}
// tests/data/gradient_classes.png: tests/data/gradient_classes.html as Edge renders it
// (tools/edge_reference.ps1), the CSS generated for the class strings below.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#pragma clang diagnostic ignored "-Wc++11-narrowing"  // Apple clang 17 embeds bytes past 127 as negative values
const u8 kEdgeGradientClasses[] = {
#embed "data/gradient_classes.png"
};
#pragma clang diagnostic pop

// Most of the palette colors (oklch) lie outside sRGB: like Edge, gradients interpolate them
// unclipped (ColorStop::oklab).
constexpr const char* kGradientCases[] = {
    "left-[20px] top-[20px] bg-linear-to-r from-red-500 to-blue-500",
    "left-[260px] top-[20px] bg-linear-45 from-indigo-500 via-purple-500 to-pink-500",
    "left-[20px] top-[100px] bg-linear-to-tr/srgb from-emerald-500 from-10% to-sky-500 to-90%",
    "left-[260px] top-[100px] bg-linear-to-r/longer from-[#f43f5e] to-[#14b8a6]",
    "left-[20px] top-[180px] bg-radial from-amber-400 to-orange-600",
    "left-[260px] top-[180px] bg-radial-[circle_at_25%_75%] from-white to-zinc-900",
    "left-[20px] top-[260px] bg-conic-180 from-red-500 via-yellow-400 to-red-500",
    "left-[260px] top-[260px] bg-linear-to-b from-black/60 to-transparent",
    "left-[20px] top-[340px] bg-[linear-gradient(135deg,#f97316,#db2777)]",
    "left-[260px] top-[340px] bg-linear-to-r/hsl from-[#ef4444] to-[#3b82f6]",
};

Node* GradientClassesApp() {
  return div("relative h-[430px] w-[480px] bg-white", repeat(IW_COUNT(kGradientCases), [&](u32 i) {
    return div(fmt("absolute h-[60px] w-[200px] %s", kGradientCases[i]));
  }));
}

// Gradient classes end to end (class compiler, cascade, paint, rasterizer) against Edge rendering
// the CSS generated for them: linear (sides, corners, angles), radial, conic, via stops,
// positions, transparent stops, the Oklab default and the srgb, hsl and longer hue modifiers.
TEST(ui_runtime_gradient_classes_match_edge) {
  codec::Image ref;
  REQUIRE(codec::png_decode(Slice<const u8>(kEdgeGradientClasses, sizeof kEdgeGradientClasses), &ref) ==
          codec::PngError::None);
  Rig r({(f32)ref.w, (f32)ref.h});
  r.rt.mount(GradientClassesApp);
  r.settle();
  r.pixel(0, 0);  // reads the canvas into r.px
  Element* box = r.rt.doc.root->first->first;
  for (u32 i = 0; i < IW_COUNT(kGradientCases); i++, box = box->next) {
    REQUIRE(box && box->style->gradient);
    Rect b = window_rect(box);
    u32 worst = 0, n = 0;
    f64 sum = 0;
    for (i32 y = (i32)b.y0 + 1; y < (i32)b.y1 - 1; y++) {
      for (i32 x = (i32)b.x0 + 1; x < (i32)b.x1 - 1; x++) {
        const u8* p = &ref.rgba[(u32)((y * ref.w + x) * 4)];
        const u8* q = &r.px[(u32)((y * r.size.x + x) * 4)];
        u32 d = (u32)max(max(abs((i32)p[0] - q[0]), abs((i32)p[1] - q[1])), abs((i32)p[2] - q[2]));
        worst = max(worst, d);
        sum += d;
        n++;
      }
    }
    if (test::verbose()) printf("  %-70s worst %2u, mean %.2f\n", kGradientCases[i], worst, sum / n);
    // A level of rounding; 2 where the conic gradient's seam antialiases.
    EXPECTF(worst <= 2 && sum / n < 1, "%s: worst %u, mean %.2f", kGradientCases[i], worst, sum / n);
  }
}

// A rounded scroll area of 60 rows on a card (the component's ScrollArea markup), a strip that scrolls
// sideways, and with g_scroll_extra an overlay over the list and a gradient under the strip.
static bool g_scroll_extra = false;
Node* ScrollMoveApp() {
  return div("h-full bg-background p-3",
                div("relative h-40 w-56 rounded-md border bg-card",
                       div("size-full rounded-[inherit] overflow-auto",
                              div("p-2", repeat(60, [&](u32 i) {
                                       return div("flex items-center gap-2 rounded-sm px-2 py-1.5 text-sm "
                                                     "hover:bg-accent",
                                                     div("size-3 rounded-full bg-emerald-500"),
                                                     txt("", fmt("v1.%u.0-beta.%u", i % 4, i)))
                                           ->key(i);
                                     }))),
                       div(g_scroll_extra ? Str("absolute top-10 left-8 h-12 w-24 rounded-md border bg-popover shadow-md")
                                             : Str("hidden"))),
                div(g_scroll_extra ? Str("mt-2 w-56 overflow-x-auto bg-linear-to-r from-sky-100 to-pink-100")
                                      : Str("mt-2 w-56 overflow-x-auto"),
                       div("flex w-[800px] gap-2 p-1", repeat(20, [&](u32 i) {
                                return div("h-6 w-9 shrink-0 rounded bg-indigo-400", txt("text-xs", fmt("%u", i)))
                                    ->key(i);
                              }))));
}

constexpr u64 kScrollMoveStartNs = 1'000'000'000;

// Keep overlay scrollbars at the same instant in the scroll frame and its reference repaint.
struct ScrollMoveRig : Rig {
  explicit ScrollMoveRig(f32 scale = 1, Fn<u64()> now = [] { return kScrollMoveStartNs; }) : Rig({300, 240}, scale) {
    rt.options.now = rt.ui.options.now = now;
    rt.mount(ScrollMoveApp);
    settle();
  }
};

// Pixels of the last frame that differ from a full repaint of the same state (the first one at
// *at).
u32 differs_from_repaint(ScrollMoveRig& r, V2i* at) {
  r.pixel(0, 0);
  Array<u8> last;
  last.append(r.px.data, r.px.len);
  r.rt.repaint();
  r.rt.frame(r.cpu);
  r.pixel(0, 0);
  u32 n = 0;
  for (u32 i = 0; i < last.len; i += 4) {
    if (memcmp(&last[i], &r.px[i], 4) == 0) continue;
    if (n++ == 0) *at = {(i32)(i / 4) % r.size.x, (i32)(i / 4) / r.size.x};
  }
  return n;
}

// Scrolling a wheel notch at a time (whole device px at 1x and 1.5x) moves the list's pixels
// (DrawList::move) and draws only the strip it uncovers, the rounded corners, the scrollbar and
// what changed (a hovered row): the canvas stays what a full repaint shows, frame after frame,
// sideways too. With an overlay over the list, a gradient under the strip, or a scroll that is no
// whole pixel (nor one that rounds to 0 px: no move of 0 px), everything is drawn as before.
TEST(ui_runtime_scroll_moves_pixels) {
  const f32 scales[] = {1, 1.5f};
  for (f32 scale : scales) {
    for (u32 extra = 0; extra < 2; extra++) {
      g_scroll_extra = extra;
      ScrollMoveRig r(scale);
      Element* card = r.rt.doc.root->first->first;
      Element* list = card->first;
      Element* strip = card->next;
      REQUIRE(list && strip && list->scroll_size().y > 200 && strip->scroll_size().x > 400);
      r.send({.kind = platform::EventKind::MouseMove, .pos = {40, 70}});  // a row under the pointer
      r.settle();
      V2i at;
      const struct {
        Element* el;
        V2 by;
        bool whole;  // a whole number of device px at both scales
      } steps[] = {{list, {0, 24}, true}, {list, {0, 24}, true}, {list, {0, 50}, true}, {list, {0, -32}, true},
                   {strip, {30, 0}, true}, {strip, {-14, 0}, true}, {list, {0, 1e-4f}, false},
                   {list, {0, 0.25f}, false}};
      for (u32 k = 0; k < IW_COUNT(steps); k++) {
        Element* el = steps[k].el;
        REQUIRE(scroll_to(el, el->scroll() + steps[k].by));
        r.rt.frame(r.cpu);
        bool moves = steps[k].whole && !extra;
        EXPECTF((r.rt.stats.paint.moved_px > 0) == moves, "scale %g, %s, step %u: moved %llu px", (f64)scale,
                extra ? "overlay" : "plain", k, (unsigned long long)r.rt.stats.paint.moved_px);
        if (moves)  // the strip, corners, scrollbar and hovered rows: less than it moved
          EXPECTF(r.rt.stats.paint.damage_px < r.rt.stats.paint.moved_px, "step %u: damage %llu px", k,
                  (unsigned long long)r.rt.stats.paint.damage_px);
        r.settle();  // the hover follows the rows under the pointer (a frame after the scroll's)
        if (k % 3 != 2 && k + 1 < IW_COUNT(steps)) continue;  // a few frames on, then compare
        u32 n = differs_from_repaint(r, &at);
        EXPECTF(n == 0, "scale %g, %s, after step %u: %u pixels differ from a repaint, first at (%d, %d)", (f64)scale,
                extra ? "overlay" : "plain", k, n, at.x, at.y);
      }
    }
  }
  g_scroll_extra = false;
}

// Markers sit on the rail (#13): a scroll that moves the list's pixels leaves their bands in place,
// so the canvas stays what a full repaint shows.
TEST(ui_runtime_scroll_move_keeps_scrollbar_markers) {
  ScrollMoveRig r;
  Element* list = r.rt.doc.root->first->first->first;
  REQUIRE(list && list->scroll_size().y > 200);
  ScrollbarMarker m[] = {{.offset = 300, .length = 40, .color = rgb(0xE5484D)},
                         {.offset = 900, .length = 30, .color = rgb(0x3E63DD)}};
  scrollbar_markers(&r.rt.doc, list, 1, {m, IW_COUNT(m)}, ScrollbarMarkerPress::Jump);
  r.send({.kind = platform::EventKind::MouseMove, .pos = {40, 70}});
  r.settle();
  const f32 steps[] = {24, 24, 50, -32};
  for (u32 k = 0; k < IW_COUNT(steps); k++) {
    REQUIRE(scroll_to(list, list->scroll() + V2{0, steps[k]}));
    r.rt.frame(r.cpu);
    EXPECTF(r.rt.stats.paint.moved_px > 0, "step %u: no move", k);
    r.settle();
    V2i at;
    u32 n = differs_from_repaint(r, &at);
    EXPECTF(n == 0, "after step %u: %u pixels differ from a repaint, first at (%d, %d)", k, n, at.x, at.y);
  }
}

// However many markers a rail has, a pixel move repaints its track as two rects (its pixels and
// their copy), and still matches a full repaint. The clock stands still: a debug step with 10000
// markers outlasts the rail's 600 ms hide, and a repaint after it rightly draws no rail.
TEST(ui_runtime_scroll_move_marker_damage_is_constant) {
  u64 clock = kScrollMoveStartNs;
  ScrollMoveRig r(1, [&clock] { return clock; });
  Element* list = r.rt.doc.root->first->first->first;
  REQUIRE(list && list->scroll_size().y > 200);
  static ScrollbarMarker m[10000];
  for (u32 i = 0; i < IW_COUNT(m); i++)
    m[i] = {.offset = (f32)(i % 997), .length = 3, .color = (i & 1) ? rgb(0xE5484D) : rgb(0x3E63DD)};
  scrollbar_markers(&r.rt.doc, list, 1, {m, IW_COUNT(m)});
  r.settle();
  const f32 steps[] = {24, 50, -32};
  for (u32 k = 0; k < IW_COUNT(steps); k++) {
    iw_test_scroll_move_bars = ~0u;
    REQUIRE(scroll_to(list, list->scroll() + V2{0, steps[k]}));
    r.rt.frame(r.cpu);
    EXPECTF(r.rt.stats.paint.moved_px > 0, "step %u: no move", k);
    EXPECTF(iw_test_scroll_move_bars <= 2, "step %u: %u scrollbar rects", k, iw_test_scroll_move_bars);
    r.settle();
    V2i at;
    u32 n = differs_from_repaint(r, &at);
    EXPECTF(n == 0, "after step %u: %u pixels differ from a repaint, first at (%d, %d)", k, n, at.x, at.y);
  }
  clock += kScrollbarHideNs;  // the hide frame takes the rail and its markers away
  REQUIRE(r.rt.wake_at() && r.rt.wake_at() <= clock);
  r.rt.frame(r.cpu);
  V2i at;
  u32 n = differs_from_repaint(r, &at);
  EXPECTF(n == 0, "after the hide: %u pixels differ from a repaint, first at (%d, %d)", n, at.x, at.y);
}

static StateHandle<bool> g_spinning;

static ScrollbarState g_thumb_state;
static u32 g_thumb_paints;

// A thumb painter sees Hovered while the pointer is on its rail and Normal once it leaves; a rail
// without painters records nothing.
TEST(ui_runtime_scrollbar_painter_sees_hover) {
  Rig r;
  r.rt.mount([]() {
    return div("p-6 flex gap-4", div("w-32 h-24 overflow-y-auto bg-white", div("h-96")),
                  div("w-32 h-24 overflow-y-auto bg-white", div("h-96")));
  });
  r.settle();
  Element* list = r.rt.doc.root->first->first;
  Element* plain = list->next;
  g_thumb_paints = 0;
  scrollbar_painters(&r.rt.doc, list, {.thumb = [](const ScrollbarPartPaint& p) {
    g_thumb_state = p.state;
    g_thumb_paints++;
    p.dl->rounded(p.rect, p.color, p.radius);
  }});
  r.send({.kind = platform::EventKind::MouseMove, .pos = center(list)});
  r.settle();
  REQUIRE(g_thumb_paints > 0);
  EXPECT(g_thumb_state == ScrollbarNormal);
  auto thumb = [&](Element* el) {
    ScrollbarGeometry g;
    EXPECT(scrollbar_geometry(el, element_box(el, &r.rt.doc).padding, 1, &g));
    return V2{(g.thumb.x0 + g.thumb.x1) * 0.5f, (g.thumb.y0 + g.thumb.y1) * 0.5f};
  };
  u32 before = g_thumb_paints;
  r.send({.kind = platform::EventKind::MouseMove, .pos = thumb(list)});
  r.settle();
  EXPECT(g_thumb_paints > before);
  EXPECT(g_thumb_state == ScrollbarHovered);
  r.send({.kind = platform::EventKind::MouseMove, .pos = center(list) - V2{20, 0}});
  r.settle();
  EXPECT(g_thumb_state == ScrollbarNormal);
  r.send({.kind = platform::EventKind::MouseMove, .pos = center(plain)});
  r.settle();
  r.send({.kind = platform::EventKind::MouseMove, .pos = thumb(plain)});
  REQUIRE(hit_test(&r.rt.doc, thumb(plain)).scrollbar == plain);
  EXPECT(plain->paint_cache && plain->paint_cache->scrolled && !plain->paint_cache->scrolled->hover_axis);
}

Node* LayeredApp() {
  g_spinning = use_state(true);
  return div("p-6", div("opacity-50 bg-white p-4 w-32", div("h-10 w-10 rounded-md bg-primary"),
                              g_spinning.get() ? div("size-4 animate-[spin_3s_linear_infinite] bg-primary") : nullptr));
}

// Group opacity draws through a layer target, which the backend keeps while frames follow (an
// animation) and for kTrimIdleNs after the last frame drawn (a hover moments later reuses it), then
// lets go of at wake_at() without running a frame.
static u64 g_clock = 1'000'000'000;
TEST(ui_runtime_idle_releases_layer_targets) {
  Rig r;
  r.rt.options.now = [] { return g_clock; };
  r.rt.mount(LayeredApp);
  r.settle();
  EXPECT(r.rt.wake_at() != 0);
  EXPECT_EQ(r.cpu->stats().layers, 1u);
  Color under = r.pixel(40, 40);
  g_spinning.set(false);
  r.settle();
  EXPECT(!r.rt.pending());
  EXPECT_EQ(r.rt.wake_at(), g_clock + kTrimIdleNs);
  EXPECT_EQ(r.cpu->stats().layers, 1u);
  g_clock += kTrimIdleNs / 2;  // drawn again before the trim: it waits a whole idle period again
  r.rt.repaint();
  r.settle();
  EXPECT_EQ(r.rt.wake_at(), g_clock + kTrimIdleNs);
  EXPECT_EQ(r.cpu->stats().layers, 1u);
  g_clock += kTrimIdleNs - 1;
  r.rt.frame(r.cpu);
  EXPECT_EQ(r.cpu->stats().layers, 1u);
  g_clock = r.rt.wake_at();
  u32 observed = 0;
  r.rt.on_frame_start = [&] {
    observed++;
    r.rt.repaint();  // like a statistics display, observing a frame changes what is drawn
  };
  // The host requests an otherwise clean frame to sample external state. Both native requests
  // are due, and only the observer creates damage. Exercise the queue used by all three hosts.
  platform::util::FrameRequests queue;
  auto dispatch = [&] {
    if (queue.due(g_clock) && !(queue.take_wake(g_clock) && r.rt.trim_idle(r.cpu))) r.rt.frame(r.cpu);
  };
  queue.wake_at = g_clock;
  queue.requested = true;
  dispatch();
  EXPECT_EQ(observed, 1u);
  EXPECT(r.rt.stats.rendered);
  EXPECT_EQ(r.rt.wake_at(), g_clock + kTrimIdleNs);
  g_clock = r.rt.wake_at();
  queue.wake_at = g_clock;
  queue.content_at = g_clock + 1;  // a later explicit request survives the trim
  u64 frame = r.rt.doc.frame;
  dispatch();
  EXPECT_EQ(queue.next_at(), g_clock + 1);
  EXPECT_EQ(observed, 1u);
  EXPECT_EQ(r.rt.doc.frame, frame);
  EXPECT(!r.rt.pending() && r.rt.wake_at() == 0);
  EXPECT_EQ(r.cpu->stats().layers, 0u);
  EXPECT(near(r.pixel(40, 40), under, 0));
  g_clock++;  // the retained host request now draws through a new layer target
  dispatch();
  EXPECT_EQ(observed, 2u);
  EXPECT_EQ(r.cpu->stats().layers, 1u);
  EXPECT(near(r.pixel(40, 40), under, 0));
}
static void check_glyph_capacity_trim(bool wake_only) {
  u32 requests = 0;
  Rig r;
  r.rt.options.now = [] { return g_clock; };
  r.rt.mount(LayeredApp);
  r.settle();
  g_spinning.set(false);
  r.settle();
  u64 trim = r.rt.wake_at();
  REQUIRE_EQ(trim, g_clock + kTrimIdleNs);

  TextLayout label;
  label.fonts = r.rt.fonts;
  String words;
  for (u32 i = 0; i < 1000; i++) words.append('W');
  gpu::DrawList dl;
  auto draw = [&](u32 n, bool uncached) {
    text::text_layout_set(&label, sub(words.str(), 0, n), label.params);
    text::text_layout(&label, -1);
    text::TextDraw d;
    text::TextSpan unmatched = {2000, 2001, {}};
    if (uncached) d.spans = {&unmatched, 1};
    dl.reset();
    return text::text_draw(&label, &dl, &r.rt.atlas, 1, d);
  };
  REQUIRE(draw(1000, false));
  text::atlas_begin_frame(&r.rt.atlas);
  REQUIRE(draw(1000, false));
  REQUIRE(draw(100, false));
  REQUIRE(ui::positioned_cache(&label)->entries.cap >= 1000);
  REQUIRE(draw(100, true));
  REQUIRE_EQ(dl.quads.len, 100u);
  gpu::Quad expected[100];
  memcpy(expected, dl.quads.data, sizeof(expected));
  EXPECT_EQ(r.rt.wake_at(), trim);  // no timer was added to age this cache
  r.rt.request_frame = [&] { requests++; };
  u64 frame = r.rt.doc.frame;
  REQUIRE(!r.rt.trim_idle(r.cpu));
  EXPECT(ui::positioned_cache(&label)->entries.cap >= 1000);
  g_clock = trim;
  if (wake_only) {
    REQUIRE(r.rt.trim_idle(r.cpu));
    EXPECT_EQ(r.rt.doc.frame, frame);
  } else {
    r.rt.frame(r.cpu);
    EXPECT(!r.rt.stats.rendered);
  }
  EXPECT(!r.rt.pending() && !r.rt.wake_at());
  EXPECT_EQ(requests, 0u);
  EXPECT_EQ(ui::positioned_cache(&label)->entries.cap, 125u);
  u32 lookups = r.rt.atlas.lookups;
  REQUIRE(draw(100, false));
  REQUIRE_EQ(dl.quads.len, 100u);
  EXPECT(!memcmp(expected, dl.quads.data, sizeof(expected)));
  EXPECT_EQ(r.rt.atlas.lookups, lookups);
}

TEST(ui_runtime_glyph_capacity_trim) { check_glyph_capacity_trim(false); }
TEST(ui_runtime_glyph_capacity_trim_only_wake) { check_glyph_capacity_trim(true); }

TEST(ui_runtime_glyph_capacity_after_measure) {
  String page;
  for (u32 row = 0; row < 100; row++) {
    if (row) page.append('\n');
    for (u32 col = 0; col < 100; col++) page.append('W');
  }
  static StateHandle<bool> small;
  Runtime rt;
  rt.resize({2000, 3000}, 1);
  rt.mount(+[](const Str& words) {
    small = use_state(false);
    return txt("whitespace-pre", small.get() ? sub(words, 0, 100) : words);
  }, page.str());
  rt.frame(nullptr);  // measure and paint, with no backend to arm an idle trim
  rt.repaint();
  rt.frame(nullptr);  // admit the stable large layout before measuring the smaller one
  Array<Element*> labels;
  collect(rt.doc.root, Tag::Text, &labels);
  REQUIRE_EQ(labels.len, 1u);
  auto* layout = labels[0]->text_layout;
  REQUIRE(layout && ui::positioned_cache(layout));
  REQUIRE_EQ(ui::positioned_cache(layout)->entries.len, 10000u);
  u32 large = ui::positioned_cache(layout)->entries.cap;
  small.set(true);
  rt.frame(nullptr);  // measurement invalidates the large layout before atlas_begin_frame
  REQUIRE(rt.stats.text_sets > 0);
  REQUIRE_EQ(ui::positioned_cache(layout)->entries.len, 100u);
  REQUIRE_EQ(rt.wake_at(), 0u);
  for (u32 i = 1; i < 119; i++) rt.frame(nullptr);
  EXPECT_EQ(ui::positioned_cache(layout)->entries.cap, large);
  rt.frame(nullptr);
  EXPECT_EQ(ui::positioned_cache(layout)->entries.cap, 125u);
  EXPECT(!rt.pending() && !rt.wake_at());
}

TEST(ui_runtime_covered_spinner_idle_trim) {
  Rig r;
  u64 clock = 1'000'000'000, start = clock;
  r.rt.options.now = [&] { return clock; };
  r.rt.mount(LayeredApp);
  r.settle();
  Element* spin = r.rt.doc.root->first->first->last;
  REQUIRE(spin && spin->style);
  r.rt.set_visible(false);
  clock += 100'000'000;
  r.rt.frame(r.cpu);  // the last already-requested frame
  u64 frame = r.rt.doc.frame;
  f32 angle = spin->style->transform.rotate;
  REQUIRE_EQ(r.rt.wake_at(), clock + kTrimIdleNs);
  REQUIRE_EQ(r.cpu->stats().layers, 1u);
  for (int i = 0; i < 2; i++) {
    clock += kTrimIdleNs;
    if (u64 at = r.rt.wake_at(); at && at <= clock && !r.rt.trim_idle(r.cpu)) r.rt.frame(r.cpu);
    EXPECT_EQ(r.rt.doc.frame, frame);
    EXPECT_EQ(spin->style->transform.rotate, angle);
    EXPECT_EQ(r.cpu->stats().layers, 0u);
    EXPECT_EQ(r.rt.wake_at(), 0);
  }
  r.rt.set_visible(true);
  REQUIRE(r.rt.anim_wake_at() && r.rt.anim_wake_at() <= clock);
  r.rt.frame(r.cpu);
  EXPECT_NEAR(spin->style->transform.rotate, fmod((f64)(clock - start) / 3e9 * 360, 360.0), 0.05);
  EXPECT(r.rt.stats.rendered);
}

TEST(ui_scrollbar_review_layout_rehit_clock) {
  Rig r;
  u64 clock = 100'000'000;
  r.rt.options.now = [&] { return clock; };
  static StateHandle<bool> moved;
  r.rt.mount([]() {
    moved = use_state(false);
    return div(moved.get() ? Str("pl-40") : Str("pl-0"),
                  div("w-32 h-24 overflow-y-auto scrollbar-show-scroll scrollbar-delay-25",
                         div("h-96")));
  });
  r.settle();
  Element* list = r.rt.doc.root->first->first;
  ScrollbarGeometry g;
  REQUIRE(scrollbar_geometry(list, element_box(list, &r.rt.doc).padding, 1, &g));
  V2 p{g.track.x1 - 2, g.track.y0 + 10};
  r.send({.kind = platform::EventKind::Wheel, .pos = center(list), .wheel = {0, -1}});
  r.settle();
  r.send({.kind = platform::EventKind::MouseMove, .pos = p});
  r.settle();
  REQUIRE(hit_test(&r.rt.doc, p).scrollbar == list);
  clock = 1'000'000'000;
  moved.set(true);
  r.settle();
  p.x += 160;
  EXPECT_EQ(r.rt.stats.paint.wake_at, clock + 25'000'000);
  EXPECT(hit_test(&r.rt.doc, p, clock + 24'999'999).scrollbar == list);
  EXPECT(!hit_test(&r.rt.doc, p, clock + 25'000'000).scrollbar);
}

TEST(ui_runtime_scrollbar_hover_schedules_damage) {
  u64 clock = 100'000'000;
  Rig r;
  r.rt.options.now = [&] { return clock; };
  r.rt.mount([]() {
    return div("p-6", div("w-32 h-24 overflow-y-auto scrollbar-thin bg-white", div("h-96")),
                  div("w-32 h-24 overflow-hidden scrollbar-thin bg-white", div("h-96")));
  });
  r.settle();
  Element* list = r.rt.doc.root->first->first;
  ScrollbarGeometry g;
  REQUIRE(scrollbar_geometry(list, element_box(list, &r.rt.doc).padding, 1, &g));
  i32 x = (i32)((g.thumb.x0 + g.thumb.x1) * 0.5f), y = (i32)((g.thumb.y0 + g.thumb.y1) * 0.5f);
  Color off = r.pixel(x, y);
  r.send({.kind = platform::EventKind::MouseMove, .pos = center(list)});
  REQUIRE_EQ(r.rt.doc.root->dirty, 0);
  REQUIRE(r.rt.pending());
  r.settle();
  Color on = r.pixel(x, y);
  EXPECT(!near(off, on));
  r.send({.kind = platform::EventKind::MouseMove, .pos = {2, 2}});
  r.settle();
  REQUIRE_EQ(r.rt.stats.paint.wake_at, clock + kScrollbarHideNs);
  EXPECT_EQ(r.pixel(x, y), on);
  clock += kScrollbarHideNs;
  r.rt.frame(r.cpu);
  EXPECT(near(off, r.pixel(x, y), 0));
  Element* hidden = list->next;
  REQUIRE(hidden && hidden->style->scrollbar);
  r.send({.kind = platform::EventKind::MouseMove, .pos = center(hidden)});
  EXPECT(hidden->state & StateHover);
  EXPECT(!paint_damage_pending(&r.rt.doc));
  r.settle();
  r.send({.kind = platform::EventKind::MouseMove, .pos = {2, 2}});
  EXPECT(!(hidden->state & StateHover));
  EXPECT(!paint_damage_pending(&r.rt.doc));
}

// The CPU rasterizer, 30 ms slower per frame, counting trims (on the render thread).
struct SlowLayerBackend final : gpu::Backend {
  gpu::Backend* in = gpu::create_cpu_backend(nullptr);
  u32 trims = 0;
  ~SlowLayerBackend() override { heap_delete(in); }
  Str name() override { return in->name(); }
  Str device() override { return in->device(); }
  Slice<const gpu::Timing> init_timings() override { return in->init_timings(); }
  gpu::Texture texture_create(i32 w, i32 h, gpu::TexFormat f) override { return in->texture_create(w, h, f); }
  void texture_update(gpu::Texture t, RectI r, const void* p, i32 stride) override { in->texture_update(t, r, p, stride); }
  void texture_destroy(gpu::Texture t) override { in->texture_destroy(t); }
  void resize(V2i s) override { in->resize(s); }
  void render(const gpu::DrawList& dl) override {
    Mutex m;
    CondVar c;
    MutexLock l(m);
    for (u64 end = time_ns() + 30'000'000, now; (now = time_ns()) < end;) cond_wait_for(&c, &m, end - now);
    in->render(dl);
  }
  bool read_pixels(RectI r, u8* rgba) override { return in->read_pixels(r, rgba); }
  const gpu::Stats& stats() override { return in->stats(); }
  void set_vsync(bool on) override { in->set_vsync(on); }
  void finish() override { in->finish(); }
  void trim() override {
    __atomic_add_fetch(&trims, 1u, __ATOMIC_ACQ_REL);
    in->trim();
  }
};

Node* StaticLayerApp() {
  return div("p-6", div("opacity-50 bg-white p-4 w-32", div("h-10 w-10 rounded-md bg-primary")));
}

// Behind a render thread the backend's stats lag its frames: the one frame that first draws
// through a layer target (nothing follows it) still arms the idle trim, which then runs exactly
// once, in the frame at wake_at, with no idle frames before it.
TEST(ui_runtime_render_thread_arms_the_trim_with_the_first_layer) {
  classes_set_log_unknown(false);
  SlowLayerBackend* slow = heap_new<SlowLayerBackend>();
  gpu::Backend* b = gpu::create_render_thread(slow);
  {
    Runtime rt;
    rt.options.now = [] { return g_clock; };
    rt.resize({400, 300}, 1);
    b->resize({400, 300});
    rt.mount(StaticLayerApp);
    u32 frames = 0;
    for (; rt.pending() && frames < 16; frames++) rt.frame(b);
    EXPECT(frames >= 1);
    EXPECT_EQ(rt.wake_at(), g_clock + kTrimIdleNs);
    b->finish();
    EXPECT_EQ(b->stats().layers, 1u);
    EXPECT_EQ(__atomic_load_n(&slow->trims, __ATOMIC_ACQUIRE), 0u);
    g_clock = rt.wake_at();
    rt.frame(b);
    b->finish();
    EXPECT(!rt.stats.rendered);
    EXPECT(!rt.pending() && rt.wake_at() == 0);
    EXPECT_EQ(__atomic_load_n(&slow->trims, __ATOMIC_ACQUIRE), 1u);
    EXPECT_EQ(b->stats().layers, 0u);
    rt.ui.unmount();
    rt.detach_backend(b);
  }
  heap_delete(b);
}

// An idle window's trim (trim_idle at wake_at, no frame) reaches the render thread at once: an
// idle window sends nothing else. The layer target goes with no frame, flush or finish after it,
// and the stats show it gone once the thread ran the trim.
TEST(ui_runtime_render_thread_runs_the_idle_trim_without_a_frame) {
  classes_set_log_unknown(false);
  SlowLayerBackend* slow = heap_new<SlowLayerBackend>();
  gpu::Backend* b = gpu::create_render_thread(slow);
  {
    Runtime rt;
    rt.options.now = [] { return g_clock; };
    rt.resize({400, 300}, 1);
    b->resize({400, 300});
    rt.mount(StaticLayerApp);
    for (u32 frames = 0; rt.pending() && frames < 16; frames++) rt.frame(b);
    b->finish();
    EXPECT_EQ(b->stats().layers, 1u);
    g_clock = rt.wake_at();
    EXPECT(rt.trim_idle(b));
    {
      Mutex m;
      CondVar c;
      MutexLock l(m);
      for (u64 end = time_ns() + test::kWatchdogNs; b->stats().layers && time_ns() < end;) cond_wait_for(&c, &m, 1'000'000);
    }
    EXPECT_EQ(b->stats().layers, 0u);
    EXPECT_EQ(__atomic_load_n(&slow->trims, __ATOMIC_ACQUIRE), 1u);  // counted before the stats change
    rt.ui.unmount();
    rt.detach_backend(b);
  }
  heap_delete(b);
}

// A layout effect (user code inside the frame, before paint) lets go of the frame's backend (the
// window closed, the GPU took over): the frame uses it no more, and the next backend draws it all.
struct DetachedFake final : gpu::Backend {
  gpu::Backend* in = gpu::create_cpu_backend(nullptr);
  bool dead = false;
  u32 after = 0;  // calls once dead
  void use() { after += dead; }
  ~DetachedFake() override { heap_delete(in); }
  Str name() override { return in->name(); }
  Str device() override { return in->device(); }
  Slice<const gpu::Timing> init_timings() override { return in->init_timings(); }
  gpu::Texture texture_create(i32 w, i32 h, gpu::TexFormat f) override { return use(), in->texture_create(w, h, f); }
  void texture_update(gpu::Texture t, RectI r, const void* p, i32 stride) override { use(), in->texture_update(t, r, p, stride); }
  void texture_destroy(gpu::Texture t) override { use(), in->texture_destroy(t); }
  gpu::Texture texture_failed() override { return use(), in->texture_failed(); }
  void resize(V2i s) override { use(), in->resize(s); }
  void render(const gpu::DrawList& dl) override { use(), in->render(dl); }
  void submit(gpu::DrawList& dl) override { use(), in->submit(dl); }
  void flush() override { use(), in->flush(); }
  bool read_pixels(RectI r, u8* rgba) override { return use(), in->read_pixels(r, rgba); }
  const gpu::Stats& stats() override { return use(), in->stats(); }
  void set_vsync(bool on) override { use(), in->set_vsync(on); }
  void finish() override { use(), in->finish(); }
  void trim() override { use(), in->trim(); }
};
static Runtime* g_detaching_rt;
static DetachedFake* g_detached;
Node* DetachesItsBackend() {
  use_layout_effect([] {
    if (!g_detached || g_detached->dead) return;
    g_detaching_rt->detach_backend(g_detached);
    g_detached->dead = true;
  });
  return div("p-6 bg-white", txt("text-lg", "Hello"));
}

TEST(ui_runtime_backend_let_go_inside_the_frame_is_not_used) {
  classes_set_log_unknown(false);
  Rig r;
  DetachedFake* f = heap_new<DetachedFake>();
  f->resize(r.size);
  g_detaching_rt = &r.rt;
  g_detached = f;
  r.rt.mount(DetachesItsBackend);
  r.rt.frame(f);
  EXPECT(f->dead);
  EXPECT_EQ(f->after, 0u);
  r.rt.backend_changed();
  r.rt.frame(r.cpu);
  r.settle();
  EXPECT_EQ(f->after, 0u);
  EXPECT(near(r.pixel(2, 2), rgb(0xffffff)));
  g_detached = nullptr;
  heap_delete(f);
}

// A backend whose first creates turn out to have no storage (a render thread's, out of video
// memory: texture_failed reports them a frame later; they draw nothing). The glyph atlas's
// textures are retired and created again, at most once more at once and then after a growing
// wait (no create per frame while memory stays short); once one is created the text is drawn.
struct FlakyFake final : gpu::Backend {
  gpu::Backend* in;  // not owned
  u32 decline = 0;   // creates to fail next
  u32 creates = 0;
  Array<gpu::Texture> failed, bad;
  u32 reported = 0;
  explicit FlakyFake(gpu::Backend* b) : in(b) {}
  bool is_bad(gpu::Texture t) {
    for (gpu::Texture x : bad)
      if (x == t) return true;
    return false;
  }
  Str name() override { return in->name(); }
  Str device() override { return in->device(); }
  Slice<const gpu::Timing> init_timings() override { return in->init_timings(); }
  gpu::Texture texture_create(i32 w, i32 h, gpu::TexFormat f) override {
    creates++;
    gpu::Texture t = in->texture_create(w, h, f);
    if (decline) {
      decline--;
      failed.push(t);
      bad.push(t);
      failures_pending_ = true;
    }
    return t;
  }
  void texture_update(gpu::Texture t, RectI r, const void* p, i32 stride) override {
    if (!is_bad(t)) in->texture_update(t, r, p, stride);
  }
  void texture_destroy(gpu::Texture t) override {
    for (u32 i = 0; i < bad.len; i++)  // a handle the next create may reuse
      if (bad[i] == t) bad[i] = 0;
    in->texture_destroy(t);
  }
  gpu::Texture texture_failed() override {
    gpu::Texture t = reported < failed.len ? failed[reported++] : 0;
    failures_pending_ = reported < failed.len;
    return t;
  }
  void resize(V2i s) override { in->resize(s); }
  void render(const gpu::DrawList& dl) override { in->render(dl); }
  bool read_pixels(RectI r, u8* rgba) override { return in->read_pixels(r, rgba); }
  const gpu::Stats& stats() override { return in->stats(); }
  void set_vsync(bool on) override { in->set_vsync(on); }
  void finish() override { in->finish(); }
};
static u64 g_flaky_clock;
Node* AtlasText() { return div("p-6 bg-white", txt("text-lg", "Hello")); }

TEST(ui_runtime_atlas_recovers_from_failed_creates) {
  classes_set_log_unknown(false);
  Rig ref, r;
  ref.rt.mount(AtlasText);
  ref.settle();
  g_flaky_clock = 1'000'000'000;
  r.rt.options.now = [] { return g_flaky_clock; };
  FlakyFake f(r.cpu);
  f.decline = 3;
  r.rt.mount(AtlasText);
  r.rt.frame(&f);  // 1st create (fails)
  r.rt.frame(&f);  // reported: retired, the 2nd at once (fails)
  EXPECT_EQ(f.creates, 2u);
  for (u32 i = 0; i < 20; i++) r.rt.frame(&f);  // reported: a wait before the 3rd
  EXPECTF(f.creates == 2, "%u creates in 22 frames without time passing", f.creates);
  u64 wake = r.rt.wake_at();
  EXPECT(wake > g_flaky_clock);
  for (u32 i = 0; i < 8 && f.creates < 4; i++) {  // waits that grow; the 4th create succeeds
    if (u64 at = r.rt.wake_at()) g_flaky_clock = max(g_flaky_clock, at);
    r.rt.frame(&f);
    r.rt.frame(&f);
  }
  EXPECT_EQ(f.creates, 4u);
  r.rt.frame(&f);
  u32 creates = f.creates;
  Array<u8> a, b;
  a.resize((u32)(r.size.x * r.size.y * 4));
  b.resize(a.len);
  REQUIRE(r.cpu->read_pixels({0, 0, r.size.x, r.size.y}, a.data));
  REQUIRE(ref.cpu->read_pixels({0, 0, r.size.x, r.size.y}, b.data));
  EXPECT(memcmp(a.data, b.data, a.len) == 0);  // the text is drawn
  EXPECT_EQ(f.creates, creates);
  r.rt.detach_backend(&f);
}

// 10 frames that draw everything again with nothing pending: the recovery polls they made.
static u64 recovery_polls(Runtime& rt, gpu::Backend* b, u32* drawn) {
  u64 polls = iw_test_texture_recovery_polls;
  for (u32 i = 0; i < 10; i++) {
    rt.repaint();
    rt.frame(b);
    b->finish();
    *drawn += rt.stats.rendered;
  }
  return iw_test_texture_recovery_polls - polls;
}

// A frame polls the textures a render thread could not create (Backend::texture_failed) and the
// atlas's recovery wait only while the backend reports one or a wait runs: 10 frames drawing
// everything with nothing pending make no poll, on a backend and behind a render thread. A
// reported failure is polled by the next frame, which creates the texture again; the frames
// after it poll no more.
TEST(ui_runtime_polls_texture_recovery_only_when_pending) {
  classes_set_log_unknown(false);
  {
    Rig r;
    r.rt.mount(AtlasText);
    r.settle();
    u32 drawn = 0;
    u64 polls = recovery_polls(r.rt, r.cpu, &drawn);
    EXPECT_EQ(drawn, 10u);
    EXPECTF(polls == 0, "on the backend: %llu polls in %u frames drawn", (unsigned long long)polls, drawn);
  }
  gpu::Backend* b = gpu::create_render_thread(gpu::create_cpu_backend(nullptr));
  {
    Runtime rt;
    rt.resize({400, 300}, 1);
    b->resize({400, 300});
    rt.mount(AtlasText);
    for (u32 frames = 0; rt.pending() && frames < 16; frames++) rt.frame(b);
    b->finish();
    u32 drawn = 0;
    u64 polls = recovery_polls(rt, b, &drawn);
    EXPECT_EQ(drawn, 10u);
    EXPECTF(polls == 0, "behind a render thread: %llu polls in %u frames drawn", (unsigned long long)polls, drawn);
    rt.ui.unmount();
    rt.detach_backend(b);
  }
  heap_delete(b);
  Rig r;
  FlakyFake f(r.cpu);
  f.decline = 1;
  r.rt.mount(AtlasText);
  r.rt.frame(&f);  // the create (fails)
  u64 polls = iw_test_texture_recovery_polls;
  r.rt.frame(&f);  // reported: retired and created again
  EXPECT_EQ(iw_test_texture_recovery_polls - polls, 1u);
  EXPECT_EQ(f.creates, 2u);
  u32 drawn = 0;
  polls = recovery_polls(r.rt, &f, &drawn);
  EXPECT_EQ(drawn, 10u);
  EXPECTF(polls == 0, "after the recovery: %llu polls in %u frames drawn", (unsigned long long)polls, drawn);
  EXPECT_EQ(f.creates, 2u);
  r.rt.detach_backend(&f);
}

// A layout effect pumps the platform's messages inside a frame the app drives itself (benchmarks,
// smoke runs): a task posted meanwhile (the GPU taking over, replacing the backend the frame holds)
// waits for the frame to end.
static bool g_task_ran, g_task_ran_in_frame;
Node* PumpsInsideTheFrame() {
  use_layout_effect([] {
    if (g_task_ran) return;
    platform::post([] { g_task_ran = true; });
    platform::pump();
    g_task_ran_in_frame = g_task_ran;
  });
  return div("p-6", txt("", "pumps"));
}

TEST(ui_runtime_posted_tasks_wait_for_the_frame) {
  if (!iw::test_platform::platform_ready(true)) return;
  classes_set_log_unknown(false);
  Rig r;
  g_task_ran = g_task_ran_in_frame = false;
  r.rt.mount(PumpsInsideTheFrame);
  r.rt.frame(r.cpu);
  EXPECT(!g_task_ran_in_frame);
  platform::pump();
  EXPECT(g_task_ran);
}

// A tree built without the tree module: the style module cuts it below kMaxElementDepth (display:
// none, the subtree left unresolved), which bounds layout, paint and hit testing the same way.
TEST(ui_runtime_deep_dom_is_cut_by_style) {
  constexpr u32 kDeep = 2000;
  Element* els = (Element*)heap_alloc(sizeof(Element) * kDeep);
  Document doc;
  doc.viewport = {400, 300};
  for (u32 i = 0; i < kDeep; i++) {
    Element* e = IW_NEW(&els[i]) Element();
    e->classes = i % 2 ? Str("pl-px min-h-2") : Str("flex flex-col min-h-2");
    if (i) append_child(&els[i - 1], e);
    else doc.root = e;
    mark_dirty(e, DirtyStyle | DirtyLayout | DirtyPaint);
  }
  resolve_styles(&doc);
  layout(&doc, LayoutContext{});
  gpu::DrawList dl;
  PaintStats ps = paint(&doc, &dl, PaintContext{});
  Element* deepest = &els[kMaxElementDepth];
  EXPECT(deepest->style->layout.display != Display::None && deepest->rect.h() == 8);
  EXPECT(els[kMaxElementDepth + 1].style->layout.display == Display::None);
  EXPECT(!els[kMaxElementDepth + 2].style);
  EXPECT(ps.damage_rects > 0);
  Rect box = element_box(deepest, &doc).border;
  EXPECT(hit_test(&doc, {box.x0 + 0.5f, (box.y0 + box.y1) * 0.5f}).el == deepest);
  // Nothing changed: nothing to do.
  EXPECT_EQ(paint(&doc, &dl, PaintContext{}).damage_rects, 0);
  paint_shutdown(&doc);
  layout_release_tree(doc.root);
  for (u32 i = 0; i < kDeep; i++) style_release(&els[i]);
  heap_free(els);
}

static Runtime* g_teardown_rt = nullptr;
static bool g_teardown_fired = false;
static bool g_teardown_second_fired = false;
static u64 g_teardown_clock = 0;

static void destroy_teardown_rt() {
  if (g_teardown_rt) {
    Runtime* dead = g_teardown_rt;
    g_teardown_rt = nullptr;
    g_teardown_fired = true;
    heap_delete(dead);
  }
}

static Node* PlainNode() { return div("h-8 w-8 bg-blue-500", "ok"); }

static Node* LayoutEffectTeardown() {
  use_layout_effect([] { destroy_teardown_rt(); });
  return div("h-8 w-8 bg-blue-500", "ok");
}

static Node* EffectTeardown() {
  use_effect([] { destroy_teardown_rt(); });
  return div("h-8 w-8 bg-blue-500", "ok");
}

static Node* CaptionNode() {
  Ref<Element*> r = use_window_areas();
  return div("h-10 w-64 bg-blue-500", div("h-10 w-32")->attr("data-window-area", "caption"))->ref(r);
}

static Node* TimerTeardownNode() {
  use_timeout([] { destroy_teardown_rt(); }, 10);
  use_timeout([] { g_teardown_second_fired = true; }, 10);
  return div("h-8 w-8 bg-blue-500", "ok");
}

static u32 g_verify_renders = 0;
static Node* VerifyTeardownNode() {
  g_verify_renders++;
  if (g_verify_renders == 2) {
    destroy_teardown_rt();
    return nullptr;
  }
  return div("h-8 w-8 bg-blue-500", "ok");
}

static Element* find_test_id(Element* el, Str id) {
  if (!el) return nullptr;
  if (const Attr* a = find_attr(el, "data-testid"); a && a->value == id) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* hit = find_test_id(c, id)) return hit;
  return nullptr;
}

static Node* TwoAnimatedNode() {
  return div("flex", div("size-8 bg-black animate-out fade-out-0 ease-linear duration-100")->test_id("a0"),
                div("size-8 bg-black animate-out fade-out-0 ease-linear duration-100")->test_id("a1"));
}

static Node* TwoResizedNode() {
  return div("w-full", div("w-full h-8 bg-blue-500")->test_id("r0"), div("w-full h-8 bg-red-500")->test_id("r1"));
}

static Node* QueryResizedNode() {
  return div("@container w-full", div("w-8 h-4 @md:h-8 bg-blue-500")->test_id("qc"));
}

static Node* ContainerAndObservedNode() {
  return div("w-full", div("@container w-full", div("w-8 h-4 @md:h-8 bg-blue-500")->test_id("cq"))->test_id("cbox"),
                div("w-full h-8 bg-red-500")->test_id("obs"));
}

static bool g_verify_arm = false;
static u32 g_verify_theme_renders = 0;
static bool g_verify_cleanup_ran = false;
static StateHandle<i32> g_verify_child_state;
static StateHandle<i32> g_verify_third_state;

static Node* VerifyThemeThird() {
  g_verify_third_state = use_state(0);
  return div("h-4 w-4", fmt("%d", g_verify_third_state.get()));
}

static Node* VerifyThemeSibling() {
  use_effect([] {
    return [] {
      g_verify_cleanup_ran = true;
      // Runs during unmount after VerifyThemeTeardownChild was freed; verify_note must not read
      // dangling s.rendering.
      g_verify_third_state.set(1);
    };
  });
  return div("h-4 w-4", "sib");
}

static Node* VerifyThemeTeardownChild() {
  g_verify_child_state = use_state(0);
  if (g_verify_arm) {
    g_verify_theme_renders++;
    if (g_verify_theme_renders == 2) {
      Theme* th = use_theme();
      (void)th;
      destroy_teardown_rt();
      return nullptr;
    }
  }
  return div("h-8 w-8 bg-blue-500", fmt("%d", g_verify_child_state.get()));
}

static Node* VerifyThemeTeardownRoot() {
  return div("flex", component(VerifyThemeTeardownChild), component(VerifyThemeSibling), component(VerifyThemeThird));
}

static Node* FocusScopeAutoFocusTeardownNode() {
  Ref<Element*> box = use_ref<Element*>(nullptr);
  overlay::use_focus_scope(box, {.active = true, .on_mount_auto_focus = [](Event&) { destroy_teardown_rt(); }});
  return div("h-16 w-32", el(Tag::Button, "h-8 w-16", "go"))->ref(box);
}

static Node* FocusScopeFocusHandlerTeardownNode() {
  Ref<Element*> box = use_ref<Element*>(nullptr);
  overlay::use_focus_scope(box, {.active = true});
  return div("h-16 w-32", el(Tag::Button, "h-8 w-16", "go")->on_focus([](Event&) { destroy_teardown_rt(); }))->ref(box);
}

static StateHandle<bool> g_events_flag;

static Node* FixupFocusTeardownNode() {
  g_events_flag = use_state(false);
  return div("h-16 w-32", el(Tag::Button, "h-8 w-16", "go")->test_id("btn")->disabled(g_events_flag.get()));
}

static Node* HoverRefreshTeardownNode() {
  g_events_flag = use_state(false);
  Str cls = g_events_flag.get() ? Str("ml-24 h-10 w-20 bg-blue-500") : Str("h-10 w-20 bg-blue-500");
  return div("h-32 w-64", div(cls, "hit")->test_id("hit")->on_pointer_leave([](Event&) { destroy_teardown_rt(); }));
}

static StateHandle<bool> g_a11y_toggle;

static Node* AccessTeardownNode() {
  g_a11y_toggle = use_state(false);
  return div("h-16 w-32", el(Tag::Button, "h-8 w-16", g_a11y_toggle.get() ? Str("after") : Str("before"))->test_id("abtn"));
}

TEST(ui_runtime_frame_teardown_in_on_frame_start) {
  Runtime* rt = heap_new<Runtime>();
  g_teardown_rt = rt;
  g_teardown_fired = false;
  rt->resize({200, 120}, 1);
  rt->mount(PlainNode);
  rt->on_frame_start = [] { destroy_teardown_rt(); };
  rt->frame(nullptr);
  EXPECT(g_teardown_fired);
  EXPECT(!g_teardown_rt);
}

TEST(ui_runtime_frame_teardown_in_layout_effect) {
  Runtime* rt = heap_new<Runtime>();
  g_teardown_rt = rt;
  g_teardown_fired = false;
  rt->resize({200, 120}, 1);
  rt->mount(LayoutEffectTeardown);
  rt->frame(nullptr);
  EXPECT(g_teardown_fired);
  EXPECT(!g_teardown_rt);
}

TEST(ui_runtime_frame_teardown_in_effect) {
  Runtime* rt = heap_new<Runtime>();
  g_teardown_rt = rt;
  g_teardown_fired = false;
  rt->resize({200, 120}, 1);
  rt->mount(EffectTeardown);
  rt->frame(nullptr);
  EXPECT(g_teardown_fired);
  EXPECT(!g_teardown_rt);
}

TEST(ui_runtime_frame_teardown_in_chrome_and_hit_regions) {
  // Teardown inside on_chrome.
  {
    Runtime* rt = heap_new<Runtime>();
    g_teardown_rt = rt;
    g_teardown_fired = false;
    rt->resize({200, 120}, 1);
    rt->mount(PlainNode);
    rt->on_chrome = [](const platform::WindowChrome&) { destroy_teardown_rt(); };
    rt->frame(nullptr);
    EXPECT(g_teardown_fired);
    EXPECT(!g_teardown_rt);
  }
  // Teardown inside on_hit_regions.
  {
    Runtime* rt = heap_new<Runtime>();
    g_teardown_rt = rt;
    g_teardown_fired = false;
    platform::WindowFrame wf;
    wf.title_bar = platform::TitleBar::Custom;
    rt->set_window_frame(wf);
    rt->resize({200, 120}, 1);
    rt->mount(CaptionNode);
    rt->on_hit_regions = [](Slice<const platform::HitRegion>) { destroy_teardown_rt(); };
    rt->on_frame_end = [] { g_teardown_fired = false; };
    rt->frame(nullptr);
    EXPECT(g_teardown_fired);
    EXPECT(!g_teardown_rt);
  }
}

TEST(ui_runtime_frame_teardown_in_timer) {
  Runtime* rt = heap_new<Runtime>();
  g_teardown_rt = rt;
  g_teardown_fired = false;
  g_teardown_second_fired = false;
  g_teardown_clock = 1'000'000'000ULL;
  rt->options.now = [] { return g_teardown_clock; };
  rt->ui.options.now = [] { return g_teardown_clock; };
  rt->resize({200, 120}, 1);
  rt->mount(TimerTeardownNode);
  rt->frame(nullptr);
  EXPECT(!g_teardown_fired);
  g_teardown_clock += 50'000'000ULL;
  rt->frame(nullptr);
  EXPECT(g_teardown_fired);
  EXPECT(!g_teardown_second_fired);
  EXPECT(!g_teardown_rt);
}

TEST(ui_runtime_frame_teardown_in_render_verify) {
  Runtime* rt = heap_new<Runtime>();
  g_teardown_rt = rt;
  g_teardown_fired = false;
  g_verify_renders = 0;
  rt->ui.options.verify = true;
  rt->resize({200, 120}, 1);
  rt->mount(VerifyTeardownNode);
  rt->frame(nullptr);
  EXPECT(g_teardown_fired);
  EXPECT(!g_teardown_rt);
}

TEST(ui_runtime_frame_teardown_in_anim_idle) {
  Runtime* rt = heap_new<Runtime>();
  g_teardown_rt = rt;
  g_teardown_fired = false;
  g_teardown_second_fired = false;
  g_teardown_clock = 1'000'000'000ULL;
  rt->options.now = [] { return g_teardown_clock; };
  rt->ui.options.now = [] { return g_teardown_clock; };
  rt->resize({200, 120}, 1);
  rt->mount(TwoAnimatedNode);
  rt->frame(nullptr);
  Element* e0 = find_test_id(rt->doc.root, "a0");
  Element* e1 = find_test_id(rt->doc.root, "a1");
  REQUIRE(e0 && e1);
  REQUIRE(anim_on_idle(&rt->doc, e0, [] { destroy_teardown_rt(); }));
  REQUIRE(anim_on_idle(&rt->doc, e1, [] { g_teardown_second_fired = true; }));
  g_teardown_clock += 200'000'000ULL;
  rt->frame(nullptr);
  EXPECT(g_teardown_fired);
  EXPECT(!g_teardown_second_fired);
  EXPECT(!g_teardown_rt);
}

TEST(ui_runtime_frame_teardown_in_layout_observe) {
  // First layout_for_queries with two observed elements: destroying the runtime in the first
  // observer must not UAF the second element in notify_resized or touch Runtime after return.
  {
    Runtime* rt = heap_new<Runtime>();
    g_teardown_rt = rt;
    g_teardown_fired = false;
    g_teardown_second_fired = false;
    rt->resize({200, 120}, 1);
    rt->mount(TwoResizedNode);
    rt->frame(nullptr);
    Element* e0 = find_test_id(rt->doc.root, "r0");
    Element* e1 = find_test_id(rt->doc.root, "r1");
    REQUIRE(e0 && e1);
    layout_observe(e0, [](Element*) { destroy_teardown_rt(); });
    layout_observe(e1, [](Element*) { g_teardown_second_fired = true; });
    rt->resize({300, 120}, 1);
    rt->frame(nullptr);
    EXPECT(g_teardown_fired);
    EXPECT(!g_teardown_second_fired);
    EXPECT(!g_teardown_rt);
  }
  // Second layout_for_queries inside the container-query settlement loop.
  {
    Runtime* rt = heap_new<Runtime>();
    g_teardown_rt = rt;
    g_teardown_fired = false;
    rt->resize({200, 120}, 1);
    rt->mount(QueryResizedNode);
    rt->frame(nullptr);
    Element* child = find_test_id(rt->doc.root, "qc");
    REQUIRE(child);
    layout_observe(child, [](Element*) { destroy_teardown_rt(); });
    rt->resize({500, 120}, 1);
    rt->frame(nullptr);
    EXPECT(g_teardown_fired);
    EXPECT(!g_teardown_rt);
  }
}

TEST(ui_runtime_frame_teardown_in_overlays_frame) {
  // Teardown inside on_mount_auto_focus.
  {
    Runtime* rt = heap_new<Runtime>();
    g_teardown_rt = rt;
    g_teardown_fired = false;
    rt->resize({200, 120}, 1);
    rt->mount(FocusScopeAutoFocusTeardownNode);
    rt->frame(nullptr);
    EXPECT(g_teardown_fired);
    EXPECT(!g_teardown_rt);
  }
  // Teardown inside the focus handler invoked by PendingAuto's focus().
  {
    Runtime* rt = heap_new<Runtime>();
    g_teardown_rt = rt;
    g_teardown_fired = false;
    rt->resize({200, 120}, 1);
    rt->mount(FocusScopeFocusHandlerTeardownNode);
    rt->frame(nullptr);
    EXPECT(g_teardown_fired);
    EXPECT(!g_teardown_rt);
  }
}

TEST(ui_runtime_frame_teardown_in_events_update) {
  // Teardown inside fixup_focus's focus_changed callback.
  {
    Runtime* rt = heap_new<Runtime>();
    g_teardown_rt = rt;
    g_teardown_fired = false;
    rt->resize({200, 120}, 1);
    rt->mount(FixupFocusTeardownNode);
    rt->frame(nullptr);
    Element* btn = find_test_id(rt->doc.root, "btn");
    REQUIRE(btn);
    focus(&rt->doc, btn, true);
    rt->doc.focus_changed = [](Document*, Element*) { destroy_teardown_rt(); };
    g_events_flag.set(true);
    rt->frame(nullptr);
    EXPECT(g_teardown_fired);
    EXPECT(!g_teardown_rt);
  }
  // Teardown inside refresh_hover's PointerLeave listener.
  {
    Runtime* rt = heap_new<Runtime>();
    g_teardown_rt = rt;
    g_teardown_fired = false;
    rt->resize({300, 160}, 1);
    rt->mount(HoverRefreshTeardownNode);
    rt->frame(nullptr);
    Element* hit = find_test_id(rt->doc.root, "hit");
    REQUIRE(hit);
    platform::Event mv;
    mv.kind = platform::EventKind::MouseMove;
    mv.pos = center(hit);
    rt->input(mv);
    REQUIRE(rt->doc.hover == hit);
    g_events_flag.set(true);
    rt->frame(nullptr);
    EXPECT(g_teardown_fired);
    EXPECT(!g_teardown_rt);
  }
}

TEST(ui_runtime_frame_teardown_in_access_frame) {
  // AccessHears::All path.
  {
    Runtime* rt = heap_new<Runtime>();
    g_teardown_rt = rt;
    g_teardown_fired = false;
    rt->resize({200, 120}, 1);
    rt->mount(AccessTeardownNode);
    rt->frame(nullptr);
    AccessTree* t = access_enable(&rt->doc, &rt->text_input);
    t->on_events = [](AccessTree*) { destroy_teardown_rt(); };
    g_a11y_toggle.set(true);
    rt->frame(nullptr);
    EXPECT(g_teardown_fired);
    EXPECT(!g_teardown_rt);
  }
  // AccessHears::Focus path.
  {
    Runtime* rt = heap_new<Runtime>();
    g_teardown_rt = rt;
    g_teardown_fired = false;
    rt->resize({200, 120}, 1);
    rt->mount(AccessTeardownNode);
    rt->frame(nullptr);
    AccessTree* t = access_enable(&rt->doc, &rt->text_input);
    t->listening = [] { return AccessHears::Focus; };
    t->on_events = [](AccessTree*) { destroy_teardown_rt(); };
    Element* btn = find_test_id(rt->doc.root, "abtn");
    REQUIRE(btn);
    focus(&rt->doc, btn, true);
    rt->frame(nullptr);
    EXPECT(g_teardown_fired);
    EXPECT(!g_teardown_rt);
  }
}

TEST(ui_runtime_nested_notify_frame_hook_keeps_reentrancy_guard) {
  Runtime rt;
  rt.resize({200, 120}, 1);
  rt.mount(PlainNode);
  u32 chrome_calls = 0;
  u32 frame_starts = 0;
  rt.on_chrome = [&chrome_calls](const platform::WindowChrome&) { chrome_calls++; };
  rt.on_frame_start = [&rt, &frame_starts] {
    frame_starts++;
    if (frame_starts == 1) {
      rt.update_chrome();
      rt.frame(nullptr);  // must remain blocked by the outer notify_frame_hook guard
    }
  };
  rt.frame(nullptr);
  EXPECT_EQ(chrome_calls, 1u);
  EXPECT_EQ(frame_starts, 1u);
  EXPECT_EQ(rt.stats.frame, 1u);
}

TEST(ui_runtime_frame_unmount_container_in_layout_observe) {
  Runtime rt;
  rt.resize({200, 120}, 1);
  rt.mount(ContainerAndObservedNode);
  rt.frame(nullptr);
  Element* obs = find_test_id(rt.doc.root, "obs");
  REQUIRE(obs);
  bool unmounted = false;
  layout_observe(obs, [&rt, &unmounted](Element*) {
    unmounted = true;
    rt.ui.unmount();
  });
  rt.resize({500, 120}, 1);
  rt.frame(nullptr);
  EXPECT(unmounted);
  EXPECT(!rt.doc.root);
}

TEST(ui_runtime_frame_teardown_in_render_verify_with_theme_hook) {
  Runtime* rt = heap_new<Runtime>();
  g_teardown_rt = rt;
  g_teardown_fired = false;
  g_verify_arm = false;
  g_verify_theme_renders = 0;
  g_verify_cleanup_ran = false;
  rt->resize({200, 120}, 1);
  rt->mount(VerifyThemeTeardownRoot);
  rt->frame(nullptr);
  rt->ui.options.verify = true;
  g_verify_arm = true;
  g_verify_child_state.set(1);
  rt->frame(nullptr);
  EXPECT(g_teardown_fired);
  EXPECT(g_verify_cleanup_ran);
  EXPECT(!g_teardown_rt);
}

TEST(ui_runtime_events_update_unmount_in_focus_changed_now_zero) {
  Runtime rt;
  rt.resize({200, 120}, 1);
  rt.mount(FixupFocusTeardownNode);
  rt.frame(nullptr);
  Element* btn = find_test_id(rt.doc.root, "btn");
  REQUIRE(btn);
  platform::Event mv;
  mv.kind = platform::EventKind::MouseMove;
  mv.pos = center(btn);
  rt.input(mv);
  focus(&rt.doc, btn, true);
  static Runtime* unmount_rt = nullptr;
  static bool unmounted = false;
  unmount_rt = &rt;
  unmounted = false;
  rt.doc.focus_changed = [](Document*, Element*) {
    unmounted = true;
    unmount_rt->ui.unmount();
  };
  g_events_flag.set(true);
  rt.ui.render();
  events_update(&rt.doc);
  unmount_rt = nullptr;
  EXPECT(unmounted);
  EXPECT(!rt.doc.root);
}

TEST(ui_runtime_update_chrome_unmount_in_on_chrome_no_uaf) {
  // Unmounting inside on_chrome during update_chrome must not read freed root->style.
  {
    Runtime rt;
    rt.resize({200, 120}, 1);
    rt.mount(PlainNode);
    bool fired = false;
    rt.on_chrome = [&rt, &fired](const platform::WindowChrome&) {
      fired = true;
      rt.ui.unmount();
    };
    rt.update_chrome();
    EXPECT(fired);
    EXPECT(!rt.doc.root);
  }
  // Destroying Runtime inside on_chrome during update_chrome remains safe.
  {
    Runtime* rt = heap_new<Runtime>();
    g_teardown_rt = rt;
    g_teardown_fired = false;
    rt->resize({200, 120}, 1);
    rt->mount(PlainNode);
    rt->on_chrome = [](const platform::WindowChrome&) { destroy_teardown_rt(); };
    rt->update_chrome();
    EXPECT(g_teardown_fired);
    EXPECT(!g_teardown_rt);
  }
}
}  // namespace iw::ui::test_runtime
