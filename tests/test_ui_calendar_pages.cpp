#include "test.h"
#include "../apps/gallery/gallery_app.h"
#include "ui/testing.h"

namespace iw::ui::test_calendar_pages {
TEST(ui_gallery_unregister_images_on_route_exit_without_file_probe) {
  Router router(gallery::routes::kTable, {.initial = "/images"});
  testing::Screen s({.viewport = {1280, 820}});
  s.mount(gallery::Gallery, gallery::GalleryProps{.router = &router, .stats = false});
  s.load_images();
  REQUIRE(s.query_by_text("loaded"));
  const ImageStats before = image_stats(&s.doc);
  router.navigate("/calendar");
  s.load_images();
  REQUIRE(s.get_by_role(testing::Role::Heading, "Calendar"));
  EXPECT_EQ(image_stats(&s.doc).probes, before.probes);
  EXPECT_EQ(image_stats(&s.doc).errors, before.errors);
}

TEST(ui_gallery_calendar_avatar_and_ratio_routes) {
  using testing::Role;
  const u32 before = images_detail::img_registry().len;
  Router router(gallery::routes::kTable);
  testing::Screen s({.viewport = {1280, 820}});
  s.mount(gallery::Gallery, gallery::GalleryProps{.router = &router, .stats = false});
  Element* sidebar = s.get_by_role(Role::Navigation, "Sections");
  REQUIRE(sidebar);
  auto open = [&](Str title) {
    Element* link = s.within(sidebar).get_by_role(Role::Link, title);
    REQUIRE(link);
    scroll_into_view(link);
    s.act();
    s.click(link);
    EXPECT(s.get_by_role(Role::Heading, title));
  };
  open("Calendar");
  EXPECT(s.query_all_by_role(Role::Grid).len >= 8);
  EXPECT(s.get_by_role(Role::Button, "In a week"));
  open("Avatar");
  EXPECT(s.query_all_by_role(Role::Img, "Erin Finch").len >= 2);
  EXPECT(s.get_by_role(Role::Heading, "Failed image"));
  Element* trigger = s.get_by_role(Role::Button, "Account menu");
  REQUIRE(trigger);
  s.focus(trigger);
  s.key(platform::Key::Enter);
  EXPECT(s.get_by_role(Role::Menu));
  s.key(platform::Key::Escape);
  EXPECT(!s.query_by_role(Role::Menu));
  open("Aspect Ratio");
  constexpr Str pictures[] = {"Landscape", "Square", "Portrait"};
  for (Str name : pictures) {
    Element* image = s.get_by_role(Role::Img, name);
    REQUIRE(image);
    EXPECT(image->rect.w() > 0 && image->rect.h() > 0);
  }
  {
    Router second_router(gallery::routes::kTable, {.initial = "/aspect-ratio"});
    testing::Screen second;
    second.mount(gallery::Gallery, gallery::GalleryProps{.router = &second_router, .stats = false});
    s.ui.unmount();
    EXPECT_EQ(images_detail::img_registry().len, before + 3);
  }
  EXPECT_EQ(images_detail::img_registry().len, before);
}
}  // namespace iw::ui::test_calendar_pages
