#include "test.h"
#include "../apps/gallery/gallery_app.h"
#include "ui/testing.h"

namespace gallery::test_charts {

static Element* slot_in(Element* root, Str slot) {
  if (const Attr* a = find_attr(root, "data-slot"); a && a->value == slot) return root;
  for (Element* child = root->first; child; child = child->next)
    if (Element* match = slot_in(child, slot)) return match;
  return nullptr;
}

TEST(gallery_charts_survey_examples_and_legends) {
  Router router(routes::kTable, {.initial = "/charts"});
  testing::Screen screen({.viewport = {1280, 820}});
  screen.mount(Gallery, GalleryProps{.router = &router, .stats = false});
  Element* survey = screen.get_by_test_id("wetland-survey");
  REQUIRE(survey);
  auto examples = screen.within(survey);
  EXPECT(examples.query_by_test_id("survey-line"));
  Element* card = examples.get_by_test_id("survey-change-card");
  REQUIRE(card);
  EXPECT(screen.within(card).query_by_test_id("survey-bars"));
  Element* radar = examples.get_by_test_id("survey-radar");
  Element* radial = examples.get_by_test_id("survey-radial");
  REQUIRE(radar && radial);
  Element* readings = slot_in(radar, "chart-legend");
  Element* habitats = slot_in(radial, "chart-legend");
  REQUIRE(readings && habitats);
  EXPECT(screen.within(readings).query_by_text("Calls heard"));
  EXPECT(screen.within(readings).query_by_text("Nests found"));
  EXPECT(screen.within(habitats).query_by_text("Reeds"));
}

TEST(gallery_charts_negative_survey_bar_tooltip) {
  Router router(routes::kTable, {.initial = "/charts"});
  testing::Screen screen({.viewport = {1280, 820}, .pixels = true});
  screen.mount(Gallery, GalleryProps{.router = &router, .stats = false});
  Element* plot = screen.get_by_test_id("survey-bars");
  REQUIRE(plot);
  if (scroll_into_view(plot)) screen.act();
  auto axis = screen.within(plot);
  Element* low = axis.get_by_text("-2");
  Element* zero = axis.get_by_text("0");
  Element* pond = axis.get_by_text("Pond");
  REQUIRE(low && zero && pond);
  const Rect a = screen.box(low), b = screen.box(zero), row = screen.box(pond);
  const f32 low_x = (a.x0 + a.x1) * 0.5f, zero_x = (b.x0 + b.x1) * 0.5f;
  const V2 point{(low_x + zero_x) * 0.5f, (row.y0 + row.y1) * 0.5f};
  // The bars share one mask element. Measure Pond's painted run before hover adds the cursor.
  Element* marks = slot_in(plot, "chart-marks");
  REQUIRE(marks && marks->first && marks->first->style);
  const Color ink = marks->first->style->text.color;
  const Rect bounds = screen.box(plot);
  i32 left = (i32)point.x, right = left, y = (i32)point.y;
  while (left > (i32)bounds.x0 && screen.pixel(left - 1, y) == ink) --left;
  while (right < (i32)ceilf(bounds.x1) && screen.pixel(right, y) == ink) ++right;
  EXPECT_NEAR(left, low_x, 1);
  EXPECT_NEAR(right, zero_x, 1.5);
  screen.pointer_move(point);
  Element* tip = screen.get_by_role(testing::Role::Tooltip);
  REQUIRE(tip);
  EXPECT(screen.within(tip).query_by_text("Pond"));
  EXPECT(screen.within(tip).query_by_text("Visit change"));
  Element* value = screen.within(tip).get_by_text("-2");
  REQUIRE(value);
  const Rect box = screen.box(tip), number = screen.box(value);
  EXPECT(box.x0 >= bounds.x0 && box.x1 <= bounds.x1 && box.y0 >= bounds.y0 && box.y1 <= bounds.y1);
  EXPECT(number.x0 >= box.x0 && number.x1 <= box.x1 && number.y0 >= box.y0 && number.y1 <= box.y1);
  EXPECT(box.y0 > point.y || box.x0 >= b.x1);
}

}  // namespace gallery::test_charts
