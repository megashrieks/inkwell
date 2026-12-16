# `ui/components/calendar.h`

A calendar shows the days of a month in a grid, one row per week, and lets a
person pick days with a click: the day of a meeting, a few days to work from
home, or the nights of a hotel stay. `Calendar` builds one.
`Calendar({.mode = CalendarMode::Single})` shows this
month: its name at the top, between a button that goes to the month before
and one that goes to the month after, a row of short weekday names, Su to
Sa, and the days under them, with today on a soft fill. A click on a day
selects it, and a click on another day moves the selection there.

Call `Calendar` directly with its props: each call keeps its own
component state in the tree, remembering the month it shows, the day with
the keyboard focus, and the days that are selected unless you keep those
yourself.

A date is a `Date`, from `base/date.h`, which this header includes for you:
`Date{2026, 6, 12}` is the 12th of June 2026, the year first, and `Date{}`
is no date at all. Two dates make a `DateRange`, from one day to another:
`DateRange{{2026, 6, 12}, {2026, 6, 15}}` runs from the 12th of June to the
15th. The examples on this page fix today to the 8th of June 2026, a Monday,
so that their pictures do not change from day to day.

```cpp
struct DayMatcher {
  bool all = false;
  Slice<const Date> dates;
  DateRange range;
  Date before;
  Date after;
  u8 days_of_week = 0;
  Fn<bool(Date)> fn;
  bool operator==(const DayMatcher& b) const;
};
```

A set of days, for the props that need one, like `disabled`, the days that
cannot be picked: the weekends, the 25th of December, or every day before
today. A matcher has several parts, and a day is in the set when any part
takes it. A part you leave out takes no day, so `DayMatcher{}` is an empty
set.

| Field | The days it takes | Default |
|---|---|---|
| `all` | Every day, when it is `true` | `false` |
| `dates` | The days in a list: `{kHolidays, 2}` takes the 2 dates in the array `kHolidays` | none |
| `range` | The days of a `DateRange`, both ends included: `{{2026, 6, 15}, {2026, 6, 19}}` takes 5 days. With only `from` set, that one day | none |
| `before` | The days before this one, not the day itself: `Date{2026, 6, 8}` takes every day up to the 7th of June | none |
| `after` | The days after this one, not the day itself | none |
| `days_of_week` | The weekdays whose bits are set: bit 0 is Sunday, bit 1 Monday, and so on to bit 6, Saturday. 65 takes Sundays and Saturdays, as the example below explains | 0 |
| `fn` | The days for which your function returns `true` | none |

With both `before` and `after`, the two work together. When the `after` day
is the earlier one, the matcher takes the days between them:
`{.before = Date{2026, 6, 20}, .after = Date{2026, 6, 10}}` takes the 11th
to the 19th. Otherwise it takes the days outside them:
`{.before = Date{2026, 6, 10}, .after = Date{2026, 6, 20}}` takes every day
before the 10th and every day after the 20th.

A list is a `Slice<const Date>`, which borrows the dates and does not copy
them, so they must last as long as the calendar. An array written as
`static constexpr Date kHolidays[] = {{2026, 12, 25}, {2026, 12, 26}};` is
made when the program compiles and lasts as long as the program, so it is
always safe. For `fn`, you can write the function in place:
`{.fn = [](Date d) { return d.day == 1; }}` takes the first day of each
month. `[](Date d) { ... }` is a lambda, a function with no name that takes a
`Date`. The calendar calls it for each day it shows, about 35 times for a
month, each time it draws, so keep it quick.

