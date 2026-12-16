// Calendar dates (base/date.h) and the component Calendar (ui/components/calendar.h): civil date math
// against known dates, date-fns style formatting in a few locales, then the calendar on the real
// pipeline with Screen: modes, navigation, the keyboard, dropdown captions, disabled and hidden days,
// week numbers, accessibility, and what a navigation costs.
#include "test.h"
#include "base/date.h"
#include "ui/components/components.h"
#include "ui/testing.h"

#include <stdio.h>

namespace iw::ui::test_calendar {

using testing::Role;
using testing::Screen;
using platform::Key;

String cal_text(Date d, Str pattern, const DateLocale& loc = kLocaleEnUS) {
  char buf[128];
  usize n = date_format(d, pattern, loc, buf, sizeof buf);
  return String(Str(buf, min(n, sizeof buf)));
}
String cal_iso(Date d) { return cal_text(d, "yyyy-MM-dd"); }

// ---------------------------------------------------------------------------------------------
// Dates

TEST(date_day_numbers_and_weekdays) {
  EXPECT_EQ(day_number({1970, 1, 1}), 0);
  EXPECT_EQ(day_number({1969, 12, 31}), -1);
  EXPECT_EQ(day_number({2000, 3, 1}), 11017);
  EXPECT_EQ(day_number({1, 1, 1}), -719162);
  // Round trips over two thousand years either side of the epoch, every 37th day.
  u32 bad = 0;
  for (i32 z = -800000; z <= 800000; z += 37) {
    Date d = civil_from_days(z);
    bad += day_number(d) != z || d.month < 1 || d.month > 12 || d.day < 1 || d.day > days_in_month(d.year, d.month);
  }
  EXPECT_EQ(bad, 0);
  // Consecutive days.
  Date d = {1999, 12, 31};
  for (u32 i = 0; i < 800; i++) {
    Date e = add_days(d, 1);
    EXPECT(e > d);
    EXPECT_EQ(days_between(e, d), 1);
    d = e;
  }
  EXPECT_EQ(weekday({1970, 1, 1}), 4);
  EXPECT_EQ(weekday({2000, 1, 1}), 6);
  EXPECT_EQ(weekday({2025, 6, 12}), 4);
  EXPECT_EQ(weekday({2024, 2, 29}), 4);
  EXPECT_EQ(weekday({1900, 1, 1}), 1);
  EXPECT_EQ(weekday({1, 1, 1}), 1);
  EXPECT_EQ(weekday({1969, 12, 28}), 0);
  EXPECT(is_leap_year(2000) && is_leap_year(2024) && !is_leap_year(1900) && !is_leap_year(2025));
  EXPECT_EQ(days_in_month(2024, 2), 29);
  EXPECT_EQ(days_in_month(2025, 2), 28);
  EXPECT_EQ(days_in_month(2025, 4), 30);
  EXPECT_EQ(day_of_year({2025, 6, 12}), 163);
  EXPECT_EQ(day_of_year({2024, 12, 31}), 366);
}

TEST(date_steps_clamp_like_date_fns) {
  EXPECT_EQ(cal_iso(add_months({2025, 1, 31}, 1)).str(), "2025-02-28");
  EXPECT_EQ(cal_iso(add_months({2024, 1, 31}, 1)).str(), "2024-02-29");
  EXPECT_EQ(cal_iso(add_months({2024, 3, 31}, -1)).str(), "2024-02-29");
  EXPECT_EQ(cal_iso(add_months({2025, 12, 15}, 1)).str(), "2026-01-15");
  EXPECT_EQ(cal_iso(add_months({2025, 1, 15}, -13)).str(), "2023-12-15");
  EXPECT_EQ(cal_iso(add_months({2025, 5, 31}, -36)).str(), "2022-05-31");
  EXPECT_EQ(cal_iso(add_years({2024, 2, 29}, 1)).str(), "2025-02-28");
  EXPECT_EQ(cal_iso(add_years({2024, 2, 29}, 4)).str(), "2028-02-29");
  EXPECT_EQ(cal_iso(add_weeks({2025, 12, 28}, 1)).str(), "2026-01-04");
  EXPECT_EQ(months_between({2025, 6, 1}, {2024, 12, 31}), 6);
  EXPECT_EQ(months_between({2024, 12, 31}, {2025, 6, 1}), -6);
  EXPECT_EQ(cal_iso(start_of_week({2025, 6, 12}, 0)).str(), "2025-06-08");
  EXPECT_EQ(cal_iso(start_of_week({2025, 6, 12}, 1)).str(), "2025-06-09");
  EXPECT_EQ(cal_iso(start_of_week({2025, 6, 8}, 1)).str(), "2025-06-02");
  EXPECT_EQ(cal_iso(end_of_week({2025, 6, 12}, 0)).str(), "2025-06-14");
  EXPECT_EQ(cal_iso(end_of_week({2025, 6, 12}, 6)).str(), "2025-06-13");
  EXPECT_EQ(cal_iso(end_of_month({2024, 2, 3})).str(), "2024-02-29");
  EXPECT_EQ(cal_iso(start_of_year({2024, 2, 3})).str(), "2024-01-01");
  Date a = {2025, 3, 1}, b = {2025, 2, 28};
  EXPECT(b < a && a > b && a != b && min_date(a, b) == b && max_date(a, b) == a);
  EXPECT(!Date{}.valid() && a.valid());
}

TEST(date_week_numbers) {
  // ISO 8601.
  EXPECT_EQ(iso_week({2021, 1, 3}), 53);
  EXPECT_EQ(iso_week({2021, 1, 4}), 1);
  EXPECT_EQ(iso_week({2024, 12, 30}), 1);
  EXPECT_EQ(iso_week({2025, 6, 12}), 24);
  EXPECT_EQ(iso_week({2020, 12, 31}), 53);
  // US weeks (Sunday, the week of January 1st is week 1), date-fns getWeek.
  EXPECT_EQ(week_of_year({2025, 1, 1}, 0, 1), 1);
  EXPECT_EQ(week_of_year({2024, 12, 29}, 0, 1), 1);
  EXPECT_EQ(week_year({2024, 12, 29}, 0, 1), 2025);
  EXPECT_EQ(week_of_year({2024, 12, 28}, 0, 1), 52);
  EXPECT_EQ(week_of_year({2025, 6, 12}, 0, 1), 24);
  // Monday weeks with the January 4th rule are ISO weeks.
  u32 bad = 0;
  for (Date d = {2018, 1, 1}; d < Date{2030, 1, 1}; d = add_days(d, 1)) bad += week_of_year(d, 1, 4) != iso_week(d);
  EXPECT_EQ(bad, 0);
}

TEST(date_format_patterns) {
  Date d = {2025, 6, 12};
  EXPECT_EQ(cal_text(d, "PPPP").str(), "Thursday, June 12th, 2025");
  EXPECT_EQ(cal_text(d, "PPP").str(), "June 12th, 2025");
  EXPECT_EQ(cal_text(d, "PP").str(), "Jun 12, 2025");
  EXPECT_EQ(cal_text(d, "P").str(), "06/12/2025");
  EXPECT_EQ(cal_text(d, "LLLL y").str(), "June 2025");
  EXPECT_EQ(cal_text(d, "LLL dd, y").str(), "Jun 12, 2025");
  EXPECT_EQ(cal_text(d, "M/d/y").str(), "6/12/2025");
  EXPECT_EQ(cal_text({33, 1, 5}, "yyyy-MM-dd").str(), "0033-01-05");
  EXPECT_EQ(cal_text(d, "yy").str(), "25");
  EXPECT_EQ(cal_text(d, "cccccc cccc EEE EEEEE MMMMM").str(), "Th Thursday Thu T J");
  EXPECT_EQ(cal_text(d, "'Today is' EEEE, 'it''s' h").str(), "Today is Thursday, it's h");
  const u16 days[] = {1, 2, 3, 4, 11, 12, 13, 21, 22, 23, 31};
  const char* ordinals[] = {"1st", "2nd", "3rd", "4th", "11th", "12th", "13th", "21st", "22nd", "23rd", "31st"};
  for (u32 i = 0; i < IW_COUNT(days); i++) EXPECT_EQ(cal_text({2025, 1, days[i]}, "do").str(), cstr(ordinals[i]));
  // Other locales.
  EXPECT_EQ(cal_text(d, "PPP", kLocaleEnGB).str(), "12 June 2025");
  EXPECT_EQ(cal_text(d, "PPP", kLocaleDe).str(), "12. Juni 2025");
  EXPECT_EQ(cal_text({2025, 3, 1}, "LLLL", kLocaleDe).str(), "M\u00e4rz");
  EXPECT_EQ(cal_text(d, "PPPP", kLocaleFr).str(), "jeudi 12 juin 2025");
  EXPECT_EQ(cal_text({2025, 6, 1}, "do MMMM", kLocaleFr).str(), "1er juin");
  EXPECT_EQ(cal_text(d, "PPP", kLocaleEs).str(), "12 de junio de 2025");
  // Too small a buffer: cut, the whole length returned.
  char small[5];
  EXPECT_EQ(date_format(d, "PPP", kLocaleEnUS, small, sizeof small), 15);
  EXPECT_EQ(Str(small, 5), "June ");
  EXPECT_EQ(date_format(Date{}, "PPP", kLocaleEnUS, small, sizeof small), 0);
  // ISO dates back.
  Date p;
  EXPECT(date_parse_iso("2025-06-12", &p) && p == d);
  EXPECT((date_parse_iso("2024-02-29", &p) && p == Date{2024, 2, 29}));
  EXPECT((date_parse_iso("12025-01-01", &p) && p == Date{12025, 1, 1}));
  EXPECT(!date_parse_iso("2025-02-29", &p));
  EXPECT(!date_parse_iso("2025-6-12", &p));
  EXPECT(!date_parse_iso("2025-06-12x", &p));
  EXPECT(!date_parse_iso("2025-13-01", &p));
  EXPECT(!date_parse_iso("", &p));
  REQUIRE(date_parse_iso("10000000-01-01", &p));
  EXPECT_EQ(day_number(p), 3651705472LL);
  EXPECT(civil_from_days(day_number(p)) == p);
  REQUIRE(date_parse_iso("-10000000-01-01", &p));
  EXPECT(civil_from_days(day_number(p)) == p);
}

static bool parses_to(Str text, Date want, const DateLocale& loc = kLocaleEnUS) {
  Date got;
  return date_parse(text, loc, &got) && got == want;
}

TEST(date_parse_reads_typed_dates) {
  const Date d = {2025, 6, 12};
  const Str en[] = {"2025-06-12", "6/12/2025", "06/12/2025", " 6-12-2025 ", "2025/6/12", "Jun 12, 2025",
                    "June 12th, 2025", "june 12 2025", "JUN 12 2025", "12 June 2025", "2025 Jun 12",
                    "Thursday, June 12th, 2025", "Thu, Jun 12, 2025"};
  for (Str text : en) EXPECTF(parses_to(text, d), "\"%.*s\"", (int)text.len(), text.ptr);
  EXPECT(parses_to("12/6/2025", d, kLocaleEnGB));
  EXPECT(parses_to("12 Jun 2025", d, kLocaleEnGB));
  EXPECT(parses_to("12.6.2025", d, kLocaleDe));
  EXPECT(parses_to("Donnerstag, 12. Juni 2025", d, kLocaleDe));
  EXPECT(parses_to("1. M\u00e4rz 2025", {2025, 3, 1}, kLocaleDe));
  EXPECT(parses_to("12 juin 2025", d, kLocaleFr));
  EXPECT(parses_to("1er f\u00e9vr. 2025", {2025, 2, 1}, kLocaleFr));
  EXPECT(parses_to("jueves, 12 de junio de 2025", d, kLocaleEs));
  EXPECT(parses_to("Feb 29, 2024", {2024, 2, 29}));
  // A short weekday that is also a month name gives way to the month token.
  EXPECT(parses_to("mar, 12 ago 2025", {2025, 8, 12}, kLocaleEs));
  EXPECT(parses_to("ago 12 2025 mar", {2025, 8, 12}, kLocaleEs));
  EXPECT(parses_to("mar 12 mar 2025", {2025, 3, 12}, kLocaleEs));
  EXPECT(parses_to("Do., 12. Juni 2025", d, kLocaleDe));
  EXPECT(parses_to("Jun. 12, 2025", d));
  EXPECT(parses_to("1er f\u00e9vr., 2025", {2025, 2, 1}, kLocaleFr));
  // With three numbers for the date, the ambiguous token can only be the weekday.
  EXPECT(parses_to("mar, 12/08/2025", {2025, 8, 12}, kLocaleEs));
  EXPECT(parses_to("mar 12/08/2025", {2025, 8, 12}, kLocaleEs));
  const Str bad[] = {"", "   ", "tomorrow", "Feb 29, 2025", "June 31, 2025", "13/12/2025", "6/12/25", "6/12/20255",
                     "6/12", "6/12/2025/1", "Jun Jul 12 2025", "Jun 12", "Jun 123 2025", "12st Jun 2025x",
                     "Jun 12, 2025!", "Juneteenth 2025", "0/12/2025", "6/0/2025", "6//2025", "20255-06-12",
                     "2025-02--28", "6//12/2025", "-6/12/2025", "6/12/2025,", "Jun 12,, 2025",
                     "June..12 2025", "June., 12 2025", "May., 12 2025", "Thursday., June 12 2025"};
  Date out = {1999, 1, 1};
  for (Str text : bad) EXPECTF(!date_parse(text, kLocaleEnUS, &out), "\"%.*s\"", (int)text.len(), text.ptr);
  EXPECT(out == Date(1999, 1, 1));
  EXPECT(!date_parse("12/13/2025", kLocaleEnGB, &out));
}

// Every locale's date formats read back as the same day, and mutated text either fails or yields a
// real date that reads back the same.
TEST(date_parse_fuzz) {
  const DateLocale* locales[] = {&kLocaleEnUS, &kLocaleEnGB, &kLocaleDe, &kLocaleFr, &kLocaleEs};
  const Str patterns[] = {"P", "PP", "PPP", "PPPP", "yyyy-MM-dd", "M/d/y", "d MMMM y", "MMM do y"};
  Rng rng;
  rng.state = 91;
  u32 parsed = 0;
  for (u32 iter = 0; iter < 40000; iter++) {
    const DateLocale& loc = *locales[iter % IW_COUNT(locales)];
    Str pattern = patterns[rng.below(IW_COUNT(patterns))];
    Date d = civil_from_days(day_number({1000, 1, 1}) + (i64)rng.below(3000000));
    char buf[96];
    usize n = date_format(d, pattern, loc, buf, sizeof buf);
    REQUIRE(n < sizeof buf);
    Date got;
    if (pattern != Str("M/d/y")) {
      bool back = date_parse(Str(buf, n), loc, &got) && got == d;
      EXPECTF(back, "%.*s (%.*s)", (int)n, buf, (int)loc.code.len(), loc.code.ptr);
      if (!back) return;
    }
    for (u32 m = 1 + rng.below(3); m > 0; m--) {
      u32 at = n ? rng.below((u32)n) : 0;
      u32 op = rng.below(3);
      if (op == 0 && n) buf[at] = (char)rng.below(256);
      else if (op == 1 && n) memmove(buf + at, buf + at + 1, --n - at);
      else if (n + 1 < sizeof buf) {
        static const char inserts[] = "0123456789 ,./-'aeJjM\x80\xC3\xBA";
        memmove(buf + at + 1, buf + at, n++ - at);
        buf[at] = inserts[rng.below(sizeof inserts - 1)];
      }
    }
    if (!date_parse(Str(buf, n), loc, &got)) continue;
    parsed++;
    EXPECT(got.month >= 1 && got.month <= 12 && got.day >= 1 && got.day <= days_in_month(got.year, got.month));
    char iso[32];
    usize k = date_format(got, "yyyy-MM-dd", loc, iso, sizeof iso);
    Date again;
    EXPECT(date_parse(Str(iso, k), loc, &again) && again == got);
  }
  EXPECT(parsed > 0);
}
// ---------------------------------------------------------------------------------------------
// Calendar

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

constexpr Date kToday = {2025, 6, 12};

Element* day_button(Screen& s, Str label) { return s.get_by_role(Role::Button, label); }
Element* cell_of(Element* button) { return button ? button->parent : nullptr; }
bool has_data(const Element* el, Str name, Str value) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a && a->value == value;
}

