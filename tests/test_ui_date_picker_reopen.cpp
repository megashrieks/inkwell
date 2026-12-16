#include "test.h"
#include "ui/components/date_picker.h"
#include "ui/testing.h"

namespace iw::ui::test_date_picker {

TEST(ui_date_picker_reopen_during_exit_restores_selected_day) {
  using platform::Key;
  using testing::Role;
  testing::Screen s({.animate = true});
  s.mount(components::DatePicker, components::DatePickerProps{
      .single = {.default_value = {2025, 6, 20}}, .today = {2025, 5, 12}});
  Element* trigger = s.get_by_role(Role::Button, "Jun 20, 2025");
  REQUIRE(trigger);
  s.focus(trigger);
  s.key(Key::Enter);
  s.key(Key::PageDown);
  REQUIRE(s.query_by_role(Role::Grid, "July 2025"));
  s.key(Key::Escape);
  REQUIRE(s.doc.focus == trigger);
  REQUIRE(s.query_by_role(Role::Grid, "July 2025"));  // Still mounted for the exit.
  s.key(Key::Enter);
  EXPECT(s.query_by_role(Role::Grid, "June 2025"));
  Element* selected = s.query_by_role(Role::Button, "Friday, June 20th, 2025, selected");
  EXPECT(selected && s.doc.focus == selected);
}

}  // namespace iw::ui::test_date_picker
