// bench_tree_rerender_leaf: the component tree alone when one small component's state changes (the
// status label of the 10k-row list): the render pass finds the dirty component, renders it and
// reconciles its few elements, skipping the 10k rows.
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

BENCH(tree_rerender_leaf_list_10k) {
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  b.metric("elements", s->elements());
  b.run([&] {
    g_ticker.set(g_ticker.get() == 1000 ? 1001u : 1000u);
    s->rt.ui.render();
    clear_dirty(s->rt.doc.root);
    const RenderStats& st = s->rt.ui.stats();
    b.count("rendered", st.rendered);
    b.count("touched", st.touched);
    b.count("changed", st.changed);
  });
  heap_delete(s);
}

// Implementation files last (unity build).
#include "unity_ui.inc"