// A single date calendar with local selection, June 2025, today the 12th.
Node* SingleOwn() {
  return components::Calendar({.mode = components::CalendarMode::Single,
                                   .fixed_weeks = false,
                                   .today = kToday,
                                   .classes = "rounded-lg border"});
}

TEST(ui_calendar_single_month_grid) {
  Screen s;
  route(s);
  s.mount(SingleOwn);
  EXPECT(s.unknown_classes().empty());
  Element* grid = s.get_by_role(Role::Grid, "June 2025");
  REQUIRE(grid);
  EXPECT(has_data(grid, "aria-multiselectable", "false"));
  // June 2025 starts on a Sunday and ends on a Monday: five weeks, 35 days, the last four of July.
  EXPECT_EQ(s.within(grid).get_all_by_role(Role::Row).len, 5);  // five weeks (the weekday row is aria-hidden)
  EXPECT_EQ(s.within(grid).get_all_by_role(Role::GridCell).len, 35);
  EXPECT(s.get_by_text("June 2025"));
  Element* status = s.get_by_role(Role::Status);
  REQUIRE(status);
  EXPECT(has_data(status, "aria-live", "polite"));
  // Weekday headers: shortest names, labelled with full names.
  Element* su = s.get_by_text("Su");
  REQUIRE(su);
  EXPECT_EQ(su->tag, Tag::Th);
  EXPECT(has_data(su, "aria-label", "Sunday"));
  // Today: labelled, marked, the grid's tab stop.
  Element* today = day_button(s, "Today, Thursday, June 12th, 2025");
  REQUIRE(today);
  EXPECT(has_data(cell_of(today), "data-today", "true"));
  EXPECT(has_data(cell_of(today), "data-day", "2025-06-12"));
  EXPECT(has_data(today, "data-day", "6/12/2025"));
  EXPECT_EQ(today->tab_index, 0);
  Element* other = day_button(s, "Friday, June 13th, 2025");
  REQUIRE(other);
  EXPECT_EQ(other->tab_index, -2);
  // Outside days: July's first days, muted, with their month.
  Element* july1 = day_button(s, "Tuesday, July 1st, 2025");
  REQUIRE(july1);
  EXPECT(has_data(cell_of(july1), "data-outside", "true"));
  EXPECT(has_data(cell_of(july1), "data-month", "2025-07"));
  // The previous and next buttons.
  Element* prev = s.get_by_role(Role::Button, "Go to the Previous Month");
  Element* next = s.get_by_role(Role::Button, "Go to the Next Month");
  REQUIRE(prev && next);
  EXPECT(!testing::is_disabled(prev));
  EXPECT(!find_attr(prev, "aria-disabled"));
  EXPECT_EQ(next->first->tag, Tag::Icon);
  Element* root = grid->parent->parent->parent;
  EXPECT(has_data(root, "data-slot", "calendar"));
  EXPECT(has_data(root, "data-mode", "single"));
  EXPECT(has_data(root, "lang", "en-US"));
  // Laid out: seven square cells of --cell-size (2rem) per week, plus p-3.
  EXPECT_NEAR(today->rect.w(), 32, 0.01);
  EXPECT_NEAR(today->rect.h(), 32, 0.01);
  EXPECT_NEAR(root->rect.w(), 7 * 32 + 24 + 2, 0.5);  // rounded-lg border: 1 px each side
}

