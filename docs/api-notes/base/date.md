Proleptic Gregorian calendar dates without time-of-day or time-zone components, with `constexpr` arithmetic, ISO and locale week numbering, localized pattern formatting, and human-typed date parsing.

Everything except `date_today` is allocation-free and `constexpr` or `inline` over `Date{year, month, day}`, where `Date{}` (`month == 0`) represents an unset optional date. Day numbers count signed days since `1970-01-01`, month and year steps clamp overflowing days to the target month's last day (`2025-01-31 + 1 month` yields `2025-02-28`), and five built-in `DateLocale` constants (`kLocaleEnUS`, `kLocaleEnGB`, `kLocaleDe`, `kLocaleFr`, `kLocaleEs`) drive `date_format` and `date_parse`.

Public signatures share `u8`, `u16`, `u32`, `i32`, `i64`, and `usize` (`base/core.h`) plus `Str` (`base/str.h`).

## Date

Proleptic Gregorian calendar date storing `i32 year = 0`, `u16 month = 0` (`1..12`), and `u16 day = 0` (`1..31`). A default-constructed `Date{}` has `month == 0` and acts as the unset sentinel (`valid() == false`). All six comparison operators compare `key()`, giving chronological ordering for valid dates and sorting `Date{}` by key `0`.

## type_Date.inc

Computes the day of the week for `Date{2026, 6, 12}` via `weekday(Date{2026, 6, 12})`, returning `5` (Friday, where `0` is Sunday through `6` for Saturday). Demonstrates aggregate-initializing `Date` in `{year, month, day}` order and passing it directly to a `constexpr` calendar query.

## Date::valid

Returns `month != 0`, distinguishing a set calendar date from the unset `Date{}` sentinel. Note that `valid()` does not validate `month <= 12` or `day <= days_in_month(year, month)`: callers constructing dates from untrusted fields should validate with `days_in_month`, `date_parse_iso`, or `date_parse`.

## Date_valid.inc

Checks whether a `const Date&` is populated rather than default-constructed `Date{}` by calling `self.valid()`. Calendar components use `valid()` to detect unset optional dates and empty range endpoints before formatting or performing date arithmetic.

## Date::key

Packs `(i64)year * 512 + month * 32 + day` into a single `i64` that preserves chronological ordering for every valid calendar date (`month` in `1..12`, `day` in `1..31`). Used internally by all six `Date` comparison operators and handy as a compact sortable or hashable map key.

## Date_key.inc

Extracts the packed chronological integer key of `const Date& self` via `self.key()`. Because `key()` multiplies `year` by `512` and `month` by `32`, two valid dates satisfy `a < b` if and only if `a.key() < b.key()`.

## Date::operator==

Returns `key() == o.key()`, checking whether two dates share the same packed key (identical `year`, `month`, and `day` for valid calendar dates). Evaluates in `constexpr` contexts without converting to civil day numbers.

## Date_operator.inc

Compares `const Date& self` for equality against `Date{2026, 6, 12}` using `self.operator==(Date{2026, 6, 12})`. Returns `true` when both dates have equal packed keys (for valid dates, matching year, month, and day) and `false` otherwise.

## Date::operator!=

Returns `key() != o.key()`, the logical negation of `operator==`. Useful in `constexpr` assertions, date-picker selection checks, and change detection where an unset `Date{}` must differ from any valid date.

## Date_operator2.inc

Tests whether `const Date& self` differs from `Date{2026, 6, 12}` by calling `self.operator!=(Date{2026, 6, 12})`. Because `Date{}` has key `0` while `Date{2026, 6, 12}` has a positive key, an unset date always compares unequal to any positive-year valid date.

## Date::operator<

Returns `key() < o.key()`, ordering valid dates strictly chronologically across all `i32` years without invoking `days_from_civil`. Safe in `constexpr` contexts and used by `min_date` and `max_date`.

## Date_operator3.inc

Tests whether `const Date& self` precedes `Date{2026, 6, 12}` via `self.operator<(Date{2026, 6, 12})`. Remember to check `valid()` before comparing an optional date against a real date so unset `Date{}` (key `0`) is not mistaken for an ancient date.

