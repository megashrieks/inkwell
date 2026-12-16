// bench_memory_footprint: what each scene holds once its first frame is drawn (ui/footprint.h:
// allocation capacities, deterministic), per element and part by part: the element tree with the
// tree's bookkeeping, styles and class sets, layout and paint caches, text layouts, the glyph atlas
// and the draw list. The time is the scene's mount and first frame (headless, no backend); the
// counters are the bytes, so tools/perf.ps1 reports any change to them as a work change. The first
// run of each case prints how many elements use each optional element field (the data behind a
// hot/cold split of Element).
#include "harness.h"
#include "scenes.h"
#include "ui/footprint.h"

using namespace iw;
using namespace iw::bench;

namespace {

void footprint_case(Bench& b, SceneKind kind) {
  classes_set_log_unknown(false);
  Footprint* f = heap_new<Footprint>();
  bool printed = false;
  b.run([&] {
    for (u32 i = 0; i < 3; i++) style_sweep();  // the interned styles and class sets of earlier scenes go
    Scene* s = heap_new<Scene>(kind);
    s->settle();
    footprint(&s->rt, f);
    u32 n = max(1u, f->elements);
    b.count("elements", f->elements);
    b.count("bytes_per_element", (f64)footprint_total(*f) / n);
    b.count("tree_per_element", (f64)f->tree_reserved / n);
    b.count("styles_kb", (f64)f->styles / 1024);
    b.count("classes_kb", (f64)f->classes / 1024);
    b.count("layout_per_element", (f64)f->layout / n);
    b.count("paint_per_element", (f64)f->paint / n);
    b.count("text_per_layout", f->text_layouts ? (f64)f->text / f->text_layouts : 0.0);
    b.count("atlas_kb", (f64)f->atlas / 1024);
    b.count("draw_list_kb", (f64)f->draw_list / 1024);
    b.count("total_kb", (f64)footprint_total(*f) / 1024);
    if (!printed && !b.smoke) {
      printed = true;
      String o;
      footprint_report(*f, &o);
      printf("%s", o.c_str());
    }
    heap_delete(s);
  });
  heap_delete(f);
}

}  // namespace

BENCH(footprint_gallery) { footprint_case(b, SceneKind::Gallery); }
BENCH(footprint_list_10k) { footprint_case(b, SceneKind::List); }
BENCH(footprint_text) { footprint_case(b, SceneKind::Text); }
BENCH(footprint_deep_128) { footprint_case(b, SceneKind::Deep); }

// Implementation files last (unity build).
#include "unity_ui.inc"