Example (`type_DayMatcher.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  const DayMatcher weekends{.days_of_week = (1 << 0) | (1 << 6)};
  return day_matches(weekends, Date{2026, 6, 13});
}
```

This example makes the set of weekends and asks whether Saturday, the 13th
of June 2026, is in it. `1 << 6` is the number with only bit 6 set, 64, and
`1 << 0` is 1. `|` joins the bits of the two numbers, so the weekends are
65. `day_matches`, explained below, returns `true`, because the 13th is a
Saturday. For Friday, the 12th, it would return `false`.

```cpp
// DayMatcher member
bool operator==(const DayMatcher& b) const;
```

Whether two matchers are the same: the same parts, and in `dates` the same
list, at the same address and with the same length. Two arrays that hold the
same dates are two lists, so two matchers that borrow them are not the same.
The same goes for `fn`: the same function, with the same values in it.
`CalendarProps::operator==`, further down, uses this comparison to decide
whether a calendar must be drawn again.

Example (`DayMatcher_operator.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static constexpr Date kHolidays[] = {{2026, 12, 25}, {2026, 12, 26}};

auto example() {
  const DayMatcher a{.dates = {kHolidays, 2}};
  const DayMatcher b{.dates = {kHolidays, 2}};
  return a == b;
}
```

Two matchers that borrow the same array of holidays, the 25th and the 26th
of December 2026. Their lists have the same address and the same length,
2, so `a == b` is `true`. A second array with the same two dates, given to
`b`, would make it `false`.

```cpp
inline bool range_includes(DateRange r, Date d, bool exclude_ends = false);
```

Returns whether a day is in a range, the ends included: in the range from
the 12th of June to the 15th, the 12th and the 15th are in, and the 16th is
not. With `true` as the third argument, the ends are left out, and only the
13th and the 14th are in. A range written the wrong way around, from the
15th to the 12th, holds the same days. A range with one end set holds that
one day, or no day when the ends are left out.

Example (`range_includes.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  const DateRange stay{{2026, 6, 12}, {2026, 6, 15}};
  return range_includes(stay, Date{2026, 6, 15});
}
```

A stay from the 12th to the 15th of June 2026, and the question whether the
15th is in it. `range_includes` returns `true`, because the ends are
included. `range_includes(stay, Date{2026, 6, 15}, true)` would return
`false`.

```cpp
inline bool day_matches(const DayMatcher& m, Date d);
```

Returns whether a day is in the set of a `DayMatcher`: `true` when any part
of the matcher takes it. The calendar calls it for each day it shows, to
find the days that are `disabled` or `hidden`, and the ones your
`modifiers` mark. The example `type_DayMatcher.inc`, above, calls it for a
Saturday.

Example: `type_DayMatcher.inc`, above.

```cpp
inline DateRange calendar_add_to_range(Date d, DateRange r, u32 min_nights, u32 max_nights, bool required);
```

Returns the range that a press on a day makes out of the range before it,
the way a calendar in `Range` mode picks a range. You need it only to follow
the same rules in your own code, for example to show how many nights a
press would pick before it happens. Its arguments are the day pressed, the
range so far, the fewest and the most nights, and `required`, whether the
range may become empty. The rules:

- With no range yet, the day pressed starts one. When `min_nights` is 0,
  the range is that one day. Otherwise only its start is set, and the next
  press picks its end.
- With only a start, a later day ends the range there, and an earlier day
  makes the range run from that day to the start. A press on the start
  itself makes a range of that one day when `min_nights` is 0, keeps the
  start when `required` is `true`, and otherwise empties the range.
- With a whole range, a day before its start moves the start there, and any
  other day moves the end there, so a press inside the range shortens it. A
  press on the start or the end starts again from that day. A press on a
  range of one day empties it, unless `required` is `true`.
- Last, the nights are counted, as a hotel counts them: the 12th to the 15th
  is 3 nights. A range of more nights than `max_nights`, or of fewer than
  `min_nights` when that is 2 or more, starts over: only its start is set,
  at the day pressed. 0 means no limit.

Example (`calendar_add_to_range.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  const DateRange started{{2026, 6, 12}, {}};
  return calendar_add_to_range(Date{2026, 6, 15}, started, 1, 7, true);
}
```

A range that starts on the 12th of June 2026 and has no end yet, `{}`, then
a press on the 15th, with at least 1 night, at most 7, and `required`. The
result runs from the 12th to the 15th, 3 nights. A press on the 22nd instead
would make 10 nights, more than 7, so the result would start over: it would
start on the 22nd, with no end.

```cpp
enum class CalendarMode : u8 {
  None, Single, Multiple, Range
};
```

What a press on a day does:

| Mode | A press on a day | The selection |
|---|---|---|
| `None` | Nothing. The days are plain numbers, not buttons, unless `on_day_click` is set | none |
| `Single` | Selects that day. A press on the selected day clears it, unless `required` is `true` | one `Date`, in `single` |
| `Multiple` | Adds the day, or takes it away when it was selected | a list of dates, in `multiple` |
| `Range` | Starts a range, or moves one of its ends, as `calendar_add_to_range` explains | a `DateRange`, in `range` |

A selected day is filled with the theme's main color. In a range, the two
ends are filled that way, and the days between them with a soft fill, so the
range reads as one band.

Example (`type_CalendarMode.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  StateHandle<Date> day = use_state(Date{2026, 6, 12});
  return Calendar({.mode = CalendarMode::Single,
                                      .single = {.value = day.get(),
                                                 .on_value_change = [day](Date d) { day.set(d); }},
                                      .today = Date{2026, 6, 8},
                                      .classes = "rounded-lg border"});
}
```

A calendar of June 2026 where a click selects one day, and the example keeps
the selection, not the calendar. `use_state(Date{2026, 6, 12})` keeps one
`Date` for the example from one render to the next, starting at the 12th,
and returns a handle to it, `day`. `day.get()` reads it.

In `single`, setting `.value = day.get()` puts the selection in controlled
mode: the calendar shows `value`, the 12th, and a click on another day only
calls `on_value_change` with that day. That function,
`[day](Date d) { day.set(d); }`, is a lambda, and `[day]` copies the handle
into it. `day.set(d)` stores the new day and draws the example again, so the
selection moves.

`.today = Date{2026, 6, 8}` makes the 8th today.
`.classes = "rounded-lg border"` draws a thin border around the calendar,
with its corners rounded by 9 px.

```cpp
enum class CaptionLayout : u8 {
  Label, Dropdown, DropdownMonths, DropdownYears
};
```

What the top of each month shows, between the two buttons:

| Layout | Shows |
|---|---|
| `Label` | The month and the year, as words: June 2026 |
| `Dropdown` | A list to choose the month, and one to choose the year |
| `DropdownMonths` | A list for the month, and the year as a word |
| `DropdownYears` | The month as a word, and a list for the year |

A list is a box that shows its choice, like Jun or 2026, with a small arrow.
A click opens the choices under it, and choosing one shows that month. With
the keyboard focus on it, the arrow keys change the choice without opening
the list, and Space, Enter, F4, or Alt with an arrow key open it.

The month list has all 12 months, and the ones that `start_month` and
`end_month` keep out are faded and cannot be chosen. The year list runs from
the year of `start_month` to the year of `end_month`. Without those two, it
runs from 100 years ago to this year, so in 2026 from 1926 to 2026, and the
button for the next month stops at December 2026.

Example (`type_CaptionLayout.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Calendar({.mode = CalendarMode::Single,
                                      .start_month = Date{2020, 1, 1},
                                      .end_month = Date{2030, 12, 1},
                                      .caption_layout = CaptionLayout::Dropdown,
                                      .today = Date{2026, 6, 8}});
}
```

A calendar with a list for the month and one for the year, which show Jun
and 2026. `start_month` and `end_month` keep it to the months from January
2020 to December 2030, so the year list holds the 11 years from 2020 to
2030, and in December 2030 the button for the next month is faded and does
nothing. Only the month of these two dates counts: `Date{2030, 12, 1}` stands
for all of December 2030.

```cpp
struct DayModifiers {
  bool focused = false, disabled = false, hidden = false, outside = false, today = false;
  bool selected = false, range_start = false, range_end = false, range_middle = false;
  u32 custom = 0;
};
```

What a day is, for your functions `on_day_click` and `day_content`. The
calendar calls them only for days that are buttons, and its days are buttons
only when it has a `mode` or an `on_day_click`. So
`CalendarProps{.day_content = f}`, which keeps the default
`.mode = CalendarMode::None`, shows plain numbers and never calls `f`. Each
field is `true` when the day is that:

| Field | `true` when the day is |
|---|---|
| `focused` | The one with the keyboard focus, or the one just pressed |
| `disabled` | In `disabled`, so it cannot be pressed |
| `hidden` | Left out: in `hidden`, outside `start_month` and `end_month`, or a day of another month when `show_outside_days` is `false` |
| `outside` | In the month before or after the one shown, like the 31st of May in the first row of June 2026 |
| `today` | Today |
| `selected` | Selected, or in the selected range |
| `range_start` | The first day of the selected range |
| `range_end` | The last day of the selected range |
| `range_middle` | In the selected range, but not one of its ends |

Neither function is ever called for a hidden day, so `m.hidden` is always
`false` in them: a test like `if (m.hidden) return nullptr;` in
`day_content` is never true. A disabled day is still a button, so
`day_content` is called for it, with `m.disabled` set to `true`. A click on
it does not call `on_day_click`, so that function never sees `m.disabled`
set.

The three `range_` fields are set only in `Range` mode, once the range has
both ends. A range of one day is both its start and its end.

`custom` holds one bit for each of your `modifiers`: bit 0 is set when the
first one takes the day, bit 1 when the second one does, and so on. So
`(m.custom & 1) != 0` is `true` on a day that the first modifier marks.

Example (`type_DayModifiers.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Calendar({
      .mode = CalendarMode::Single,
      .today = Date{2026, 6, 8},
      .day_content = [](Date d, const DayModifiers& m) -> Node* {
        if (m.outside) return nullptr;
        if (weekday(d) == 0 || weekday(d) == 6) return el(Tag::Span, "", "$120");
        return el(Tag::Span, "", "$100");
      },
      .classes = "[--cell-size:2.75rem]"});
}
```

A calendar that shows a price under each day, as a booking page might: $120
on Saturdays and Sundays, and $100 on the other days. `day_content` is a
function that the calendar calls for each day that is a button while it
draws, passing the date and the day's `DayModifiers`,
here `m`. It returns the node to put under the number, or `nullptr` for
nothing, as it does for the days of other months, where `m.outside` is
`true`. `.mode = CalendarMode::Single` is what makes the days buttons:
without it, the calendar would show plain numbers and no prices.

`weekday(d)`, from `base/date.h`, returns the day of the week as a number,
from 0 for Sunday to 6 for Saturday. `el(Tag::Span, "", "$120")` builds a
`span`, a piece of text, with no classes and the words $120. The calendar
makes such text 12 px and a little faded, so a price reads as a note under
its number.

`.classes = "[--cell-size:2.75rem]"` makes each day 44 px wide, instead of
32 px, to leave room for the price. `--cell-size` is the size of a day in the
calendar's own classes, and a class in square brackets sets it.

```cpp
struct CalendarModifier {
  Str name;
  DayMatcher match;
  Str classes;
};
```

A mark of your own: a name, a set of days, and the classes to add to those
days, for days that mean something to your program, like booked days or
holidays. Give a calendar a list of them in `modifiers`, up to 32.

| Field | What it does | Default |
|---|---|---|
| `name` | A name, for you to tell your marks apart. The calendar does not use it | none |
| `match` | The days to mark, from a `DayMatcher` | none |
| `classes` | The classes to add to the cell of each day that `match` takes | none |

The calendar adds your classes after the ones it gives to disabled days,
days of other months and today, so where the two set the same thing, yours
win: `opacity-100` keeps a disabled day from fading. Only the classes of a
selected range come after yours. The classes go on the cell, around the
day's button. To reach the button, start a class with `[&>button]:`, as the
example below does.

Example (`type_CalendarModifier.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static constexpr Date kBooked[] = {{2026, 6, 16}, {2026, 6, 17}, {2026, 6, 18}};
static const CalendarModifier kBookedLook[] = {
    {.name = "booked", .match = {.dates = {kBooked, 3}}, .classes = "[&>button]:line-through opacity-100"}};

auto example() {
  return Calendar({.mode = CalendarMode::Single,
                                      .today = Date{2026, 6, 8},
                                      .disabled = {.dates = {kBooked, 3}},
                                      .modifiers = {kBookedLook, 1}});
}
```

June 2026 with the 16th, 17th and 18th booked: they are in `disabled`, so
they cannot be picked and are on a gray fill, and a mark draws a line
through their numbers. Both use the same array, `kBooked`.
`[&>button]:line-through` reads: on the button inside the cell,
`&>button`, draw a line through the words. `opacity-100` keeps the booked
days from fading, so the struck numbers stay easy to read. The list of marks
must last as long as the calendar, like the dates, so it is a `static` array
too.

```cpp
struct DateChange {
  enum Kind : u8 { Add, Remove, Reset };
  enum Kind : u8 { Add, Remove, Reset } kind;
  Date date;
  void apply(Array<Date>& dates) const;
};
```

One change to a list of days, which a calendar in `Multiple` mode sends to
your `on_value_change` on each press: `kind` says what happened, and `date`
to which day.

| Kind | What happened | What `apply` does to a list |
|---|---|---|
| `Add` | A day was selected | Adds `date` at the end |
| `Remove` | A selected day was pressed again | Takes `date` out |
| `Reset` | A new day was pressed while `max` days were selected | Empties the list, then adds `date` |

The calendar sends the change, and not a new list, because the list is
yours: it lives in your state, and the calendar only borrows it to draw.

```cpp
// DateChange member
void apply(Array<Date>& dates) const;
```

Makes the change in a list of dates. In a list of the 9th and the 17th of
June, `DateChange{DateChange::Add, Date{2026, 6, 20}}` adds the 20th, and a
`Remove` of the 9th leaves only the 17th. A `Reset` to the 20th leaves only
the 20th. `Remove` takes out every copy of the date, if the list holds it
twice.

Example (`type_DateChange.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  StateHandle<Array<Date>> days = use_state_with([] {
    Array<Date> start;
    start.push(Date{2026, 6, 9});
    start.push(Date{2026, 6, 17});
    return start;
  });
  return Calendar({
      .mode = CalendarMode::Multiple,
      .multiple = {.value = days.get().slice(),
                   .on_value_change = [days](DateChange change) {
                     days.update([&](Array<Date>& list) { change.apply(list); });
                   }},
      .today = Date{2026, 6, 8}});
}
```

A calendar where a click adds or takes away a day, starting with the 9th and
the 17th of June 2026, and the example keeps the list. `use_state_with`
keeps a value from one render to the next, like `use_state`, but makes
the first value with the function you give it. Here that function builds an
`Array<Date>`, a list that can grow, and adds the two days with `push`. It
runs only the first time the example is drawn.

`days.get().slice()` lends the list to the calendar, without copying it. On
each click, `on_value_change` gets a `DateChange`, and `days.update(...)`
runs `change.apply(list)` on the list in the state, then draws the example
again, with the new list.

```cpp
template<typename V> struct CalendarListener : Fn<void(V)> {
  CalendarListener() = default;
  template<typename F> requires AcceptsCalendarChange<F,V>
  CalendarListener(F f);
};
```

The type of the `on_value_change` functions: a function that takes the new
value, and returns nothing. The value is a `Date` for `single`, a
`DateRange` for `range`, and a `DateChange` for `multiple`. Any function that
can take that value fits, like `[](Date day) { ... }` for `single`.

In `multiple`, a function that takes something else, like the whole list of
dates, stops the build with the message
`Calendar multiple.on_value_change takes DateChange by value; call change.apply(your_dates)`,
which says what to write instead.

Example (`type_CalendarListener.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

CalendarListener<Date> example() { return [](Date day) { log_info("Day %u", day.day); }; }
```

A function for `single` that writes the day picked to the log: a click on
the 12th writes `Day 12`. `log_info` writes one line, built the way `printf`
builds it, to the program's error output and to the debugger's output. `%u`
stands for the number after the text, `day.day`, the day of the month.

```cpp
template<typename T, typename Change = T> struct CalendarControl {
  overlay::Controlled<T> value;
  T default_value{};
  CalendarListener<Change> on_value_change;
  static bool same(const T& a, const T& b);
  bool operator==(const CalendarControl& b) const;
  const char* diagnostic() const;
};
```

Who keeps a selection, and what it starts as: the type of `single`,
`multiple` and `range` in `CalendarProps`. By default `value` is unset and
the calendar keeps the selection itself, starting with `default_value`. When
you assign `value` (an `overlay::Controlled<T>`), you keep the selection: the
calendar shows `value`, and a click only calls `on_value_change` with the new
value, so nothing changes on the screen until you store the value and pass it
back in `value`, as the example `type_CalendarMode.inc` does.

| Field | What it does | Default |
|---|---|---|
| `value` | An `overlay::Controlled<T>` holding the selection to show. Leave unset for uncontrolled state; assign a value (even an empty `Date{}` or empty slice) to control the selection yourself | unset (uncontrolled) |
| `default_value` | The selection the calendar starts with, when `value` is unset. It reads this only the first time it renders | none |
| `on_value_change` | The function to call after a click on a day, with the new selection | none |

`on_value_change` is called even when the click leaves the selection as it
was, as a click on the selected day does when `required` is `true`. Only in
`Multiple` mode does a click that cannot change anything call nothing, like
a click that would take a day away from a list of only `min` days.

Example (`type_CalendarControl.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Calendar({.mode = CalendarMode::Range,
                                      .range = {.default_value = {{2026, 6, 26}, {2026, 7, 3}}},
                                      .number_of_months = 2,
                                      .today = Date{2026, 6, 8}});
}
```

Two months, June and July 2026, with a range from the 26th of June to the
3rd of July that the calendar keeps itself: `default_value` is the range it
starts with, and later clicks change it with no code of yours.
`.number_of_months = 2` shows the two months side by side, on a window at
least 768 px wide, and one above the other on a narrower one. The range
spans both months: the 26th of June and the 3rd of July are on the theme's
main color, and the days between them on a soft fill. Each month also shows
the days of the other one in the week they share, so the week from the 28th
of June to the 4th of July shows twice, at the bottom of June and at the top
of July, with the band in both places. The 8th of June is on the same soft
fill as the band because it is today.

```cpp
// CalendarControl member
static bool same(const T& a, const T& b);
```

Whether two values of a selection are the same: two dates or two ranges by
their days, and two lists of days by their address and length, not by the
days in them. `operator==` and `diagnostic`, below, use it.

Example (`CalendarControl_same.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static constexpr Date kDays[] = {{2026, 6, 9}, {2026, 6, 17}};

auto example() {
  return CalendarControl<Slice<const Date>, DateChange>::same({kDays, 2}, {});
}
```

Two lists of days: `kDays`, with the 9th and the 17th of June, and an empty
list, `{}`. `same` returns `false`, because their lengths differ, 2 and 0.
`same({kDays, 2}, {kDays, 2})` would return `true`.

```cpp
// CalendarControl member
bool operator==(const CalendarControl& b) const;
```

Whether two controls are the same: whether `value` is set (and, when set,
the same `value` by `same`), the same `default_value` by `same`, and the
same `on_value_change`, by its code and the values in it.
`CalendarProps::operator==` uses it.

Example (`CalendarControl_operator.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  const CalendarControl<Date> a{.default_value = Date{2026, 6, 12}};
  const CalendarControl<Date> b{.default_value = Date{2026, 6, 12}};
  return a == b;
}
```

Two controls that both start at the 12th of June 2026 and have no function,
so `a == b` is `true`. With `Date{2026, 6, 13}` in `b`, it would be
`false`.

```cpp
// CalendarControl member
const char* diagnostic() const;
```

Returns a message when a control mixes up the two ways to keep a selection,
or `nullptr` when it is fine. Setting a non-empty `default_value` alongside
a controlled `value` (`value.set == true`) gives
`Calendar: controlled selection ignores default_value; use value instead`.

In a debug build, the one you make while you write and test a program,
`Calendar` checks its three controls this way, and stops the program with
the message and the name of the control: `(single)`, `(range)` or
`(multiple)`. The example `type_CalendarControl.inc`, above, passes, since
its `range` has only a `default_value`.

Example: `type_CalendarControl.inc`, above.

```cpp
struct CalendarProps {
  CalendarMode mode = CalendarMode::None;
  bool required = false;
  CalendarControl<Date> single;
  CalendarControl<Slice<const Date>, DateChange> multiple;
  CalendarControl<DateRange> range;
  u32 min = 0;
  u32 max = 0;
  bool exclude_disabled = false;
  bool reset_on_select = false;
  Date month;
  Date default_month;
  Fn<void(Date)> on_month_change;
  u32 number_of_months = 1;
  Date start_month, end_month;
  bool paged_navigation = false;
  bool reverse_months = false;
  bool disable_navigation = false;
  bool hide_navigation = false;
  CaptionLayout caption_layout = CaptionLayout::Label;
  bool reverse_years = false;
  Str month_dropdown_format = "LLL";
  bool show_outside_days = true;
  bool fixed_weeks = true;
  bool show_week_number = false;
  bool hide_weekdays = false;
  bool iso_week = false;
  i8 week_starts_on = -1;
  u8 first_week_contains_date = 0;
  Date today;
  DayMatcher disabled, hidden;
  Slice<const CalendarModifier> modifiers;
  Fn<void(Date, const DayModifiers&)> on_day_click;
  Fn<Node*(Date, const DayModifiers&)> day_content;
  bool auto_focus = false;
  const DateLocale* locale = nullptr;
  Str dir;
  ButtonVariant button_variant = ButtonVariant::Ghost;
  Str classes;
  Str id;
  Str aria_label;
  u64 revision = 0;
  bool operator==(const CalendarProps& b) const;
};
```

Everything about one calendar. Name only the fields you change, in the order
of the tables below, which is the order C++ wants:
`{.mode = CalendarMode::Single, .today = Date{2026, 6, 8}}`.

First, what a click picks:

| Field | What it does | Default |
|---|---|---|
| `mode` | What a click picks, from `CalendarMode` | `None` |
| `required` | The selection cannot become empty: a click on the selected day keeps it selected | `false` |
| `single` | The selection of `Single` mode, a `Date`, and who keeps it, as `CalendarControl` explains | the calendar keeps it, empty |
| `multiple` | The same for `Multiple` mode: a list of dates, changed by a `DateChange` | the calendar keeps it, empty |
| `range` | The same for `Range` mode: a `DateRange` | the calendar keeps it, empty |
| `min` | `Multiple`: the fewest days, so a click cannot take a day away from a list of `min` days. `Range`: the fewest nights, as `calendar_add_to_range` explains | 0 |
| `max` | `Multiple`: the most days, so a click on one more day starts the list over with that day alone. `Range`: the most nights. 0 means no limit | 0 |
| `exclude_disabled` | `Range`: a range over a disabled day starts over, with only its start, at the day clicked | `false` |
| `reset_on_select` | `Range`: a click after a whole range starts a new one, instead of moving an end | `false` |

Then the months:

| Field | What it does | Default |
|---|---|---|
| `month` | The first month shown, when you keep it: the buttons then only call `on_month_change`, and you give the new month back here | none |
| `default_month` | The first month shown, when the calendar keeps it. It is read only the first time | today's month |
| `on_month_change` | The function to call when the first month shown changes, with its first day: `Date{2026, 7, 1}` for July | none |
| `number_of_months` | How many months show, from 1 to 12 | 1 |
| `start_month`, `end_month` | The first and the last month a person can reach. The days before and after them are left out | none |
| `paged_navigation` | The buttons move by `number_of_months`, so with two months shown, June and July go to August and September | `false` |
| `reverse_months` | Shows the months in the other order, the latest first | `false` |
| `disable_navigation` | Turns off the buttons and the lists, and the arrow keys cannot leave the months shown | `false` |
| `hide_navigation` | Leaves out the two buttons. The keys and the lists still change the month | `false` |
| `caption_layout` | What the top of a month shows, from `CaptionLayout` | `Label` |
| `reverse_years` | The year list starts with the latest year | `false` |
| `month_dropdown_format` | How the month list writes a month: `"LLL"` gives Jun, and `"LLLL"` June | `"LLL"` |

Then the grid of days:

| Field | What it does | Default |
|---|---|---|
| `show_outside_days` | Shows the days of the months before and after that fill the first and the last week, like the 31st of May in the first week of June 2026 | `true` |
| `fixed_weeks` | Always shows six weeks, so the calendar keeps its height from month to month | `true` |
| `show_week_number` | Adds a column before the days with the number of each week in the year | `false` |
| `hide_weekdays` | Leaves out the row of weekday names | `false` |
| `iso_week` | Weeks start on Monday, and their numbers follow ISO 8601, where week 1 is the week with the year's first Thursday | `false` |
| `week_starts_on` | The first day of the week, from 0 for Sunday to 6 for Saturday, or -1 for the locale's | -1 |
| `first_week_contains_date` | For the week numbers: week 1 is the week with this day of January in it, from 1 to 7, or 0 for the locale's | 0 |

Then the days:

| Field | What it does | Default |
|---|---|---|
| `today` | The day to mark as today | the computer's date |
| `disabled` | The days that cannot be picked, from a `DayMatcher`. They are faded. When the days are buttons, they are on a gray fill too, and the arrow keys skip them, as in the example `type_CalendarProps.inc` | none |
| `hidden` | The days to leave out. Their cells stay, empty, so the weeks keep their shape | none |
| `modifiers` | Your own marks, a list of up to 32 `CalendarModifier`s | none |
| `on_day_click` | The function to call after a click on a day, with the date and its `DayModifiers` | none |
| `day_content` | The function that builds what a day shows under its number, as in the example `type_DayModifiers.inc`. It is called only for days that are buttons, so a calendar with no `mode` and no `on_day_click` never calls it | none |
| `auto_focus` | Gives the keyboard focus to the calendar when it first appears | `false` |

`on_day_click` also makes a calendar with no `mode` answer clicks: its days
become buttons, and a click calls your function and selects nothing. A click
on a disabled day selects nothing and does not call `on_day_click`.

Last, the look and the name:

| Field | What it does | Default |
|---|---|---|
| `locale` | The language of the names of the months and days, and the first day of the week. `base/date.h` has five: `kLocaleEnUS`, `kLocaleEnGB`, `kLocaleDe`, `kLocaleFr` and `kLocaleEs`. The weeks of the first start on Sunday, and those of the others on Monday | `nullptr`, which is `kLocaleEnUS` |
| `dir` | `"rtl"` for a language read from right to left: the arrows on the buttons turn around, and the Left arrow key moves to the next day | none, left to right |
| `button_variant` | The look of the two buttons, from `ButtonVariant` in `ui/components/button.h`: `Outline` gives them a border | `Ghost` |
| `classes` | Your own classes, added after the calendar's. Where the two set the same thing, yours win | none |
| `id` | The id of the calendar's element | none |
| `aria_label` | What a screen reader says for the calendar as a whole, like Arrival date | none |
| `revision` | A number to change after you edit, in place, a list, the locale, or data that a function reads, as below | 0 |

The calendar borrows your lists, your locale and your functions, and does
not copy them, so they must last as long as the calendar. Each time your
component draws, `Calendar` compares the new props with the last ones using
`CalendarProps::operator==`, and when they are the same it does not draw the
calendar again. It compares a list by its address and its length, so a list
that you change in place looks the same. After such a change, add 1 to
`revision`, and the calendar draws again.

Example (`type_CalendarProps.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Calendar({.mode = CalendarMode::Single,
                                      .show_week_number = true,
                                      .iso_week = true,
                                      .today = Date{2026, 6, 8},
                                      .disabled = {.days_of_week = (1 << 0) | (1 << 6)}});
}
```

A calendar for a meeting at work: it shows week numbers, and Saturdays and
Sundays cannot be picked. `.show_week_number = true` adds the column of
numbers, and `.iso_week = true` starts each week on Monday and numbers the
weeks the ISO 8601 way: June 2026 runs over weeks 23 to 27. A week number
always has two digits, so week 5 shows as 05. The `disabled` days are the
weekends, as in the example `type_DayMatcher.inc`.

```cpp
// CalendarProps member
bool operator==(const CalendarProps& b) const;
```

Whether two props are the same, so that `Calendar` can skip drawing again
when its props did not change. It compares numbers, dates and choices
by their values, and texts, lists and the locale by where they are, which is
quick: two texts with the same letters at two addresses are not the same.
It compares functions by their code and the values in them.

Example (`CalendarProps_operator.inc`):

```cpp
#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  constexpr Str kLook = "rounded-lg border";
  const CalendarProps a{.mode = CalendarMode::Single, .classes = kLook};
  const CalendarProps b{.mode = CalendarMode::Single, .classes = kLook};
  return a == b;
}
```

Two props with the same mode and the same classes, taken from one text,
`kLook`, so `a == b` is `true`. `String copy(kLook);` would make a copy of
the text, and `copy.str()` reads it: with `.classes = copy.str()` in `b`,
the letters are the same, but at another address, so `a == b` would be
`false`.

```cpp
template<typename... C> LibraryNode<detail::Calendar> Calendar(const CalendarProps& p, C&&... children);
```

Builds a calendar and returns its node. Call it directly as
`Calendar({...})`, so that it keeps its state from one render to the
next, as the introduction explains. The example `type_CalendarMode.inc`,
above, builds one.

Each day is a square of 32 px, and the weeks are 8 px apart. Around its
months, the calendar leaves 12 px, and has the page's background color,
except in the content of a card or a popover, where it lets their color
show. A calendar with no `mode` and no `on_day_click` shows its days as
plain numbers, which cannot be clicked or focused.

For the Tab key, the days are one stop: Tab moves the focus to the day that
had it last, else the selected day, else today, else the first day that can
be picked. From there, the Left and Right arrow keys move the focus by a day,
Up and Down by a week, and Page Up and Page Down by a month. Home and End go
to the start and the end of the week. With Shift, Left and Right move by a
month, and the other arrows and the page keys by a year. Enter and Space
pick the day with the focus. The keys skip the days in `disabled` and
`hidden`, do not go past `start_month` and `end_month`, and when they leave
the months shown, the calendar moves to the month of the new day.

For a screen reader, each month is a grid named after the month, like June
2026, and each day says its whole date, like Monday, June 8th, 2026, with
Today in front of today and selected after a selected day. Since each day
says its weekday, the screen reader skips the row of weekday names. A change
of month is read out as the new month.

Example: `type_CalendarMode.inc`, above.
