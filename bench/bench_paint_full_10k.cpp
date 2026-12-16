// bench_paint_full_10k: paint alone, everything damaged (paint_invalidate): the visible part of the
// 10k-row list (paint walks only the rows near the damage), the gallery page and the text page,
// emitting their whole draw lists (text and icons from the warm glyph atlas).
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

static void repaint_case(Bench& b, SceneKind kind) {
  Scene* s = heap_new<Scene>(kind);
  s->settle();
  b.metric("elements", s->elements());
  b.run([&] {
    paint_invalidate(&s->rt.doc);
    PaintStats st = paint(&s->rt.doc, &s->rt.dl, s->rt.paint_ctx);
    b.count("visited", st.visited);
    b.count("updated", st.updated);
    b.count("quads", st.quads);
  });
  b.metric("quads_per_frame", s->rt.dl.quads.len);
  b.metric("ns_per_quad", b.stats.median / max(1u, s->rt.dl.quads.len), "ns");
  heap_delete(s);
}

BENCH(paint_full_list_10k) { repaint_case(b, SceneKind::List); }
BENCH(paint_full_gallery) { repaint_case(b, SceneKind::Gallery); }
BENCH(paint_full_text) { repaint_case(b, SceneKind::Text); }

// Implementation files last (unity build).
#include "unity_ui.inc"
