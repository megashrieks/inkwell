#include "test.h"
#include "ui/components/date_picker.h"
#include "ui/components/label.h"
#include "ui/testing.h"

#include <stdio.h>

namespace iw::ui::test_date_picker {

using namespace components;
using platform::Key;
using testing::Role;
using testing::Screen;

constexpr Date kToday = {2025, 6, 12};

TEST(ui_date_picker_single_keyboard_commit_and_escape) {
  Screen s;
  s.mount(DatePicker, DatePickerProps{.today = kToday});
  Element* trigger = s.get_by_role(Role::Button, "Pick a date");
  REQUIRE(trigger);
  s.focus(trigger);
  s.key(Key::Enter);
  REQUIRE(s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Today, Thursday, June 12th, 2025"));
  s.key(Key::Right);
  s.key(Key::Enter);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Jun 13, 2025"));
  s.key(Key::Space);
  REQUIRE(s.query_by_role(Role::Dialog));
  s.key(Key::Left);
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Jun 13, 2025"));
}

TEST(ui_date_picker_range_completes_in_reverse_order) {
  Screen s;
  s.mount(DatePicker, DatePickerProps{.variant = DatePickerVariant::Range, .today = kToday});
  s.click(s.get_by_role(Role::Button, "Pick a date range"));
  REQUIRE(s.query_by_role(Role::Dialog));
  s.key(Key::Enter);
  REQUIRE(s.query_by_role(Role::Dialog));
  s.key(Key::Left);
  s.key(Key::Enter);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Jun 11, 2025 - Jun 12, 2025"));
}

TEST(ui_date_picker_back_to_back_range_picks_respect_ownership) {
  const bool ownerships[] = {false, true};
  for (bool controlled : ownerships) {
    Array<DateRange> requests;
    Screen s;
    DatePickerProps props{.variant = DatePickerVariant::Range,
        .range = {.on_value_change = [&requests](DateRange r) { requests.push(r); }}, .today = kToday};
    if (controlled) props.range.value = DateRange{};
    s.mount(DatePicker, props);
    s.click(s.get_by_role(Role::Button, "Pick a date range"));
    Element* first = s.get_by_role(Role::Button, "Today, Thursday, June 12th, 2025");
    Element* second = s.get_by_role(Role::Button, "Sunday, June 15th, 2025");
    Element* third = s.get_by_role(Role::Button, "Monday, June 16th, 2025");
    REQUIRE(first && second && third);
    click(&s.doc, first);
    click(&s.doc, second);
    click(&s.doc, third);
    REQUIRE_EQ(requests.len, controlled ? 3u : 2u);
    Date later = add_days(kToday, 3);
    EXPECT((requests[0] == DateRange{kToday, {}}));
    EXPECT((requests[1] == (controlled ? DateRange{later, {}} : DateRange{kToday, later})));
    s.act();
    if (controlled) {
      EXPECT((requests[2] == DateRange{add_days(kToday, 4), {}}));
      EXPECT(s.query_by_role(Role::Dialog));
      EXPECT(s.query_by_role(Role::Button, "Pick a date range"));
    } else {
      EXPECT(!s.query_by_role(Role::Dialog));
      EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Jun 12, 2025 - Jun 15, 2025"));
    }
  }
}

TEST(ui_date_picker_completed_controlled_range_ignores_later_input) {
  Array<DateRange> requests;
  Screen s;
  s.mount(DatePicker, DatePickerProps{.variant = DatePickerVariant::Range,
      .range = {.value = DateRange{kToday, {}},
                .on_value_change = [&requests](DateRange r) { requests.push(r); }}, .today = kToday});
  s.click(s.get_by_role(Role::Button, "Jun 12, 2025"));
  Element* end = s.get_by_role(Role::Button, "Sunday, June 15th, 2025");
  Element* later = s.get_by_role(Role::Button, "Monday, June 16th, 2025");
  REQUIRE(end && later);
  click(&s.doc, end);
  click(&s.doc, later);
  REQUIRE_EQ(requests.len, 1u);
  EXPECT((requests[0] == DateRange{kToday, add_days(kToday, 3)}));
  s.act();
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Jun 12, 2025"));
}

TEST(ui_date_picker_reopening_does_not_rearm_outgoing_range) {
  Array<DateRange> requests;
  Screen s({.animate = true});
  s.mount(DatePicker, DatePickerProps{.variant = DatePickerVariant::Range,
      .range = {.on_value_change = [&requests](DateRange r) { requests.push(r); }}, .today = kToday});
  s.click(s.get_by_role(Role::Button, "Pick a date range"));
  s.click(s.get_by_role(Role::Button, "Today, Thursday, June 12th, 2025"));
  s.click(s.get_by_role(Role::Button, "Sunday, June 15th, 2025"));
  REQUIRE_EQ(requests.len, 2u);
  Element* trigger = s.get_by_role(Role::Button, "Jun 12, 2025 - Jun 15, 2025");
  Element* outgoing = s.get_by_role(Role::Button, "Monday, June 16th, 2025");
  REQUIRE(trigger && outgoing);
  click(&s.doc, trigger);
  click(&s.doc, outgoing);  // Reopen requested; the new calendar has not mounted yet.
  REQUIRE_EQ(requests.len, 2u);
  s.act();
  s.click(s.get_by_role(Role::Button, "Monday, June 16th, 2025"));
  REQUIRE_EQ(requests.len, 3u);
  EXPECT((requests[2] == DateRange{add_days(kToday, 4), {}}));
}

TEST(ui_date_picker_preset_notifies_without_changing_parent_value) {
  Date requested;
  Screen s;
  s.mount(DatePicker, DatePickerProps{.variant = DatePickerVariant::Presets,
          .single = {.value = Date{2025, 5, 1},
                     .on_value_change = [&requested](Date d) { requested = d; }}, .today = kToday});
  Element* trigger = s.get_by_role(Role::Button, "May 1, 2025");
  REQUIRE(trigger);
  s.click(trigger);
  REQUIRE(s.query_by_role(Role::Grid, "May 2025"));
  s.click(s.get_by_role(Role::Button, "In a week"));
  EXPECT(requested == add_days(kToday, 7));
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "May 1, 2025"));
}

