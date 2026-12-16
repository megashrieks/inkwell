// Same driver on both revisions: the baseline ignores the gutter utility. No window, text, or GPU.
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

static void gutter_layout_case(Bench& b, bool scroll) {
  Document doc;
  Element root;
  doc.root = &root;
  doc.viewport = {300, 240};
  root.classes = scroll ? Str("h-[240px] overflow-auto scrollbar-gutter-auto") : Str("h-[240px]");
  constexpr u32 count = 1000;
  Element* rows = (Element*)heap_alloc(count * sizeof(Element));
  for (u32 i = 0; i < count; ++i) {
    IW_NEW(rows + i) Element();
    rows[i].classes = "h-[20px]";
    append_child(&root, rows + i);
    mark_dirty(rows + i, DirtyStyle);
  }
  mark_dirty(&root, DirtyStyle);
  resolve_styles(&doc);
  LayoutStats stats;
  LayoutContext ctx{.stats = &stats};
  u64 allocs = heap_alloc_count(), start = time_ns();
  layout(&doc, ctx);
  u64 first_ns = time_ns() - start, first_allocs = heap_alloc_count() - allocs;
  b.metric("first_ns", (f64)first_ns);
  b.metric("first_allocs", (f64)first_allocs);
  b.metric("first_visits", (f64)stats.visits);
  b.metric("first_runs", (f64)stats.runs);
  clear_dirty(&root);
  bool changed = true;
  b.metric("rows", count);
  b.run([&] {
    f32 old = rows[count - 1].rect.w();
    doc.viewport.x = doc.viewport.x == 300 ? 320.f : 300.f;
    stats = {};
    layout_invalidate(&root);
    layout(&doc, ctx);
    changed &= rows[count - 1].rect.w() != old;
    clear_dirty(&root);
    b.count("visits", (f64)stats.visits);
    b.count("runs", (f64)stats.runs);
  });
  b.require_work(changed && rows[count - 1].rect.y1 == 20 * count &&
                 (scroll ? root.scroll_size().y == 20 * count : root.scroll_size().y == 0),
                 "last row must resize and the actual scroll extent must match the workload");
  layout_release_tree(&root);
  for (u32 i = 0; i < count; ++i) {
    style_release(rows + i);
    rows[i].~Element();
  }
  heap_free(rows);
  style_release(&root);
}

BENCH(layout_gutter_no_scrollers) { gutter_layout_case(b, false); }
BENCH(layout_gutter_list_1k) { gutter_layout_case(b, true); }

static void gutter_panels_case(Bench& b, Display root_display, u32 height) {
  constexpr u32 panels = 1000, rows = 34;
  u32 depth = root_display == Display::Flex ? 2 : 64, count = depth + panels * (1 + rows);
  ScrollbarStyle bars;
  bars.gutter = ScrollbarGutter::Auto;
  Style root_style, panel_style, row_style;
  root_style.layout.display = root_display;
  root_style.layout.flex_direction = FlexDirection::Column;
  panel_style.layout.height = len_px((f32)height);
  panel_style.layout.overflow_y = Overflow::Auto;
  panel_style.scrollbar = &bars;
  row_style.layout.height = len_px(10);
  Element* nodes = (Element*)heap_alloc(count * sizeof(Element));
  for (u32 i = 0; i < count; ++i) IW_NEW(nodes + i) Element();
  nodes->style = &root_style;
  for (u32 i = 1; i < depth; ++i) append_child(nodes + i - 1, nodes + i);
  for (u32 i = 0; i < panels; ++i) {
    Element* panel = nodes + depth + i * (1 + rows);
    panel->style = &panel_style;
    append_child(nodes + depth - 1, panel);
    for (u32 j = 1; j <= rows; ++j) {
      panel[j].style = &row_style;
      append_child(panel, panel + j);
    }
  }
  Document doc;
  doc.root = nodes;
  doc.viewport = {300, 240};
  LayoutStats stats;
  LayoutContext ctx{.stats = &stats};
  auto reset = [&] {
    // Drop first-solve decisions, but reuse the layout pools. Changing width makes every rect move.
    layout_release_tree(nodes);
    clear_dirty(nodes);
    if (height < 340)
      for (Element* p = nodes[depth - 1].first; p; p = p->next) p->gutters = 0;
    doc.viewport.x = doc.viewport.x == 300 ? 320.f : 300.f;
    stats = {};
  };
  b.run(steps(reset, [&] { layout(&doc, ctx); }, [&] {
    Element* panel = nodes[depth - 1].last;
    b.count("visits", (f64)stats.visits);
    b.count("caches", (f64)stats.caches);
    bool over = height < 340;
    b.require_work(stats.caches == count && panel->gutters == (over ? GutterRight : 0) && panel->scroll_size().y == 340 &&
                   panel->last->rect.w() == doc.viewport.x - (over ? 10 : 0) && panel->last->rect.y1 == 340,
                   "first layout must reserve a right gutter only when the fixed rows overflow");
  }));
  layout_release_tree(nodes);
  for (u32 i = 0; i < count; ++i) nodes[i].~Element();
  heap_free(nodes);
}

BENCH(layout_gutter_fitting_panels_1k) { gutter_panels_case(b, Display::Block, 340); }
BENCH(layout_gutter_stretched_fitting_1k) { gutter_panels_case(b, Display::Flex, 340); }
BENCH(layout_gutter_stretched_overflowing_1k) { gutter_panels_case(b, Display::Flex, 320); }

#include "unity_ui.inc"
