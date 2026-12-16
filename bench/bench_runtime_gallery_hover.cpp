// bench_runtime_gallery_hover: the whole frame pipeline (render, styles, layout, paint) of the gallery
// page when the pointer enters and leaves a button, headless (no backend: the UI's CPU work only).
// One iteration is one frame: the pointer enters on odd iterations and leaves on even ones.
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

BENCH(runtime_gallery_hover) {
  Scene* s = heap_new<Scene>(SceneKind::Gallery);
  s->settle();
  b.metric("elements", s->elements());
  b.run(steps([] {}, [&] { s->hover(); }, [&] {
    b.require_work(!!(s->hover_target()->state & StateHover) == s->hovered, "hover should enter and leave the button");
    count_frame(b, s->rt.stats);
  }));
  heap_delete(s);
}

// Implementation files last (unity build).
#include "unity_ui.inc"
