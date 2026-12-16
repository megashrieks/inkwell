# `ui/components/date_picker.h`

A date picker is a button that shows a day, like Jun 12, 2026, and opens a
[calendar](calendar.md) under itself when a person presses it, so that they
can pick another day: the day a task is due, the first night of a trip, or a
birthday. The calendar shows only while a person picks, so the picker takes
the room of one button, 40 px tall. `DatePicker` builds one, in five
variants, from a button for one day to a text field where a person types the
day.

Before a day is picked, the button says Pick a date, or Pick a date range
for a range. After, it shows the day in the short form of the picker's
language: Jun 12, 2026 in English as written in the United States, the
default, or 12 Jun 2026 in English as written in the United Kingdom.

Call `DatePicker` directly as `DatePicker({...})`: it mounts a component
instance in the tree that keeps whether its calendar is open, and the picked
day when you do not keep it yourself. The example on this page fixes today to
the 8th of June 2026, a Monday, as the [calendar page](calendar.md) does, so
that its picture does not change from day to day.

```cpp
enum class DatePickerVariant : u8 {
  Single, Range, Presets, DateOfBirth, Input
};
```

Which date picker `DatePicker` builds: the value of `variant` in
`DatePickerProps`. Every variant but `Input` is a button with a thin border
that opens the calendar under itself.

| Variant | What a person sees and does |
|---|---|
| `Single` | One day. A click on a day picks it and closes the calendar. The default |
| `Range` | A range of days, like Jun 26, 2026 - Jul 3, 2026. The first click sets the start, and the calendar stays open for the second, which sets the end and closes it. The two clicks can come in either order: the earlier day is the start |
| `Presets` | One day, with three buttons under the calendar: Today, Tomorrow and In a week. A click on one picks its day and closes the calendar: with today the 8th of June, they pick the 8th, the 9th and the 15th |
| `DateOfBirth` | One day in the past, like a birthday. The top of the calendar has two lists instead of the month's name, one for the month and one for the year, from 100 years ago to this year: 1926 to 2026, when today is in 2026. The days after today cannot be picked, and the calendar does not go past this month |
| `Input` | A text field 240 px wide where a person types the day, like 6/12/2026, with a small button at its right end that opens the calendar. `DatePicker`, below, gives the rules for typed days |

The lists of `DateOfBirth` save a lot of clicks: going back from June 2026
to March 1990 takes one pick in each list, where the button for the month
before would take 435 presses. `Presets` and `DateOfBirth` pick one day, so
they use `single`, as `Single` and `Input` do. Only `Range` uses `range`.

```cpp
struct DatePickerProps {
  DatePickerVariant variant = DatePickerVariant::Single;
  CalendarControl<Date> single;
  CalendarControl<DateRange> range;
  Date today;
  Str placeholder;
  DayMatcher disabled;
  const DateLocale* locale = nullptr;
  Str id;
  const char* diagnostic() const;
};
```

The props of `DatePicker`. With none of them set, `DatePickerProps{}` gives
a `Single` picker that keeps the day itself, with no day at first, and lets
a person pick any day.

