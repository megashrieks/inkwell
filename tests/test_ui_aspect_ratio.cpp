#include "test.h"
#include "ui/components/aspect_ratio.h"
#include "ui/testing.h"

namespace iw::ui::test_aspect_ratio {
TEST(ui_aspect_ratio_direct_flex_item_does_not_stretch) {
  testing::Screen s;
  s.mount([]() { return div("flex w-60 h-64", components::AspectRatio({.ratio = 1.5f})->test_id("frame")); });
  EXPECT_NEAR(s.get_by_test_id("frame")->rect.h(), 160, 0.01);
}
TEST(ui_aspect_ratio_resizes_custom_ratio_and_content) {
  testing::Screen s({.viewport = {240, 640}});
  s.mount([]() {
    return div("", components::AspectRatio({.ratio = 1.5f}, div("size-full")->test_id("content"))->test_id("custom"),
                 components::AspectRatio({.ratio = 9.f / 16})->test_id("portrait"),
                 components::AspectRatio({.ratio = 0})->test_id("square"));
  });
  Element* custom = s.get_by_test_id("custom");
  Element* content = s.get_by_test_id("content");
  REQUIRE(custom && content);
  EXPECT_NEAR(custom->rect.h(), 160, 0.01);
  EXPECT_NEAR(content->rect.h(), 160, 0.01);
  s.resize({144, 640});
  EXPECT_NEAR(custom->rect.h(), 96, 0.01);
  EXPECT_NEAR(content->rect.h(), 96, 0.01);
  EXPECT_NEAR(s.get_by_test_id("portrait")->rect.h(), 256, 0.01);
  EXPECT_NEAR(s.get_by_test_id("square")->rect.h(), 144, 0.01);
}
}  // namespace iw::ui::test_aspect_ratio
