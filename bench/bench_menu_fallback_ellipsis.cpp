// One warm reopen of the six-row dropdown. Closing and inspecting the rendered menu are untimed.
#include "harness.h"
#include "../tests/menu_ellipsis_fixture.h"
#include "text/text_layout.h"

using namespace iw;

BENCH(menu_fallback_ellipsis_reopen) {
  test_menu_ellipsis::Fonts fonts;
  IW_CHECK(fonts.init());
  ui::testing::Screen screen;
  screen.rt.fonts = fonts.collection;
  screen.mount(test_menu_ellipsis::page);
  auto* trigger = screen.get_by_test_id("trigger");
  screen.click(trigger);
  text::TextWork before;
  b.run(bench::steps([&] {
    screen.key(platform::Key::Escape);
    screen.advance(300);
    b.require_work(!screen.query_by_test_id("clip"), "the menu should unmount before reopening");
    before = text::text_work();
  }, [&] {
    screen.click(trigger);
  }, [&] {
    auto* label = screen.query_by_test_id("clip");
    b.require_work(label && label->text_layout && label->text_layout->ellipsis_count == 1 &&
                   screen.query_all_by_role(ui::testing::Role::MenuItem).len == 6, "expected six rows and a truncated label");
    auto opened = text::text_work();
    b.count("shapes", (f64)(opened.shapes - before.shapes));
    b.count("lines", (f64)(opened.lines - before.lines));
  }));
}

#include "ui/testing.cpp"
#include "unity_ui.inc"
