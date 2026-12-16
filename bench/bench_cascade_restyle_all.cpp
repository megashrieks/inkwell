// bench_cascade_restyle_all: every element of a scene resolved again with nothing changed (all
// DirtyStyle, warm caches): the per-element cost of the cascade's matching and cache lookup, the
// floor of any restyle. Reported per element too (ns_per_element).
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

static void restyle_case(Bench& b, SceneKind kind) {
  Scene* s = heap_new<Scene>(kind);
  s->settle();
  Array<Element*> all;
  collect_elements(s->rt.doc.root, &all);
  b.metric("elements", all.len);
  b.run([&] {
    for (Element* e : all) mark_dirty(e, DirtyStyle);
    ResolveStats st;
    resolve_styles(&s->rt.doc, {}, &st);
    clear_dirty(s->rt.doc.root);
    b.count("resolved", st.resolved);
    b.count("computed", st.computed);
  });
  b.metric("ns_per_element", b.stats.median / all.len, "ns");
  heap_delete(s);
}

BENCH(cascade_restyle_all_gallery) { restyle_case(b, SceneKind::Gallery); }
BENCH(cascade_restyle_all_list_10k) { restyle_case(b, SceneKind::List); }

// Implementation files last (unity build).
#include "unity_ui.inc"
