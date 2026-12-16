#include "test.h"
#include "ui/components/native_select.h"
#include "ui/testing.h"

namespace iw::ui::test_native_select_index {
using namespace components;
using testing::Role;

static Node* form() {
  static constexpr NativeSelectOption stock[] = {
      {.value = "ink", .label = "Ink"}, {.value = "wax", .label = "Wax", .disabled = true},
      {.value = "paper", .label = "Paper"}};
  return div("flex flex-col items-start gap-4 bg-background p-4",
                NativeSelect({.options = {stock, 3}, .label = "Supply"}),
                NativeSelect({.options = {stock, 3}, .disabled = true, .label = "Locked"}),
                NativeSelect({.options = {stock, 3}, .label = "Custom", .classes = "bg-[#336699]"}));
}

TEST(ui_fields_native_select_index_strip) {
  constexpr ThemeMode modes[] = {ThemeMode::Light, ThemeMode::Dark};
  for (auto theme : modes) {
    testing::Screen s({.viewport = {240, 240}, .pixels = true});
    s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "%s", m); };
    s.rt.theme.set_mode(theme);
    s.mount(form);
    auto* trigger = s.get_by_role(Role::Combobox, "Supply");
    auto* locked = s.get_by_role(Role::Combobox, "Locked");
    auto* custom = s.get_by_role(Role::Combobox, "Custom");
    REQUIRE(trigger && locked && custom);
    auto sample = [&](Element* el, i32 dy) {
      Rect box = s.box(el);
      return s.pixel((i32)box.x0 + 8, (i32)box.y1 - dy);
    };
    Rect box = s.box(trigger);
    Color paper = s.pixel((i32)box.x0 - 2, (i32)box.y0);
    EXPECT(trigger->style->border_color[SideBottom].a == 0);
    EXPECT(sample(trigger, 1) == paper);
    EXPECT(locked->style->background.a == 255 && locked->style->background != paper);
    EXPECT(sample(custom, 4) == rgb(0x336699));
    s.tab();
    REQUIRE(s.doc.focus == trigger);
    EXPECT(trigger->style->border_color[SideTop].a > 0);
    EXPECT(s.pixel((i32)box.x0 + 8, (i32)box.y0) != paper);
    s.key(platform::Key::Space);
    auto* ink = s.get_by_role(Role::Option, "Ink");
    auto* paper_opt = s.get_by_role(Role::Option, "Paper");
    REQUIRE(ink && paper_opt);
    auto* selected = find_attr(ink, "aria-selected");
    EXPECT(selected && selected->value == Str("true"));
    s.key(platform::Key::Down);
    REQUIRE(find_attr(paper_opt, "data-highlighted"));
    EXPECT(paper_opt->style->background.a > 0);
    EXPECT(!(paper_opt->style->background == ink->style->background));
    s.key(platform::Key::Enter);
    EXPECT(!s.query_by_role(Role::ListBox));
    EXPECT(s.get_by_text("Paper"));
    s.tab();
    EXPECT(s.doc.focus == custom);
    EXPECT_EQ(s.errors, 0u);
  }
}
}  // namespace iw::ui::test_native_select_index
