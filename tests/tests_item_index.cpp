#include "test.h"
#include "ui/components/item.h"
#include "ui/testing.h"

namespace iw::ui::test_item_index {
using namespace components;
using testing::Role;
using testing::Screen;

Node* IndexPage() {
  auto row = [&](ItemVariant variant, ItemSize size, Str title, Str mark, bool link) {
    Node* n = ItemAs(link ? Tag::A : Tag::Div, {.variant = variant, .size = size},
                     ItemMedia({.variant = ItemMediaVariant::Icon}, mark),
                     ItemContent({}, ItemTitle({}, title), ItemDescription({}, "Working collection")),
                     ItemActions({}, link ? txt({}, "Read") : el(Tag::Button, {}, "Inspect")));
    return link ? n->attr("href", "#notes") : n;
  };
  return div("bg-background text-foreground p-4",
                ItemGroup({}, row(ItemVariant::Outline, ItemSize::Default, "Field notes", "F", true),
                          ItemSeparator(), row(ItemVariant::Muted, ItemSize::Sm, "Binding slips", "B", false),
                          Item({}, ItemMedia({}, "3"), ItemContent({}, ItemTitle({}, "Reserve stock")))));
}

TEST(ui_item_index_density_roles_and_keyboard_ink) {
  Screen s({.viewport = {420, 210}, .pixels = true});
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "%s", m); };
  s.rt.theme.set_mode(ThemeMode::System);
  s.mount(IndexPage);
  Color light_surface{}, light_focus{};
  for (int dark = 0; dark < 2; ++dark) {
    s.system_theme({.dark = dark != 0});
    Element* link = s.get_by_role(Role::Link);
    auto rows = s.get_all_by_role(Role::ListItem);
    REQUIRE(link && rows.len == 3 && link->parent == rows[0]);
    Element* button = s.get_by_role(Role::Button, "Inspect");
    REQUIRE(button && button->parent->parent == rows[1]);
    Rect full = s.box(link), compact = s.box(rows[1]);
    Rect media = s.box(link->first), content = s.box(link->first->next), actions = s.box(link->last);
    EXPECT(media.x1 < content.x0 && content.x1 < actions.x0 && actions.x1 <= full.x1);
    EXPECT(compact.h() < full.h() && s.box(rows[1]->first).h() == media.h());
    Color surface = s.pixel((i32)compact.x1 - 5, (i32)((compact.y0 + compact.y1) / 2));
    EXPECT_EQ(surface, rows[1]->style->background);
    i32 x = (i32)((full.x0 + full.x1) / 2), y = (i32)full.y0 - 1;
    i32 inside_x = (i32)full.x1 - 5, inside_y = (i32)((full.y0 + full.y1) / 2);
    Color rest = s.pixel(x, y), resting_fill = s.pixel(inside_x, inside_y);
    s.hover(link);
    EXPECT(s.pixel(inside_x, inside_y) != resting_fill);
    s.unhover();
    s.tab(dark != 0);  // second pass starts on the trailing button
    REQUIRE(s.doc.focus == link && s.doc.focus_visible);
    Color focus = s.pixel(x, y);
    EXPECT(focus != rest);
    s.tab();
    EXPECT(s.doc.focus == button);
    EXPECT_EQ(s.pixel(x, y), rest);
    if (dark) {
      EXPECT(surface != light_surface && focus != light_focus);
    } else {
      light_surface = surface;
      light_focus = focus;
    }
  }
}
}  // namespace iw::ui::test_item_index