## Date::operator<=

Returns `key() <= o.key()`, checking whether `*this` is chronologically earlier than or equal to `o` for valid calendar dates. Commonly used to test inclusive range bounds (`d >= range.from && d <= range.to`).

## Date_operator4.inc

Checks whether `const Date& self` is on or before `Date{2026, 6, 12}` using `self.operator<=(Date{2026, 6, 12})`. Both operands compare via their `i64` packed `key()`, avoiding division or calendar conversion overhead inside tight calendar-grid loops.

## Date::operator>

Returns `key() > o.key()`, checking whether `*this` is chronologically strictly after `o` for valid calendar dates. Evaluates in a single 64-bit integer comparison in both runtime and `constexpr` code.

## Date_operator5.inc

Tests whether `const Date& self` falls strictly after `Date{2026, 6, 12}` via `self.operator>(Date{2026, 6, 12})`. Useful for validating range constraints (`to > from`) or disabling future calendar cells past a maximum selectable date.

## Date::operator>=

Returns `key() >= o.key()`, checking whether `*this` falls on or after `o` chronologically for valid calendar dates. Pair with `operator<=` to test closed `[from, to]` intervals cleanly.

## Date_operator6.inc

Tests whether `const Date& self` falls on or after `Date{2026, 6, 12}` using `self.operator>=(Date{2026, 6, 12})`. Verify `self.valid()` first if `self` can be an unset optional date whose `key()` is `0`.

## DateRange

Inclusive pair of calendar dates `{Date from, to;}` with `operator==` and `operator!=`. Conventionally `from <= to` when both endpoints are valid; `to` (or both endpoints) may remain unset (`Date{}`) while a user is mid-selection in a calendar range picker.

## type_DateRange.inc

Compares `const DateRange& self` against a default-constructed empty `DateRange{}` via `self.operator==(DateRange{})`. Returns `true` only when both `self.from` and `self.to` have the same key as `Date{}` (`0`), cleanly detecting an unselected range.

## DateRange::operator==

Returns `from == o.from && to == o.to`, comparing both endpoints by `Date::operator==`. Works in `constexpr` contexts and lets UI state compare previous and next range selections in one expression.

## DateRange::operator!=

Returns `!(*this == o)`, evaluating to `true` whenever either `from` or `to` differs between the two ranges. Used to detect range changes when updating controlled calendar pickers.

## DateRange_operator2.inc

Tests whether `const DateRange& self` differs from an empty `DateRange{}` via `self.operator!=(DateRange{})`. Evaluates to `true` as soon as either `from` or `to` is set to a non-zero date key.

## is_leap_year

Returns `true` if proleptic Gregorian year `y` is a leap year: `(y % 4 == 0 && y % 100 != 0) || y % 400 == 0`. Follows astronomical year numbering where year `0` (1 BCE) is divisible by `400` and therefore a leap year.

## is_leap_year.inc

Checks whether proleptic Gregorian year `1` is a leap year via `is_leap_year(1)`, returning `false`. Years like `2000` and `2024` return `true`, whereas century years not divisible by `400` such as `1900` and `2100` return `false`.

## days_in_month

Returns the number of days (`28`, `29`, `30`, or `31`) in month `m` (`1..12`) of proleptic Gregorian year `y`, returning `29` for February in leap years. Callers must pass `m` in `1..12`, because `(m - 1) % 12` wraps out-of-range values without clamping.

## days_in_month.inc

Queries the length of January in year `1` via `days_in_month(1, 1)`, returning `31`. Always pass 1-based months `1..12` (so February is `2`, returning `29` in leap years like `2024` and `28` otherwise).

## days_from_civil

Converts a proleptic Gregorian civil date `(y, m, d)` into a signed 64-bit count of days since `1970-01-01` (`0` for `1970-01-01`, negative for earlier dates). Uses an `i64` year parameter and return value so every `i32` `Date::year` maps without overflow.

## days_from_civil.inc