TEST(ui_calendar_single_selects_and_clears) {
  Screen s;
  route(s);
  s.mount(SingleOwn);
  Element* d20 = day_button(s, "Friday, June 20th, 2025");
  REQUIRE(d20);
  s.click(d20);
  EXPECT(day_button(s, "Friday, June 20th, 2025, selected") == d20);
  EXPECT(has_data(d20, "data-selected-single", "true"));
  EXPECT(has_data(cell_of(d20), "aria-selected", "true"));
  EXPECT(has_data(cell_of(d20), "data-selected", "true"));
  // The selected day is the tab stop now (over today).
  EXPECT_EQ(d20->tab_index, 0);
  // Another day moves the selection; the selected day again clears it.
  Element* d21 = day_button(s, "Saturday, June 21st, 2025");
  s.click(d21);
  EXPECT(has_data(d21, "data-selected-single", "true"));
  EXPECT(has_data(d20, "data-selected-single", "false"));
  EXPECT(!find_attr(cell_of(d20), "aria-selected"));
  s.click(d21);
  EXPECT(has_data(d21, "data-selected-single", "false"));
  EXPECT(!s.query_by_role(Role::Button, ", selected", testing::Match::Substring));
}

// A calendar whose parent owns the selection and the month.
struct OwnedState {
  Date date;
  Date month;
  u32 selects = 0, month_changes = 0;
};
static OwnedState g_owned;

Node* SingleOwned() {
  StateHandle<Date> date = use_state(g_owned.date);
  StateHandle<Date> month = use_state(Date{2025, 6, 1});
  return components::Calendar({.mode = components::CalendarMode::Single,
                                   .required = true,
                                   .single = {.value = date.get(), .on_value_change =
                                       [date](Date d) {
                                         g_owned.selects++;
                                         g_owned.date = d;
                                         date.set(d);
                                       }},
                                   .month = month.get(),
                                   .on_month_change =
                                       [month](Date m) {
                                         g_owned.month_changes++;
                                         g_owned.month = m;
                                         month.set(m);
                                       },
                                   .today = kToday});
}

TEST(ui_calendar_owned_selection_and_month) {
  g_owned = {};
  g_owned.date = {2025, 6, 3};
  Screen s;
  route(s);
  s.mount(SingleOwned);
  Element* d3 = day_button(s, "Tuesday, June 3rd, 2025, selected");
  REQUIRE(d3);
  // required: pressing the selected day keeps it.
  s.click(d3);
  EXPECT_EQ(g_owned.selects, 1);
  EXPECT_EQ(cal_iso(g_owned.date).str(), "2025-06-03");
  EXPECT(day_button(s, "Tuesday, June 3rd, 2025, selected"));
  s.click(s.get_by_role(Role::Button, "Go to the Next Month"));
  EXPECT_EQ(g_owned.month_changes, 1);
  EXPECT_EQ(cal_iso(g_owned.month).str(), "2025-07-01");
  EXPECT(s.get_by_role(Role::Grid, "July 2025"));
  s.click(day_button(s, "Thursday, July 24th, 2025"));
  EXPECT_EQ(cal_iso(g_owned.date).str(), "2025-07-24");
  EXPECT(day_button(s, "Thursday, July 24th, 2025, selected"));
}

Node* RangeTwoMonths() {
  return components::Calendar({.mode = components::CalendarMode::Range,
                                   .range = {.default_value = {{2025, 1, 12}, {2025, 2, 11}}},
                                   .default_month = {2025, 1, 12},
                                   .number_of_months = 2,
                                   .today = kToday});
}

TEST(ui_calendar_range_two_months) {
  Screen s;
  route(s);
  s.mount(RangeTwoMonths);
  REQUIRE(s.get_by_role(Role::Grid, "January 2025"));
  REQUIRE(s.get_by_role(Role::Grid, "February 2025"));
  EXPECT(has_data(s.get_by_role(Role::Grid, "January 2025"), "aria-multiselectable", "true"));
  Element* start = day_button(s, "Sunday, January 12th, 2025, selected");
  Element* middle = day_button(s, "Monday, January 20th, 2025, selected");
  Element* end = day_button(s, "Tuesday, February 11th, 2025, selected");
  REQUIRE(start && middle && end);
  EXPECT(has_data(start, "data-range-start", "true"));
  EXPECT(has_data(start, "data-range-middle", "false"));
  EXPECT(has_data(middle, "data-range-middle", "true"));
  EXPECT(has_data(end, "data-range-end", "true"));
  EXPECT(has_data(start, "data-selected-single", "false"));
  // Outside days show in both months (February 1st in January's last week).
  EXPECT_EQ(s.get_all_by_role(Role::Button, "Saturday, February 1st, 2025, selected").len, 2);
  // A press before the start moves the start; after it, the end.
  Element* feb = s.get_by_role(Role::Grid, "February 2025");
  s.click(day_button(s, "Friday, January 10th, 2025"));
  EXPECT(has_data(day_button(s, "Friday, January 10th, 2025, selected"), "data-range-start", "true"));
  s.click(s.within(feb).get_by_role(Role::Button, "Wednesday, February 5th, 2025, selected"));
  EXPECT(has_data(s.within(feb).get_by_role(Role::Button, "Wednesday, February 5th, 2025, selected"), "data-range-end", "true"));
  EXPECT(s.within(feb).get_by_role(Role::Button, "Thursday, February 6th, 2025"));
  // Pressing the start makes a one-day range at it; again clears the range.
  s.click(day_button(s, "Friday, January 10th, 2025, selected"));
  Element* one = day_button(s, "Friday, January 10th, 2025, selected");
  REQUIRE(one);
  EXPECT(has_data(one, "data-range-start", "true"));
  EXPECT(has_data(one, "data-range-end", "true"));
  EXPECT_EQ(s.query_all_by_role(Role::Button, ", selected", testing::Match::Substring).len, 1);
  s.click(one);
  EXPECT_EQ(s.query_all_by_role(Role::Button, ", selected", testing::Match::Substring).len, 0);
  // From nothing: a one-day range, then a press extends it.
  s.click(day_button(s, "Monday, February 17th, 2025"));
  s.click(day_button(s, "Friday, February 14th, 2025"));
  EXPECT(has_data(day_button(s, "Friday, February 14th, 2025, selected"), "data-range-start", "true"));
  EXPECT(has_data(day_button(s, "Monday, February 17th, 2025, selected"), "data-range-end", "true"));
  EXPECT_EQ(s.query_all_by_role(Role::Button, ", selected", testing::Match::Substring).len, 4);
}

