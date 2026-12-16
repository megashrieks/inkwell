#include "test.h"
#include "../apps/gallery/gallery_app.h"
#include "ui/cascade.h"
#include "ui/components/resizable.h"
#include "ui/testing.h"

namespace iw::ui::test_resizable {
using namespace components;
using testing::Screen;
using testing::Role;

static V2 mid(Rect r) { return {(r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2}; }

TEST(ui_resizable_only_adjacent_panels_change_and_cancel_restores) {
  Screen s({.viewport = {416, 200}});
  s.mount([]() {
    char name[] = "One";
    ResizablePanel panels[] = {{Str(name, 3), txt("", "First"), 1}, {"Two", txt("", "Second"), 2},
                               {"Three", txt("", "Third"), 1}};
    return ResizablePanelGroup({.classes = "h-[200px]"}, panels);
  });
  Element* a = s.get_by_role(Role::Separator, "One");
  Element* b = s.get_by_role(Role::Separator, "Two");
  REQUIRE(a && b);
  EXPECT_NEAR(a->prev->rect.w(), 100, 0.1);
  EXPECT_NEAR(b->prev->rect.w(), 200, 0.1);
  s.focus(a);
  s.key(platform::Key::Left, platform::ModAlt);
  EXPECT_NEAR(a->prev->rect.w(), 100, 0.1);
  V2 start{a->rect.x0 + 2, 20};
  s.pointer_down(start);
  s.pointer_move({start.x + 40, 100});
  EXPECT_NEAR(a->prev->rect.w(), 140, 0.1);
  EXPECT_NEAR(a->next->rect.w(), 160, 0.1);
  EXPECT_NEAR(b->next->rect.w(), 100, 0.1);
  s.key(platform::Key::Escape);
  EXPECT_NEAR(a->prev->rect.w(), 100, 0.1);
  s.pointer_up(start);
  s.pointer_down(start);
  // Warm-up frames: panel text painted at a stable origin on consecutive frames admits its glyph cache once.
  for (int i = 5; i <= 8; ++i) s.pointer_move({start.x + i, start.y});
  // Live numeric panel sizes: distinct in-range moves allocate nothing and intern no style.
  auto styles = style_memory_stats();
  u64 allocs = heap_alloc_count();
  for (int i = 1; i <= 16; ++i) {
    s.pointer_move({start.x + 8 + i, start.y});
    EXPECT_NEAR(a->prev->rect.w(), 108 + i, 0.1);
  }
  EXPECT_EQ(heap_alloc_count() - allocs, 0);
  auto after = style_memory_stats();
  EXPECT_EQ(after.bytes, styles.bytes);
  EXPECT_EQ(after.styles, styles.styles);
  EXPECT_EQ(after.var_texts, styles.var_texts);
  s.pointer_up({start.x + 600, start.y});
  EXPECT_NEAR(a->prev->rect.w(), 300, 0.1);
  EXPECT_NEAR(a->next->rect.w(), 0, 0.1);
  s.resize({816, 200});
  EXPECT_NEAR(a->prev->rect.w(), 600, 0.1);
  EXPECT_NEAR(b->next->rect.w(), 200, 0.1);
  EXPECT(!s.rt.pending());
}

TEST(ui_resizable_vertical_keyboard_limits_and_drag) {
  Screen s({.viewport = {200, 208}});
  s.mount([]() {
    ResizablePanel panels[] = {{"Top", nullptr, -4}, {"Bottom", nullptr}};
    return ResizablePanelGroup({.orientation = Orientation::Vertical, .classes = "h-[208px]"}, panels);
  });
  auto* handle = s.get_by_role(Role::Separator, "Top");
  REQUIRE(handle);
  EXPECT(find_attr(handle, "aria-orientation")->value == "horizontal");
  EXPECT(find_attr(handle, "aria-controls")->value == find_attr(handle->prev, "id")->value);
  s.focus(handle);
  s.key(platform::Key::Left);
  EXPECT_NEAR(handle->prev->rect.h(), 100, 0.1);
  s.key(platform::Key::Down);
  EXPECT_NEAR(handle->prev->rect.h(), 110, 0.1);
  s.key(platform::Key::End);
  EXPECT_NEAR(handle->prev->rect.h(), 200, 0.1);
  s.key(platform::Key::Home);
  EXPECT_NEAR(handle->prev->rect.h(), 0, 0.1);
  s.drag_at({60, handle->rect.y0 + 3}, {80, 48});
  EXPECT_NEAR(handle->prev->rect.h(), 48, 0.1);
  EXPECT(find_attr(handle, "aria-valuenow")->value == "24");
}

TEST(ui_resizable_reversed_group_inside_scaled_parent) {
  Screen s({.viewport = {800, 400}});
  s.mount([]() {
    ResizablePanel p[] = {{"One", nullptr}, {"Two", nullptr}};
    return div("origin-top-left scale-200 w-[208px]",
                  ResizablePanelGroup({.classes = "flex-row-reverse h-20"}, p));
  });
  Element* h = s.get_by_role(Role::Separator, "One");
  REQUIRE(h);
  Rect start = s.box(h);
  EXPECT_NEAR(start.w(), 16, 0.1);
  s.drag(h, {20, 0});
  EXPECT_NEAR(s.box(h).x0, start.x0 + 20, 0.1);
  EXPECT_NEAR(h->prev->rect.w(), 90, 0.1);
  s.focus(h);
  s.key(platform::Key::Left);
  EXPECT_NEAR(s.box(h).x0, start.x0, 0.1);
}

// An active drag owns its two panels: a neighbor's drag or keys wait until it ends, so a
// cancel never restores weights someone else changed meanwhile (here: every panel hidden).
TEST(ui_resizable_overlapping_drags_never_collapse_every_panel) {
  Screen s({.viewport = {316, 200}});
  s.mount([]() {
    ResizablePanel p[] = {{"One", nullptr}, {"Two", nullptr}, {"Three", nullptr}};
    return ResizablePanelGroup({.classes = "h-[200px]"}, p);
  });
  Element* a = s.get_by_role(Role::Separator, "One");
  Element* b = s.get_by_role(Role::Separator, "Two");
  REQUIRE(a && b);
  s.focus(a);
  s.key(platform::Key::Home);
  s.focus(b);
  s.key(platform::Key::Home);
  EXPECT_NEAR(b->next->rect.w(), 300, 0.1);
  V2 pa = mid(s.box(a)), pb = mid(s.box(b));
  s.touch_down(1, pa);
  s.touch_move(1, {pa.x + 1, pa.y});
  s.touch_down(2, pb);
  s.touch_move(2, {pb.x + 300, pb.y});
  s.touch_up(2, {pb.x + 300, pb.y});
  EXPECT_NEAR(b->next->rect.w(), 300, 0.1);
  s.focus(b);
  s.key(platform::Key::End);
  EXPECT_NEAR(b->next->rect.w(), 300, 0.1);
  s.touch_cancel(1, pa);
  EXPECT_NEAR(b->next->rect.w(), 300, 0.1);
  // Released: the neighbor moves again.
  s.key(platform::Key::End);
  EXPECT_NEAR(b->prev->rect.w(), 300, 0.1);
  s.drag_at(mid(s.box(b)), {-150, 0});
  EXPECT_NEAR(b->prev->rect.w(), 150, 0.1);
  EXPECT_NEAR(b->next->rect.w(), 150, 0.1);
}

// Right to left, a row's first panel is on the right: the divider follows the pointer and the
// arrows move it the way they point, as in a reversed row.
TEST(ui_resizable_rtl_row_follows_pointer_and_arrows) {
  Screen s({.viewport = {208, 80}});
  s.mount([]() {
    ResizablePanel p[] = {{"One", nullptr}, {"Two", nullptr}};
    return div("", ResizablePanelGroup({.classes = "h-20"}, p))->attr("dir", "rtl");
  });
  Element* h = s.get_by_role(Role::Separator, "One");
  REQUIRE(h);
  Rect start = s.box(h);
  EXPECT_NEAR(h->prev->rect.x0, 108, 0.1);
  s.drag(h, {20, 0});
  EXPECT_NEAR(s.box(h).x0, start.x0 + 20, 0.1);
  EXPECT_NEAR(h->prev->rect.w(), 80, 0.1);
  s.focus(h);
  s.key(platform::Key::Right);
  EXPECT_NEAR(s.box(h).x0, start.x0 + 30, 0.1);
  s.key(platform::Key::Left);
  EXPECT_NEAR(s.box(h).x0, start.x0 + 20, 0.1);
}

static StateHandle<u32> g_resizable_mode;

TEST(ui_resizable_sibling_grows_while_divider_is_held) {
  Screen s({.viewport = {208, 160}});
  s.mount([]() {
    g_resizable_mode = use_state(0u);
    auto group = [](const auto& panels) { return ResizablePanelGroup({.classes = "h-20"}, panels); };
    ResizablePanel two[] = {{"A", nullptr}, {"A2", nullptr}};
    ResizablePanel three[] = {{"A", nullptr}, {"A2", nullptr}, {"A3", nullptr}};
    ResizablePanel other[] = {{"B", nullptr}, {"B2", nullptr}};
    Node* a = g_resizable_mode.get() ? group(three) : group(two);
    return div("flex flex-col", a, group(other));
  });
  Element* b = s.get_by_role(Role::Separator, "B");
  REQUIRE(b);
  V2 at = mid(s.box(b));
  s.focus(b);
  s.pointer_down(at);
  g_resizable_mode.set(1);
  s.act();
  REQUIRE(s.get_by_role(Role::Separator, "A2"));
  s.key(platform::Key::Home);
  EXPECT_NEAR(b->prev->rect.w(), 100, 0.1);
  s.pointer_up(at);
  s.key(platform::Key::Home);
  EXPECT_NEAR(b->prev->rect.w(), 0, 0.1);
  s.key(platform::Key::End);
  EXPECT_NEAR(b->prev->rect.w(), 200, 0.1);
}

static Node* ReconfiguredGroup() {
  auto mode = use_state(0u);
  g_resizable_mode = mode;
  Site site;
  if (mode.get() == 1) {
    ResizablePanel p[] = {{"One", nullptr, 1}, {"Two", nullptr, 2}, {"Three", nullptr, 1}};
    return ResizablePanelGroup({.classes = "h-[208px]"}, p, site);
  }
  ResizablePanel p[] = {{"One", nullptr}, {"Two", nullptr}};
  return ResizablePanelGroup({.orientation = mode.get() == 2 ? Orientation::Vertical : Orientation::Horizontal, .classes = "h-[208px]"}, p,
      site);
}

// A drag pressed before the group changed its panels or orientation writes nothing after it.
TEST(ui_resizable_reconfigured_group_ignores_rest_of_drag) {
  Screen s({.viewport = {208, 208}});
  s.mount(ReconfiguredGroup);
  Element* h = s.get_by_role(Role::Separator, "One");
  REQUIRE(h);
  V2 at = mid(s.box(h));
  s.pointer_down(at);
  g_resizable_mode.set(1);
  s.act();
  s.pointer_up(at);
  h = s.get_by_role(Role::Separator, "One");
  REQUIRE(h);
  EXPECT_NEAR(h->prev->rect.w(), 48, 0.1);
  EXPECT_NEAR(h->next->rect.w(), 96, 0.1);
  EXPECT_NEAR(h->next->next->next->rect.w(), 48, 0.1);

  g_resizable_mode.set(0);
  s.act();
  h = s.get_by_role(Role::Separator, "One");
  REQUIRE(h);
  at = mid(s.box(h));
  s.pointer_down(at);
  g_resizable_mode.set(2);
  s.act();
  s.pointer_move({at.x + 40, at.y});
  s.pointer_up({at.x + 40, at.y});
  h = s.get_by_role(Role::Separator, "One");
  REQUIRE(h);
  EXPECT_NEAR(h->prev->rect.h(), 100, 0.1);
  s.focus(h);
  s.key(platform::Key::Down);
  EXPECT_NEAR(h->prev->rect.h(), 110, 0.1);
}

TEST(ui_resizable_orientation_change_releases_a_stationary_press) {
  Screen s({.viewport = {208, 208}});
  s.mount(ReconfiguredGroup);
  Element* h = s.get_by_role(Role::Separator, "One");
  REQUIRE(h);
  V2 at = mid(s.box(h));
  s.focus(h);
  s.pointer_down(at);
  g_resizable_mode.set(3);  // Same horizontal group, new render: the press still owns the pair.
  s.act();
  s.key(platform::Key::Right);
  EXPECT_NEAR(h->prev->rect.w(), 100, 0.1);
  g_resizable_mode.set(2);
  s.act();
  s.key(platform::Key::Down);
  EXPECT_NEAR(h->prev->rect.h(), 110, 0.1);
  s.pointer_up(at);
  g_resizable_mode.set(0);
  s.act();
  // A fresh press sees no input at all between the two orientation changes.
  at = mid(s.box(h));
  s.pointer_down(at);
  g_resizable_mode.set(2);
  s.act();
  g_resizable_mode.set(0);
  s.act();
  s.pointer_move({at.x + 40, at.y});
  EXPECT_NEAR(h->prev->rect.w(), 110, 0.1);
  s.pointer_up({at.x + 60, at.y});
  EXPECT_NEAR(h->prev->rect.w(), 110, 0.1);
}

TEST(ui_resizable_collapsed_content_leaves_and_reenters_tab_order) {
  Screen s;
  s.mount([]() {
    ResizablePanel p[] = {{"First", nullptr}, {"Second", el(Tag::Button, "", "Inside")}};
    return div("", ResizablePanelGroup({.classes = "h-20"}, p), el(Tag::Button, "", "After"));
  });
  Element* h = s.get_by_role(Role::Separator, "First");
  Element* inside = s.get_by_role(Role::Button, "Inside");
  REQUIRE(h && inside);
  s.focus(h);
  s.key(platform::Key::End);
  EXPECT(!s.query_by_role(Role::Button, "Inside"));
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "After"));
  s.focus(h);
  s.key(platform::Key::Left);
  EXPECT(s.query_by_role(Role::Button, "Inside") == inside);
  s.tab();
  EXPECT(s.doc.focus == inside);
}

TEST(ui_resizable_modified_arrow_leaves_gallery_history_shortcut_alone) {
  Router router(gallery::routes::kTable, {.initial = "/button"});
  Screen s;
  s.mount(gallery::Gallery, gallery::GalleryProps{.router = &router, .stats = false});
  router.navigate("/resizable");
  s.act();
  Element* h = s.get_by_role(Role::Separator, "Outline");
  REQUIRE(h);
  s.focus(h);
  auto width = h->prev->rect.w();
  s.key(platform::Key::Left, platform::ModShift);
  EXPECT_NEAR(h->prev->rect.w(), width, 0.1);
  s.key(platform::Key::Left);
  EXPECT(h->prev->rect.w() < width);
  s.key(platform::Key::Left, platform::ModAlt);
  EXPECT_EQ(router.location().path, "/button");
}
}  // namespace iw::ui::test_resizable