Computes the signed civil day number for `0001-01-01` via `days_from_civil(1, 1, 1)`, returning `-719162` (days before the `1970-01-01` epoch). Pair with `civil_from_days` to perform exact multi-decade day offsets in `i64` arithmetic.

## civil_from_days

Inverse of `days_from_civil`: converts a signed day count `z` since `1970-01-01` back into a `Date`. Returns an invalid `Date{}` if `z` lies outside `[days_from_civil(INT32_MIN, 1, 1), days_from_civil(INT32_MAX, 12, 31)]`, preventing `i32` year overflow.

## civil_from_days.inc

Converts day number `1` back to a calendar date via `civil_from_days(1)`, returning `Date{1970, 1, 2}` (one day after the `1970-01-01` epoch). Check `.valid()` on the result whenever `z` may exceed the `i32` year bounds.

## day_number

Convenience wrapper returning `days_from_civil(d.year, d.month, d.day)`, the signed 64-bit day count since `1970-01-01`. Callers should pass a valid `Date` (`d.valid()`); used internally by `weekday`, `add_days`, `days_between`, and week calculations.

## day_number.inc

Converts `Date{2026, 6, 12}` into its signed day offset from `1970-01-01` via `day_number(Date{2026, 6, 12})`, returning `20616`. Subtracting two `day_number` values yields the exact signed number of calendar days between them.

## weekday

Returns the day of the week for `d` as `0` (Sunday) through `6` (Saturday), computed from `day_number(d)` across both negative and positive day numbers (`1970-01-01` is `4`, Thursday). Pass a valid `Date` because invalid `month == 0` inputs are not checked.

## add_days

Returns `d` shifted forward (or backward for negative `n`) by `n` calendar days via `civil_from_days(day_number(d) + (i64)n)`. Returns an invalid `Date{}` when `!d.valid()` or when the shifted date falls outside `i32` year bounds.

## add_days.inc

Advances `Date{2026, 6, 12}` by `1` day via `add_days(Date{2026, 6, 12}, 1)`, returning `Date{2026, 6, 13}`. Pass negative offsets to step backward across month or year boundaries automatically, and verify `.valid()` if extreme offsets could overflow `i32` years.

## add_weeks

Returns `d` shifted by `(i64)n * 7` calendar days. Returns an invalid `Date{}` if `!d.valid()` or if the resulting date overflows the `i32` year range, preserving the weekday whenever the result is valid.

## add_weeks.inc

Steps `Date{2026, 6, 12}` forward by `1` week (`7` days) via `add_weeks(Date{2026, 6, 12}, 1)`, returning `Date{2026, 6, 19}`. Equivalent to `add_days(d, n * 7)` without risk of `i32` multiplication overflow because `n` is widened to `i64` first.

## add_months

Returns `d` shifted by `n` calendar months, clamping `day` to the target month's last day when the target month is shorter (for example, `2025-01-31` plus `1` month yields `2025-02-28`). Returns `Date{}` when `!d.valid()` or if the target year falls outside `[INT32_MIN, INT32_MAX]`.

## add_months.inc

Advances `Date{2026, 6, 12}` by `1` month via `add_months(Date{2026, 6, 12}, 1)`, returning `Date{2026, 7, 12}`. When starting from a month-end day such as `31`, `add_months` clamps smoothly to `28`, `29`, or `30` instead of rolling into the next month.

## add_years

Returns `d` shifted by `n` calendar years by delegating to `add_months_i64(d, (i64)n * 12)`. Clamps February 29 to February 28 when landing in a non-leap year, and returns `Date{}` when `!d.valid()` or when the target year overflows `i32`.

## add_years.inc

Advances `Date{2026, 6, 12}` by `1` year via `add_years(Date{2026, 6, 12}, 1)`, returning `Date{2027, 6, 12}`. Leap-day inputs like `Date{2024, 2, 29}` plus `1` year clamp cleanly to `Date{2025, 2, 28}` via the shared month-addition rule.

## days_between

Returns `day_number(a) - day_number(b)`, the signed number of calendar days from `b` to `a`. Positive when `a > b`, `0` when equal, and negative when `a < b`; note the `a - b` argument order. Both arguments must be valid dates.

