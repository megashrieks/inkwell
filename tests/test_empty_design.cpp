// Standalone focused control: include after tests.cpp in a private runner.
#include "test.h"
#include "ui/components/button.h"
#include "ui/components/empty.h"
#include "ui/icons.h"
#include "ui/testing.h"

namespace iw::ui::test_empty_design {

using namespace components;
using testing::Role;
using testing::Screen;

static u32 opened;

static Node* proof() {
  return div("bg-background text-foreground p-2",
                Empty({},
                      EmptyHeader({},
                                  EmptyMedia({.variant = EmptyMediaVariant::Icon},
                                             icon("", icons::Bookmark))->test_id("stamp"),
                                  EmptyTitle({}, "No saved pages"),
                                  EmptyDescription({}, "Start with a page from your reading list.",
                                                   el(Tag::A, {}, "Reading guide")->attr("href", "#guide"))),
                      EmptyContent({}, Button({.on_click = [] { ++opened; }}, "Open list"))));
}

TEST(empty_design_reading_column_and_nested_actions) {
  Screen s({.viewport = {360, 280}, .pixels = true});
  s.rt.theme.set_mode(ThemeMode::System);
  s.mount(proof);
  Color light_face{}, light_title{}, light_copy{};
  for (int dark = 0; dark < 2; ++dark) {
    s.system_theme({.dark = dark != 0});
    Element* stamp = s.get_by_test_id("stamp");
    Element* title = s.get_by_text("No saved pages");
    Element* guide = s.get_by_role(Role::Link, "Reading guide");
    Element* open = s.get_by_role(Role::Button, "Open list");
    REQUIRE(stamp && title && guide && open);
    Element* copy = guide->parent;
    REQUIRE(copy && copy->style && title->style && guide->style);
    Rect mark = s.box(stamp);
    EXPECT_NEAR(mark.w(), 48, 0.1);
    EXPECT_NEAR(mark.h(), 36, 0.1);
    EXPECT(mark.y1 <= s.box(title).y0 && s.box(title).y1 <= s.box(copy).y0);
    EXPECT(s.box(copy).y1 < s.box(open).y0);
    EXPECT(title->style->text.size > copy->style->text.size);
    EXPECT(guide->style->text.decoration_lines & DecorationUnderline);
    Color face = s.pixel((i32)mark.x0 + 8, (i32)((mark.y0 + mark.y1) * 0.5f));
    EXPECT(face == stamp->style->background);
    if (!dark) {
      light_face = face;
      light_title = title->style->text.color;
      light_copy = copy->style->text.color;
    } else {
      EXPECT(face != light_face);
      EXPECT(title->style->text.color != light_title);
      EXPECT(copy->style->text.color != light_copy);
    }
  }
  opened = 0;
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "Reading guide"));
  s.tab();
  Element* open = s.get_by_role(Role::Button, "Open list");
  EXPECT(s.doc.focus == open);
  s.key(platform::Key::Enter);
  EXPECT_EQ(opened, 1u);
  s.click(open);
  EXPECT_EQ(opened, 2u);
  EXPECT_EQ(s.errors, 0u);
}

}  // namespace iw::ui::test_empty_design
