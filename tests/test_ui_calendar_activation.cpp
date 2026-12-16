#include "test.h"
#include "ui/components/date_picker.h"
#include "ui/testing.h"

namespace iw::ui::test_calendar_activation {

using namespace components;
using platform::EventKind;
using platform::Key;
using testing::Role;
using testing::Screen;

TEST(ui_calendar_pending_navigation_activation) {
  constexpr Date feb = {2024, 2, 29}, mar = {2024, 3, 29};
  const Key activations[] = {Key::Enter, Key::KpEnter, Key::Space, Key::Unknown};
  for (Key key : activations) {
    Screen s;
    Date picked;
    u32 count = 0;
    s.mount(DatePicker, DatePickerProps{.single = {.on_value_change = [&](Date d) { picked = d; ++count; }},
                                        .today = feb});
    s.click(s.get_by_role(Role::Button, "Pick a date"));
    Element* day = s.get_by_role(Role::Button, "Today, Thursday, February 29th, 2024");
    REQUIRE(day && s.doc.focus == day);
    Rect box = s.box(day);
    V2 pos = {(box.x0 + box.x1) / 2, (box.y0 + box.y1) / 2};
    s.rt.input({.kind = EventKind::KeyDown, .key = Key::PageDown});
    s.rt.input({.kind = EventKind::KeyUp, .key = Key::PageDown});
    if (key == Key::Unknown) {
      s.rt.input({.kind = EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = pos});
      s.rt.input({.kind = EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = pos});
    } else {
      s.rt.input({.kind = EventKind::KeyDown, .key = key});
      s.rt.input({.kind = EventKind::KeyUp, .key = key});
    }
    s.act();
    EXPECT_EQ(count, 1u);
    EXPECT(picked == (key == Key::Unknown ? feb : mar));
    EXPECT(!s.query_by_role(Role::Dialog));
  }
}

struct MonthResponse {
  bool accept;
  Date request, picked;
  u32 count = 0;
};

struct ControlledMonthProps { MonthResponse* response; };

Node* ControlledMonth(const ControlledMonthProps& p) {
  auto month = use_state(Date{2024, 2, 1});
  auto* response = p.response;
  return Calendar({
      .mode = CalendarMode::Single,
      .single = {.on_value_change = [response](Date d) { response->picked = d; ++response->count; }},
      .month = month.get(),
      .on_month_change = [response, month](Date m) {
        response->request = m;
        if (response->accept) month.set(m);
      },
      .today = {2024, 2, 29}, .auto_focus = true});
}

TEST(ui_calendar_pending_navigation_controlled_month) {
  constexpr Date feb = {2024, 2, 29}, mar = {2024, 3, 29}, march = {2024, 3, 1};
  for (int accepted = 0; accepted <= 1; ++accepted) {
    MonthResponse response{.accept = accepted != 0};
    Screen s;
    s.mount(ControlledMonth, ControlledMonthProps{&response});
    REQUIRE(s.doc.focus == s.get_by_role(Role::Button, "Today, Thursday, February 29th, 2024"));
    s.rt.input({.kind = EventKind::KeyDown, .key = Key::PageDown});
    s.rt.input({.kind = EventKind::KeyUp, .key = Key::PageDown});
    s.rt.input({.kind = EventKind::KeyDown, .key = Key::Enter});
    s.rt.input({.kind = EventKind::KeyUp, .key = Key::Enter});
    s.act();
    EXPECT(response.request == march);
    EXPECT_EQ(response.count, 1u);
    EXPECT(response.picked == (accepted ? mar : feb));
    EXPECT(s.query_by_role(Role::Grid, accepted ? Str("March 2024") : Str("February 2024")));
  }
}

}  // namespace iw::ui::test_calendar_activation