## days_between.inc

Computes the signed day difference from `Date{2026, 6, 12}` to itself via `days_between(Date{2026, 6, 12}, Date{2026, 6, 12})`, returning `0`. Remember that `days_between(a, b)` evaluates `a - b`, so pass the later date first for a positive count.

## months_between

Returns `((i64)a.year - b.year) * 12 + ((i32)a.month - (i32)b.month)`, the signed calendar month difference from `b` to `a`, ignoring `day` components. Positive when `a` is in a later month than `b`, `0` in the same month, and negative when earlier.

## months_between.inc

Computes the signed calendar month difference between two identical `Date{2026, 6, 12}` values via `months_between(...)`, returning `0`. Because `day` is ignored, `months_between({2026, 7, 1}, {2026, 6, 30})` returns `1`.

## same_month

Returns `a.year == b.year && a.month == b.month`, testing whether two dates belong to the same calendar year and month regardless of `day`. Used by calendar views to distinguish current-month days from leading and trailing outside days.

## same_month.inc

Tests whether two `Date{2026, 6, 12}` values share the same year and month via `same_month(...)`, returning `true`. Dates in June of different years (`2025` vs `2026`) return `false` because both `year` and `month` must match.

## start_of_month

Returns `Date{d.year, d.month, 1}`, the first day of `d`'s calendar month. Does not check `d.valid()`, so callers should verify `d.valid()` beforehand when `d` may be unset.

## start_of_month.inc

Returns the first day of June 2026 (`Date{2026, 6, 1}`) by calling `start_of_month(Date{2026, 6, 12})`. Calendar grids commonly combine `start_of_month` with `start_of_week` to find the top-left cell of a month view.

## end_of_month

Returns `Date{d.year, d.month, (u16)days_in_month(d.year, d.month)}`, the last day of `d`'s calendar month (`28`, `29`, `30`, or `31` depending on month and leap year). Pass a valid `Date` because `d.valid()` is not checked.

## end_of_month.inc

Returns the final day of June 2026 (`Date{2026, 6, 30}`) via `end_of_month(Date{2026, 6, 12})`. Leap-year February inputs such as `Date{2024, 2, 10}` return `Date{2024, 2, 29}` automatically through `days_in_month`.

## start_of_year

Returns `Date{d.year, 1, 1}`, January 1st of `d.year`. Does not check `d.valid()`, so ensure `d` is a valid calendar date before calling; evaluates in constant time in `constexpr` contexts.

## start_of_year.inc

Returns `Date{2026, 1, 1}` by calling `start_of_year(Date{2026, 6, 12})`. Useful for year-to-date range presets, annual calendar headers, or computing day offsets relative to the beginning of a calendar year.

## end_of_year

Returns `Date{d.year, 12, 31}`, December 31st of `d.year`. Does not check `d.valid()`, so ensure `d` is a valid calendar date before calling; evaluates in constant time in `constexpr` contexts.

## end_of_year.inc

Returns `Date{2026, 12, 31}` by calling `end_of_year(Date{2026, 6, 12})`. Pair with `start_of_year` to build a full-year `DateRange` covering every calendar day from January 1 through December 31 of `d.year`.

## start_of_week

Returns the first day of `d`'s week when weeks begin on `week_starts_on` (`0` = Sunday through `6` = Saturday, reduced modulo `7`). Returns `Date{}` when `!d.valid()` or when stepping backward underflows `INT32_MIN`.

## start_of_week.inc

Finds the Monday starting the week of `Date{2026, 6, 12}` (a Friday) via `start_of_week(Date{2026, 6, 12}, 1)`, returning `Date{2026, 6, 8}`. Pass `loc.week_starts_on` to match any locale's calendar row layout.

## end_of_week

Returns the seventh and last day (`start_of_week + 6` days) of `d`'s week when weeks start on `week_starts_on` (`0` = Sunday through `6` = Saturday, reduced modulo `7`). Returns `Date{}` when `!d.valid()` or on `i32` year overflow.