TEST(ui_date_picker_birth_date_excludes_future_and_navigates_years) {
  Screen s;
  s.mount(DatePicker, DatePickerProps{.variant = DatePickerVariant::DateOfBirth, .today = kToday});
  s.click(s.get_by_role(Role::Button, "Pick a date"));
  REQUIRE(s.query_by_role(Role::Dialog));
  Element* future = s.get_by_role(Role::Button, "Friday, June 13th, 2025");
  REQUIRE(future);
  EXPECT(testing::is_disabled(future));
  Rect rect = s.box(future);
  s.click_at({(rect.x0 + rect.x1) / 2, (rect.y0 + rect.y1) / 2});
  REQUIRE(s.query_by_role(Role::Dialog));
  Element* year = s.get_by_role(Role::Combobox, "Choose the Year");
  REQUIRE(year);
  s.focus(year);
  s.key(Key::Enter);
  REQUIRE(s.query_by_role(Role::ListBox, "Choose the Year"));
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "2025"));
  s.key(Key::Home);
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "1925"));
  s.key(Key::Enter);
  EXPECT(!s.query_by_role(Role::ListBox));
  REQUIRE(s.query_by_role(Role::Dialog));
  EXPECT_EQ(testing::text_content(s.get_by_role(Role::Combobox, "Choose the Year")).str(), "1925");
  REQUIRE(s.query_by_role(Role::Grid, "June 1925"));
  s.click(s.get_by_role(Role::Button, "Monday, June 1st, 1925"));
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Jun 1, 1925"));
}

TEST(ui_date_picker_reports_wrong_selection_control) {
  DatePickerProps p{.variant = DatePickerVariant::Range, .single = {.default_value = kToday}};
  REQUIRE(p.diagnostic());
  EXPECT_EQ(cstr(p.diagnostic()), "DatePicker: use range, not single, for a range picker");
}

