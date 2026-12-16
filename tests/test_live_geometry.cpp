#include "test.h"
#include "ui/cascade.h"
#include "ui/events.h"
#include "ui/layout.h"
#include "ui/paint.h"
#include "ui/tree.h"
#include <stdio.h>
#if IW_OS_WINDOWS
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace iw::test_live_geometry {
using namespace ui;
static thread_local u32 hit_visits;
#define IW_TEST_HIT_VISIT() (++::iw::test_live_geometry::hit_visits)

struct Control {
  decltype(use_ref()) thumb;
  decltype(thumb) other;
  StateHandle<bool> shown;
  StateHandle<f32> pct;
  u32 renders = 0;
};

struct Props { Control* c; };
Node* control(const Props& p) {
  Control& c = *p.c;
  c.renders++;
  c.thumb = use_ref();
  c.shown = use_state(true);
  c.pct = use_state(25.f);
  Node* thumb = nullptr;
  if (c.shown.get()) {
    thumb = div("w-[8px] h-[8px] bg-black")->ref(c.thumb)
        ->on(EventType::PointerMove, [h = c.thumb](Event& e) { h->set_translate(e.pos.x, 0); })
        ->on_pointer_up([shown = c.shown] { shown.set(false); });
  }
  return div("w-[200px]",
    div("flex w-full", div("basis-(--panel-a) h-[8px]")->style_num("--panel-a", c.pct.get(), Unit::Percent)),
    thumb);
}

struct Fixture {
  Control c;
  Document doc;
  Ui ui;
  gpu::DrawList dl;
  ResolveStats resolved;
  LayoutStats layout_work;
  u32 requests = 0;
  u64 restyled = 0;
  explicit Fixture(Node* (*root)(const Props&) = control) {
    doc.viewport = {1040, 100};
    ui.options.request_frame = [this] { requests++; };
    doc.on_destroy = [this](Element* e) { paint_release(&doc, e); layout_release(e); style_release(e); };
    ui.mount(&doc, root, Props{&c});
    frame();
  }
  ~Fixture() { ui.unmount(); paint_shutdown(&doc); }
  void frame() {
    if (ui.needs_render()) ui.render();
    resolve_styles(&doc, {}, &resolved);
    restyled += resolved.resolved;
    layout(&doc, {.stats = &layout_work});
    paint(&doc, &dl, {});
  }
};

static void expect_no_intern_growth(const StyleMemoryStats& before) {
  auto after = style_memory_stats();
  EXPECT_EQ(after.bytes, before.bytes);
  EXPECT_EQ(after.styles, before.styles);
  EXPECT_EQ(after.class_sets, before.class_sets);
  EXPECT_EQ(after.var_texts, before.var_texts);
  EXPECT_EQ(after.var_lists, before.var_lists);
  EXPECT_EQ(after.cache_entries, before.cache_entries);
}

TEST(live_geometry_paint_drag) {
  Fixture f;
  Element* thumb = f.doc.root->first->last;
  REQUIRE(thumb);
  const Rect origin = element_box(thumb, &f.doc).border;
  u32 renders = f.c.renders;
  auto move = [&](f32 x) {
    Event e{.type = EventType::PointerMove, .target = thumb, .pos = {x, origin.y0 + 2}};
    EXPECT(dispatch(&f.doc, e));
  };
  move(400);
  EXPECT_EQ(hit_test(&f.doc, {origin.x0 + 402, origin.y0 + 2}).el, thumb);
  EXPECT(!f.ui.needs_render());
  EXPECT(!(f.doc.root->dirty & (DirtyStyle | DirtyStyleBelow | DirtyLayout | DirtyLayoutBelow)));
  f.frame();
  const Rect moved = element_box(thumb, &f.doc).border;
  bool visible = false;
  for (const auto& q : f.dl.quads)
    if (q.color == rgb(0) && Rect{q.x0, q.y0, q.x1, q.y1} == moved) visible = true;
  EXPECT(visible);
  EXPECT_EQ(moved, translate(origin, {400, 0}));
  EXPECT_EQ(hit_test(&f.doc, {moved.x0 + 2, moved.y0 + 2}).el, thumb);
  EXPECT(hit_test(&f.doc, {origin.x0 + 2, origin.y0 + 2}).el != thumb);
  bool old_damage = false, new_damage = false;
  for (RectI r : f.dl.damage) {
    old_damage |= intersect(r, rect_cover(origin)) == rect_cover(origin);
    new_damage |= intersect(r, rect_cover(moved)) == rect_cover(moved);
    EXPECT(r.w() < 32 && r.h() < 32);
  }
  EXPECT(old_damage && new_damage);
  auto before = style_memory_stats();
  u64 styles = f.restyled, layouts = f.layout_work.runs;
  u32 requests = f.requests;
  u64 allocs = heap_alloc_count();
  for (int x = 0; x <= 1000; x++) {
    move((f32)x);
    f.frame();
  }
  EXPECT_EQ(heap_alloc_count() - allocs, 0u);
  EXPECT_EQ(f.c.renders, renders);
  EXPECT_EQ(f.restyled - styles, 0u);
  EXPECT_EQ(f.layout_work.runs - layouts, 0u);
  EXPECT_EQ(f.requests - requests, 1001u);
  expect_no_intern_growth(before);
  EXPECT_EQ(element_box(thumb, &f.doc).border, translate(origin, {1000, 0}));
  auto saved = f.c.thumb;
  Event up{.type = EventType::PointerUp, .target = thumb};
  EXPECT(dispatch(&f.doc, up));
  f.frame();
  EXPECT_EQ(f.c.renders, renders + 1);
  requests = f.requests;
  saved->set_translate(20, 0);
  EXPECT_EQ(f.requests, requests);
  EXPECT(!f.ui.needs_render());
  EXPECT(!(f.doc.root->dirty & (DirtyPaint | DirtyPaintBelow)));
  f.ui.unmount();
  f.ui.mount(&f.doc, control, Props{&f.c});
  f.frame();
  requests = f.requests;
  saved->set_translate(40, 0);
  EXPECT_EQ(f.requests, requests);
  EXPECT(!f.ui.needs_render());
  EXPECT(!(f.doc.root->dirty & (DirtyPaint | DirtyPaintBelow)));
}

TEST(live_geometry_coalesced_translate) {
  Fixture f;
  Element* thumb = f.doc.root->first->last;
  const Rect origin = element_box(thumb, &f.doc).border;
  const u32 renders = f.c.renders;
  const u64 styles = f.restyled;
  auto handle = f.c.thumb;
  u32 notified = 0;
  f.ui.options.request_frame = [&] {
    ++notified;
    if (notified == 1) handle->set_translate(64, 0);
  };
  handle->set_translate(-0.f, 0);
  EXPECT_EQ(notified, 0u);
  handle->set_translate(32, 0);
  EXPECT_EQ(notified, 1u);
  EXPECT_EQ(thumb->offset().x, 64.f);
  EXPECT_EQ(hit_test(&f.doc, {origin.x0 + 65, origin.y0 + 1}).el, thumb);
  f.frame();
  EXPECT_EQ(element_box(thumb, &f.doc).border, translate(origin, {64, 0}));
  handle->set_translate(64, -0.f);
  EXPECT_EQ(notified, 1u);
  EXPECT(!(f.doc.root->dirty & (DirtyPaint | DirtyPaintBelow)));
  handle->set_translate(0, 0);
  EXPECT_EQ(notified, 2u);
  f.frame();
  EXPECT_EQ(element_box(thumb, &f.doc).border, origin);
  EXPECT_EQ(f.c.renders, renders);
  EXPECT_EQ(f.restyled, styles);
  f.ui.options.request_frame = nullptr;
}

TEST(live_geometry_rebound_translate) {
  Fixture f;
  auto stale = f.c.thumb;
  f.ui.unmount();
  f.ui.mount(&f.doc, control, Props{&f.c});
  f.frame();
  Element* thumb = f.doc.root->first->last;
  const Rect origin = element_box(thumb, &f.doc).border;
  u32 requests = f.requests, renders = f.c.renders;
  stale->set_translate(64, 0);
  EXPECT_EQ(f.requests, requests);
  EXPECT_EQ(thumb->offset().x, 0.f);
  Event e{.type = EventType::PointerMove, .target = thumb, .pos = {64, origin.y0 + 2}};
  EXPECT(dispatch(&f.doc, e));
  f.frame();
  EXPECT_EQ(f.requests, requests + 1);
  EXPECT_EQ(f.c.renders, renders);
  const Rect moved = translate(origin, {64, 0});
  bool visible = false, old_damage = false, new_damage = false;
  for (const auto& q : f.dl.quads)
    if (q.color == rgb(0) && Rect{q.x0, q.y0, q.x1, q.y1} == moved) visible = true;
  for (RectI r : f.dl.damage) {
    old_damage |= intersect(r, rect_cover(origin)) == rect_cover(origin);
    new_damage |= intersect(r, rect_cover(moved)) == rect_cover(moved);
  }
  EXPECT(visible && old_damage && new_damage);
}

static Node* foreign_thumb(const Props& p) {
  return div("w-[8px] h-[8px] bg-black")->ref(p.c->other);
}

TEST(live_geometry_cross_ui_binding) {
  Fixture a;
  auto handle = a.c.thumb;
  {
    Fixture b;
    b.ui.unmount();
    b.c.other = handle;
    b.ui.mount(&b.doc, foreign_thumb, Props{&b.c});
    b.frame();
    Element* thumb = b.doc.root->first;
    a.c.shown.set(false);  // removing an older binding must not clear B's
    a.frame();
    u32 ar = a.requests, br = b.requests;
    REQUIRE_EQ(hit_test(&b.doc, {2, 2}).el, thumb);
    handle->set_translate(32, 0);
    EXPECT_EQ(a.requests, ar);
    EXPECT_EQ(b.requests, br + 1);
    EXPECT(!a.doc.live_offset_moved);
    EXPECT(b.doc.live_offset_moved);
    EXPECT_EQ(hit_test(&b.doc, {34, 2}).el, thumb);
    if (b.requests != br) b.frame();  // an idle host only paints when notified
    bool painted = false;
    for (const auto& q : b.dl.quads)
      if (q.color == rgb(0) && Rect{q.x0, q.y0, q.x1, q.y1} == Rect{32, 0, 40, 8}) painted = true;
    EXPECT(painted);
    EXPECT(hit_test(&b.doc, {2, 2}).el != thumb);
  }
  u32 ar = a.requests;
  handle->set_translate(64, 0);  // B gone, A's hook still live
  EXPECT_EQ(a.requests, ar);
  a.c.shown.set(true);
  a.frame();
  ar = a.requests;
  handle->set_translate(16, 0);
  EXPECT_EQ(a.requests, ar + 1);
  EXPECT_EQ(a.doc.root->first->last->offset().x, 16.f);
}

TEST(live_geometry_numeric_layout) {
  Fixture f;
  Element* panel = f.doc.root->first->first->first;
  REQUIRE(panel);
  EXPECT_EQ(panel->rect.w(), 50.f);
  f.c.pct.set(50.f);
  f.frame();
  EXPECT_EQ(panel->rect.w(), 100.f);
  EXPECT_EQ(f.resolved.resolved, 1u);
  auto before = style_memory_stats();
  u64 styles = f.restyled;
  u64 allocs = heap_alloc_count();
  for (u32 i = 1; i <= 1000; ++i) {
    f.c.pct.set(i * 0.1f);
    f.frame();
  }
  EXPECT_EQ(panel->rect.w(), 200.f);
  EXPECT_EQ(heap_alloc_count() - allocs, 0u);
  EXPECT_EQ(f.resolved.resolved, 1u);
  EXPECT_EQ(f.restyled - styles, 1000u);
  expect_no_intern_growth(before);
}
static Node* deferred_control(const Props& p) {
  auto& c = *p.c;
  c.thumb = use_ref();
  c.shown = use_state(false);
  return div(c.shown.get() ? Str("mt-[500px] h-[8px] w-[80px] bg-black") : Str("mt-[500px] h-[8px] w-[8px] bg-black"))
      ->ref(c.thumb);
}

TEST(live_geometry_deferred_resize_hit) {
  Fixture f(deferred_control);
  Element* box = f.doc.root->first;
  f.c.shown.set(true);
  f.frame();
  REQUIRE(paint_stale(box));
  Rect old = element_box(box, &f.doc).border;
  REQUIRE_EQ(old.w(), 80.f);
  f.c.thumb->set_translate(0, -old.y0);
  EXPECT_EQ(hit_test(&f.doc, {40, 4}).el, box);
  f.frame();
  EXPECT_EQ(hit_test(&f.doc, {40, 4}).el, box);
}

static Node* indexed_rows(const Props& p) {
  auto& c = *p.c;
  c.thumb = use_ref();
  c.other = use_ref();
  return div("w-[80px]", repeat(10000, [&](u32 i) {
    Node* row = div("h-[8px] bg-black");
    if (i == 0) row->ref(c.other);
    if (i == 9999) row->ref(c.thumb);
    return row;
  }));
}

TEST(live_geometry_indexed_pending_hits) {
  Fixture f(indexed_rows);
  Element* list = f.doc.root->first;
  auto check = [&](Element* expected) {
    hit_visits = 0;
    EXPECT_EQ(hit_test(&f.doc, {4, 12}).el, expected);
    EXPECTF(hit_visits && hit_visits < 64, "visited %u elements for one row among 10000", hit_visits);
    if (test::verbose()) printf("  indexed rows: 10000, hit visits: %u\n", hit_visits);
  };
  check(list->first->next);
  f.c.other->set_translate(0, 8);
  check(list->first->next);  // the moved earlier sibling stays behind
  f.c.thumb->set_translate(0, 8 - 9999 * 8);
  check(list->last);  // dirty slots and the ordinary candidate in tree order
  f.frame();
  check(list->last);
}

static Node* bad_name(const Props&) {
  return div("basis-(--panel-a)")->style_num("panel-a", 25, Unit::Percent);
}

TEST(live_geometry_invalid_name_diagnostic) {
  int fd[2];
#if IW_OS_WINDOWS
  REQUIRE(_pipe(fd, 4096, _O_BINARY) == 0);
  int err = _fileno(stderr), saved = _dup(err);
  REQUIRE(saved >= 0 && _dup2(fd[1], err) == 0);
  _close(fd[1]);
#else
  REQUIRE(pipe(fd) == 0);
  int err = fileno(stderr), saved = dup(err);
  REQUIRE(saved >= 0 && dup2(fd[1], err) >= 0);
  close(fd[1]);
#endif
  Fixture f(bad_name);
  fflush(stderr);
  char buf[512]{};
#if IW_OS_WINDOWS
  int restored = _dup2(saved, err);
  _close(saved);
  int n = _read(fd[0], buf, sizeof(buf) - 1);
  _close(fd[0]);
#else
  int restored = dup2(saved, err);
  close(saved);
  auto n = read(fd[0], buf, sizeof(buf) - 1);
  close(fd[0]);
#endif
  REQUIRE(restored >= 0 && n >= 0);
  while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) n--;
#if IW_DEBUG
  EXPECT_EQ(Str(buf, (usize)n), Str("Node::style_num: expected a custom property name like --panel-a, got 'panel-a'"));
#else
  EXPECT_EQ(n, 0);
#endif
}
}  // namespace iw::test_live_geometry