## end_of_week.inc

Finds the Sunday ending the Monday-started week of `Date{2026, 6, 12}` via `end_of_week(Date{2026, 6, 12}, 1)`, returning `Date{2026, 6, 14}`. Pair with `start_of_week` using the same `week_starts_on` value to obtain a complete 7-day range.

## day_of_year

Returns the 1-based ordinal day within `d.year` (`1` for January 1 through `365` or `366` for December 31), or `0` when `!d.valid()`. Computed in constant time from `day_number(d) - days_from_civil(d.year, 1, 1) + 1`.

## day_of_year.inc

Computes the 1-based ordinal day number of `Date{2026, 6, 12}` within non-leap year `2026` via `day_of_year(Date{2026, 6, 12})`, returning `163`. Returns `0` cleanly when given an unset `Date{}`.

## iso_week

Returns the ISO 8601 week number (`1` to `52` or `53`) for `d`, where weeks start on Monday and week `1` contains the year's first Thursday (equivalently January 4). Returns `0` when `!d.valid()`. Dates in early January or late December can belong to week `52`/`53` of the prior year or week `1` of the next year.

## iso_week.inc

Computes the ISO 8601 week number for `Date{2026, 6, 12}` via `iso_week(Date{2026, 6, 12})`, returning `24`. Unlike `week_of_year`, `iso_week` fixes Monday start (`1`) and Thursday / January 4 rule (`4`) directly.

## week_year

Returns the calendar year to which `d`'s locale week belongs, where weeks start on `week_starts_on` (`0..6`) and week `1` is the week containing January `first_week_contains_date` (clamped to `1..7`; `1` for US, `4` for ISO/most of Europe). Returns `0` when `!d.valid()`, and clamps extreme boundary years to `[INT32_MIN, INT32_MAX]`.

## week_year.inc

Queries the week-numbering year of `Date{2026, 6, 12}` for Monday-start weeks where week `1` holds January 1 (`week_year(Date{2026, 6, 12}, 1, 1)`), returning `2026`. Near New Year boundaries, `week_year` can differ from `d.year` by plus or minus one.

## week_of_year

Returns the 1-based locale week number (`1` to `53`) of `d` inside `week_year(d, week_starts_on, first_week_contains_date)`, or `0` when `!d.valid()`. Clamps `first_week_contains_date` to `[1, 7]` (`loc.week_starts_on` and `loc.first_week_contains_date` supply locale defaults).

## week_of_year.inc

Computes the locale week number for `Date{2026, 6, 12}` with Monday start and January 1 in week `1` via `week_of_year(Date{2026, 6, 12}, 1, 1)`, returning `24`. Pass `loc.week_starts_on` and `loc.first_week_contains_date` to match a `DateLocale`.

## min_date

Returns the chronologically earlier of `a` and `b` (`a < b ? a : b`, returning `b` when both keys are equal). Operates in `constexpr` contexts using `Date::operator<`; check `.valid()` first if either date may be unset.

## min_date.inc

Returns the earlier of two `Date{2026, 6, 12}` values via `min_date(...)`, yielding `Date{2026, 6, 12}`. Pair with `max_date` to normalize unordered range endpoints (`{min_date(a, b), max_date(a, b)}`) after a drag or two-click selection.

## max_date

Returns the chronologically later of `a` and `b` (`a < b ? b : a`, returning `a` when both keys are equal). Operates in `constexpr` contexts using `Date::operator<`; verify `.valid()` before mixing optional dates with real dates.

## max_date.inc

Returns the later of two `Date{2026, 6, 12}` values via `max_date(...)`, yielding `Date{2026, 6, 12}`. Combine with `min_date` to clamp a candidate date into a closed `[min, max]` interval.

## date_parse_iso

Strict `constexpr` ISO 8601 calendar-date parser for `"yyyy-MM-dd"`: optional leading `-`, `4` to `10` year digits within `[INT32_MIN, INT32_MAX]`, then `-MM-DD` (two digits each), with no leading/trailing whitespace or extra characters. Validates `1 <= month <= 12` and `1 <= day <= days_in_month(year, month)`. Writes `*out` only when returning `true`; leaves `*out` unchanged on `false`.