TEST(ui_date_picker_selection_can_unmount_its_form) {
  Date notified;
  Screen s;
  s.mount(DatePicker, DatePickerProps{.single = {.on_value_change = [&s, &notified](Date d) {
                                        s.ui.unmount();
                                        notified = d;
                                      }},
                                      .today = kToday});
  s.click(s.get_by_role(Role::Button, "Pick a date"));
  REQUIRE(s.query_by_role(Role::Dialog));
  s.key(Key::Enter);
  EXPECT(!s.doc.root);
  EXPECT(notified == kToday);
}

TEST(ui_date_picker_arrow_down_opens_and_escape_restores_focus) {
  Screen s;
  s.mount(DatePicker, DatePickerProps{.single = {.default_value = {2025, 6, 20}}, .today = kToday});
  Element* trigger = s.get_by_role(Role::Button, "Jun 20, 2025");
  REQUIRE(trigger);
  EXPECT_EQ(find_attr(trigger, "aria-haspopup")->value, Str("dialog"));
  EXPECT_EQ(find_attr(trigger, "aria-expanded")->value, Str("false"));
  s.focus(trigger);
  s.key(Key::Down);
  REQUIRE(s.query_by_role(Role::Dialog));
  EXPECT_EQ(find_attr(trigger, "aria-expanded")->value, Str("true"));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Friday, June 20th, 2025, selected"));
  s.key(Key::Down);  // the calendar's own navigation: a week later
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Friday, June 27th, 2025"));
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == trigger);
  EXPECT_EQ(find_attr(trigger, "aria-expanded")->value, Str("false"));
}

TEST(ui_date_picker_click_selects_closes_and_skips_disabled_days) {
  Array<Date> picks;
  const Date blocked[] = {{2025, 6, 13}};
  Screen s;
  s.mount(DatePicker, DatePickerProps{.single = {.on_value_change = [&picks](Date d) { picks.push(d); }},
                                      .today = kToday, .disabled = {.dates = {blocked, 1}}});
  s.click(s.get_by_role(Role::Button, "Pick a date"));
  REQUIRE(s.query_by_role(Role::Dialog));
  Element* off = s.get_by_role(Role::Button, "Friday, June 13th, 2025");
  REQUIRE(off);
  EXPECT(testing::is_disabled(off));
  click(&s.doc, off);
  s.act();
  EXPECT_EQ(picks.len, 0u);
  REQUIRE(s.query_by_role(Role::Dialog));
  s.click(s.get_by_role(Role::Button, "Saturday, June 14th, 2025"));
  REQUIRE_EQ(picks.len, 1u);
  EXPECT(picks[0] == Date(2025, 6, 14));
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Jun 14, 2025"));
}

#if IW_OS_MACOS
constexpr u8 kShortcut = platform::ModSuper;
#else
constexpr u8 kShortcut = platform::ModCtrl;
#endif

static void clear_field(Screen& s, Element* field) {
  s.focus(field);
  s.key(Key::A, kShortcut);
  s.key(Key::Backspace);
}

struct PickLog {
  Array<Date>* picks;
};

static Node* LabelledInputPicker(const PickLog& log) {
  return div("", Label({.for_id = "due"}, "Due date"),
                DatePicker({.variant = DatePickerVariant::Input,
                                .single = {.on_value_change = [picks = log.picks](Date d) { picks->push(d); }},
                                .today = kToday, .disabled = {.days_of_week = 1}, .id = "due"}));
}

