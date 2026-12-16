// bench_layout_flex_10k: layout alone, the whole tree again (layout_invalidate): the 10k-row list
// (flex rows, fixed heights, text leaves measured from their cached text layouts) and the gallery
// page. Reported per element too.
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

static void relayout_case(Bench& b, SceneKind kind) {
  Scene* s = heap_new<Scene>(kind);
  s->settle();
  u32 n = s->elements();
  b.metric("elements", n);
  b.run([&] {
    LayoutStats st;
    s->rt.layout_ctx.stats = &st;
    layout_invalidate(s->rt.doc.root);
    layout(&s->rt.doc, s->rt.layout_ctx);
    s->rt.layout_ctx.stats = nullptr;
    clear_dirty(s->rt.doc.root);
    b.count("visits", (f64)st.visits);
    b.count("runs", (f64)st.runs);
    b.count("text_measures", (f64)st.text_measures);
  });
  b.metric("ns_per_element", b.stats.median / n, "ns");
  heap_delete(s);
}

BENCH(layout_full_list_10k) { relayout_case(b, SceneKind::List); }
BENCH(layout_full_gallery) { relayout_case(b, SceneKind::Gallery); }

// Implementation files last (unity build).
#include "unity_ui.inc"
