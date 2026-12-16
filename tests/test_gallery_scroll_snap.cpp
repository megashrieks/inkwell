#include "test.h"
#include "../apps/gallery/gallery_app.h"
#include "ui/testing.h"

namespace gallery::test_scroll_snap {

// The Scroll Area page's carousel rests on its slides: Next and a wheel notch go a slide on,
// Previous a slide back.
TEST(gallery_scroll_snap_carousel_rests_on_slides) {
  Router router(routes::kTable, {.initial = "/scroll-area"});
  testing::Screen s({.viewport = {1280, 820}});
  s.mount(Gallery, GalleryProps{.router = &router, .stats = false});
  Element* carousel = s.get_by_test_id("snap-carousel");
  REQUIRE(carousel && carousel->first);
  Element* viewport = carousel->first;
  if (scroll_into_view(carousel)) s.act();
  REQUIRE(viewport->scroll_size().x >= kSnapSlideStops[kSnapSlides - 1] + kSnapSlideWidth);
  s.click(s.get_by_test_id("snap-next"));
  s.advance(400);
  EXPECT_EQ(viewport->scroll().x, 300.f);
  s.wheel(viewport, {1, 0});  // a notch, less than a slide: still the next one
  s.advance(400);
  EXPECT_EQ(viewport->scroll().x, 600.f);
  s.click(s.get_by_test_id("snap-prev"));
  s.advance(400);
  EXPECT_EQ(viewport->scroll().x, 300.f);
}

}  // namespace gallery::test_scroll_snap
