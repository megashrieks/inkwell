#include "test.h"
#include "../apps/gallery/gallery_app.h"
#include "ui/testing.h"

namespace gallery::test_direction {

// The direction page mirrors its components and switches them back to left to right.
TEST(gallery_direction_page_mirrors_and_switches) {
  using testing::Role;
  Router router(routes::kTable, {.initial = "/direction"});
  testing::Screen s({.viewport = {1280, 820}});
  s.mount(Gallery, GalleryProps{.router = &router, .stats = false});
  Element* first = s.get_by_role(Role::Tab, "الحساب");
  Element* second = s.get_by_role(Role::Tab, "كلمة المرور");
  REQUIRE(first && second);
  EXPECT(s.box(first).x0 > s.box(second).x0);
  EXPECT_EQ(first->style->text.direction, Direction::Rtl);
  Element* trigger = s.get_by_role(Role::Button, "الحساب");
  if (scroll_into_view(trigger)) s.act();
  s.click(trigger);
  Element* menu = s.get_by_role(Role::Menu);
  REQUIRE(menu);
  EXPECT_EQ(menu->style->text.direction, Direction::Rtl);  // from the provider, in the top layer
  s.key(platform::Key::Escape);
  Element* toggle = s.get_by_test_id("direction-toggle");
  if (scroll_into_view(toggle)) s.act();
  s.click(toggle);
  first = s.get_by_role(Role::Tab, "الحساب");
  second = s.get_by_role(Role::Tab, "كلمة المرور");
  EXPECT(s.box(first).x0 < s.box(second).x0);
  EXPECT_EQ(first->style->text.direction, Direction::Ltr);
}

}  // namespace gallery::test_direction