TEST(ui_date_picker_input_parses_typed_dates) {
  Array<Date> picks;
  Screen s;
  s.mount(LabelledInputPicker, PickLog{&picks});
  Element* field = s.get_by_label_text("Due date");
  REQUIRE(field);
  EXPECT(testing::role_of(field) == Role::Textbox);
  EXPECT(s.get_by_role(Role::Button, "Choose date"));
  auto invalid = [&] { return find_attr(field, "aria-invalid") != nullptr; };
  s.type(field, "6/20/2025");  // the partial dates before it do not parse
  REQUIRE_EQ(picks.len, 1u);
  EXPECT(picks[0] == Date(2025, 6, 20));
  EXPECT(!invalid());
  EXPECT_EQ(testing::value(field), Str("6/20/2025"));
  s.tab();  // committed: the picker's format
  EXPECT_EQ(testing::value(field), Str("Jun 20, 2025"));
  // Unreadable text keeps the value and shows what was typed.
  s.type(field, "5");
  EXPECT(invalid());
  EXPECT_EQ(testing::value(field), Str("Jun 20, 20255"));
  EXPECT_EQ(picks.len, 1u);
  s.key(Key::Backspace);
  EXPECT(!invalid());
  EXPECT_EQ(picks.len, 1u);
  // An empty field clears the value.
  clear_field(s, field);
  REQUIRE_EQ(picks.len, 2u);
  EXPECT(picks[1] == Date{});
  EXPECT(!invalid());
  // A disabled day (a Sunday) and a day the month lacks are not dates the picker takes.
  const Str rejected[] = {"Jun 22, 2025", "June 31, 2025", "31/12/2025"};
  for (Str text : rejected) {
    s.type(field, text);
    EXPECT(invalid());
    EXPECT_EQ(testing::value(field), text);
    clear_field(s, field);
  }
  EXPECT_EQ(picks.len, 2u);
  s.type(field, "2025-07-04");
  EXPECT(!invalid());
  REQUIRE_EQ(picks.len, 3u);
  EXPECT(picks[2] == Date(2025, 7, 4));
}
TEST(ui_date_picker_input_opens_from_the_field_and_returns_to_it) {
  Screen s;
  s.mount(DatePicker, DatePickerProps{.variant = DatePickerVariant::Input, .today = kToday});
  Element* field = s.get_by_placeholder("Pick a date");
  REQUIRE(field);
  s.type(field, "Jul 4, 2025");
  s.key(Key::Down);
  REQUIRE(s.query_by_role(Role::Grid, "July 2025"));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Friday, July 4th, 2025, selected"));
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == field);
  // A day chosen on the calendar replaces the typed text.
  s.key(Key::Down);
  s.key(Key::Right);
  s.key(Key::Enter);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == field);
  EXPECT_EQ(testing::value(field), Str("Jul 5, 2025"));
  // The button opens it too, and focus returns to the button.
  Element* button = s.get_by_role(Role::Button, "Choose date");
  s.click(button);
  REQUIRE(s.query_by_role(Role::Grid, "July 2025"));
  s.key(Key::Escape);
  EXPECT(s.doc.focus == button);
}

TEST(ui_date_picker_input_follows_a_controlled_value) {
  Screen s;
  s.mount([]() {
    auto date = use_state(Date{2025, 6, 1});
    return div("", DatePicker({.variant = DatePickerVariant::Input,
                                      .single = {.value = date.get(),
                                                 .on_value_change =
                                                     [date](Date d) { if (!d.valid() || d.year == 2025) date.set(d); }},
                                      .today = kToday}),
                  Button({.on_click = [date] { date.set({2025, 6, 30}); }}, "End of June"));
  });
  Element* field = s.get_by_role(Role::Textbox);
  REQUIRE(field);
  EXPECT_EQ(testing::value(field), Str("Jun 1, 2025"));
  clear_field(s, field);
  s.type(field, "Jun 9, 2025");
  EXPECT_EQ(testing::value(field), Str("Jun 9, 2025"));
  s.type(field, "0");  // Jun 9, 20250: unreadable
  s.key(Key::Backspace);
  s.key(Key::Backspace);
  s.type(field, "6");  // Jun 9, 2026: the parent keeps June 9
  EXPECT_EQ(testing::value(field), Str("Jun 9, 2025"));
  s.click(s.get_by_role(Role::Button, "End of June"));
  EXPECT_EQ(testing::value(field), Str("Jun 30, 2025"));
}