TEST(ui_calendar_range_rules) {
  using components::calendar_add_to_range;
  auto iso = [](DateRange r) {
    String o;
    o.appendf("%s..%s", r.from.valid() ? cal_iso(r.from).c_str() : "", r.to.valid() ? cal_iso(r.to).c_str() : "");
    return o;
  };
  Date d1 = {2025, 3, 10}, d2 = {2025, 3, 14}, d3 = {2025, 3, 20};
  EXPECT_EQ(iso(calendar_add_to_range(d1, {}, 0, 0, false)).str(), "2025-03-10..2025-03-10");
  EXPECT_EQ(iso(calendar_add_to_range(d1, {}, 2, 0, false)).str(), "2025-03-10..");
  EXPECT_EQ(iso(calendar_add_to_range(d2, {d1, {}}, 0, 0, false)).str(), "2025-03-10..2025-03-14");
  EXPECT_EQ(iso(calendar_add_to_range(d1, {d2, {}}, 0, 0, false)).str(), "2025-03-10..2025-03-14");
  EXPECT_EQ(iso(calendar_add_to_range(d1, {d1, {}}, 1, 0, false)).str(), "..");
  EXPECT_EQ(iso(calendar_add_to_range(d1, {d1, {}}, 1, 0, true)).str(), "2025-03-10..");
  EXPECT_EQ(iso(calendar_add_to_range(d1, {d1, d1}, 0, 0, true)).str(), "2025-03-10..2025-03-10");
  EXPECT_EQ(iso(calendar_add_to_range(d3, {d1, d2}, 0, 0, false)).str(), "2025-03-10..2025-03-20");
  EXPECT_EQ(iso(calendar_add_to_range(d2, {d1, d3}, 0, 0, false)).str(), "2025-03-10..2025-03-14");
  // max nights: too long a range starts over; min nights: too short too.
  EXPECT_EQ(iso(calendar_add_to_range(d3, {d1, d2}, 0, 5, false)).str(), "2025-03-20..");
  EXPECT_EQ(iso(calendar_add_to_range(d2, {d1, {}}, 7, 0, false)).str(), "2025-03-14..");
  // Matchers.
  components::DayMatcher m{.before = {2025, 3, 5}};
  EXPECT(components::day_matches(m, {2025, 3, 4}) && !components::day_matches(m, {2025, 3, 5}));
  m = {.before = {2025, 3, 20}, .after = {2025, 3, 10}};
  EXPECT(components::day_matches(m, {2025, 3, 11}) && !components::day_matches(m, {2025, 3, 10}) &&
         !components::day_matches(m, {2025, 3, 20}));
  m = {.before = {2025, 3, 10}, .after = {2025, 3, 20}};
  EXPECT(components::day_matches(m, {2025, 3, 9}) && components::day_matches(m, {2025, 3, 21}) &&
         !components::day_matches(m, {2025, 3, 15}));
  m = {.days_of_week = 1 | 1 << 6};
  EXPECT(components::day_matches(m, {2025, 6, 14}) && components::day_matches(m, {2025, 6, 15}) &&
         !components::day_matches(m, {2025, 6, 16}));
  m = {.range = {{2025, 3, 20}, {2025, 3, 10}}};
  EXPECT(components::day_matches(m, {2025, 3, 15}) && components::day_matches(m, {2025, 3, 20}));
  m = {.fn = [](Date d) { return d.day == 13; }};
  EXPECT(components::day_matches(m, {2025, 6, 13}) && !components::day_matches(m, {2025, 6, 12}));
}

static components::DateChange g_multi;

Node* MultipleMax() {
  return components::Calendar({.mode = components::CalendarMode::Multiple,
                                   .multiple = {.value = Slice<const Date>{},
                                                .on_value_change = [](components::DateChange c) { g_multi = c; }},
                                   .max = 3,
                                   .today = kToday});
}

// A controlled parent can save and apply this value after the event and the next render.
TEST(ui_calendar_multiple_reports_presses) {
  g_multi = {};
  Screen s;
  route(s);
  s.mount(MultipleMax);
  s.click(day_button(s, "Monday, June 2nd, 2025"));
  Array<Date> dates;
  g_multi.apply(dates);
  REQUIRE_EQ(dates.len, 1u);
  EXPECT_EQ(cal_iso(dates[0]).str(), "2025-06-02");
  EXPECT(!s.query_by_role(Role::Button, "Monday, June 2nd, 2025, selected"));
}

Node* MultipleOwn() {
  static const Date kInitial[] = {{2025, 6, 2}, {2025, 6, 4}};
  return components::Calendar({.mode = components::CalendarMode::Multiple,
                                   .multiple = {.default_value = {kInitial, 2}},
                                   .min = 1,
                                   .max = 3,
                                   .today = kToday});
}

TEST(ui_calendar_multiple_toggles_within_min_and_max) {
  Screen s;
  route(s);
  s.mount(MultipleOwn);
  auto selected = [&] { return s.query_all_by_role(Role::Button, ", selected", testing::Match::Substring).len; };
  EXPECT_EQ(selected(), 2);
  s.click(day_button(s, "Friday, June 6th, 2025"));
  EXPECT_EQ(selected(), 3);
  // A fourth day over max starts over with it.
  s.click(day_button(s, "Monday, June 9th, 2025"));
  EXPECT_EQ(selected(), 1);
  EXPECT(day_button(s, "Monday, June 9th, 2025, selected"));
  // min 1: the last day stays.
  s.click(day_button(s, "Monday, June 9th, 2025, selected"));
  EXPECT_EQ(selected(), 1);
  s.click(day_button(s, "Tuesday, June 10th, 2025"));
  s.click(day_button(s, "Monday, June 9th, 2025, selected"));
  EXPECT_EQ(selected(), 1);
  EXPECT(day_button(s, "Tuesday, June 10th, 2025, selected"));
  Element* toggle = day_button(s, "Friday, June 6th, 2025");
  for (u32 i = 0; i < 8; ++i) s.click(toggle);
  u64 before = heap_alloc_count();
  for (u32 i = 0; i < 8; ++i) s.click(toggle);
  EXPECT_EQ(heap_alloc_count() - before, 0u);
}

TEST(ui_calendar_keyboard_moves_the_focus) {
  Screen s;
  route(s);
  s.mount(SingleOwn);
  Element* today = day_button(s, "Today, Thursday, June 12th, 2025");
  REQUIRE(today);
  s.focus(today);
  auto focused = [&]() -> String {
    Element* f = s.doc.focus;
    const Attr* a = f && f->parent ? find_attr(f->parent, "data-day") : nullptr;
    return String(a ? a->value : Str("none"));
  };
  EXPECT(has_data(cell_of(today), "data-focused", "true"));
  s.key(Key::Right);
  EXPECT_EQ(focused().str(), "2025-06-13");
  EXPECT_EQ(s.doc.focus->tab_index, 0);
  EXPECT_EQ(today->tab_index, -2);
  s.key(Key::Down);
  EXPECT_EQ(focused().str(), "2025-06-20");
  s.key(Key::Left);
  EXPECT_EQ(focused().str(), "2025-06-19");
  s.key(Key::Up);
  EXPECT_EQ(focused().str(), "2025-06-12");
  s.key(Key::Home);
  EXPECT_EQ(focused().str(), "2025-06-08");
  s.key(Key::End);
  EXPECT_EQ(focused().str(), "2025-06-14");
  // A month later: the grid follows.
  s.key(Key::PageDown);
  EXPECT_EQ(focused().str(), "2025-07-14");
  EXPECT(s.query_by_role(Role::Grid, "July 2025"));
  EXPECT(has_data(s.doc.focus->parent, "data-focused", "true"));
  EXPECT_EQ(s.doc.focus->tab_index, 0);  // the tab stop follows the focus (the day focused last)
  s.key(Key::PageUp, platform::ModShift);
  EXPECT_EQ(focused().str(), "2024-07-14");
  EXPECT(s.query_by_role(Role::Grid, "July 2024"));
  s.key(Key::Right, platform::ModShift);
  EXPECT_EQ(focused().str(), "2024-08-14");
  s.key(Key::Down, platform::ModShift);
  EXPECT_EQ(focused().str(), "2025-08-14");
  // Moving into another month's first days goes to that month.
  for (u32 i = 0; i < 3; i++) s.key(Key::Down);
  EXPECT_EQ(focused().str(), "2025-09-04");
  EXPECT(s.query_by_role(Role::Grid, "September 2025"));
  // Enter selects the focused day.
  s.key(Key::Enter);
  EXPECT(s.query_by_role(Role::Button, "Thursday, September 4th, 2025, selected"));
  EXPECT(s.doc.focus == s.query_by_role(Role::Button, "Thursday, September 4th, 2025, selected"));
  // Leaving the grid keeps the day the grid tabs back to.
  s.blur();
  EXPECT_EQ(focused().str(), "none");
  Element* sel = s.get_by_role(Role::Button, "Thursday, September 4th, 2025, selected");
  EXPECT_EQ(sel->tab_index, 0);
}

