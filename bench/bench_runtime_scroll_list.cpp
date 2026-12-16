// bench_runtime_scroll_list: the whole frame pipeline when the 10k-row list scrolls a wheel notch
// (down on odd iterations, up on even ones): the wheel event, then layout of the new offset and the
// damage-driven repaint of the visible rows; headless (the UI's CPU work only).
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

BENCH(runtime_scroll_list_10k) {
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  b.metric("elements", s->elements());
  Element* list = s->scroller();
  f32 before;
  b.run(steps([&] { before = list->scroll().y; }, [&] { s->scroll(); }, [&] {
    b.require_work(s->scrolled ? list->scroll().y > before : list->scroll().y < before, "wheel input should move the list");
    count_frame(b, s->rt.stats);
  }));
  heap_delete(s);
}

// Implementation files last (unity build).
#include "unity_ui.inc"
