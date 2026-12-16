// ui perf budgets: the deterministic work counters of a frame (ui/runtime.h FrameStats) for the
// interactions the benchmarks time (bench/scenes.h scenes on the headless runtime), checked in every
// test run on every OS. Timings are noisy on shared machines and CI runners; these counters are
// not, so an algorithmic regression (a hover that restyles the page, a scroll whose work grows
// with the list, a steady frame that allocates) fails here whatever the timing noise. Timing
// belongs to the bench executables (tools/perf.ps1). Budgets leave headroom over the measured values
// (noted with each) and fail on work that grows with the document. With -v the counters print.
#include "test.h"
#include "../bench/scenes.h"
#include "ui/footprint.h"

namespace iw::ui::test_perf {

using namespace iw::bench;

bool verbose_counters() { return test::verbose(); }

TEST(ui_perf_frame_batch_parity) {
  gpu::DrawList dl;
  dl.batches.push({0, 3, 5, gpu::NeedsEffects});
  RecordedFrame expected;
  record_frame(&expected, dl);

  // Set tail bytes in the final array elements, not in temporaries copied by value.
  constexpr usize end = offsetof(gpu::Batch, needs) + sizeof(gpu::Batch::needs);
  u8 bytes[sizeof(gpu::Batch)];
  memcpy(bytes, dl.batches.data, sizeof bytes);
  memset(bytes + end, 0, sizeof bytes - end);
  memcpy(dl.batches.data, bytes, sizeof bytes);
  memset(bytes + end, 0xff, sizeof bytes - end);
  memcpy(expected.batches.data, bytes, sizeof bytes);
  EXPECT(same_frame(dl, expected));

  record_frame(&expected, dl);
  expected.batches[0].needs = gpu::NeedsTransforms;
  EXPECT(!same_frame(dl, expected));
}

TEST(ui_perf_list_full_repaint_work) {
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  auto& rt = s->rt;
  // Damage the viewport without invalidating the caches: the same output through the warm index.
  paint_damage(&rt.doc, {0, 0, rt.doc.viewport.x, rt.doc.viewport.y});
  PaintStats warm = paint(&rt.doc, &rt.dl, rt.paint_ctx);
  RecordedFrame expected;
  record_frame(&expected, rt.dl);
  u32 bounds = iw_test_paint_index_bounds, contributions = iw_test_paint_child_contributions;
  u64 visits = iw_test_paint_update_visits, allocs = heap_alloc_count();
  paint_invalidate(&rt.doc);
  PaintStats full = paint(&rt.doc, &rt.dl, rt.paint_ctx);
  allocs = heap_alloc_count() - allocs;
  bounds = iw_test_paint_index_bounds - bounds;
  contributions = iw_test_paint_child_contributions - contributions;
  visits = iw_test_paint_update_visits - visits;
  EXPECT(warm.full && full.full && full.quads > 0);
  EXPECT(same_frame(rt.dl, expected));
  EXPECT_EQ(allocs, 0u);
  EXPECT_EQ(bounds, g_scene_list_rows);  // only the list needs an index
  EXPECT_EQ(contributions, visits);  // collect each visited child once during the exact rebuild
  if (verbose_counters())
    printf("  %u index bounds, %u child contributions, %llu visits, %u quads (%016llx)\n",
           bounds, contributions, (unsigned long long)visits, full.quads,
           (unsigned long long)hash_bytes(rt.dl.quads.data, rt.dl.quads.len * sizeof(gpu::Quad)));
  heap_delete(s);
}

TEST(ui_perf_full_frames_skip_edge_owner_probes) {
  auto check = [](const char* name, const PaintStats& p) {
    if (verbose_counters()) printf("  %s: %u edge-owner probes, %u grid notes, %u deferred, %u updated, %u visited, %u quads\n",
        name, iw_test_edge_owner_probes, iw_test_grid_skip_notes, p.deferred, p.updated, p.visited, p.quads);
    EXPECT(p.full && p.updated && p.visited && p.quads);
    EXPECT_EQ(iw_test_edge_owner_probes, 0u);
    EXPECT_EQ(iw_test_grid_skip_notes, 0u);
  };
  const SceneKind kinds[] = {SceneKind::List, SceneKind::Gallery};
  for (auto kind : kinds) {
    Scene* s = heap_new<Scene>(kind);
    if (kind == SceneKind::List) {
      iw_test_edge_owner_probes = iw_test_grid_skip_notes = 0;
      s->frame();
      check("cold list", s->rt.stats.paint);
    }
    s->settle();
    iw_test_edge_owner_probes = iw_test_grid_skip_notes = 0;
    paint_invalidate(&s->rt.doc);
    auto p = paint(&s->rt.doc, &s->rt.dl, s->rt.paint_ctx);
    check(kind == SceneKind::List ? "full list" : "full gallery", p);
    heap_delete(s);
  }
}

TEST(ui_perf_list_pointer_miss_and_burst) {
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  auto walks = iw_test_hit_walks;
  auto checks = iw_test_hit_checks, stores = iw_test_hit_stores;
  const f32 xs[] = {24, 50, 600, 1250};
  for (u32 i = 0; i < 64; ++i)
    EXPECT(hit_test(&s->rt.doc, {xs[i & 3], 60 + (f32)(i / 4) * 45.5f}).el);
  EXPECT_EQ(iw_test_hit_walks - walks, 64u);
  EXPECT_EQ(iw_test_hit_checks - checks, 0u);
  EXPECT_EQ(iw_test_hit_stores - stores, 0u);
  if (verbose_counters()) printf("  distinct: %llu walks, %u validations, %u stores\n",
      iw_test_hit_walks - walks, iw_test_hit_checks - checks, iw_test_hit_stores - stores);

  Element* rows[] = {s->by_id("row-a"), s->by_id("row-b")};
  V2 points[] = {s->center(rows[0]), s->center(rows[1])};
  auto move = [&](u32 i) {
    s->send({.kind = platform::EventKind::MouseMove, .pos = points[i]});
    EXPECT(rows[i]->state & StateHover);
    EXPECT(!(rows[i ^ 1]->state & StateHover));
  };
  move(1);
  s->frame();
  for (u32 i = 0; i < 4; ++i) move(i & 1);
  walks = iw_test_hit_walks;
  checks = iw_test_hit_checks;
  stores = iw_test_hit_stores;
  for (u32 i = 0; i < 64; ++i) move(i & 1);
  EXPECT_EQ(iw_test_hit_walks - walks, 0u);
  EXPECT_EQ(iw_test_hit_checks - checks, 64u);
  EXPECT_EQ(iw_test_hit_stores - stores, 0u);
  if (verbose_counters()) printf("  alternating: %llu walks, %u validations, %u stores\n",
      iw_test_hit_walks - walks, iw_test_hit_checks - checks, iw_test_hit_stores - stores);
  heap_delete(s);
}

void print_frame(const char* what, const FrameStats& f) {
  if (!verbose_counters()) return;
  printf("  %-28s rendered %u, style visited %u resolved %u restyled %u, layout visits %llu runs %llu, paint updated %u "
         "visited %u quads %u damage %.1f kpx, glyph lookups %u, shapes %u, allocs %llu\n",
         what, f.render.rendered, f.style.visited, f.style.resolved, f.style.changed, (unsigned long long)f.layout.visits,
         (unsigned long long)f.layout.runs, f.paint.updated, f.paint.visited, f.paint.quads, (f64)f.paint.damage_px * 1e-3,
         f.glyph_lookups, f.text_shapes, (unsigned long long)f.allocs);
}

// The largest value of each counter over a few frames of an interaction (after a warm-up that
// cached both of its states).
struct Peak {
  FrameStats max;
  void add(const FrameStats& f) {
    FrameStats& m = max;
    m.render.rendered = iw::max(m.render.rendered, f.render.rendered);
    m.render.touched = iw::max(m.render.touched, f.render.touched);
    m.style.visited = iw::max(m.style.visited, f.style.visited);
    m.style.resolved = iw::max(m.style.resolved, f.style.resolved);
    m.style.computed = iw::max(m.style.computed, f.style.computed);
    m.style.changed = iw::max(m.style.changed, f.style.changed);
    m.layout.visits = iw::max(m.layout.visits, f.layout.visits);
    m.layout.runs = iw::max(m.layout.runs, f.layout.runs);
    m.paint.updated = iw::max(m.paint.updated, f.paint.updated);
    m.paint.visited = iw::max(m.paint.visited, f.paint.visited);
    m.paint.quads = iw::max(m.paint.quads, f.paint.quads);
    m.paint.damage_px = iw::max(m.paint.damage_px, f.paint.damage_px);
    m.glyph_lookups = iw::max(m.glyph_lookups, f.glyph_lookups);
    m.glyph_rasters = iw::max(m.glyph_rasters, f.glyph_rasters);
    m.text_shapes = iw::max(m.text_shapes, f.text_shapes);
    m.text_lines = iw::max(m.text_lines, f.text_lines);
    m.allocs = iw::max(m.allocs, f.allocs);
  }
};

template<typename F> FrameStats peak_of(Scene* s, const char* what, F&& interaction) {
  for (u32 i = 0; i < 4; i++) interaction();
  Peak p;
  for (u32 i = 0; i < 4; i++) {
    interaction();
    p.add(s->rt.stats);
  }
  print_frame(what, p.max);
  return p.max;
}

// Heap allocations of a frame that shapes a changed text: none on Windows and Linux; on macOS the
// fonts module's CoreText path allocates while shaping (measured 2 per shaped label in CI).
#if IW_OS_MACOS
constexpr u64 kShapeAllocs = 2;
#else
constexpr u64 kShapeAllocs = 0;
#endif

#define BUDGET(value, limit) \
  EXPECTF((u64)(value) <= (u64)(limit), "%s: %s = %llu, budget %llu", what, #value, (unsigned long long)(value), \
          (unsigned long long)(limit))

// Hovering a button of the gallery restyles and repaints the button alone: no render, no layout,
// a damage the size of the button, nothing allocated or rasterized.
TEST(ui_perf_budget_gallery_hover) {
  Scene* s = heap_new<Scene>(SceneKind::Gallery);
  s->settle();
  const char* what = "gallery hover";
  FrameStats f = peak_of(s, what, [&] { s->hover(); });
  BUDGET(f.render.rendered, 0);
  BUDGET(f.style.visited, 16);   // measured 8 (the button and its path from the root)
  BUDGET(f.style.resolved, 4);   // 2
  BUDGET(f.style.changed, 2);    // 1
  BUDGET(f.layout.visits, 0);
  BUDGET(f.paint.updated, 2);    // 1
  BUDGET(f.paint.visited, 64);   // 47
  BUDGET(f.paint.quads, 16);     // 8
  BUDGET(f.paint.damage_px, 4000);  // 3040: the button (80 x 36) with its antialiasing
  BUDGET(f.text_shapes, 0);
  BUDGET(f.glyph_rasters, 0);
  BUDGET(f.allocs, 0);
  heap_delete(s);
}

// Steady frames of every gallery interaction allocate nothing, and nothing is shaped or rasterized
// again once both states were seen.
TEST(ui_perf_budget_gallery_steady_frames) {
  Scene* s = heap_new<Scene>(SceneKind::Gallery);
  s->settle();
  struct Case {
    const char* name;
    void (Scene::*fn)();
  };
  const Case cases[] = {{"gallery focus", &Scene::focus},   {"gallery scroll", &Scene::scroll},
                        {"gallery text", &Scene::text},     {"gallery theme", &Scene::theme},
                        {"gallery resize", &Scene::resize}};
  for (const Case& c : cases) {
    const char* what = c.name;
    FrameStats f = peak_of(s, what, [&] { (s->*c.fn)(); });
    BUDGET(f.allocs, c.fn == &Scene::text ? kShapeAllocs : 0);
    BUDGET(f.glyph_rasters, 0);
    BUDGET(f.style.computed, 0);
    if (c.fn == &Scene::text) {
      BUDGET(f.render.rendered, 1);  // the status label's component
      BUDGET(f.text_shapes, 1);
      BUDGET(f.layout.visits, 40);   // measured 11 in the list header; the gallery's is a flex row
    }
    if (c.fn == &Scene::focus) {
      BUDGET(f.layout.visits, 0);    // a focus ring is paint only
      BUDGET(f.paint.updated, 4);
    }
  }
  heap_delete(s);
}

// The work of hovering a row, changing a text and scrolling a list must not grow with the list:
// the same frames on a list four times longer cost the same (paint walks only the rows near the
// damage, the cascade only the changed rows, layout only what moved).
TEST(ui_perf_budget_list_work_is_independent_of_rows) {
  u32 saved = g_scene_list_rows;
  FrameStats small[3], big[3];
  const char* names[3] = {"list hover", "list text", "list scroll"};
  for (u32 pass = 0; pass < 2; pass++) {
    g_scene_list_rows = pass ? 2000 : 500;
    Scene* s = heap_new<Scene>(SceneKind::List);
    s->settle();
    FrameStats* out = pass ? big : small;
    out[0] = peak_of(s, names[0], [&] { s->hover(); });
    out[1] = peak_of(s, names[1], [&] { s->text(); });
    out[2] = peak_of(s, names[2], [&] { s->scroll(); });
    heap_delete(s);
  }
  g_scene_list_rows = saved;
  for (u32 k = 0; k < 3; k++) {
    const char* what = names[k];
    const FrameStats &a = small[k], &b = big[k];
    // Element addresses affect memo eviction, not which parts of the tree need visiting.
    BUDGET(b.style.visited, a.style.visited);
    BUDGET(b.layout.visits, a.layout.visits);
    BUDGET(b.layout.runs, a.layout.runs);
    BUDGET(b.paint.updated, a.paint.updated);
    BUDGET(b.paint.visited, a.paint.visited + 8);  // child index searches may look at a few more
    BUDGET(b.paint.quads, a.paint.quads);
    BUDGET(b.allocs, k == 1 ? kShapeAllocs : 0);
    BUDGET(b.style.computed, 0);
  }
  // Absolute budgets on the larger list.
  const char* what = "list hover";
  BUDGET(big[0].style.resolved, 10);  // measured 8: two rows and their children
  BUDGET(big[0].layout.visits, 0);
  BUDGET(big[0].paint.quads, 64);     // 46
  what = "list text";
  BUDGET(big[1].layout.visits, 16);   // 11
  what = "list scroll";
  BUDGET(big[2].layout.visits, 0);
  BUDGET(big[2].paint.visited, 200);  // 132: the visible rows
}

template<typename Check> void check_list_theme_toggles(Check check) {
  u32 saved = g_scene_list_rows;
  g_scene_list_rows = 500;
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  for (u32 i = 0; i < 2; i++) {
    s->theme();
    Element* last_row = s->scroller()->last;
    EXPECT(element_box(last_row, &s->rt.doc).border.y0 >= s->rt.doc.viewport.y);
    EXPECT_EQ(last_row->last->style->text.color, rgb(i == 0 ? 0xa1a1aa : 0x71717a));
    check(s->rt.stats);
  }
  heap_delete(s);
  g_scene_list_rows = saved;
}

TEST(ui_list_offscreen_row_follows_theme) {
  check_list_theme_toggles([](const FrameStats&) {});
}

TEST(ui_perf_budget_list_theme_rule_matches) {
  check_list_theme_toggles([](const FrameStats& f) {
    const char* what = "list theme";
    print_frame(what, f);
    // Each row, icon, label and trailing text is visited; only the matches are shared.
    EXPECT(f.style.visited >= 4 * g_scene_list_rows);
    BUDGET(f.style.resolved, 32);
  });
}

// A label changing width inside a row of the list (a fixed height, filling the list's width) lays
// out that row alone, whatever the number of rows: the row is a relayout boundary (layout's
// invalidate: before, every row of the list was visited again, 10009 visits with 10k rows).
TEST(ui_perf_budget_list_row_text_layout) {
  u32 saved = g_scene_list_rows;
  g_scene_list_rows = 2000;
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  Element* label = s->by_id("row-a")->first->next;  // the row's version text
  Str original = label->text;  // the tree's own storage: put back before the tree frees it
  Str texts[2] = {"v1.0.4-beta.4", "v1.0.4-beta.4-with-a-longer-tag"};
  const char* what = "list row text";
  FrameStats f = peak_of(s, what, [&, k = 0u]() mutable {
    label->text = texts[k++ & 1];
    mark_dirty(label, DirtyLayout | DirtyPaint);
    s->frame();
  });
  BUDGET(f.layout.visits, 16);  // measured 10: the label, its row and the path from the root
  BUDGET(f.layout.runs, 4);
  label->text = original;
  heap_delete(s);
  g_scene_list_rows = saved;
}

// Memory budgets (bytes), with the values measured on Windows in the comments.
constexpr u64 kTreePerElement = 950;           // 842: elements (472 B with the tree's own), regions, strings
constexpr u64 kPaintPerElement = 184;          // 165: 144 B caches (scroll moves) in chunks of 256
constexpr u64 kTextPerLayout = 960;            // 870 (fonts differ by OS)
constexpr u64 kStylesAndClasses = 1150 << 10;  // the class sets and computed styles the scene uses
constexpr u64 kTotalPerElement = 4500;         // the scene's own, the 1 MB glyph atlas included
constexpr u64 kListRowBytes = 7900;            // 7227 for a row of four elements

// Memory: what the UI holds (ui/footprint.h: the capacities of what the modules allocated, so the
// same in every run) for the gallery scene, and what a row adds to the list. A field added to
// Element, a cache that grows, arrays reserved larger or a pool that keeps more fail here on every
// OS. Shaping differs a little between the OSes' fonts: the budgets leave room for it.
TEST(ui_perf_budget_memory) {
  for (u32 i = 0; i < 3; i++) style_sweep();  // what earlier tests interned
  Footprint* f = heap_new<Footprint>();
  Scene* s = heap_new<Scene>(SceneKind::Gallery);
  s->settle();
  // Fields are made when an input is first edited or focused: make one.
  auto find_input = [](auto& self, Element* el) -> Element* {
    if (el->tag == Tag::Input) return el;
    for (Element* c = el->first; c; c = c->next)
      if (Element* found = self(self, c)) return found;
    return nullptr;
  };
  Element* input = find_input(find_input, s->rt.doc.root);
  EXPECT(input && text_field(&s->rt.text_input, input));
  s->settle();
  footprint(&s->rt, f);
  heap_delete(s);
  const char* what = "gallery memory";
  u32 n = max(1u, f->elements);
  if (verbose_counters()) {
    String o;
    footprint_report(*f, &o);
    printf("%s", o.c_str());
  }
  BUDGET(f->element_size, 280);                    // sizeof(Element): grows only by agreement (dom.h)
  BUDGET(f->tree_parts.element_size, 384);         // its tree pool block (HostElement): the next class is 448
  BUDGET(f->tree_reserved / n, kTreePerElement);
  BUDGET(f->layout / n, 280);                      // LayoutCache (256 B) per laid out element, few extensions
  BUDGET(f->paint / n, kPaintPerElement);
  BUDGET(f->text / max(1u, f->text_layouts + f->text_fields), kTextPerLayout);
  EXPECT(f->text_fields > 0);                      // the gallery's inputs: their blocks count in text
  EXPECT(f->layout_reserved >= f->layout);         // the pools' chunks, reported apart from the caches in use
  BUDGET(f->styles_used + f->classes_used, kStylesAndClasses);  // (other tests' styles may stay interned)
  BUDGET((footprint_own(*f) - f->scratch) / n, kTotalPerElement);  // the scratch arena is the thread's, not the scene's
  // The list: a row (four elements: the row, an icon, two texts) costs the same however many there are.
  u64 bytes[2];
  u32 elements[2];
  u64 parts[2][5];
  u32 saved = g_scene_list_rows;
  for (u32 pass = 0; pass < 2; pass++) {
    for (u32 i = 0; i < 3; i++) style_sweep();
    g_scene_list_rows = pass ? 2000 : 500;
    s = heap_new<Scene>(SceneKind::List);
    s->settle();
    footprint(&s->rt, f);
    bytes[pass] = footprint_total(*f) - f->atlas - f->scratch;  // the atlas and scratch do not grow per row
    elements[pass] = f->elements;
    u64 p[5] = {f->tree_reserved, f->layout, f->text, f->paint, f->styles + f->classes};
    memcpy(parts[pass], p, sizeof p);
    heap_delete(s);
  }
  g_scene_list_rows = saved;
  what = "list memory per row";
  u64 per_row = (bytes[1] - bytes[0]) / 1500;
  if (verbose_counters()) {
    auto row = [&](u32 k) { return (f64)(parts[1][k] - parts[0][k]) / 1500; };
    printf("  list: %u -> %u elements, %.1f -> %.1f KB: %llu bytes per row (tree %.0f, layout %.0f, text %.0f, paint %.0f, "
           "styles %.0f)\n",
           elements[0], elements[1], (f64)bytes[0] / 1024, (f64)bytes[1] / 1024, (unsigned long long)per_row, row(0), row(1),
           row(2), row(3), row(4));
  }
  BUDGET(elements[1] - elements[0], 4 * 1500);
  BUDGET(per_row, kListRowBytes);
  heap_delete(f);
}

}  // namespace iw::ui::test_perf