## date_parse_iso.inc

Calls `date_parse_iso("Notes", out)`, which returns `false` without modifying `*out` because `"Notes"` is not a strict `"yyyy-MM-dd"` ISO date. Valid strings like `"2026-06-12"` return `true` and populate `*out` with `Date{2026, 6, 12}`.

## date_today

Returns today's calendar `Date` in the host's local time zone from the system clock (`time(nullptr)` with `localtime_s` on Windows and `localtime_r` on POSIX). Unlike the pure calendar math functions, `date_today` is runtime-only and depends on the system clock and local time-zone rules.

## date_today.inc

Reads the current local calendar date from the host OS via `date_today()` and returns it as a `Date`. In deterministic tests or snapshot captures, inject an explicit `Date` instead of calling `date_today()` directly.

## Ordinal

`enum class Ordinal : u8` selecting how `date_format` formats the `do` ordinal-day token: `English` (`1st`, `2nd`, `3rd`, `4th`, `11th`, `21st`), `Period` (`1.`, German), `French` (`1er`, `2e`), and `Degree` (`1` followed by U+00BA masculine ordinal indicator, Spanish).

## type_Ordinal.inc

Declares `constexpr auto example = Ordinal::English`, selecting English ordinal day suffixes (`st`, `nd`, `rd`, `th`) for a custom `DateLocale::ordinal` field. Used by `date_format` whenever a pattern contains the `do` token.

## DateLocale

Immutable locale data table driving calendar grids, `date_format`, and `date_parse`. Holds BCP 47 `code`, 12 month names (`months`, optional `months_standalone` which falls back to `months` when empty, and `months_short`), 7 weekday names starting from Sunday (`weekdays`, `weekdays_short`, `weekdays_min`), `week_starts_on` (`0` default), `first_week_contains_date` (`1` default), `year_first` (`false` default), `ordinal` (`Ordinal::English` default), and five date patterns (`date_full` for `PPPP`, `date_long` for `PPP`, `date_medium` for `PP`, `date_short` for `P`, and `date_numeric`).

## type_DateLocale.inc

Returns a const reference to the built-in German locale `kLocaleDe` (`"de"`, Monday week start, `first_week_contains_date = 4`, `Ordinal::Period`, `"dd.MM.y"` short date). Pass any `DateLocale` reference to `date_format`, `date_parse`, or calendar components.

## kLocaleEnUS

Built-in `inline constexpr DateLocale` for US English (`code = "en-US"`): Sunday week start (`0`), `first_week_contains_date = 1`, `Ordinal::English`, `date_short = "MM/dd/yyyy"`, `date_medium = "MMM d, y"`, `date_long = "MMMM do, y"`, `date_full = "EEEE, MMMM do, y"`, and `date_numeric = "M/d/y"`.

## kLocaleEnUS.inc

Returns `const DateLocale&` referencing the built-in US English locale `kLocaleEnUS`. Because all five built-in locales are `inline constexpr` globals with static storage duration, returning a `const DateLocale&` never dangles or allocates.

## kLocaleEnGB

Built-in `inline constexpr DateLocale` for British English (`code = "en-GB"`): Monday week start (`1`), `first_week_contains_date = 4` (ISO week rule), `Ordinal::English`, `date_short = "dd/MM/yyyy"`, `date_medium = "d MMM yyyy"`, `date_long = "d MMMM yyyy"`, `date_full = "EEEE d MMMM yyyy"`, and `date_numeric = "dd/MM/y"`.

## kLocaleEnGB.inc

Returns `const DateLocale&` referencing the built-in British English locale `kLocaleEnGB`. Using `kLocaleEnGB` switches numeric `date_parse` and `P` formatting to day-first `dd/MM/yyyy` order and Monday-first calendar rows.

## kLocaleDe

