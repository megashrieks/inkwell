#include "test.h"
#include "ui/components/layout.h"
#include "ui/testing.h"
#include "../apps/gallery/list_demo.h"

namespace iw::ui::test_scroll_area {
TEST(ui_scroll_area_native_thumb_paints_and_drags) {
  testing::Screen s({.viewport = {180, 160}, .pixels = true});
  s.mount([]() {
    return div("", components::ScrollArea({.classes = "w-32 h-24 bg-white"}, div("h-96"))->test_id("area"),
                  div("size-4 bg-border"));
  });
  Element* area = s.get_by_test_id("area");
  REQUIRE(area && area->first);
  Element* view = area->first;
  REQUIRE(!view->next && view->first && !view->first->next);
  Rect port = element_box(view, &s.doc).padding;
  ScrollbarGeometry g;
  REQUIRE(scrollbar_geometry(view, port, 1, &g));
  EXPECT_NEAR(g.track.w(), 10, 0.01);
  EXPECT_NEAR(g.thumb.w(), 7, 0.01);
  EXPECT_NEAR(view->first->rect.w(), port.w(), 0.01);
  i32 x = (i32)((g.thumb.x0 + g.thumb.x1) / 2), y = (i32)((g.thumb.y0 + g.thumb.y1) / 2);
  EXPECT_EQ(s.pixel(x, y), rgb(0xffffff));
  s.pointer_move({50, 40});
  Color border = s.pixel(5, 100);
  EXPECT(!(border == rgb(0xffffff)));
  EXPECT_EQ(s.pixel(x, y), border);
  EXPECT_EQ(s.pixel(x, 60), rgb(0xffffff));
  s.drag_at({(f32)x, (f32)y}, {0, 40});
  EXPECT(view->scroll().y > 0);
  EXPECT_EQ(s.pixel(x, y), rgb(0xffffff));
  EXPECT_EQ(s.pixel(x, y + 40), border);
}

TEST(ui_scroll_area_gallery_horizontal_keys_and_fitting_axis) {
  testing::Screen s({.viewport = {640, 800}});
  s.mount(gallery::ScrollAreaExamples);
  Element* list = s.get_by_test_id("list");
  REQUIRE(list && list->first);
  s.tab();
  REQUIRE(s.doc.focus == list->first);
  s.key(platform::Key::Down);
  EXPECT(list->first->scroll().y > 0);
  s.tab();
  Element* strip = s.doc.focus;
  REQUIRE(strip && strip != list->first);
  ScrollbarGeometry g;
  Rect port = element_box(strip, &s.doc).padding;
  REQUIRE(scrollbar_geometry(strip, port, 0, &g));
  EXPECT(!scrollbar_geometry(strip, port, 1, &g));
  s.key(platform::Key::Right);
  EXPECT(strip->scroll().x > 0);
  EXPECT_EQ(strip->scroll().y, 0.f);
}
}  // namespace iw::ui::test_scroll_area