| Field | What it does | Default |
|---|---|---|
| `variant` | Which picker to build, from the table above | `Single` |
| `single` | The picked day, for every variant but `Range`, as a [`CalendarControl<Date>`](calendar.md#CalendarControl). By default `value` is unset and the picker keeps the day itself, starting with `default_value`. Assign `value` to control it yourself: the picker shows `value`, and a pick only calls `on_value_change` with the new day | the picker keeps it, with no day at first |
| `range` | The picked range, for `Range` only, as a `CalendarControl<DateRange>` that works the same way. `on_value_change` is called after each of the two clicks: first with a range that has only its start, then with the whole range | the picker keeps it, with no range at first |
| `today` | The day that the calendar marks as today, and whose month it shows when no day is picked. `Presets` and `DateOfBirth` count from it too. `Date{}`, no date, means today on the computer's clock | `Date{}` |
| `placeholder` | The words on the button, or in the empty field of `Input`, before a day is picked | Pick a date, or Pick a date range for `Range` |
| `disabled` | The days that cannot be picked, as a [`DayMatcher`](calendar.md#DayMatcher): `{.before = Date{2026, 6, 8}}` refuses every day before the 8th of June 2026. The calendar fades those days, a preset button for one of them is disabled, and typing one marks the field of `Input` as wrong. A list of days in it, and anything that its function reads, must last as long as the picker | none |
| `locale` | The language of the calendar, of the day on the button and of typed days: a pointer to a `DateLocale` from `base/date.h`. `&kLocaleEnGB` writes the 12th of June 2026 as 12 Jun 2026 and starts each week on Monday. The others are `kLocaleEnUS`, the default, and `kLocaleDe`, `kLocaleFr` and `kLocaleEs`, which write that day as 12. Jun 2026, 12 juin 2026 and 12 jun 2026 | `nullptr`, which means `kLocaleEnUS` |
| `id` | For `Input`, the id of the text field, so that a `Label` can name it: with `.id = "due"`, `Label({.for_id = "due"}, "Due date")` names the field, and a click on those words moves the keyboard focus into it. The other variants do not use it | none |

`diagnostic` returns a message when the props mix up the two selections, or
`nullptr` when they are fine. A `Range` picker with anything in `single`
gives `DatePicker: use range, not single, for a range picker`, and any other
variant with anything in `range` gives
`DatePicker: use single unless variant is Range`. Otherwise it returns what
[`CalendarControl::diagnostic`](calendar.md#CalendarControl::diagnostic)
says about the selection that the variant uses, such as setting both `value`
and `default_value`. In a debug build, the one you make while you write and
test a program, `DatePicker` checks its props this way and stops the program
with the message.

```cpp
template<typename... C> LibraryNode<detail::DatePicker> DatePicker(const DatePickerProps& p, C&&... children);
```

Builds the date picker that `p` describes. The button, or the field of
`Input`, sits in the page, and the calendar opens in a layer above the page,
so it covers what is under the button instead of pushing it down.

- A click on the button opens the calendar 4 px under it, lined up with the
  button's left edge, or its right edge in a language written from right to
  left. When the window has no room under the button, the calendar opens
  above it. From the keyboard, Enter, Space and the Down arrow open it.
- The calendar opens at the month of the picked day, or of today when no day
  is picked, and puts the keyboard focus on that day, so the arrow keys move
  from it at once.
- Picking a day, or the end of a range, closes the calendar and puts the
  focus back on the button. Escape closes it the same way and changes
  nothing. A click outside the calendar closes it too, and leaves the focus
  where the click was.

In `Input`, the field reads the day as a person types it, in the order of
the picker's language. In the default language, Jun 12, 2026, 6/12/2026 and
2026-06-12 all give the 12th of June 2026. The calendar of `Input` opens
under the field, lined up with its right edge.

- Each key that leaves a whole date in the field picks that day at once, so
  the calendar and your `on_value_change` have it before the person leaves
  the field.
- When the text ends in a number of one digit, like 2026-06-1, the picker
  waits, since the next key may make it the 12th. It takes the day on Enter,
  when the focus leaves the field, or when the calendar opens.
- Text it cannot read, like 6/31/2026 (June has 30 days) or June 12 (no
  year), and a day that `disabled` refuses, give the field a red border and
  mark it as invalid for a screen reader. The picked day stays as it was.
  The border is also red while a person types, until the text is a whole
  date: at 6/12/20 it is red.
- A field left empty, or with only spaces, clears the day.
- The small button at the right end of the field, which a screen reader
  calls Choose date, opens the calendar. The Down arrow in the field opens
  it too, and then closing it puts the focus back in the field.

Example (`due.inc`):

```cpp
#include "ui/components/date_picker.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr Date kToday{2026, 6, 8};

Node* example() {
  StateHandle<Date> due = use_state(Date{2026, 6, 12});
  return div("flex items-center gap-3",
                DatePicker({.single = {.value = due.get(),
                                                            .on_value_change = [due](Date d) { due.set(d); }},
                                                 .today = kToday,
                                                 .disabled = {.before = kToday}}),
                txt("text-sm text-muted-foreground",
                        fmt("Days left: %lld", (long long)days_between(due.get(), kToday))));
}
```

A `Single` picker for the day a task is due, with a line at its right that
counts the days left, and the example keeps the day.
`constexpr Date kToday{2026, 6, 8};` makes `kToday` a constant that the
compiler knows, the 8th of June 2026, which the example uses as today.

`use_state(Date{2026, 6, 12})` keeps one `Date` for the example from one
render to the next, starting at the 12th, and returns a `StateHandle<Date>`,
a handle to it, `due`. `due.get()` reads the day. `div` builds a plain
box, with its classes first and its children after them:
`flex items-center` puts the picker and the line side by side, centered from
top to bottom, and `gap-3` leaves 12 px between them.

`DatePicker({...})` builds the picker. In `single`, setting
`.value = due.get()` puts the selection in controlled mode: the button shows
`value`, and a pick only calls `on_value_change` with the new day. That
function, `[due](Date d) { due.set(d); }`, is a lambda, a function with no
name, and `[due]` copies the handle into it. `due.set(d)` stores the day and
draws the example again, so the button and the line change together.
`.today = kToday` makes the 8th today, and `.disabled = {.before = kToday}`
refuses every day before it.

`txt` builds a line of words, with its classes first: `text-sm` makes
them 14 px, and `text-muted-foreground` gives them a softer color. `fmt`
makes the words the way `printf` does, and `days_between(due.get(), kToday)`
counts the days from today to the due day: 4, from the 8th to the 12th.
`%lld` stands for a whole number of the type `long long`, and `(long long)`
turns the `i64` that `days_between` returns into that type.

The picture shows the calendar open, as after a click on the button: June
2026, with the 12th selected, the 8th on a soft fill as today, and the days
before the 8th faded, on a gray fill, since `disabled` refuses them. The
ring around the 12th shows that the calendar put the keyboard focus there. A
click on the 19th would close the calendar, and then the button would say
Jun 19, 2026, and the line Days left: 11.
