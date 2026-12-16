# `base/date.h`

Proleptic Gregorian calendar dates without time-of-day or time-zone components, with `constexpr` arithmetic, ISO and locale week numbering, localized pattern formatting, and human-typed date parsing.

Everything except `date_today` is allocation-free and `constexpr` or `inline` over `Date{year, month, day}`, where `Date{}` (`month == 0`) represents an unset optional date. Day numbers count signed days since `1970-01-01`, month and year steps clamp overflowing days to the target month's last day (`2025-01-31 + 1 month` yields `2025-02-28`), and five built-in `DateLocale` constants (`kLocaleEnUS`, `kLocaleEnGB`, `kLocaleDe`, `kLocaleFr`, `kLocaleEs`) drive `date_format` and `date_parse`.

Public signatures share `u8`, `u16`, `u32`, `i32`, `i64`, and `usize` (`base/core.h`) plus `Str` (`base/str.h`).

```cpp
struct Date {
  i32 year = 0;
  u16 month = 0;
  u16 day = 0;
  constexpr bool valid() const;
  constexpr i64 key() const;
  constexpr bool operator==(const Date& o) const;
  constexpr bool operator!=(const Date& o) const;
  constexpr bool operator<(const Date& o) const;
  constexpr bool operator<=(const Date& o) const;
  constexpr bool operator>(const Date& o) const;
  constexpr bool operator>=(const Date& o) const;
};
```

Proleptic Gregorian calendar date storing `i32 year = 0`, `u16 month = 0` (`1..12`), and `u16 day = 0` (`1..31`). A default-constructed `Date{}` has `month == 0` and acts as the unset sentinel (`valid() == false`). All six comparison operators compare `key()`, giving chronological ordering for valid dates and sorting `Date{}` by key `0`.

