#include "test.h"
#include "ui/components/date_picker.h"
#include "ui/testing.h"

namespace iw::ui::test_calendar_pointer_focus {

TEST(ui_calendar_duplicate_pointer_move_preserves_keyboard_year_focus) {
  using namespace components;
  using platform::Key;
  using testing::Role;
  testing::Screen s;
  s.mount(DatePicker, DatePickerProps{.variant = DatePickerVariant::DateOfBirth, .today = {2025, 6, 12}});
  s.click(s.get_by_role(Role::Button, "Pick a date"));
  s.focus(s.get_by_role(Role::Combobox, "Choose the Year"));
  s.key(Key::Enter);
  Element* under_pointer = s.get_by_role(Role::Option, "2024");
  Element* next = s.get_by_role(Role::Option, "2025");
  REQUIRE(under_pointer && next);
  Rect r = s.box(under_pointer);
  V2 pos = {(r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2};
  s.pointer_move(pos);
  REQUIRE(s.doc.focus == under_pointer);
  s.key(Key::Down);
  REQUIRE(s.doc.focus == next);
  s.pointer_move(pos);
  EXPECT(s.doc.focus == next);
  s.pointer_move({pos.x + 1, pos.y});
  EXPECT(s.doc.focus == under_pointer);
}

}  // namespace iw::ui::test_calendar_pointer_focus