Node* Bounded() {
  static const Date kOff[] = {{2025, 6, 13}, {2025, 6, 16}};
  return components::Calendar({.mode = components::CalendarMode::Single,
                                   .start_month = {2025, 5, 1},
                                   .end_month = {2025, 6, 1},
                                   .show_outside_days = false,
                                   .fixed_weeks = false,
                                   .today = kToday,
                                   .disabled = {.dates = {kOff, 2}, .days_of_week = 1 << 0},
                                   .hidden = {.range = {{2025, 6, 24}, {2025, 6, 25}}}});
}

TEST(ui_calendar_disabled_hidden_and_bounds) {
  Screen s;
  route(s);
  s.mount(Bounded);
  Element* next = s.get_by_role(Role::Button, "Go to the Next Month");
  REQUIRE(next);
  EXPECT(testing::is_disabled(next));
  EXPECT(has_data(next, "aria-disabled", "true"));
  EXPECT_EQ(next->tab_index, -2);
  Element* prev = s.get_by_role(Role::Button, "Go to the Previous Month");
  REQUIRE(prev);
  EXPECT(!testing::is_disabled(prev));
  EXPECT(!find_attr(prev, "aria-disabled"));
  // Disabled days: disabled buttons, muted cells; pressing them does nothing.
  Element* d13 = day_button(s, "Friday, June 13th, 2025");
  REQUIRE(d13);
  EXPECT(d13->state & StateDisabled);
  EXPECT(has_data(cell_of(d13), "data-disabled", "true"));
  Element* sunday = day_button(s, "Sunday, June 15th, 2025");
  REQUIRE(sunday);
  EXPECT(sunday->state & StateDisabled);
  // Hidden days and outside days have no buttons.
  EXPECT(!s.query_by_role(Role::Button, "Tuesday, June 24th, 2025"));
  EXPECT(!s.query_by_role(Role::Button, "Saturday, May 31st, 2025"));
  Element* cell = s.get_by_role(Role::Grid, "June 2025");
  u32 hidden = 0;
  for (Element* c : s.within(cell).get_all_by_role(Role::GridCell)) hidden += has_data(c, "data-hidden", "true");
  EXPECT_EQ(hidden, 2 + 5);  // the 24th and 25th, and July 1st to 5th
  // The keyboard skips disabled and hidden days and stays within the bounds.
  s.focus(day_button(s, "Today, Thursday, June 12th, 2025"));
  s.key(Key::Home);  // Sunday is disabled: focus the first enabled day in that week.
  EXPECT(s.doc.focus == day_button(s, "Monday, June 9th, 2025"));
  s.focus(day_button(s, "Today, Thursday, June 12th, 2025"));
  s.key(Key::Right);
  EXPECT(s.doc.focus == day_button(s, "Saturday, June 14th, 2025"));
  s.key(Key::Right);  // the 15th is a Sunday, the 16th listed
  EXPECT(s.doc.focus == day_button(s, "Tuesday, June 17th, 2025"));
  s.key(Key::Down);  // the 24th is hidden
  s.key(Key::PageDown);  // past the end: the last day
  EXPECT(s.doc.focus == day_button(s, "Monday, June 30th, 2025"));
  s.key(Key::PageUp, platform::ModShift);  // a year back: clamped to the first day
  EXPECT(s.query_by_role(Role::Grid, "May 2025"));
  EXPECT(s.doc.focus == day_button(s, "Thursday, May 1st, 2025"));
  EXPECT(has_data(s.get_by_role(Role::Button, "Go to the Previous Month"), "aria-disabled", "true"));
}

Node* WeekNumbers() {
  return components::Calendar({.mode = components::CalendarMode::Single,
                                   .default_month = {2025, 2, 1},
                                   .fixed_weeks = true,
                                   .show_week_number = true,
                                   .today = kToday});
}

TEST(ui_calendar_week_numbers_and_fixed_weeks) {
  Screen s;
  route(s);
  s.mount(WeekNumbers);
  Element* grid = s.get_by_role(Role::Grid, "February 2025");
  REQUIRE(grid);
  // February 2025: Saturday the 1st to Friday the 28th, five weeks, six fixed.
  Array<Element*> headers = s.within(grid).get_all_by_role(Role::RowHeader);
  EXPECT_EQ(headers.len, 6);
  EXPECT(has_data(headers[0], "aria-label", "Week 5"));
  EXPECT_EQ(testing::text_content(headers[0]).str(), "05");
  EXPECT(has_data(headers[5], "aria-label", "Week 10"));
  EXPECT(has_data(grid->parent->parent->parent, "data-week-numbers", "true"));
  EXPECT(s.within(grid).get_by_role(Role::Button, "Saturday, March 8th, 2025"));  // six weeks: to March 8th
}

Node* Dropdowns() {
  return components::Calendar({.mode = components::CalendarMode::Single,
                                   .caption_layout = components::CaptionLayout::Dropdown,
                                   .today = kToday,
                                   .classes = "rounded-lg border"});
}

TEST(ui_calendar_dropdown_caption) {
  Screen s;
  route(s);
  s.mount(Dropdowns);
  Element* months = s.get_by_role(Role::Combobox, "Choose the Month");
  Element* years = s.get_by_role(Role::Combobox, "Choose the Year");
  REQUIRE(months && years);
  EXPECT_EQ(testing::text_content(months).str(), "Jun");
  EXPECT_EQ(testing::text_content(years).str(), "2025");
  EXPECT(has_data(months, "aria-expanded", "false"));
  // The visible label next to the transparent select, and the live caption.
  EXPECT_EQ(testing::text_content(months->next).str(), "Jun");
  EXPECT(has_data(months->next, "aria-hidden", "true"));
  EXPECT(s.get_by_role(Role::Status));
  EXPECT_EQ(testing::text_content(s.get_by_role(Role::Status)).str(), "June 2025");
  // Closed, arrows change the value like a native select.
  s.focus(months);
  EXPECT(months->parent->state & StateFocusWithin);  // the dropdown root's has-focus ring
  s.key(Key::Down);
  EXPECT(s.get_by_role(Role::Grid, "July 2025"));
  EXPECT_EQ(testing::text_content(months).str(), "Jul");
  s.key(Key::Home);
  EXPECT(s.get_by_role(Role::Grid, "January 2025"));
  s.key(Key::Up);  // at the first option already
  EXPECT(s.get_by_role(Role::Grid, "January 2025"));
  // Typing picks an option by its name.
  Event text;
  text.type = EventType::Text;
  text.target = months;
  text.text = "d";
  s.dispatch(text);
  s.act();
  EXPECT(s.get_by_role(Role::Grid, "December 2025"));
  // The year list: the last 100 years, the shown year focused.
  s.click(years);
  Element* list = s.get_by_role(Role::ListBox, "Choose the Year");
  REQUIRE(list);
  EXPECT(has_data(years, "aria-expanded", "true"));
  EXPECT_EQ(s.within(list).get_all_by_role(Role::Option).len, 101);
  Element* y2025 = s.within(list).get_by_role(Role::Option, "2025");
  REQUIRE(y2025);
  EXPECT(has_data(y2025, "aria-selected", "true"));
  EXPECT(s.doc.focus == y2025);
  EXPECT(s.within(list).get_by_role(Role::Option, "1925"));
  // Keys move between options; Enter picks.
  s.key(Key::Up);
  s.key(Key::Up);
  EXPECT(s.doc.focus == s.within(list).get_by_role(Role::Option, "2023"));
  s.key(Key::Enter);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT(s.get_by_role(Role::Grid, "December 2023"));
  EXPECT(s.doc.focus == years);
  // A press on an option picks it.
  s.click(years);
  list = s.get_by_role(Role::ListBox, "Choose the Year");
  REQUIRE(list);
  Element* y2020 = s.within(list).get_by_role(Role::Option, "2020");
  s.click(y2020);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT(s.get_by_role(Role::Grid, "December 2020"));
  // Escape closes without a change; so does a second press on the select.
  s.click(months);
  REQUIRE(s.query_by_role(Role::ListBox, "Choose the Month"));
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "Dec"));
  s.key(Key::Up);
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT(s.get_by_role(Role::Grid, "December 2020"));
  s.click(months);
  EXPECT(s.query_by_role(Role::ListBox, "Choose the Month"));
  s.click(months);
  EXPECT(!s.query_by_role(Role::ListBox));
  // The navigation stops at this year's end.
  s.click(s.get_by_role(Role::Button, "Go to the Next Month"));
  EXPECT(s.get_by_role(Role::Grid, "January 2021"));
}