Example (`type_Date.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return weekday(Date{2026, 6, 12});
}
```

Computes the day of the week for `Date{2026, 6, 12}` via `weekday(Date{2026, 6, 12})`, returning `5` (Friday, where `0` is Sunday through `6` for Saturday). Demonstrates aggregate-initializing `Date` in `{year, month, day}` order and passing it directly to a `constexpr` calendar query.

```cpp
// Date member
constexpr bool valid() const;
```

Returns `month != 0`, distinguishing a set calendar date from the unset `Date{}` sentinel. Note that `valid()` does not validate `month <= 12` or `day <= days_in_month(year, month)`: callers constructing dates from untrusted fields should validate with `days_in_month`, `date_parse_iso`, or `date_parse`.

Example (`Date_valid.inc`):

```cpp
#include "base/date.h"

using namespace iw;

decltype(auto) example(const Date& self) {
  return self.valid();
}
```

Checks whether a `const Date&` is populated rather than default-constructed `Date{}` by calling `self.valid()`. Calendar components use `valid()` to detect unset optional dates and empty range endpoints before formatting or performing date arithmetic.

```cpp
// Date member
constexpr i64 key() const;
```

Packs `(i64)year * 512 + month * 32 + day` into a single `i64` that preserves chronological ordering for every valid calendar date (`month` in `1..12`, `day` in `1..31`). Used internally by all six `Date` comparison operators and handy as a compact sortable or hashable map key.

Example (`Date_key.inc`):

```cpp
#include "base/date.h"

using namespace iw;

decltype(auto) example(const Date& self) {
  return self.key();
}
```

Extracts the packed chronological integer key of `const Date& self` via `self.key()`. Because `key()` multiplies `year` by `512` and `month` by `32`, two valid dates satisfy `a < b` if and only if `a.key() < b.key()`.

```cpp
// Date member
constexpr bool operator==(const Date& o) const;
```

Returns `key() == o.key()`, checking whether two dates share the same packed key (identical `year`, `month`, and `day` for valid calendar dates). Evaluates in `constexpr` contexts without converting to civil day numbers.

Example (`Date_operator.inc`):

```cpp
#include "base/date.h"

using namespace iw;

decltype(auto) example(const Date& self) {
  return self.operator==(Date{2026, 6, 12});
}
```

Compares `const Date& self` for equality against `Date{2026, 6, 12}` using `self.operator==(Date{2026, 6, 12})`. Returns `true` when both dates have equal packed keys (for valid dates, matching year, month, and day) and `false` otherwise.

```cpp
// Date member
constexpr bool operator!=(const Date& o) const;
```

Returns `key() != o.key()`, the logical negation of `operator==`. Useful in `constexpr` assertions, date-picker selection checks, and change detection where an unset `Date{}` must differ from any valid date.

Example (`Date_operator2.inc`):

```cpp
#include "base/date.h"

using namespace iw;

decltype(auto) example(const Date& self) {
  return self.operator!=(Date{2026, 6, 12});
}
```

Tests whether `const Date& self` differs from `Date{2026, 6, 12}` by calling `self.operator!=(Date{2026, 6, 12})`. Because `Date{}` has key `0` while `Date{2026, 6, 12}` has a positive key, an unset date always compares unequal to any positive-year valid date.

```cpp
// Date member
constexpr bool operator<(const Date& o) const;
```

Returns `key() < o.key()`, ordering valid dates strictly chronologically across all `i32` years without invoking `days_from_civil`. Safe in `constexpr` contexts and used by `min_date` and `max_date`.

Example (`Date_operator3.inc`):

```cpp
#include "base/date.h"

using namespace iw;

decltype(auto) example(const Date& self) {
  return self.operator<(Date{2026, 6, 12});
}
```

Tests whether `const Date& self` precedes `Date{2026, 6, 12}` via `self.operator<(Date{2026, 6, 12})`. Remember to check `valid()` before comparing an optional date against a real date so unset `Date{}` (key `0`) is not mistaken for an ancient date.

```cpp
// Date member
constexpr bool operator<=(const Date& o) const;
```

Returns `key() <= o.key()`, checking whether `*this` is chronologically earlier than or equal to `o` for valid calendar dates. Commonly used to test inclusive range bounds (`d >= range.from && d <= range.to`).

Example (`Date_operator4.inc`):

```cpp
#include "base/date.h"

using namespace iw;

decltype(auto) example(const Date& self) {
  return self.operator<=(Date{2026, 6, 12});
}
```

Checks whether `const Date& self` is on or before `Date{2026, 6, 12}` using `self.operator<=(Date{2026, 6, 12})`. Both operands compare via their `i64` packed `key()`, avoiding division or calendar conversion overhead inside tight calendar-grid loops.

```cpp
// Date member
constexpr bool operator>(const Date& o) const;
```

Returns `key() > o.key()`, checking whether `*this` is chronologically strictly after `o` for valid calendar dates. Evaluates in a single 64-bit integer comparison in both runtime and `constexpr` code.

Example (`Date_operator5.inc`):

```cpp
#include "base/date.h"

using namespace iw;

decltype(auto) example(const Date& self) {
  return self.operator>(Date{2026, 6, 12});
}
```

Tests whether `const Date& self` falls strictly after `Date{2026, 6, 12}` via `self.operator>(Date{2026, 6, 12})`. Useful for validating range constraints (`to > from`) or disabling future calendar cells past a maximum selectable date.

```cpp
// Date member
constexpr bool operator>=(const Date& o) const;
```

Returns `key() >= o.key()`, checking whether `*this` falls on or after `o` chronologically for valid calendar dates. Pair with `operator<=` to test closed `[from, to]` intervals cleanly.

Example (`Date_operator6.inc`):

```cpp
#include "base/date.h"

using namespace iw;

decltype(auto) example(const Date& self) {
  return self.operator>=(Date{2026, 6, 12});
}
```

Tests whether `const Date& self` falls on or after `Date{2026, 6, 12}` using `self.operator>=(Date{2026, 6, 12})`. Verify `self.valid()` first if `self` can be an unset optional date whose `key()` is `0`.

```cpp
struct DateRange {
  Date from, to;
  constexpr bool operator==(const DateRange& o) const;
  constexpr bool operator!=(const DateRange& o) const;
};
```

Inclusive pair of calendar dates `{Date from, to;}` with `operator==` and `operator!=`. Conventionally `from <= to` when both endpoints are valid; `to` (or both endpoints) may remain unset (`Date{}`) while a user is mid-selection in a calendar range picker.

```cpp
// DateRange member
constexpr bool operator==(const DateRange& o) const;
```

Returns `from == o.from && to == o.to`, comparing both endpoints by `Date::operator==`. Works in `constexpr` contexts and lets UI state compare previous and next range selections in one expression.

Example (`type_DateRange.inc`):

```cpp
#include "base/date.h"

using namespace iw;

decltype(auto) example(const DateRange& self) {
  return self.operator==(DateRange{});
}
```

Compares `const DateRange& self` against a default-constructed empty `DateRange{}` via `self.operator==(DateRange{})`. Returns `true` only when both `self.from` and `self.to` have the same key as `Date{}` (`0`), cleanly detecting an unselected range.

```cpp
// DateRange member
constexpr bool operator!=(const DateRange& o) const;
```

Returns `!(*this == o)`, evaluating to `true` whenever either `from` or `to` differs between the two ranges. Used to detect range changes when updating controlled calendar pickers.

Example (`DateRange_operator2.inc`):

```cpp
#include "base/date.h"

using namespace iw;

decltype(auto) example(const DateRange& self) {
  return self.operator!=(DateRange{});
}
```

Tests whether `const DateRange& self` differs from an empty `DateRange{}` via `self.operator!=(DateRange{})`. Evaluates to `true` as soon as either `from` or `to` is set to a non-zero date key.

```cpp
constexpr bool is_leap_year(i32 y);
```

Returns `true` if proleptic Gregorian year `y` is a leap year: `(y % 4 == 0 && y % 100 != 0) || y % 400 == 0`. Follows astronomical year numbering where year `0` (1 BCE) is divisible by `400` and therefore a leap year.

Example (`is_leap_year.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return is_leap_year(1);
}
```

Checks whether proleptic Gregorian year `1` is a leap year via `is_leap_year(1)`, returning `false`. Years like `2000` and `2024` return `true`, whereas century years not divisible by `400` such as `1900` and `2100` return `false`.

```cpp
constexpr u32 days_in_month(i32 y, u32 m);
```

Returns the number of days (`28`, `29`, `30`, or `31`) in month `m` (`1..12`) of proleptic Gregorian year `y`, returning `29` for February in leap years. Callers must pass `m` in `1..12`, because `(m - 1) % 12` wraps out-of-range values without clamping.

Example (`days_in_month.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return days_in_month(1, 1);
}
```

Queries the length of January in year `1` via `days_in_month(1, 1)`, returning `31`. Always pass 1-based months `1..12` (so February is `2`, returning `29` in leap years like `2024` and `28` otherwise).

```cpp
constexpr i64 days_from_civil(i64 y, u32 m, u32 d);
```

Converts a proleptic Gregorian civil date `(y, m, d)` into a signed 64-bit count of days since `1970-01-01` (`0` for `1970-01-01`, negative for earlier dates). Uses an `i64` year parameter and return value so every `i32` `Date::year` maps without overflow.

Example (`days_from_civil.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return days_from_civil(1, 1, 1);
}
```

Computes the signed civil day number for `0001-01-01` via `days_from_civil(1, 1, 1)`, returning `-719162` (days before the `1970-01-01` epoch). Pair with `civil_from_days` to perform exact multi-decade day offsets in `i64` arithmetic.

```cpp
constexpr Date civil_from_days(i64 z);
```

Inverse of `days_from_civil`: converts a signed day count `z` since `1970-01-01` back into a `Date`. Returns an invalid `Date{}` if `z` lies outside `[days_from_civil(INT32_MIN, 1, 1), days_from_civil(INT32_MAX, 12, 31)]`, preventing `i32` year overflow.

Example (`civil_from_days.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return civil_from_days(1);
}
```

Converts day number `1` back to a calendar date via `civil_from_days(1)`, returning `Date{1970, 1, 2}` (one day after the `1970-01-01` epoch). Check `.valid()` on the result whenever `z` may exceed the `i32` year bounds.

```cpp
constexpr i64 day_number(Date d);
```

Convenience wrapper returning `days_from_civil(d.year, d.month, d.day)`, the signed 64-bit day count since `1970-01-01`. Callers should pass a valid `Date` (`d.valid()`); used internally by `weekday`, `add_days`, `days_between`, and week calculations.

Example (`day_number.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return day_number(Date{2026, 6, 12});
}
```

Converts `Date{2026, 6, 12}` into its signed day offset from `1970-01-01` via `day_number(Date{2026, 6, 12})`, returning `20616`. Subtracting two `day_number` values yields the exact signed number of calendar days between them.

```cpp
constexpr u32 weekday(Date d);
```

Returns the day of the week for `d` as `0` (Sunday) through `6` (Saturday), computed from `day_number(d)` across both negative and positive day numbers (`1970-01-01` is `4`, Thursday). Pass a valid `Date` because invalid `month == 0` inputs are not checked.

Example: `type_Date.inc`, above.

```cpp
constexpr Date add_days(Date d, i32 n);
```

Returns `d` shifted forward (or backward for negative `n`) by `n` calendar days via `civil_from_days(day_number(d) + (i64)n)`. Returns an invalid `Date{}` when `!d.valid()` or when the shifted date falls outside `i32` year bounds.

Example (`add_days.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return add_days(Date{2026, 6, 12}, 1);
}
```

Advances `Date{2026, 6, 12}` by `1` day via `add_days(Date{2026, 6, 12}, 1)`, returning `Date{2026, 6, 13}`. Pass negative offsets to step backward across month or year boundaries automatically, and verify `.valid()` if extreme offsets could overflow `i32` years.

```cpp
constexpr Date add_weeks(Date d, i32 n);
```

Returns `d` shifted by `(i64)n * 7` calendar days. Returns an invalid `Date{}` if `!d.valid()` or if the resulting date overflows the `i32` year range, preserving the weekday whenever the result is valid.

Example (`add_weeks.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return add_weeks(Date{2026, 6, 12}, 1);
}
```

Steps `Date{2026, 6, 12}` forward by `1` week (`7` days) via `add_weeks(Date{2026, 6, 12}, 1)`, returning `Date{2026, 6, 19}`. Equivalent to `add_days(d, n * 7)` without risk of `i32` multiplication overflow because `n` is widened to `i64` first.

```cpp
constexpr Date add_months(Date d, i32 n);
```

Returns `d` shifted by `n` calendar months, clamping `day` to the target month's last day when the target month is shorter (for example, `2025-01-31` plus `1` month yields `2025-02-28`). Returns `Date{}` when `!d.valid()` or if the target year falls outside `[INT32_MIN, INT32_MAX]`.

Example (`add_months.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return add_months(Date{2026, 6, 12}, 1);
}
```

Advances `Date{2026, 6, 12}` by `1` month via `add_months(Date{2026, 6, 12}, 1)`, returning `Date{2026, 7, 12}`. When starting from a month-end day such as `31`, `add_months` clamps smoothly to `28`, `29`, or `30` instead of rolling into the next month.

```cpp
constexpr Date add_years(Date d, i32 n);
```

Returns `d` shifted by `n` calendar years by delegating to `add_months_i64(d, (i64)n * 12)`. Clamps February 29 to February 28 when landing in a non-leap year, and returns `Date{}` when `!d.valid()` or when the target year overflows `i32`.

Example (`add_years.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return add_years(Date{2026, 6, 12}, 1);
}
```

Advances `Date{2026, 6, 12}` by `1` year via `add_years(Date{2026, 6, 12}, 1)`, returning `Date{2027, 6, 12}`. Leap-day inputs like `Date{2024, 2, 29}` plus `1` year clamp cleanly to `Date{2025, 2, 28}` via the shared month-addition rule.

```cpp
constexpr i64 days_between(Date a, Date b);
```

Returns `day_number(a) - day_number(b)`, the signed number of calendar days from `b` to `a`. Positive when `a > b`, `0` when equal, and negative when `a < b`; note the `a - b` argument order. Both arguments must be valid dates.

Example (`days_between.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return days_between(Date{2026, 6, 12}, Date{2026, 6, 12});
}
```

Computes the signed day difference from `Date{2026, 6, 12}` to itself via `days_between(Date{2026, 6, 12}, Date{2026, 6, 12})`, returning `0`. Remember that `days_between(a, b)` evaluates `a - b`, so pass the later date first for a positive count.

```cpp
constexpr i64 months_between(Date a, Date b);
```

Returns `((i64)a.year - b.year) * 12 + ((i32)a.month - (i32)b.month)`, the signed calendar month difference from `b` to `a`, ignoring `day` components. Positive when `a` is in a later month than `b`, `0` in the same month, and negative when earlier.

Example (`months_between.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return months_between(Date{2026, 6, 12}, Date{2026, 6, 12});
}
```

Computes the signed calendar month difference between two identical `Date{2026, 6, 12}` values via `months_between(...)`, returning `0`. Because `day` is ignored, `months_between({2026, 7, 1}, {2026, 6, 30})` returns `1`.

```cpp
constexpr bool same_month(Date a, Date b);
```

Returns `a.year == b.year && a.month == b.month`, testing whether two dates belong to the same calendar year and month regardless of `day`. Used by calendar views to distinguish current-month days from leading and trailing outside days.

Example (`same_month.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return same_month(Date{2026, 6, 12}, Date{2026, 6, 12});
}
```

Tests whether two `Date{2026, 6, 12}` values share the same year and month via `same_month(...)`, returning `true`. Dates in June of different years (`2025` vs `2026`) return `false` because both `year` and `month` must match.

```cpp
constexpr Date start_of_month(Date d);
```

Returns `Date{d.year, d.month, 1}`, the first day of `d`'s calendar month. Does not check `d.valid()`, so callers should verify `d.valid()` beforehand when `d` may be unset.

Example (`start_of_month.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return start_of_month(Date{2026, 6, 12});
}
```

Returns the first day of June 2026 (`Date{2026, 6, 1}`) by calling `start_of_month(Date{2026, 6, 12})`. Calendar grids commonly combine `start_of_month` with `start_of_week` to find the top-left cell of a month view.

```cpp
constexpr Date end_of_month(Date d);
```

Returns `Date{d.year, d.month, (u16)days_in_month(d.year, d.month)}`, the last day of `d`'s calendar month (`28`, `29`, `30`, or `31` depending on month and leap year). Pass a valid `Date` because `d.valid()` is not checked.

Example (`end_of_month.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return end_of_month(Date{2026, 6, 12});
}
```

Returns the final day of June 2026 (`Date{2026, 6, 30}`) via `end_of_month(Date{2026, 6, 12})`. Leap-year February inputs such as `Date{2024, 2, 10}` return `Date{2024, 2, 29}` automatically through `days_in_month`.

```cpp
constexpr Date start_of_year(Date d);
```

Returns `Date{d.year, 1, 1}`, January 1st of `d.year`. Does not check `d.valid()`, so ensure `d` is a valid calendar date before calling; evaluates in constant time in `constexpr` contexts.

Example (`start_of_year.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return start_of_year(Date{2026, 6, 12});
}
```

Returns `Date{2026, 1, 1}` by calling `start_of_year(Date{2026, 6, 12})`. Useful for year-to-date range presets, annual calendar headers, or computing day offsets relative to the beginning of a calendar year.

```cpp
constexpr Date end_of_year(Date d);
```

Returns `Date{d.year, 12, 31}`, December 31st of `d.year`. Does not check `d.valid()`, so ensure `d` is a valid calendar date before calling; evaluates in constant time in `constexpr` contexts.

Example (`end_of_year.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return end_of_year(Date{2026, 6, 12});
}
```

Returns `Date{2026, 12, 31}` by calling `end_of_year(Date{2026, 6, 12})`. Pair with `start_of_year` to build a full-year `DateRange` covering every calendar day from January 1 through December 31 of `d.year`.

```cpp
constexpr Date start_of_week(Date d, u32 week_starts_on);
```

Returns the first day of `d`'s week when weeks begin on `week_starts_on` (`0` = Sunday through `6` = Saturday, reduced modulo `7`). Returns `Date{}` when `!d.valid()` or when stepping backward underflows `INT32_MIN`.

Example (`start_of_week.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return start_of_week(Date{2026, 6, 12}, 1);
}
```

Finds the Monday starting the week of `Date{2026, 6, 12}` (a Friday) via `start_of_week(Date{2026, 6, 12}, 1)`, returning `Date{2026, 6, 8}`. Pass `loc.week_starts_on` to match any locale's calendar row layout.

```cpp
constexpr Date end_of_week(Date d, u32 week_starts_on);
```

Returns the seventh and last day (`start_of_week + 6` days) of `d`'s week when weeks start on `week_starts_on` (`0` = Sunday through `6` = Saturday, reduced modulo `7`). Returns `Date{}` when `!d.valid()` or on `i32` year overflow.

Example (`end_of_week.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return end_of_week(Date{2026, 6, 12}, 1);
}
```

Finds the Sunday ending the Monday-started week of `Date{2026, 6, 12}` via `end_of_week(Date{2026, 6, 12}, 1)`, returning `Date{2026, 6, 14}`. Pair with `start_of_week` using the same `week_starts_on` value to obtain a complete 7-day range.

```cpp
constexpr u32 day_of_year(Date d);
```

Returns the 1-based ordinal day within `d.year` (`1` for January 1 through `365` or `366` for December 31), or `0` when `!d.valid()`. Computed in constant time from `day_number(d) - days_from_civil(d.year, 1, 1) + 1`.

Example (`day_of_year.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return day_of_year(Date{2026, 6, 12});
}
```

Computes the 1-based ordinal day number of `Date{2026, 6, 12}` within non-leap year `2026` via `day_of_year(Date{2026, 6, 12})`, returning `163`. Returns `0` cleanly when given an unset `Date{}`.

```cpp
constexpr u32 iso_week(Date d);
```

Returns the ISO 8601 week number (`1` to `52` or `53`) for `d`, where weeks start on Monday and week `1` contains the year's first Thursday (equivalently January 4). Returns `0` when `!d.valid()`. Dates in early January or late December can belong to week `52`/`53` of the prior year or week `1` of the next year.

Example (`iso_week.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return iso_week(Date{2026, 6, 12});
}
```

Computes the ISO 8601 week number for `Date{2026, 6, 12}` via `iso_week(Date{2026, 6, 12})`, returning `24`. Unlike `week_of_year`, `iso_week` fixes Monday start (`1`) and Thursday / January 4 rule (`4`) directly.

```cpp
constexpr i32 week_year(Date d, u32 week_starts_on, u32 first_week_contains_date);
```

Returns the calendar year to which `d`'s locale week belongs, where weeks start on `week_starts_on` (`0..6`) and week `1` is the week containing January `first_week_contains_date` (clamped to `1..7`; `1` for US, `4` for ISO/most of Europe). Returns `0` when `!d.valid()`, and clamps extreme boundary years to `[INT32_MIN, INT32_MAX]`.

Example (`week_year.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return week_year(Date{2026, 6, 12}, 1, 1);
}
```

Queries the week-numbering year of `Date{2026, 6, 12}` for Monday-start weeks where week `1` holds January 1 (`week_year(Date{2026, 6, 12}, 1, 1)`), returning `2026`. Near New Year boundaries, `week_year` can differ from `d.year` by plus or minus one.

```cpp
constexpr u32 week_of_year(Date d, u32 week_starts_on, u32 first_week_contains_date);
```

Returns the 1-based locale week number (`1` to `53`) of `d` inside `week_year(d, week_starts_on, first_week_contains_date)`, or `0` when `!d.valid()`. Clamps `first_week_contains_date` to `[1, 7]` (`loc.week_starts_on` and `loc.first_week_contains_date` supply locale defaults).

Example (`week_of_year.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return week_of_year(Date{2026, 6, 12}, 1, 1);
}
```

Computes the locale week number for `Date{2026, 6, 12}` with Monday start and January 1 in week `1` via `week_of_year(Date{2026, 6, 12}, 1, 1)`, returning `24`. Pass `loc.week_starts_on` and `loc.first_week_contains_date` to match a `DateLocale`.

```cpp
constexpr Date min_date(Date a, Date b);
```

Returns the chronologically earlier of `a` and `b` (`a < b ? a : b`, returning `b` when both keys are equal). Operates in `constexpr` contexts using `Date::operator<`; check `.valid()` first if either date may be unset.

Example (`min_date.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return min_date(Date{2026, 6, 12}, Date{2026, 6, 12});
}
```

Returns the earlier of two `Date{2026, 6, 12}` values via `min_date(...)`, yielding `Date{2026, 6, 12}`. Pair with `max_date` to normalize unordered range endpoints (`{min_date(a, b), max_date(a, b)}`) after a drag or two-click selection.

```cpp
constexpr Date max_date(Date a, Date b);
```

Returns the chronologically later of `a` and `b` (`a < b ? b : a`, returning `a` when both keys are equal). Operates in `constexpr` contexts using `Date::operator<`; verify `.valid()` before mixing optional dates with real dates.

Example (`max_date.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return max_date(Date{2026, 6, 12}, Date{2026, 6, 12});
}
```

Returns the later of two `Date{2026, 6, 12}` values via `max_date(...)`, yielding `Date{2026, 6, 12}`. Combine with `min_date` to clamp a candidate date into a closed `[min, max]` interval.

```cpp
constexpr bool date_parse_iso(Str s, Date* out);
```

Strict `constexpr` ISO 8601 calendar-date parser for `"yyyy-MM-dd"`: optional leading `-`, `4` to `10` year digits within `[INT32_MIN, INT32_MAX]`, then `-MM-DD` (two digits each), with no leading/trailing whitespace or extra characters. Validates `1 <= month <= 12` and `1 <= day <= days_in_month(year, month)`. Writes `*out` only when returning `true`; leaves `*out` unchanged on `false`.

Example (`date_parse_iso.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example(Date* out) {
  return date_parse_iso("Notes", out);
}
```

Calls `date_parse_iso("Notes", out)`, which returns `false` without modifying `*out` because `"Notes"` is not a strict `"yyyy-MM-dd"` ISO date. Valid strings like `"2026-06-12"` return `true` and populate `*out` with `Date{2026, 6, 12}`.

```cpp
inline Date date_today();
```

Returns today's calendar `Date` in the host's local time zone from the system clock (`time(nullptr)` with `localtime_s` on Windows and `localtime_r` on POSIX). Unlike the pure calendar math functions, `date_today` is runtime-only and depends on the system clock and local time-zone rules.

Example (`date_today.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example() {
  return date_today();
}
```

Reads the current local calendar date from the host OS via `date_today()` and returns it as a `Date`. In deterministic tests or snapshot captures, inject an explicit `Date` instead of calling `date_today()` directly.

```cpp
enum class Ordinal : u8 {
  English, Period, French, Degree
};
```

`enum class Ordinal : u8` selecting how `date_format` formats the `do` ordinal-day token: `English` (`1st`, `2nd`, `3rd`, `4th`, `11th`, `21st`), `Period` (`1.`, German), `French` (`1er`, `2e`), and `Degree` (`1` followed by U+00BA masculine ordinal indicator, Spanish).

Example (`type_Ordinal.inc`):

```cpp
#include "base/date.h"

using namespace iw;

constexpr auto example = Ordinal::English;
```

Declares `constexpr auto example = Ordinal::English`, selecting English ordinal day suffixes (`st`, `nd`, `rd`, `th`) for a custom `DateLocale::ordinal` field. Used by `date_format` whenever a pattern contains the `do` token.

```cpp
struct DateLocale {
  Str code;
  Str months[12];
  Str months_standalone[12];
  Str months_short[12];
  Str weekdays[7];
  Str weekdays_short[7];
  Str weekdays_min[7];
  u8 week_starts_on = 0;
  u8 first_week_contains_date = 1;
  bool year_first = false;
  Ordinal ordinal = Ordinal::English;
  Str date_full;
  Str date_long;
  Str date_medium;
  Str date_short;
  Str date_numeric;
};
```

Immutable locale data table driving calendar grids, `date_format`, and `date_parse`. Holds BCP 47 `code`, 12 month names (`months`, optional `months_standalone` which falls back to `months` when empty, and `months_short`), 7 weekday names starting from Sunday (`weekdays`, `weekdays_short`, `weekdays_min`), `week_starts_on` (`0` default), `first_week_contains_date` (`1` default), `year_first` (`false` default), `ordinal` (`Ordinal::English` default), and five date patterns (`date_full` for `PPPP`, `date_long` for `PPP`, `date_medium` for `PP`, `date_short` for `P`, and `date_numeric`).

Example (`type_DateLocale.inc`):

```cpp
#include "base/date.h"

using namespace iw;

const DateLocale& example() { return kLocaleDe; }
```

Returns a const reference to the built-in German locale `kLocaleDe` (`"de"`, Monday week start, `first_week_contains_date = 4`, `Ordinal::Period`, `"dd.MM.y"` short date). Pass any `DateLocale` reference to `date_format`, `date_parse`, or calendar components.

```cpp
DateLocale const kLocaleEnUS;
```

Built-in `inline constexpr DateLocale` for US English (`code = "en-US"`): Sunday week start (`0`), `first_week_contains_date = 1`, `Ordinal::English`, `date_short = "MM/dd/yyyy"`, `date_medium = "MMM d, y"`, `date_long = "MMMM do, y"`, `date_full = "EEEE, MMMM do, y"`, and `date_numeric = "M/d/y"`.

Example (`kLocaleEnUS.inc`):

```cpp
#include "base/date.h"

using namespace iw;

const DateLocale& example() { return kLocaleEnUS; }
```

Returns `const DateLocale&` referencing the built-in US English locale `kLocaleEnUS`. Because all five built-in locales are `inline constexpr` globals with static storage duration, returning a `const DateLocale&` never dangles or allocates.

```cpp
DateLocale const kLocaleEnGB;
```

Built-in `inline constexpr DateLocale` for British English (`code = "en-GB"`): Monday week start (`1`), `first_week_contains_date = 4` (ISO week rule), `Ordinal::English`, `date_short = "dd/MM/yyyy"`, `date_medium = "d MMM yyyy"`, `date_long = "d MMMM yyyy"`, `date_full = "EEEE d MMMM yyyy"`, and `date_numeric = "dd/MM/y"`.

Example (`kLocaleEnGB.inc`):

```cpp
#include "base/date.h"

using namespace iw;

const DateLocale& example() { return kLocaleEnGB; }
```

Returns `const DateLocale&` referencing the built-in British English locale `kLocaleEnGB`. Using `kLocaleEnGB` switches numeric `date_parse` and `P` formatting to day-first `dd/MM/yyyy` order and Monday-first calendar rows.

```cpp
DateLocale const kLocaleDe;
```

Built-in `inline constexpr DateLocale` for German (`code = "de"`): Monday week start (`1`), `first_week_contains_date = 4`, `Ordinal::Period`, German month and weekday names (UTF-8), `date_short = "dd.MM.y"`, `date_medium = "do MMM y"`, `date_long = "do MMMM y"`, `date_full = "EEEE, do MMMM y"`, and `date_numeric = "d.M.y"`.

Example: `type_DateLocale.inc`, above.

```cpp
DateLocale const kLocaleFr;
```

Built-in `inline constexpr DateLocale` for French (`code = "fr"`): Monday week start (`1`), `first_week_contains_date = 4`, `Ordinal::French`, lowercase UTF-8 French month and weekday names with standard abbreviations (`janv.`, `lun.`), `date_short = "dd/MM/y"`, `date_medium = "d MMM y"`, `date_long = "d MMMM y"`, `date_full = "EEEE d MMMM y"`, and `date_numeric = "dd/MM/y"`.

Example (`kLocaleFr.inc`):

```cpp
#include "base/date.h"

using namespace iw;

const DateLocale& example() { return kLocaleFr; }
```

Returns `const DateLocale&` referencing the built-in French locale `kLocaleFr`. Passes French month names, abbreviation dots (`janv.` or `janv`), and `1er` / `2e` ordinal suffixes into `date_format` and `date_parse`.

```cpp
DateLocale const kLocaleEs;
```

Built-in `inline constexpr DateLocale` for Spanish (`code = "es"`): Monday week start (`1`), `first_week_contains_date = 1`, `Ordinal::Degree`, lowercase UTF-8 Spanish month and weekday names, `date_short = "dd/MM/y"`, `date_medium = "d MMM y"`, `date_long = "d 'de' MMMM 'de' y"`, `date_full = "EEEE, d 'de' MMMM 'de' y"`, and `date_numeric = "d/M/y"`.

Example (`kLocaleEs.inc`):

```cpp
#include "base/date.h"

using namespace iw;

const DateLocale& example() { return kLocaleEs; }
```

Returns `const DateLocale&` referencing the built-in Spanish locale `kLocaleEs`. Includes quoted `"de"` literals in `date_long` and `date_full` that `date_format` prints verbatim and `date_parse` recognizes as allowed filler words.

```cpp
inline usize date_format(Date d, Str pattern, const DateLocale& loc, char* out, usize cap);
```

Allocation-free pattern formatter writing up to `cap` bytes into `out` (**not** null-terminated) and returning the full untruncated byte length (`0` when `!d.valid()`; return value `> cap` indicates truncation, and `cap == 0` measures required length). Supported tokens: `y`/`yy`/`yyyy` (year), `M`/`MM`/`MMM`/`MMMM`/`MMMMM+` (month number, short, full, initial), `L`.. (same using `months_standalone` when non-empty), `d`/`dd`/`do` (day and ordinal day), `E`..`EEEEEE+` and `c`.. (weekday short, full, initial, minimal), `P`/`PP`/`PPP`/`PPPP` (locale short/medium/long/full patterns expanded up to depth `2`), and `'literal'` quotes (`''` emits `'`); all other characters copy verbatim.

Example (`date_format.inc`):

```cpp
#include "base/date.h"

using namespace iw;

auto example(const DateLocale& loc, char* out) {
  return date_format(Date{2026, 6, 12}, "Notes", loc, out, 1);
}
```

Formats `Date{2026, 6, 12}` with pattern `"Notes"` into `out` with `cap = 1` via `date_format(...)`. Because none of `N`, `o`, `t`, `e`, `s` are date tokens, they copy literally: `'N'` is written into `out[0]` without a NUL terminator and `5` is returned, signaling truncation. Pass a real pattern like `"PPP"` and a larger buffer (for example `char buf[64]`) in application code.

```cpp
inline bool date_parse(Str s, const DateLocale& loc, Date* out);
```

Allocation-free localized date parser for human-typed input using `loc`. Trims leading and trailing ASCII spaces/tabs and accepts: exact 10-byte ISO `"yyyy-MM-dd"`, three numbers in `loc.date_short` day/month order or year-first (`yyyy/M/d`), or a locale month name (`months`, `months_short`, or `months_standalone`, ASCII case-insensitive with optional trailing `.` on abbreviations) plus a 1-2 digit day and 4-digit year in either order. Permits weekday names, ordinal suffixes (`st`, `nd`, `rd`, `th`, `er`, `e`, U+00BA), quoted literals from `date_long`/`date_full`, and spaces plus at most one separator (`,`, `/`, `.`, `-`) between tokens. Rejects non-4-digit years and invalid calendar days; writes `*out` only on `true`.

Example (`parse_local.inc`):

```cpp
#include "base/date.h"

using namespace iw;

bool example(Str entry, Date* date) { return date_parse(entry, kLocaleEnGB, date); }
```

Parses a user-entered string `entry` using British English conventions (`kLocaleEnGB`, day-first `dd/MM/yyyy` or English month names) via `date_parse(entry, kLocaleEnGB, date)`. On `true`, `*date` holds the validated `Date`; on `false`, `*date` is left untouched.
