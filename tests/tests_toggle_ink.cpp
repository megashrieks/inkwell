#include "test.h"
#include "ui/components/toggle.h"
#include "ui/testing.h"

namespace iw::ui::test_toggle_ink {

TEST(ui_toggle_ink_keyboard_and_disabled_faces) {
  Color light_paper{}, light_disabled{};
  for (int dark = 0; dark < 2; ++dark) {
    testing::Screen s({.viewport = {320, 80}, .pixels = true});
    s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    s.rt.theme.set_mode(ThemeMode::System);
    s.mount(+[]() {
      using namespace components;
      return div("flex gap-4 p-4 bg-background",
                    Toggle({.label = "Index"}, "Index"),
                    Toggle({.default_pressed = true, .disabled = true, .label = "Locked"}, "Locked"),
                    Toggle({.pressed = false, .variant = ToggleVariant::Outline, .label = "Proof"}, "Proof"),
                    div("w-2 h-2 bg-primary text-primary-foreground")->test_id("ink"));
    });
    s.system_theme({.dark = dark != 0});
    auto* index = s.get_by_role(testing::Role::Button, "Index");
    auto* locked = s.get_by_role(testing::Role::Button, "Locked");
    auto* proof = s.get_by_role(testing::Role::Button, "Proof");
    auto* ink = s.get_by_test_id("ink");
    REQUIRE(index && locked && proof && ink);
    const Rect r = s.box(index);
    const i32 x = (i32)(r.x0 + r.w() / 2), y = (i32)r.y0;
    Color paper = s.pixel(x, y - 1);
    if (dark) EXPECT(paper != light_paper);
    else light_paper = paper;
    EXPECT(s.pixel(x, y + 3) == paper);
    s.tab();
    REQUIRE(s.doc.focus == index);
    EXPECT(s.pixel(x, y - 1) != paper);
    s.key(platform::Key::Space);
    REQUIRE(find_attr(index, "aria-pressed") && find_attr(index, "data-state"));
    EXPECT_EQ(find_attr(index, "aria-pressed")->value, "true");
    EXPECT_EQ(find_attr(index, "data-state")->value, "on");
    EXPECT(index->style->background == ink->style->background);
    EXPECT(index->style->text.color == ink->style->text.color);
    Color pressed = s.pixel(x, y + 3);
    EXPECT(pressed == ink->style->background && pressed != paper);
    Rect d = s.box(locked);
    V2 disabled_center{d.x0 + d.w() / 2, d.y0 + d.h() / 2};
    Color disabled = s.pixel((i32)disabled_center.x, (i32)d.y0 + 3);
    EXPECT(disabled != pressed && disabled != paper);
    if (dark) EXPECT(disabled != light_disabled);
    else light_disabled = disabled;
    s.key(platform::Key::Enter);
    EXPECT_EQ(find_attr(index, "aria-pressed")->value, "false");
    EXPECT(s.pixel(x, y + 3) == paper);
    s.tab();
    EXPECT(s.doc.focus == proof);
    EXPECT(s.pixel(x, y - 1) == paper);
    s.key(platform::Key::Space);
    REQUIRE(find_attr(proof, "aria-pressed"));
    EXPECT_EQ(find_attr(proof, "aria-pressed")->value, "false");
    s.click_at(disabled_center);
    REQUIRE(find_attr(locked, "aria-pressed"));
    EXPECT_EQ(find_attr(locked, "aria-pressed")->value, "true");
    EXPECT_EQ(s.errors, 0u);
  }
}

}  // namespace iw::ui::test_toggle_ink