TEST(ui_date_picker_presets_skip_disabled_days) {
  Array<Date> picks;
  Screen s;
  s.mount(DatePicker, DatePickerProps{.variant = DatePickerVariant::Presets,
                                      .single = {.on_value_change = [&picks](Date d) { picks.push(d); }},
                                      .today = kToday, .disabled = {.after = kToday}});
  s.click(s.get_by_role(Role::Button, "Pick a date"));
  Element* tomorrow = s.get_by_role(Role::Button, "Tomorrow");
  Element* week = s.get_by_role(Role::Button, "In a week");
  REQUIRE(tomorrow && week);
  EXPECT(testing::is_disabled(tomorrow));
  EXPECT(testing::is_disabled(week));
  click(&s.doc, tomorrow);
  s.act();
  EXPECT_EQ(picks.len, 0u);
  REQUIRE(s.query_by_role(Role::Dialog));
  Element* today = s.get_by_role(Role::Button, "Today");
  EXPECT(!testing::is_disabled(today));
  s.click(today);
  REQUIRE_EQ(picks.len, 1u);
  EXPECT(picks[0] == kToday);
}

TEST(ui_date_picker_birth_date_adds_future_days_to_a_caller_interval) {
  Screen s;
  // The caller disables June 2 to 9; a birth date can't be after today either.
  s.mount(DatePicker, DatePickerProps{.variant = DatePickerVariant::DateOfBirth, .today = kToday,
                                      .disabled = {.before = {2025, 6, 10}, .after = {2025, 6, 1}}});
  s.click(s.get_by_role(Role::Button, "Pick a date"));
  REQUIRE(s.query_by_role(Role::Grid, "June 2025"));
  auto off = [&](Str name) {
    Element* el = s.get_by_role(Role::Button, name);
    return el && testing::is_disabled(el);
  };
  EXPECT(off("Friday, June 13th, 2025"));
  EXPECT(off("Monday, June 30th, 2025"));
  EXPECT(off("Thursday, June 5th, 2025"));
  EXPECT(!off("Sunday, June 1st, 2025"));
  EXPECT(!off("Wednesday, June 11th, 2025"));
  EXPECT(!off("Today, Thursday, June 12th, 2025"));
}

// Platform key events straight into the runtime: no frame runs until act().
static void key_without_render(Screen& s, Key k) {
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = k, .time = s.clock});
  s.rt.input({.kind = platform::EventKind::KeyUp, .key = k, .time = s.clock});
}

TEST(ui_date_picker_single_ignores_keys_after_it_closes) {
  Array<Date> picks;
  Screen s;
  s.mount(DatePicker, DatePickerProps{.single = {.on_value_change = [&picks](Date d) { picks.push(d); }},
                                      .today = kToday});
  s.focus(s.get_by_role(Role::Button, "Pick a date"));
  s.key(Key::Enter);
  REQUIRE(s.query_by_role(Role::Dialog));
  key_without_render(s, Key::Enter);
  key_without_render(s, Key::Right);
  key_without_render(s, Key::Enter);
  s.act();
  REQUIRE_EQ(picks.len, 1u);
  EXPECT(picks[0] == kToday);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.query_by_role(Role::Button, "Jun 12, 2025"));
}

TEST(ui_date_picker_inline_dropdown_allows_future_year_pick) {
  Screen s;
  s.mount(DatePicker, DatePickerProps{.today = kToday});
  s.click(s.get_by_role(Role::Button, "Pick a date"));
  REQUIRE(s.query_by_role(Role::Dialog));
  Element* month = s.get_by_role(Role::Combobox, "Choose the Month");
  Element* year = s.get_by_role(Role::Combobox, "Choose the Year");
  REQUIRE(month && year);
  s.focus(year);
  s.key(Key::Enter);
  REQUIRE(s.query_by_role(Role::ListBox, "Choose the Year"));
  Element* future = s.query_by_role(Role::Option, "2028");
  REQUIRE(future);
  s.click(future);
  EXPECT_EQ(testing::text_content(s.get_by_role(Role::Combobox, "Choose the Year")).str(), "2028");
  REQUIRE(s.query_by_role(Role::Grid, "June 2028"));
}

