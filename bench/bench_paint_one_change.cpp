// bench_paint_one_change: paint alone after one element changed: a row of the 10k list switches
// between two styles (its hover background: the damage is the row), and the list scrolls by one row
// (the damage is the whole viewport of the list, the rows walked are the visible ones).
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

BENCH(paint_one_row_list_10k) {
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  Element* row = s->by_id("row-a");
  // The row's two styles (with and without hover), resolved once.
  const Style* plain = row->style;
  row->state |= StateHover;
  for (Element* e = row; e; e = e->parent) mark_dirty(e, DirtyStyle);
  s->settle();
  const Style* hovered = row->style;
  IW_CHECK(hovered != plain);
  bool on = false;
  b.metric("elements", s->elements());
  b.run([&] {
    on = !on;
    row->style = on ? plain : hovered;  // (the cascade's references stay with the cached styles)
    mark_dirty(row, DirtyPaint);
    PaintStats st = paint(&s->rt.doc, &s->rt.dl, s->rt.paint_ctx);
    b.count("visited", st.visited);
    b.count("updated", st.updated);
    b.count("quads", st.quads);
    b.count("damage_kpx", (f64)st.damage_px * 1e-3);
  });
  row->style = hovered;
  heap_delete(s);
}

BENCH(paint_scroll_list_10k) {
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  Element* list = s->by_id("list");
  bool down = false;
  b.metric("elements", s->elements());
  b.run([&] {
    down = !down;
    list->set_scroll({list->scroll().x, down ? 32.0f * 50 : 32.0f * 49});
    mark_dirty(list, DirtyPaint);
    PaintStats st = paint(&s->rt.doc, &s->rt.dl, s->rt.paint_ctx);
    b.count("visited", st.visited);
    b.count("updated", st.updated);
    b.count("quads", st.quads);
    b.count("damage_kpx", (f64)st.damage_px * 1e-3);
  });
  heap_delete(s);
}

// Many small invalidations outside the viewport: paint converts and culls the pending rects,
// but emits nothing. Queueing them is outside the measurement.
BENCH(paint_pending_damage) {
  constexpr u32 n = 2048;
  Scene* s = heap_new<Scene>(SceneKind::Gallery);
  s->settle();
  b.run(steps([&] {
    for (u32 i = 0; i < n; i++) {
      f32 x = 2000 + (f32)i;
      paint_damage(&s->rt.doc, {x, 10, x + 3, 20});
    }
  }, [&] {
    PaintStats st = paint(&s->rt.doc, &s->rt.dl, s->rt.paint_ctx);
    IW_CHECK(!st.damage_rects);
  }));
  heap_delete(s);
}

// Implementation files last (unity build).
#include "unity_ui.inc"
