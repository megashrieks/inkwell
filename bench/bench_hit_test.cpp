// bench_hit_test: what is under the pointer (hit_test: reverse paint order with the last paint's
// bounds) at points spread over the window, and the events module's whole pointer move (hit test,
// hover bits, enter and leave dispatch) without the frame that follows.
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

static void hit_case(Bench& b, SceneKind kind) {
  Scene* s = heap_new<Scene>(kind);
  s->settle();
  V2 pts[256];
  Rng rng;
  for (V2& p : pts) p = {rng.range(0, s->viewport.x), rng.range(0, s->viewport.y)};
  u32 k = 0;
  b.metric("elements", s->elements());
  b.run([&] {
    HitResult h = hit_test(&s->rt.doc, pts[k++ & 255]);
    keep((u64)(uintptr_t)h.el);
  });
  heap_delete(s);
}

BENCH(hit_test_list_10k) { hit_case(b, SceneKind::List); }
BENCH(hit_test_gallery) { hit_case(b, SceneKind::Gallery); }
BENCH(hit_test_deep_128) { hit_case(b, SceneKind::Deep); }

BENCH(hit_test_offtrack_clipped_64) {
  Document doc;
  doc.viewport = {100, 80};
  Style plain{}, clip{}, scroll{};
  clip.layout.overflow_x = clip.layout.overflow_y = Overflow::Hidden;
  clip.layout.border[SideRight] = 12;
  scroll.layout.overflow_y = Overflow::Auto;
  Element root, parent, scrollers[64];
  doc.root = &root;
  root.style = &plain;
  parent.style = &clip;
  root.rect = parent.rect = {0, 0, 100, 80};
  append_child(&root, &parent);
  for (Element& el : scrollers) {
    el.style = &scroll;
    el.rect = {0, 0, 128, 80};
    el.set_scroll_size({128, 300});
    append_child(&parent, &el);
  }
  gpu::DrawList dl;
  paint(&doc, &dl, {.now = 1});
  HitResult hit;
  b.metric("scrollers", IW_COUNT(scrollers));
  b.run([&] {
    hit = hit_test(&doc, {94.5f, 40.5f});
    keep((u64)(uintptr_t)hit.el);
  });
  b.require_work(hit.el == &parent && !hit.scrollbar, "the clipped scrollers must leave the parent border hittable");
  paint_shutdown(&doc);
}

BENCH(pointer_move_list_10k) {
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  V2 a = s->center(s->by_id("row-a")), c = s->center(s->by_id("row-b"));
  bool on = false;
  b.metric("elements", s->elements());
  b.run([&] {
    on = !on;
    s->send({.kind = platform::EventKind::MouseMove, .pos = on ? a : c});
    clear_dirty(s->rt.doc.root);
  });
  heap_delete(s);
}

// Implementation files last (unity build).
#include "unity_ui.inc"