// The calendar's lists move the focus with ArrowUp (menu_key, which gets no root ref) and PageUp
// (their own step). A FocusIn listener closes the whole screen, its document with it: neither may
// read the released document, list or option afterwards.
static Screen* g_closing = nullptr;
TEST(ui_calendar_dropdown_focus_handler_closes_document) {
  const Key keys[] = {Key::Up, Key::PageUp};
  for (Key k : keys) {
    g_closing = heap_new<Screen>();
    route(*g_closing);
    g_closing->mount(Dropdowns);
    g_closing->click(g_closing->get_by_role(Role::Combobox, "Choose the Year"));
    Element* list = g_closing->get_by_role(Role::ListBox, "Choose the Year");
    REQUIRE(list);
    Element* from = g_closing->within(list).get_by_role(Role::Option, "2025");
    REQUIRE(from && g_closing->doc.focus == from);
    add_document_listener(&g_closing->doc, EventType::FocusIn, [](Event&) {
      heap_delete(g_closing);
      g_closing = nullptr;
    });
    Document* doc = &g_closing->doc;
    Event e;
    e.type = EventType::KeyDown;
    e.target = from;
    e.key = k;
    dispatch(doc, e);  // the event alone: a key through the Screen reads it after
    EXPECT(!g_closing);
    if (g_closing) heap_delete(g_closing);
    g_closing = nullptr;
  }
}

// Booked days: disabled, and a modifier whose classes strike them through (the component's
// calendar-booked-dates example); prices under the days (calendar-custom-days).
static const Date kBooked[] = {{2025, 2, 12}, {2025, 2, 13}, {2025, 2, 14}};
const components::CalendarModifier kBookedModifier[] = {
    {.name = "booked", .match = {.dates = {kBooked, 3}}, .classes = "[&>button]:line-through opacity-100"}};

Node* Booked() {
  return components::Calendar({.mode = components::CalendarMode::Single,
                               .default_month = {2025, 2, 1},
                               .today = kToday,
                               .disabled = {.dates = {kBooked, 3}},
                               .modifiers = {kBookedModifier, 1},
                               .day_content = [](Date d, const components::DayModifiers& m) -> Node* {
                                 if (m.outside) return nullptr;
                                 u32 wd = weekday(d);
                                 return el(Tag::Span, "", wd == 0 || wd == 6 ? Str("$120") : Str("$100"));
                               }});
}

TEST(ui_calendar_modifiers_and_day_content) {
  Screen s;
  route(s);
  s.mount(Booked);
  Element* b12 = day_button(s, "Wednesday, February 12th, 2025");
  REQUIRE(b12);
  EXPECT(b12->state & StateDisabled);
  const Element* td = cell_of(b12);
  EXPECT(find(td->classes, Str("[&>button]:line-through opacity-100")) >= 0);
  // The modifier's opacity-100 comes after the disabled opacity-50: it wins.
  EXPECT_NEAR(td->style->opacity, 1, 0.001);
  EXPECT(b12->style->text.decoration_lines & DecorationLineThrough);
  Element* b11 = day_button(s, "Tuesday, February 11th, 2025");
  REQUIRE(b11);
  EXPECT_EQ(testing::text_content(b11).str(), "11$100");
  EXPECT_EQ(testing::text_content(day_button(s, "Saturday, February 15th, 2025")).str(), "15$120");
  EXPECT_EQ(testing::text_content(day_button(s, "Saturday, March 1st, 2025")).str(), "1");  // outside: no price
  // [&>span]:text-xs on the price.
  Element* price = b11->last;
  REQUIRE(price && price->tag == Tag::Span);
  EXPECT_NEAR(price->style->text.size, 12, 0.01);
}

Node* ReadOnly() {
  return components::Calendar({.single = {.default_value = {2025, 6, 3}}, .today = kToday});
}

TEST(ui_calendar_without_mode_has_no_buttons) {
  Screen s;
  route(s);
  s.mount(ReadOnly);
  Element* grid = s.get_by_role(Role::Grid, "June 2025");
  REQUIRE(grid);
  EXPECT_EQ(s.within(grid).query_all_by_role(Role::Button).len, 0);
  Element* today = s.get_by_role(Role::GridCell, "Today, Thursday, June 12th, 2025");
  REQUIRE(today);
  EXPECT_EQ(testing::text_content(today).str(), "12");
  EXPECT(s.get_by_role(Role::GridCell, "Tuesday, June 3rd, 2025"));
}

static DateRange g_range;
Node* RangeOwned() {
  StateHandle<DateRange> r = use_state(DateRange{});
  return components::Calendar({.mode = components::CalendarMode::Range,
                                   .range = {.value = r.get(), .on_value_change =
                                       [r](DateRange v) {
                                         g_range = v;
                                         r.set(v);
                                       }},
                                   .exclude_disabled = true,
                                   .number_of_months = 2,
                                   .paged_navigation = true,
                                   .today = kToday,
                                   .disabled = {.dates = {kBooked, 3}}});
}

TEST(ui_calendar_range_owned_paged_and_exclude_disabled) {
  g_range = {};
  Screen s;
  route(s);
  s.mount(RangeOwned);
  EXPECT(s.get_by_role(Role::Grid, "June 2025") && s.get_by_role(Role::Grid, "July 2025"));
  s.click(s.get_by_role(Role::Button, "Go to the Previous Month"));
  s.click(s.get_by_role(Role::Button, "Go to the Previous Month"));
  EXPECT(s.get_by_role(Role::Grid, "February 2025") && s.get_by_role(Role::Grid, "March 2025"));
  s.click(day_button(s, "Monday, February 10th, 2025"));
  EXPECT_EQ(cal_iso(g_range.from).str(), "2025-02-10");
  EXPECT_EQ(cal_iso(g_range.to).str(), "2025-02-10");
  // Over the booked days: starts over at the pressed day.
  s.click(day_button(s, "Monday, February 17th, 2025"));
  EXPECT_EQ(cal_iso(g_range.from).str(), "2025-02-17");
  EXPECT(!g_range.to.valid());
  Element* mar = s.get_by_role(Role::Grid, "March 2025");
  s.click(s.within(mar).get_by_role(Role::Button, "Wednesday, March 5th, 2025"));
  EXPECT_EQ(cal_iso(g_range.to).str(), "2025-03-05");
  EXPECT(has_data(s.within(mar).get_by_role(Role::Button, "Wednesday, March 5th, 2025, selected"), "data-range-end", "true"));
}

Node* Rtl() {
  return components::Calendar({.mode = components::CalendarMode::Single, .today = kToday, .dir = "rtl"});
}

TEST(ui_calendar_rtl_arrows) {
  Screen s;
  route(s);
  s.mount(Rtl);
  Element* root = s.get_by_role(Role::Grid, "June 2025")->parent->parent->parent;
  EXPECT(has_data(root, "dir", "rtl"));
  s.focus(day_button(s, "Today, Thursday, June 12th, 2025"));
  s.key(Key::Left);  // the next day in RTL
  EXPECT(s.doc.focus == day_button(s, "Friday, June 13th, 2025"));
  EXPECT(s.box(s.doc.focus).x0 < s.box(day_button(s, "Today, Thursday, June 12th, 2025")).x0);
  s.key(Key::Right);
  s.key(Key::Right);
  EXPECT(s.doc.focus == day_button(s, "Wednesday, June 11th, 2025"));
  // the component's RTL selectors turn the chevrons.
  Element* next = s.get_by_role(Role::Button, "Go to the Next Month");
  EXPECT_NEAR(next->first->style->transform.rotate, 180, 0.01);
  EXPECT(s.box(next).x0 < s.box(s.get_by_role(Role::Button, "Go to the Previous Month")).x0);
}

TEST(ui_calendar_changing_bounds_and_paging_clamp_entire_view) {
  static StateHandle<Date> end;
  static Date reported;
  Screen s;
  s.mount([]() -> Node* {
    end = use_state(Date{2025,12,1});
    return components::Calendar({.default_month = {2025,10,1},
        .on_month_change = [](Date m) { reported = m; }, .number_of_months = 2,
        .end_month = end.get(), .paged_navigation = true});
  });
  s.click(s.get_by_role(Role::Button, "Go to the Next Month"));
  EXPECT((reported == Date{2025,11,1}));
  EXPECT(s.query_by_role(Role::Grid, "November 2025") && s.query_by_role(Role::Grid, "December 2025"));
  end.set({2025,6,1}); s.act();
  EXPECT(s.query_by_role(Role::Grid, "May 2025") && s.query_by_role(Role::Grid, "June 2025"));
  end.set({2025,12,1}); s.act();
  EXPECT(s.query_by_role(Role::Grid, "May 2025"));
}

TEST(ui_calendar_skips_static_days_and_recovers_hidden_focus) {
  static Date hidden[1];
  static StateHandle<u32> version, other;
  static u32 days;
  hidden[0] = {};
  Screen s;
  s.mount([]() {
    version = use_state(0u); other = use_state(0u);
    return div("", txt("", fmt("%u", other.get())),
      components::Calendar({.mode = components::CalendarMode::Single,
        .number_of_months = 12, .fixed_weeks = true, .today = kToday, .hidden = {.dates = {hidden,1}},
        .day_content = [](Date, const components::DayModifiers&) -> Node* { ++days; return nullptr; },
        .revision = version.get()}));
  });
  days = 0;
  for (u32 i=1;i<=16;i++) { other.set(i); s.act(); }
  EXPECT_EQ(days, 0u);
  if (test::verbose()) printf("  static calendar: %u day renders in 16 unrelated parent updates (504 cells)\n", days);
  s.focus(day_button(s, "Today, Thursday, June 12th, 2025"));
  hidden[0] = kToday; version.set(1); s.act();
  REQUIRE(s.doc.focus && find_attr(s.doc.focus, "data-day"));
  EXPECT(s.doc.focus->tab_index == 0);
  Element* old = s.doc.focus;
  s.key(Key::Right);
  EXPECT(s.doc.focus && s.doc.focus != old);
}

