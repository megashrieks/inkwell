#include "test.h"
#include "ui/components/calendar.h"

namespace iw::ui::test_calendar_equality {
using namespace components;

// Each check starts from the defaults; no other field can mask a missing comparison.
template<typename T, typename V>
static bool notices(V T::*field, V value) {
  const T original{};
  T changed = original;
  changed.*field = value;
  return original != changed && changed != original;
}

TEST(calendar_equality_props) {
  using P = CalendarProps;
  P a{}, b{};
  // If the binding no longer matches, update operator== and add a single-field check below.
  // Counting members rather than bytes catches additions that fit in existing padding.
  [[maybe_unused]] const auto& [
    mode, required, single, multiple, range, min, max, exclude_disabled, reset_on_select,
    month, default_month, on_month_change, number_of_months, start_month, end_month, paged_navigation,
    reverse_months, disable_navigation, hide_navigation, caption_layout, reverse_years, month_dropdown_format,
    show_outside_days, fixed_weeks, show_week_number, hide_weekdays, iso_week, week_starts_on,
    first_week_contains_date, today, disabled, hidden, modifiers, on_day_click, day_content, auto_focus,
    locale, dir, button_variant, classes, id, aria_label, revision
  ] = a;
  const Date day{2025, 6, 12};
  const CalendarModifier modifier{};
  EXPECT(P{} == P{});
  EXPECT(notices(&P::mode, CalendarMode::Single));
  EXPECT(notices(&P::required, true));
  EXPECT(notices(&P::single, decltype(P::single){.value = Date{}}));
  EXPECT(notices(&P::multiple, decltype(P::multiple){.value = Slice<const Date>{}}));
  EXPECT(notices(&P::range, decltype(P::range){.value = DateRange{}}));
  EXPECT(notices(&P::min, 1u));
  EXPECT(notices(&P::max, 1u));
  EXPECT(notices(&P::exclude_disabled, true));
  EXPECT(notices(&P::reset_on_select, true));
  EXPECT(notices(&P::month, day));
  EXPECT(notices(&P::default_month, day));
  EXPECT(notices(&P::on_month_change, {[](Date) {}}));
  EXPECT(notices(&P::number_of_months, 2u));
  EXPECT(notices(&P::start_month, day));
  EXPECT(notices(&P::end_month, day));
  EXPECT(notices(&P::paged_navigation, true));
  EXPECT(notices(&P::reverse_months, true));
  EXPECT(notices(&P::disable_navigation, true));
  EXPECT(notices(&P::hide_navigation, true));
  EXPECT(notices(&P::caption_layout, CaptionLayout::Dropdown));
  EXPECT(notices(&P::reverse_years, true));
  char short_pattern[] = "LLL";
  EXPECT(notices(&P::month_dropdown_format, Str(short_pattern, 3)));
  EXPECT(notices(&P::show_outside_days, false));
  EXPECT(notices(&P::fixed_weeks, false));
  EXPECT(notices(&P::show_week_number, true));
  EXPECT(notices(&P::hide_weekdays, true));
  EXPECT(notices(&P::iso_week, true));
  EXPECT(notices(&P::week_starts_on, i8{0}));
  EXPECT(notices(&P::first_week_contains_date, u8{1}));
  EXPECT(notices(&P::today, day));
  EXPECT(notices(&P::disabled, DayMatcher{.all = true}));
  EXPECT(notices(&P::hidden, DayMatcher{.all = true}));
  EXPECT(notices(&P::modifiers, {&modifier, 0}));
  a.modifiers = {&modifier, 0};
  b.modifiers = {&modifier, 1};
  EXPECT(a != b);
  b.modifiers = a.modifiers;
  a.month_dropdown_format = Str(short_pattern, 2);
  b.month_dropdown_format = Str(short_pattern, 3);
  EXPECT(a != b);
  EXPECT(notices(&P::on_day_click, {[](Date, const DayModifiers&) {}}));
  EXPECT(notices(&P::day_content, {[](Date, const DayModifiers&) -> Node* { return nullptr; }}));
  EXPECT(notices(&P::auto_focus, true));
  EXPECT(notices(&P::locale, &kLocaleEnUS));
  EXPECT(notices(&P::dir, Str("rtl")));
  EXPECT(notices(&P::button_variant, ButtonVariant::Outline));
  EXPECT(notices(&P::classes, Str("rounded")));
  EXPECT(notices(&P::id, Str("dates")));
  EXPECT(notices(&P::aria_label, Str("Select a day")));
  EXPECT(notices(&P::revision, u64{1}));
}

TEST(calendar_equality_controls) {
  using Single = CalendarControl<Date>;
  using Multiple = CalendarControl<Slice<const Date>, DateChange>;
  using Range = CalendarControl<DateRange>;
  const Date day{2025, 6, 12};
  EXPECT(Single{} == Single{});
  EXPECT(notices(&Single::value, {Date{}}));  // set, even to the default date
  EXPECT(notices(&Single::value, {day}));
  EXPECT(notices(&Single::default_value, day));
  EXPECT(notices(&Single::on_value_change, {[](Date) {}}));
  EXPECT(notices(&Range::default_value, {day, day}));
  EXPECT(notices(&Range::value, {DateRange{day, day}}));
  EXPECT(notices(&Multiple::default_value, {&day, 0}));
  EXPECT(notices(&Multiple::value, {Slice<const Date>{&day, 0}}));
  Multiple a{}, b{};
  a.value = Slice<const Date>{&day, 0};
  b.value = Slice<const Date>{&day, 1};
  EXPECT(a != b);
}

TEST(calendar_equality_day_matcher) {
  using M = DayMatcher;
  const Date day{2025, 6, 12};
  EXPECT(M{} == M{});
  EXPECT(notices(&M::all, true));
  EXPECT(notices(&M::dates, {&day, 0}));
  M a{}, b{};
  a.dates = {&day, 0};
  b.dates = {&day, 1};
  EXPECT(a != b);
  EXPECT(notices(&M::range, {day, day}));
  EXPECT(notices(&M::before, day));
  EXPECT(notices(&M::after, day));
  EXPECT(notices(&M::days_of_week, u8{1}));
  EXPECT(notices(&M::fn, {[](Date) { return true; }}));
}
}  // namespace iw::ui::test_calendar_equality