TEST(ui_date_picker_input_waits_for_the_last_day_digit) {
  Array<Date> picks;
  Screen s;
  s.mount(LabelledInputPicker, PickLog{&picks});
  Element* field = s.get_by_label_text("Due date");
  REQUIRE(field);
  s.type(field, "2025-02-30");  // 2025-02-3 on the way is not February 3rd
  EXPECT_EQ(picks.len, 0u);
  EXPECT(find_attr(field, "aria-invalid"));
  EXPECT_EQ(testing::value(field), Str("2025-02-30"));
  clear_field(s, field);
  s.type(field, "2025-02-3");
  EXPECT_EQ(picks.len, 0u);
  EXPECT(!find_attr(field, "aria-invalid"));
  EXPECT_EQ(testing::value(field), Str("2025-02-3"));
  s.tab();  // the commit takes a one digit day
  REQUIRE_EQ(picks.len, 1u);
  EXPECT(picks[0] == Date(2025, 2, 3));
  EXPECT_EQ(testing::value(field), Str("Feb 3, 2025"));
}

static bool inside(const Element* root, const Element* el) {
  for (; el; el = el->parent)
    if (el == root) return true;
  return false;
}

TEST(ui_date_picker_input_opens_into_a_month_without_enabled_days) {
  Screen s;
  s.mount(DatePicker, DatePickerProps{.variant = DatePickerVariant::Input, .today = kToday,
                                      .disabled = {.before = {2025, 7, 1}}});
  Element* field = s.get_by_placeholder("Pick a date");
  REQUIRE(field);
  s.focus(field);
  s.key(Key::Down);
  Element* dialog = s.query_by_role(Role::Dialog);
  REQUIRE(dialog);
  REQUIRE(s.query_by_role(Role::Grid, "June 2025"));
  EXPECT(s.doc.focus && s.doc.focus != field && inside(dialog, s.doc.focus));
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == field);
}

TEST(ui_date_picker_input_drops_a_draft_the_value_replaced) {
  Screen s;
  s.mount([]() {
    auto date = use_state(kToday);
    return div("", DatePicker({.variant = DatePickerVariant::Input,
                                      .single = {.value = date.get(),
                                                 .on_value_change = [date](Date d) { date.set(d); }},
                                      .today = kToday}),
                  Button({.on_click = [date] { date.set({2025, 6, 13}); }}, "13th"),
                  Button({.on_click = [date] { date.set(kToday); }}, "12th"));
  });
  Element* field = s.get_by_role(Role::Textbox);
  REQUIRE(field);
  s.type(field, "x");
  EXPECT(find_attr(field, "aria-invalid"));
  EXPECT_EQ(testing::value(field), Str("Jun 12, 2025x"));
  s.click(s.get_by_role(Role::Button, "13th"));
  EXPECT_EQ(testing::value(field), Str("Jun 13, 2025"));
  s.click(s.get_by_role(Role::Button, "12th"));
  EXPECT_EQ(testing::value(field), Str("Jun 12, 2025"));
  EXPECT(!find_attr(field, "aria-invalid"));
}

TEST(ui_date_picker_input_commit_can_unmount_its_form) {
  Date notified;
  Screen s;
  s.mount(DatePicker, DatePickerProps{.variant = DatePickerVariant::Input,
                                      .single = {.on_value_change = [&s, &notified](Date d) {
                                        s.ui.unmount();
                                        notified = d;
                                      }},
                                      .today = kToday});
  Element* field = s.get_by_placeholder("Pick a date");
  REQUIRE(field);
  s.type(field, "2025-02-3");
  s.key(Key::Enter);
  EXPECT(!s.doc.root);
  EXPECT(notified == Date(2025, 2, 3));
}

TEST(ui_date_picker_input_commits_a_retyped_one_digit_day) {
  Array<Date> picks;
  Screen s;
  s.mount(LabelledInputPicker, PickLog{&picks});
  Element* field = s.get_by_label_text("Due date");
  REQUIRE(field);
  s.type(field, "2025-02-3");
  s.key(Key::Enter);
  REQUIRE_EQ(picks.len, 1u);
  EXPECT(picks[0] == Date(2025, 2, 3));
  clear_field(s, field);  // focus stays in the field
  REQUIRE_EQ(picks.len, 2u);
  EXPECT(!picks[1].valid());
  s.type(field, "2025-02-3");  // the same text the field last committed
  EXPECT_EQ(picks.len, 2u);
  s.key(Key::Enter);
  REQUIRE_EQ(picks.len, 3u);
  EXPECT(picks[2] == Date(2025, 2, 3));
  EXPECT_EQ(testing::value(field), Str("Feb 3, 2025"));
  s.tab();  // Enter took it: leaving does not publish again
  EXPECT_EQ(picks.len, 3u);
  // Leaving settles a retyped draft too, once.
  clear_field(s, field);
  s.type(field, "2025-02-3");
  s.key(Key::Enter);
  clear_field(s, field);
  s.type(field, "2025-02-3");
  EXPECT_EQ(picks.len, 6u);
  s.tab();
  REQUIRE_EQ(picks.len, 7u);
  EXPECT(picks[6] == Date(2025, 2, 3));
  EXPECT_EQ(testing::value(field), Str("Feb 3, 2025"));
}

