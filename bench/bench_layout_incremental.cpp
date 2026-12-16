// bench_layout_incremental: layout alone after small changes: one row label of the 10k list changes
// length (its text is measured again; the row is a fixed-height box, so nothing else moves), and
// the text page's width changes (every paragraph wraps again: text layouts rebuild their lines).
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

BENCH(layout_one_label_list_10k) {
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  Element* label = s->by_id("row-a")->first->next;  // the row's version text
  Str texts[2] = {"v1.0.4-beta.4", "v1.0.4-beta.4-with-a-longer-tag"};
  u32 k = 0;
  b.metric("elements", s->elements());
  b.run([&] {
    label->text = texts[k++ & 1];
    mark_dirty(label, DirtyLayout | DirtyPaint);
    LayoutStats st;
    s->rt.layout_ctx.stats = &st;
    layout(&s->rt.doc, s->rt.layout_ctx);
    s->rt.layout_ctx.stats = nullptr;
    clear_dirty(s->rt.doc.root);
    b.count("visits", (f64)st.visits);
    b.count("runs", (f64)st.runs);
    b.count("text_measures", (f64)st.text_measures);
  });
  heap_delete(s);
}

BENCH(layout_resize_text_page) {
  Scene* s = heap_new<Scene>(SceneKind::Text);
  s->settle();
  bool wide = true;
  b.metric("elements", s->elements());
  b.run([&] {
    wide = !wide;
    s->rt.doc.viewport = wide ? V2{1280, 800} : V2{1040, 800};
    layout_invalidate(s->rt.doc.root);  // what the runtime's resize does at a new width (via the root)
    LayoutStats st;
    s->rt.layout_ctx.stats = &st;
    layout(&s->rt.doc, s->rt.layout_ctx);
    s->rt.layout_ctx.stats = nullptr;
    clear_dirty(s->rt.doc.root);
    b.count("visits", (f64)st.visits);
    b.count("runs", (f64)st.runs);
    b.count("text_measures", (f64)st.text_measures);
  });
  heap_delete(s);
}

// Implementation files last (unity build).
#include "unity_ui.inc"