Built-in `inline constexpr DateLocale` for German (`code = "de"`): Monday week start (`1`), `first_week_contains_date = 4`, `Ordinal::Period`, German month and weekday names (UTF-8), `date_short = "dd.MM.y"`, `date_medium = "do MMM y"`, `date_long = "do MMMM y"`, `date_full = "EEEE, do MMMM y"`, and `date_numeric = "d.M.y"`.

## kLocaleFr

Built-in `inline constexpr DateLocale` for French (`code = "fr"`): Monday week start (`1`), `first_week_contains_date = 4`, `Ordinal::French`, lowercase UTF-8 French month and weekday names with standard abbreviations (`janv.`, `lun.`), `date_short = "dd/MM/y"`, `date_medium = "d MMM y"`, `date_long = "d MMMM y"`, `date_full = "EEEE d MMMM y"`, and `date_numeric = "dd/MM/y"`.

## kLocaleFr.inc

Returns `const DateLocale&` referencing the built-in French locale `kLocaleFr`. Passes French month names, abbreviation dots (`janv.` or `janv`), and `1er` / `2e` ordinal suffixes into `date_format` and `date_parse`.

## kLocaleEs

Built-in `inline constexpr DateLocale` for Spanish (`code = "es"`): Monday week start (`1`), `first_week_contains_date = 1`, `Ordinal::Degree`, lowercase UTF-8 Spanish month and weekday names, `date_short = "dd/MM/y"`, `date_medium = "d MMM y"`, `date_long = "d 'de' MMMM 'de' y"`, `date_full = "EEEE, d 'de' MMMM 'de' y"`, and `date_numeric = "d/M/y"`.

## kLocaleEs.inc

Returns `const DateLocale&` referencing the built-in Spanish locale `kLocaleEs`. Includes quoted `"de"` literals in `date_long` and `date_full` that `date_format` prints verbatim and `date_parse` recognizes as allowed filler words.

## date_format

Allocation-free pattern formatter writing up to `cap` bytes into `out` (**not** null-terminated) and returning the full untruncated byte length (`0` when `!d.valid()`; return value `> cap` indicates truncation, and `cap == 0` measures required length). Supported tokens: `y`/`yy`/`yyyy` (year), `M`/`MM`/`MMM`/`MMMM`/`MMMMM+` (month number, short, full, initial), `L`.. (same using `months_standalone` when non-empty), `d`/`dd`/`do` (day and ordinal day), `E`..`EEEEEE+` and `c`.. (weekday short, full, initial, minimal), `P`/`PP`/`PPP`/`PPPP` (locale short/medium/long/full patterns expanded up to depth `2`), and `'literal'` quotes (`''` emits `'`); all other characters copy verbatim.

## date_format.inc

Formats `Date{2026, 6, 12}` with pattern `"Notes"` into `out` with `cap = 1` via `date_format(...)`. Because none of `N`, `o`, `t`, `e`, `s` are date tokens, they copy literally: `'N'` is written into `out[0]` without a NUL terminator and `5` is returned, signaling truncation. Pass a real pattern like `"PPP"` and a larger buffer (for example `char buf[64]`) in application code.

## date_parse

Allocation-free localized date parser for human-typed input using `loc`. Trims leading and trailing ASCII spaces/tabs and accepts: exact 10-byte ISO `"yyyy-MM-dd"`, three numbers in `loc.date_short` day/month order or year-first (`yyyy/M/d`), or a locale month name (`months`, `months_short`, or `months_standalone`, ASCII case-insensitive with optional trailing `.` on abbreviations) plus a 1-2 digit day and 4-digit year in either order. Permits weekday names, ordinal suffixes (`st`, `nd`, `rd`, `th`, `er`, `e`, U+00BA), quoted literals from `date_long`/`date_full`, and spaces plus at most one separator (`,`, `/`, `.`, `-`) between tokens. Rejects non-4-digit years and invalid calendar days; writes `*out` only on `true`.

## parse_local.inc

Parses a user-entered string `entry` using British English conventions (`kLocaleEnGB`, day-first `dd/MM/yyyy` or English month names) via `date_parse(entry, kLocaleEnGB, date)`. On `true`, `*date` holds the validated `Date`; on `false`, `*date` is left untouched.