TEST(ui_calendar_listener_ownership_and_diagnostics) {
  using namespace components;
  static DateRange observed;
  CalendarControl<DateRange> bad{.value = DateRange{{2025,6,1},{}}, .default_value = {{2025,6,2},{}}};
  EXPECT_EQ(cstr(bad.diagnostic()), "Calendar: controlled selection ignores default_value; use value instead");
  static_assert(!AcceptsCalendarChange<decltype([](Slice<const Date>){}),DateChange>,
                "Calendar multiple listeners take an owning DateChange, not a temporary Slice");
  Screen s;
  s.mount([]() -> Node* { return Calendar({.mode = CalendarMode::Range,
    .range = {.on_value_change = [](DateRange v){ observed=v; }}, .today=kToday}); });
  s.click(day_button(s,"Monday, June 2nd, 2025"));
  s.click(day_button(s,"Wednesday, June 4th, 2025"));
  EXPECT((observed == DateRange{{2025,6,2},{2025,6,4}}));
  EXPECT(day_button(s,"Tuesday, June 3rd, 2025, selected"));
}

TEST(ui_calendar_long_range_and_multiple_minimum) {
  using namespace components;
  DateRange century{{1900,1,1},{2002,1,1}};
  const Date late[] = {{2001,1,1}};
  EXPECT(components::detail::calendar_range_has_disabled({.dates = {late,1}}, century));
  EXPECT(components::detail::calendar_range_has_disabled({.fn = [](Date d){ return d.year == 2001; }}, century));
  EXPECT(!components::detail::calendar_range_has_disabled({.after = {2002,1,1}}, century));
  Screen s;
  s.mount([]() -> Node*{return Calendar({.mode=CalendarMode::Multiple,.min=2,.max=2,.today=kToday});});
  s.click(day_button(s,"Monday, June 2nd, 2025"));
  s.click(day_button(s,"Monday, June 2nd, 2025, selected"));
  EXPECT(day_button(s,"Monday, June 2nd, 2025, selected"));
  s.click(day_button(s,"Tuesday, June 3rd, 2025"));
  s.click(day_button(s,"Wednesday, June 4th, 2025"));
  s.click(day_button(s,"Wednesday, June 4th, 2025, selected"));
  EXPECT(day_button(s,"Wednesday, June 4th, 2025, selected"));
}

static Node* FixedMonthCal(const Date& month) {
  return components::Calendar({.mode = components::CalendarMode::Single,
                                   .default_month = month,
                                   .today = kToday});
}

TEST(ui_calendar_fixed_weeks_default_keeps_constant_height) {
  auto measure = [](Date month, f32& out_h) {
    Screen s;
    route(s);
    s.mount(FixedMonthCal, month);
    Element* grid = s.get_by_role(Role::Grid);
    REQUIRE(grid);
    EXPECT_EQ(s.within(grid).get_all_by_role(Role::Row).len, 6u);
    out_h = s.box(grid).h();
  };
  f32 h_feb26 = 0, h_jun25 = 0, h_mar24 = 0;
  measure({2026, 2, 1}, h_feb26);  // 4-week month
  measure({2025, 6, 1}, h_jun25);  // 5-week month
  measure({2024, 3, 1}, h_mar24);  // 6-week month
  EXPECT_NEAR(h_feb26, h_jun25, 0.5f);
  EXPECT_NEAR(h_jun25, h_mar24, 0.5f);
}

struct SelectionProbe {
  Document* doc;
  Element* next = nullptr;
  const void* outer = nullptr;
  u32 calls = 0;
  bool independent = false;
};

struct ProbedCalendarListener {
  SelectionProbe* probe;
  void operator()(auto) const {
    if (++probe->calls == 1) {
      probe->outer = this;
      click(probe->doc, probe->next);
      probe->outer = nullptr;
    } else {
      // Both invocations and the component are live. Neither callback alters its storage.
      probe->independent = this != probe->outer;
    }
  }
};

TEST(ui_calendar_selection_listeners_own_their_active_invocation) {
  using namespace components;
  const CalendarMode modes[] = {CalendarMode::Single, CalendarMode::Multiple, CalendarMode::Range};
  for (CalendarMode mode : modes) {
    SelectionProbe probe{};
    Screen s;
    probe.doc = &s.doc;
    ProbedCalendarListener listener{&probe};
    CalendarProps props{.mode = mode, .today = kToday};
    if (mode == CalendarMode::Single) props.single.on_value_change = listener;
    if (mode == CalendarMode::Multiple) props.multiple.on_value_change = listener;
    if (mode == CalendarMode::Range) props.range.on_value_change = listener;
    s.mount(Calendar, props);
    Element* first = day_button(s, "Today, Thursday, June 12th, 2025");
    probe.next = day_button(s, "Friday, June 13th, 2025");
    REQUIRE(first && probe.next);
    click(&s.doc, first);
    EXPECT_EQ(probe.calls, 2u);
    EXPECT(probe.independent);
  }
}

// What changing months costs: the grid's elements are reused (cells keep their positions), and after
// a warm-up a navigation allocates nothing.
TEST(ui_calendar_navigation_cost) {
  Screen s;
  route(s);
  s.mount(SingleOwn);
  Element* next = s.get_by_role(Role::Button, "Go to the Next Month");
  Element* prev = s.get_by_role(Role::Button, "Go to the Previous Month");
  for (u32 i = 0; i < 24; i++) s.click(i % 2 ? prev : next);  // warm up: pools, class strings, text
  u32 created = 0, rendered = 0;
  u64 a0 = heap_alloc_count();
  u64 t0 = time_ns();
  constexpr u32 kRounds = 40;
  for (u32 i = 0; i < kRounds; i++) {
    s.click(i % 2 ? prev : next);
    created += s.ui.stats().created;
    rendered += s.ui.stats().rendered;
  }
  f64 ms = ms_since(t0) / kRounds;
  u64 allocs = heap_alloc_count() - a0;
  u64 frame = s.doc.frame;
  s.advance(1000);
  EXPECT_EQ(s.doc.frame, frame);
  EXPECT(s.get_by_role(Role::Grid, "June 2025") || s.get_by_role(Role::Grid, "July 2025"));
  EXPECT(created <= kRounds * 8);  // a sixth week comes and goes at most
  EXPECT_EQ(allocs, 0);
  if (test::verbose())
    printf("  calendar: %.3f ms per month change (click, render, style, layout, paint), %u renders, %u elements created, "
           "%llu heap allocations in %u changes\n",
           ms, rendered, created, (unsigned long long)allocs, kRounds);
}

TEST(ui_calendar_extreme_year_grid_and_week_numbers) {
  using namespace components;
  // Upper boundary: December INT32_MAX has invalid trailing cells after the 31st.
  {
    Screen s;
    route(s);
    s.mount(+[]() -> Node* {
      return Calendar({.mode = CalendarMode::Single,
                           .default_month = {INT32_MAX, 12, 1},
                           .show_outside_days = true,
                           .fixed_weeks = true,
                           .show_week_number = true,
                           .today = {INT32_MAX, 12, 15}});
    });
    Element* grid = s.get_by_role(Role::Grid);
    REQUIRE(grid);
    Array<Element*> cells = s.within(grid).get_all_by_role(Role::GridCell);
    EXPECT_EQ(cells.len, 42u);
    u32 hidden = 0, visible_days = 0;
    for (Element* c : cells) {
      if (has_data(c, "data-hidden", "true")) {
        hidden++;
        EXPECT(!find_attr(c, "data-day"));
      } else {
        visible_days++;
        EXPECT(find_attr(c, "data-day") != nullptr);
      }
    }
    EXPECT(hidden > 0);
    EXPECT(visible_days >= 31u);
    Array<Element*> buttons = s.within(grid).get_all_by_role(Role::Button);
    REQUIRE(buttons.len >= 31u);
    s.focus(buttons[buttons.len - 1]);
    s.key(Key::Right);
    s.key(Key::Down);
    s.key(Key::End);
    s.key(Key::PageDown);
    EXPECT(s.doc.focus != nullptr);
  }
  // Lower boundary: January INT32_MIN has invalid leading cells before the 1st.
  {
    Screen s;
    route(s);
    s.mount(+[]() -> Node* {
      return Calendar({.mode = CalendarMode::Single,
                           .default_month = {INT32_MIN, 1, 1},
                           .show_outside_days = true,
                           .fixed_weeks = true,
                           .show_week_number = true,
                           .today = {INT32_MIN, 1, 15}});
    });
    Element* grid = s.get_by_role(Role::Grid);
    REQUIRE(grid);
    Array<Element*> cells = s.within(grid).get_all_by_role(Role::GridCell);
    EXPECT_EQ(cells.len, 42u);
    u32 hidden = 0;
    for (Element* c : cells)
      if (has_data(c, "data-hidden", "true")) {
        hidden++;
        EXPECT(!find_attr(c, "data-day"));
      }
    EXPECT(hidden > 0);
    Array<Element*> buttons = s.within(grid).get_all_by_role(Role::Button);
    REQUIRE(buttons.len >= 31u);
    s.focus(buttons[0]);
    s.key(Key::Left);
    s.key(Key::Up);
    s.key(Key::Home);
    s.key(Key::PageUp);
    EXPECT(s.doc.focus != nullptr);
  }
}