TEST(ui_date_picker_input_formats_a_retyped_two_digit_day) {
  Array<Date> picks;
  Screen s;
  s.mount(LabelledInputPicker, PickLog{&picks});
  Element* field = s.get_by_label_text("Due date");
  REQUIRE(field);
  s.type(field, "2025-06-12");
  s.key(Key::Enter);
  EXPECT_EQ(testing::value(field), Str("Jun 12, 2025"));
  clear_field(s, field);
  s.type(field, "2025-06-12");  // the same text the field last committed
  s.key(Key::Enter);
  EXPECT_EQ(testing::value(field), Str("Jun 12, 2025"));
  s.tab();
  EXPECT_EQ(testing::value(field), Str("Jun 12, 2025"));
  REQUIRE_EQ(picks.len, 3u);
  EXPECT(picks[2] == Date(2025, 6, 12));
  // Leaving without Enter formats it too.
  clear_field(s, field);
  s.type(field, "2025-06-12");
  s.key(Key::Enter);
  clear_field(s, field);
  s.type(field, "2025-06-12");
  s.tab();
  EXPECT_EQ(testing::value(field), Str("Jun 12, 2025"));
  EXPECT_EQ(picks.len, 7u);
}

TEST(ui_date_picker_input_opens_at_a_pending_date) {
  Array<Date> picks;
  Screen s;
  s.mount(LabelledInputPicker, PickLog{&picks});
  Element* field = s.get_by_label_text("Due date");
  REQUIRE(field);
  s.type(field, "2025-02-3");
  EXPECT_EQ(picks.len, 0u);
  s.key(Key::Down);
  REQUIRE(s.query_by_role(Role::Grid, "February 2025"));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Monday, February 3rd, 2025, selected"));
  REQUIRE_EQ(picks.len, 1u);
  EXPECT(picks[0] == Date(2025, 2, 3));
  s.key(Key::Enter);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == field);
  EXPECT_EQ(testing::value(field), Str("Feb 3, 2025"));
  EXPECT_EQ(picks.len, 1u);
}

TEST(ui_date_picker_warm_reopen_and_navigation_allocations) {
  Screen s;
  s.mount(DatePicker, DatePickerProps{.single = {.default_value = kToday}, .today = kToday});
  Element* trigger = s.get_by_role(Role::Button, "Jun 12, 2025");
  REQUIRE(trigger);
  s.focus(trigger);
  auto cycle = [&] {
    s.key(Key::Down);
    s.key(Key::Escape);
  };
  for (u32 i = 0; i < 3; i++) cycle();
  u64 a0 = heap_alloc_count();
  cycle();
  u64 reopen = heap_alloc_count() - a0;
  // Opening creates the calendar's elements; their text and paint records come from the heap (#300).
  if (test::verbose()) printf("  date picker open and close: %llu heap allocations once warm\n", (unsigned long long)reopen);
  s.key(Key::Down);
  REQUIRE(s.query_by_role(Role::Dialog));
  auto round = [&] {
    s.key(Key::Right);
    s.key(Key::Down);
    s.key(Key::Left);
    s.key(Key::Up);
  };
  round();
  round();
  a0 = heap_alloc_count();
  for (u32 i = 0; i < 4; i++) round();
  EXPECT_EQ(heap_alloc_count() - a0, 0u);
  // An idle open picker does no work.
  s.act();
  EXPECT(!s.ui.needs_render());
}

}  // namespace iw::ui::test_date_picker
