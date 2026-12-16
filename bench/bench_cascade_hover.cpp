// bench_cascade_hover: the cascade alone (resolve_styles) when the pointer enters and leaves an
// element: the hover bits the events module sets on the element and its ancestors, then the
// incremental restyle. Scenes: a button of the gallery, rows of the 10k list (one row enters as the
// next one leaves), the leaf of a 128-level tree (all 128 ancestors have hover styles).
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

static void hover_case(Bench& b, SceneKind kind) {
  Scene* s = heap_new<Scene>(kind);
  s->settle();
  Element* target = s->hover_target();
  Element* other = kind == SceneKind::List ? s->by_id("row-b") : nullptr;
  // The pointer is inside the page: the ancestors stay hovered, only the path below them changes.
  Element* stop = kind == SceneKind::Deep ? s->rt.doc.root->first : target;
  set_hover(stop->parent, nullptr, true);
  resolve_styles(&s->rt.doc);
  clear_dirty(s->rt.doc.root);
  bool on = false;
  b.metric("elements", s->elements());
  b.run([&] {
    on = !on;
    set_hover(target, stop->parent, on);
    if (other) set_hover(other, other->parent, !on);
    ResolveStats st;
    resolve_styles(&s->rt.doc, {}, &st);
    clear_dirty(s->rt.doc.root);
    b.count("visited", st.visited);
    b.count("resolved", st.resolved);
    b.count("computed", st.computed);
    b.count("restyled", st.changed);
  });
  heap_delete(s);
}

BENCH(cascade_hover_gallery_button) { hover_case(b, SceneKind::Gallery); }
BENCH(cascade_hover_list_10k_rows) { hover_case(b, SceneKind::List); }
BENCH(cascade_hover_deep_128) { hover_case(b, SceneKind::Deep); }

// Implementation files last (unity build).
#include "unity_ui.inc"