TEST(ui_calendar_extreme_year_dropdown_and_date_arithmetic) {
  using namespace components;
  EXPECT(!add_months({INT32_MAX, 12, 1}, 1).valid());
  EXPECT(!add_months({INT32_MIN, 1, 1}, -1).valid());
  EXPECT(!add_years({INT32_MAX, 6, 15}, 1).valid());
  EXPECT(!add_years({INT32_MIN, 6, 15}, -1).valid());
  EXPECT(!add_weeks({INT32_MAX, 12, 31}, 1).valid());
  EXPECT(!add_weeks({INT32_MIN, 1, 1}, -1).valid());
  EXPECT(!add_days(Date{}, 1).valid());
  u32 w_hi = iso_week({INT32_MAX, 12, 31}), w_lo = iso_week({INT32_MIN, 1, 1});
  EXPECT(w_hi >= 1 && w_hi <= 53);
  EXPECT(w_lo >= 1 && w_lo <= 53);
  u32 lw_hi = week_of_year({INT32_MAX, 12, 31}, 0, 1), lw_lo = week_of_year({INT32_MIN, 1, 1}, 0, 1);
  EXPECT(lw_hi >= 1 && lw_hi <= 53);
  EXPECT(lw_lo >= 1 && lw_lo <= 53);

  // Full positive range (0 .. INT32_MAX) overflows i32 in y1 - y0 + 1 if done in i32.
  {
    Screen s;
    route(s);
    s.mount(+[]() -> Node* {
      return Calendar({.mode = CalendarMode::Single,
                           .default_month = {2025, 6, 1},
                           .start_month = {0, 1, 1},
                           .end_month = {INT32_MAX, 12, 31},
                           .caption_layout = CaptionLayout::Dropdown,
                           .today = kToday});
    });
    Element* years = s.get_by_role(Role::Combobox, "Choose the Year");
    REQUIRE(years);
    EXPECT_EQ(testing::text_content(years).str(), "2025");
    s.click(years);
    Element* list = s.get_by_role(Role::ListBox, "Choose the Year");
    REQUIRE(list);
    Array<Element*> opts = s.within(list).get_all_by_role(Role::Option);
    EXPECT(opts.len > 0 && opts.len <= 1001u);
    Element* y2024 = s.within(list).get_by_role(Role::Option, "2024");
    REQUIRE(y2024);
    s.click(y2024);
    EXPECT(s.get_by_role(Role::Grid, "June 2024"));
  }

  // Full signed range (INT32_MIN .. INT32_MAX) wraps to 0 in i32 arithmetic.
  {
    Screen s;
    route(s);
    s.mount(+[]() -> Node* {
      return Calendar({.mode = CalendarMode::Single,
                           .default_month = {2025, 6, 1},
                           .start_month = {INT32_MIN, 1, 1},
                           .end_month = {INT32_MAX, 12, 31},
                           .caption_layout = CaptionLayout::Dropdown,
                           .today = kToday});
    });
    Element* years = s.get_by_role(Role::Combobox, "Choose the Year");
    REQUIRE(years);
    s.click(years);
    Element* list = s.get_by_role(Role::ListBox, "Choose the Year");
    REQUIRE(list);
    Array<Element*> opts = s.within(list).get_all_by_role(Role::Option);
    EXPECT(opts.len > 0 && opts.len <= 1001u);
    EXPECT(s.within(list).query_by_role(Role::Option, "2025") != nullptr);
  }

  // today at INT32_MIN without explicit start_month: add_years(today, -100) must clamp, not wrap.
  {
    Screen s;
    route(s);
    s.mount(+[]() -> Node* {
      return Calendar({.mode = CalendarMode::Single, .caption_layout = CaptionLayout::Dropdown, .today = {INT32_MIN, 1, 1}});
    });
    Element* years = s.get_by_role(Role::Combobox, "Choose the Year");
    REQUIRE(years);
    EXPECT_EQ(testing::text_content(years).str(), "-2147483648");
  }

  // Multi-month grid at INT32_MAX-12 must not wrap into INT32_MIN-01.
  {
    Screen s;
    route(s);
    s.mount(+[]() -> Node* {
      return Calendar({.mode = CalendarMode::Single,
                           .default_month = {INT32_MAX, 12, 1},
                           .number_of_months = 2,
                           .today = {INT32_MAX, 12, 15}});
    });
    Array<Element*> grids = s.query_all_by_role(Role::Grid);
    EXPECT_EQ(grids.len, 1u);
    s.click(s.get_by_role(Role::Button, "Go to the Next Month"));
    EXPECT_EQ(s.query_all_by_role(Role::Grid).len, 1u);
  }
}

TEST(ui_calendar_multiple_over_max_resets_selection) {
  using namespace components;
  static DateChange observed;
  observed = {};
  Screen s;
  route(s);
  s.mount(+[]() -> Node* {
    static const Date kInitial[] = {{2025, 6, 1}, {2025, 6, 2}, {2025, 6, 3}};
    return Calendar({.mode = CalendarMode::Multiple,
                     .multiple = {.default_value = {kInitial, 3}, .on_value_change = [](DateChange c) { observed = c; }},
                     .max = 2,
                     .today = kToday});
  });
  EXPECT_EQ(s.query_all_by_role(Role::Button, ", selected", testing::Match::Substring).len, 3u);
  s.click(day_button(s, "Wednesday, June 4th, 2025"));
  EXPECT_EQ(observed.kind, DateChange::Reset);
  EXPECT((observed.date == Date{2025, 6, 4}));
  EXPECT_EQ(s.query_all_by_role(Role::Button, ", selected", testing::Match::Substring).len, 1u);
  EXPECT(day_button(s, "Wednesday, June 4th, 2025, selected") != nullptr);
}

TEST(ui_calendar_range_half_open_and_inverted_bounds) {
  using namespace components;
  auto iso = [](DateRange r) {
    String o;
    o.appendf("%s..%s", r.from.valid() ? cal_iso(r.from).c_str() : "", r.to.valid() ? cal_iso(r.to).c_str() : "");
    return o;
  };
  Date d10 = {2025, 6, 10}, d12 = {2025, 6, 12}, d15 = {2025, 6, 15}, d20 = {2025, 6, 20}, d25 = {2025, 6, 25};
  // Half-open {invalid, to}: clicking before or after completes the range; clicking to respects required.
  EXPECT_EQ(iso(calendar_add_to_range(d15, {{}, d20}, 0, 0, true)).str(), "2025-06-15..2025-06-20");
  EXPECT_EQ(iso(calendar_add_to_range(d25, {{}, d20}, 0, 0, false)).str(), "2025-06-20..2025-06-25");
  EXPECT_EQ(iso(calendar_add_to_range(d20, {{}, d20}, 1, 0, false)).str(), "..");
  EXPECT_EQ(iso(calendar_add_to_range(d20, {{}, d20}, 1, 0, true)).str(), "2025-06-20..");
  // Inverted {from > to}: normalized before applying min/max nights so max_nights cannot be bypassed.
  EXPECT_EQ(iso(calendar_add_to_range(d15, {d20, d10}, 0, 3, false)).str(), "2025-06-15..");
  EXPECT_EQ(iso(calendar_add_to_range(d12, {d20, d10}, 0, 3, false)).str(), "2025-06-10..2025-06-12");

  // Live calendar with a half-open initial range and required = true.
  Screen s;
  route(s);
  s.mount(+[]() -> Node* {
    return Calendar({.mode = CalendarMode::Range,
                         .required = true,
                         .range = {.default_value = {{}, {2025, 6, 20}}},
                         .today = kToday});
  });
  s.click(day_button(s, "Sunday, June 15th, 2025"));
  EXPECT_EQ(s.query_all_by_role(Role::Button, ", selected", testing::Match::Substring).len, 6u);
  EXPECT(has_data(day_button(s, "Sunday, June 15th, 2025, selected"), "data-range-start", "true"));
  EXPECT(has_data(day_button(s, "Friday, June 20th, 2025, selected"), "data-range-end", "true"));
}

}  // namespace iw::ui::test_calendar
