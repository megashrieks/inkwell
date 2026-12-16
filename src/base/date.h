#pragma once
// Calendar dates: the proleptic Gregorian calendar without a time of day or a time zone, and the
// arithmetic calendars need (calendar's date-fns calls): day numbers, weekdays, steps by
// days, weeks, months and years (month and year steps clamp the day: Jan 31 + 1 month is Feb 28),
// weeks starting on any weekday, week numbers (ISO 8601 and locale weeks), today's date in the local
// time zone, and formatting with date-fns style patterns ("PPP", "LLLL y", "yyyy-MM-dd") in a
// handful of locales.
//
//   Date d = {2025, 6, 12};
//   add_months(d, 1);                                  // 2025-07-12
//   weekday(d);                                        // 4 (Thursday; 0 is Sunday)
//   char buf[64];
//   date_format(d, "PPP", kLocaleEnUS, buf, sizeof buf);  // "June 12th, 2025"
//
// Day numbers count days since 1970-01-01 (negative before), with the civil conversions from Howard
// Hinnant's public domain date algorithms. Everything is constexpr or allocation free.
#include "base/str.h"

#include <time.h>

namespace iw {

// A calendar date. Date{} (month 0) is "no date": the unset value of optional dates.
struct Date {
  i32 year = 0;
  u16 month = 0;  // 1..12
  u16 day = 0;    // 1..31
  constexpr bool valid() const { return month != 0; }
  constexpr i64 key() const { return (i64)year * 512 + month * 32 + day; }
  constexpr bool operator==(const Date& o) const { return key() == o.key(); }
  constexpr bool operator!=(const Date& o) const { return key() != o.key(); }
  constexpr bool operator<(const Date& o) const { return key() < o.key(); }
  constexpr bool operator<=(const Date& o) const { return key() <= o.key(); }
  constexpr bool operator>(const Date& o) const { return key() > o.key(); }
  constexpr bool operator>=(const Date& o) const { return key() >= o.key(); }
};

// Two dates, from <= to when both are set; to may be unset (a range being picked).
struct DateRange {
  Date from, to;
  constexpr bool operator==(const DateRange& o) const { return from == o.from && to == o.to; }
  constexpr bool operator!=(const DateRange& o) const { return !(*this == o); }
};

constexpr bool is_leap_year(i32 y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

constexpr u32 days_in_month(i32 y, u32 m) {
  constexpr u8 kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return m == 2 && is_leap_year(y) ? 29 : kDays[(m - 1) % 12];
}

// Days since 1970-01-01. A 64-bit day number covers every signed 32-bit Date year.
constexpr i64 days_from_civil(i64 y, u32 m, u32 d) {
  y -= m <= 2;
  i64 era = (y >= 0 ? y : y - 399) / 400;
  u32 yoe = (u32)(y - era * 400);
  u32 mp = m > 2 ? m - 3 : m + 9;
  u32 doy = (153 * mp + 2) / 5 + d - 1;
  u32 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (i32)doe - 719468;
}

constexpr Date civil_from_days(i64 z) {
  if (z < days_from_civil(INT32_MIN, 1, 1) || z > days_from_civil(INT32_MAX, 12, 31)) return {};
  z += 719468;
  i64 era = (z >= 0 ? z : z - 146096) / 146097;
  u32 doe = (u32)(z - era * 146097);
  u32 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  i64 y = yoe + era * 400;
  u32 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  u32 mp = (5 * doy + 2) / 153;
  u32 d = doy - (153 * mp + 2) / 5 + 1;
  u32 m = mp < 10 ? mp + 3 : mp - 9;
  return Date{(i32)(y + (m <= 2)), (u16)m, (u16)d};
}

constexpr i64 day_number(Date d) { return days_from_civil(d.year, d.month, d.day); }

namespace date_detail {

constexpr u32 weekday_from_days(i64 z) { return (u32)(z >= -4 ? (z + 4) % 7 : (z + 5) % 7 + 6); }

constexpr i64 start_of_week_days(i64 z, u32 week_starts_on) {
  return z - (i64)((weekday_from_days(z) + 7 - week_starts_on % 7) % 7);
}

constexpr Date add_months_i64(Date d, i64 n) {
  if (!d.valid()) return {};
  i64 total = (i64)d.year * 12 + (d.month - 1) + n;
  i64 y = total >= 0 ? total / 12 : -((-total + 11) / 12);
  if (y < INT32_MIN || y > INT32_MAX) return {};
  u32 m = (u32)(total - y * 12) + 1;
  u32 dim = days_in_month((i32)y, m);
  return Date{(i32)y, (u16)m, (u16)(d.day < dim ? d.day : dim)};
}

constexpr i64 week_year_i64(Date d, u32 week_starts_on, u32 first_week_contains_date) {
  u32 fwcd = first_week_contains_date < 1 ? 1 : first_week_contains_date > 7 ? 7 : first_week_contains_date;
  i64 z = day_number(d);
  i64 y = d.year;
  if (z >= start_of_week_days(days_from_civil(y + 1, 1, fwcd), week_starts_on)) return y + 1;
  if (z >= start_of_week_days(days_from_civil(y, 1, fwcd), week_starts_on)) return y;
  return y - 1;
}

}  // namespace date_detail

// 0: Sunday .. 6: Saturday.
constexpr u32 weekday(Date d) { return date_detail::weekday_from_days(day_number(d)); }

constexpr Date add_days(Date d, i32 n) { return d.valid() ? civil_from_days(day_number(d) + (i64)n) : Date{}; }
constexpr Date add_weeks(Date d, i32 n) { return d.valid() ? civil_from_days(day_number(d) + (i64)n * 7) : Date{}; }

// The same day n months later, or the month's last day when it is shorter (date-fns addMonths).
constexpr Date add_months(Date d, i32 n) { return date_detail::add_months_i64(d, n); }
constexpr Date add_years(Date d, i32 n) { return date_detail::add_months_i64(d, (i64)n * 12); }

// Calendar days and months from b to a (date-fns differenceInCalendarDays / Months).
constexpr i64 days_between(Date a, Date b) { return day_number(a) - day_number(b); }
constexpr i64 months_between(Date a, Date b) { return ((i64)a.year - b.year) * 12 + ((i32)a.month - (i32)b.month); }

constexpr bool same_month(Date a, Date b) { return a.year == b.year && a.month == b.month; }

constexpr Date start_of_month(Date d) { return Date{d.year, d.month, 1}; }
constexpr Date end_of_month(Date d) { return Date{d.year, d.month, (u16)days_in_month(d.year, d.month)}; }
constexpr Date start_of_year(Date d) { return Date{d.year, 1, 1}; }
constexpr Date end_of_year(Date d) { return Date{d.year, 12, 31}; }

// The first (last) day of d's week, weeks starting on week_starts_on (0: Sunday .. 6: Saturday).
constexpr Date start_of_week(Date d, u32 week_starts_on) {
  return d.valid() ? civil_from_days(date_detail::start_of_week_days(day_number(d), week_starts_on)) : Date{};
}
constexpr Date end_of_week(Date d, u32 week_starts_on) {
  return d.valid() ? civil_from_days(date_detail::start_of_week_days(day_number(d), week_starts_on) + 6) : Date{};
}

constexpr u32 day_of_year(Date d) { return d.valid() ? (u32)(day_number(d) - days_from_civil(d.year, 1, 1)) + 1 : 0; }

// ISO 8601 week number (weeks start on Monday; week 1 holds the year's first Thursday).
constexpr u32 iso_week(Date d) {
  if (!d.valid()) return 0;
  i64 z = day_number(d);
  u32 wd = date_detail::weekday_from_days(z);
  i64 thu = z + (4 - (i64)(wd ? wd : 7));
  i64 y = d.year;
  if (thu >= days_from_civil(y + 1, 1, 1)) y++;
  else if (thu < days_from_civil(y, 1, 1)) y--;
  return (u32)((thu - days_from_civil(y, 1, 1)) / 7) + 1;
}

// The year d's locale week belongs to, and the week number (date-fns getWeekYear / getWeek): weeks
// start on week_starts_on, and week 1 is the one holding January first_week_contains_date (1: the
// week of January 1st, US; 4: the ISO-like rule of most of Europe).
constexpr i32 week_year(Date d, u32 week_starts_on, u32 first_week_contains_date) {
  if (!d.valid()) return 0;
  i64 y = date_detail::week_year_i64(d, week_starts_on, first_week_contains_date);
  return y < INT32_MIN ? INT32_MIN : y > INT32_MAX ? INT32_MAX : (i32)y;
}
constexpr u32 week_of_year(Date d, u32 week_starts_on, u32 first_week_contains_date) {
  if (!d.valid()) return 0;
  u32 fwcd = first_week_contains_date < 1 ? 1 : first_week_contains_date > 7 ? 7 : first_week_contains_date;
  i64 wy = date_detail::week_year_i64(d, week_starts_on, fwcd);
  i64 first = date_detail::start_of_week_days(days_from_civil(wy, 1, fwcd), week_starts_on);
  i64 cur = date_detail::start_of_week_days(day_number(d), week_starts_on);
  return (u32)((cur - first) / 7) + 1;
}

constexpr Date min_date(Date a, Date b) { return a < b ? a : b; }
constexpr Date max_date(Date a, Date b) { return a < b ? b : a; }

// A date written "yyyy-MM-dd" (ISO 8601 calendar date, what "yyyy-MM-dd" formats): false for
// anything else, including days the month does not have.
constexpr bool date_parse_iso(Str s, Date* out) {
  usize i = 0;
  bool neg = s.len() && s[0] == '-';
  if (neg) i++;
  i64 y = 0;
  usize digits = 0;
  while (i < s.len() && s[i] >= '0' && s[i] <= '9' && digits < 10) y = y * 10 + (s[i++] - '0'), digits++;
  if (digits < 4) return false;
  u32 md[2] = {0, 0};
  for (u32 k = 0; k < 2; k++) {
    if (i + 3 > s.len() || s[i] != '-' || s[i + 1] < '0' || s[i + 1] > '9' || s[i + 2] < '0' || s[i + 2] > '9') return false;
    md[k] = (u32)(s[i + 1] - '0') * 10 + (u32)(s[i + 2] - '0');
    i += 3;
  }
  if (i != s.len() || md[0] < 1 || md[0] > 12) return false;
  i64 signed_y = neg ? -y : y;
  if (signed_y < INT32_MIN || signed_y > INT32_MAX) return false;
  i32 year = (i32)signed_y;
  if (md[1] < 1 || md[1] > days_in_month(year, md[0])) return false;
  *out = Date{year, (u16)md[0], (u16)md[1]};
  return true;
}

// Today in the local time zone (the system clock).
inline Date date_today() {
  time_t t = time(nullptr);
  struct tm lt = {};
#if IW_OS_WINDOWS
  localtime_s(&lt, &t);
#else
  localtime_r(&t, &lt);
#endif
  return Date{lt.tm_year + 1900, (u16)(lt.tm_mon + 1), (u16)lt.tm_mday};
}

// ---------------------------------------------------------------------------------------------
// Locales

enum class Ordinal : u8 {
  English,  // 1st 2nd 3rd 4th 11th 21st
  Period,   // 1. (German)
  French,   // 1er 2e
  Degree,   // 1º (Spanish)
};

// Names and conventions of a locale (date-fns locale data): what calendars and date formats need.
struct DateLocale {
  Str code;                   // BCP 47 tag ("en-US")
  Str months[12];             // "MMMM": names in a date ("9 de junio")
  Str months_standalone[12];  // "LLLL": names on their own (a caption); empty: months
  Str months_short[12];       // "MMM" and "LLL"
  Str weekdays[7];            // "EEEE", from Sunday
  Str weekdays_short[7];      // "EEE"
  Str weekdays_min[7];        // "EEEEEE" (calendar column headers: "Su")
  u8 week_starts_on = 0;      // 0: Sunday .. 6: Saturday
  u8 first_week_contains_date = 1;
  bool year_first = false;    // month and year controls in the order year, month
  Ordinal ordinal = Ordinal::English;
  Str date_full;              // "PPPP"
  Str date_long;              // "PPP"
  Str date_medium;            // "PP"
  Str date_short;             // "P"
  Str date_numeric;           // a date as JavaScript's toLocaleDateString() writes it
};

inline constexpr DateLocale kLocaleEnUS = {
    .code = "en-US",
    .months = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October",
               "November", "December"},
    .months_short = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"},
    .weekdays = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"},
    .weekdays_short = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"},
    .weekdays_min = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"},
    .week_starts_on = 0,
    .first_week_contains_date = 1,
    .date_full = "EEEE, MMMM do, y",
    .date_long = "MMMM do, y",
    .date_medium = "MMM d, y",
    .date_short = "MM/dd/yyyy",
    .date_numeric = "M/d/y",
};

inline constexpr DateLocale kLocaleEnGB = {
    .code = "en-GB",
    .months = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October",
               "November", "December"},
    .months_short = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"},
    .weekdays = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"},
    .weekdays_short = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"},
    .weekdays_min = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"},
    .week_starts_on = 1,
    .first_week_contains_date = 4,
    .date_full = "EEEE d MMMM yyyy",
    .date_long = "d MMMM yyyy",
    .date_medium = "d MMM yyyy",
    .date_short = "dd/MM/yyyy",
    .date_numeric = "dd/MM/y",
};

inline constexpr DateLocale kLocaleDe = {
    .code = "de",
    .months = {"Januar", "Februar", "M\u00e4rz", "April", "Mai", "Juni", "Juli", "August", "September", "Oktober",
               "November", "Dezember"},
    .months_short = {"Jan", "Feb", "M\u00e4r", "Apr", "Mai", "Jun", "Jul", "Aug", "Sep", "Okt", "Nov", "Dez"},
    .weekdays = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"},
    .weekdays_short = {"So.", "Mo.", "Di.", "Mi.", "Do.", "Fr.", "Sa."},
    .weekdays_min = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"},
    .week_starts_on = 1,
    .first_week_contains_date = 4,
    .ordinal = Ordinal::Period,
    .date_full = "EEEE, do MMMM y",
    .date_long = "do MMMM y",
    .date_medium = "do MMM y",
    .date_short = "dd.MM.y",
    .date_numeric = "d.M.y",
};

inline constexpr DateLocale kLocaleFr = {
    .code = "fr",
    .months = {"janvier", "f\u00e9vrier", "mars", "avril", "mai", "juin", "juillet", "ao\u00fbt", "septembre", "octobre",
               "novembre", "d\u00e9cembre"},
    .months_short = {"janv.", "f\u00e9vr.", "mars", "avr.", "mai", "juin", "juil.", "ao\u00fbt", "sept.", "oct.", "nov.",
                     "d\u00e9c."},
    .weekdays = {"dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi"},
    .weekdays_short = {"dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam."},
    .weekdays_min = {"di", "lu", "ma", "me", "je", "ve", "sa"},
    .week_starts_on = 1,
    .first_week_contains_date = 4,
    .ordinal = Ordinal::French,
    .date_full = "EEEE d MMMM y",
    .date_long = "d MMMM y",
    .date_medium = "d MMM y",
    .date_short = "dd/MM/y",
    .date_numeric = "dd/MM/y",
};

inline constexpr DateLocale kLocaleEs = {
    .code = "es",
    .months = {"enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto", "septiembre", "octubre",
               "noviembre", "diciembre"},
    .months_short = {"ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sept", "oct", "nov", "dic"},
    .weekdays = {"domingo", "lunes", "martes", "mi\u00e9rcoles", "jueves", "viernes", "s\u00e1bado"},
    .weekdays_short = {"dom", "lun", "mar", "mi\u00e9", "jue", "vie", "s\u00e1b"},
    .weekdays_min = {"do", "lu", "ma", "mi", "ju", "vi", "s\u00e1"},
    .week_starts_on = 1,
    .first_week_contains_date = 1,
    .ordinal = Ordinal::Degree,
    .date_full = "EEEE, d 'de' MMMM 'de' y",
    .date_long = "d 'de' MMMM 'de' y",
    .date_medium = "d MMM y",
    .date_short = "dd/MM/y",
    .date_numeric = "d/M/y",
};

// ---------------------------------------------------------------------------------------------
// Formatting

namespace date_detail {

struct Writer {
  char* out;
  usize cap, n = 0;
  void put(char c) {
    if (n < cap) out[n] = c;
    n++;
  }
  void put(Str s) {
    for (char c : s) put(c);
  }
  void num(i64 v, u32 width) {
    char buf[24];
    u32 k = 0;
    bool neg = v < 0;
    u64 u = neg ? (u64)-v : (u64)v;
    do {
      buf[k++] = (char)('0' + u % 10);
      u /= 10;
    } while (u);
    if (neg) put('-');
    for (u32 i = k; i < width; i++) put('0');
    while (k) put(buf[--k]);
  }
  // The first code point of s, its ASCII letters upper-cased (narrow names: "J" for January).
  void initial(Str s) {
    if (!s.len()) return;
    u32 cp;
    u32 used = utf8_decode(s.ptr, s.len(), &cp);
    if (used == 1 && s[0] >= 'a' && s[0] <= 'z') put((char)(s[0] - 'a' + 'A'));
    else put(sub(s, 0, used));
  }
};

inline void ordinal(Writer& w, u32 n, Ordinal style) {
  w.num(n, 1);
  switch (style) {
    case Ordinal::English: {
      u32 tens = n % 100;
      w.put(tens >= 11 && tens <= 13 ? Str("th") : n % 10 == 1 ? Str("st") : n % 10 == 2 ? Str("nd") : n % 10 == 3 ? Str("rd") : Str("th"));
      break;
    }
    case Ordinal::Period: w.put('.'); break;
    case Ordinal::French: w.put(n == 1 ? Str("er") : Str("e")); break;
    case Ordinal::Degree: w.put(Str("\u00ba")); break;
  }
}

inline void format(Writer& w, Date d, Str p, const DateLocale& loc, u32 depth) {
  for (usize i = 0; i < p.len();) {
    char c = p[i];
    if (c == '\'') {  // 'quoted text'; '' is a quote
      i++;
      if (i < p.len() && p[i] == '\'') {
        w.put('\'');
        i++;
        continue;
      }
      while (i < p.len()) {
        if (p[i] == '\'') {
          if (i + 1 < p.len() && p[i + 1] == '\'') {
            w.put('\'');
            i += 2;
            continue;
          }
          i++;
          break;
        }
        w.put(p[i++]);
      }
      continue;
    }
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
      w.put(c);
      i++;
      continue;
    }
    u32 run = 1;
    while (i + run < p.len() && p[i + run] == c) run++;
    u32 m = (d.month - 1) % 12, wd = weekday(d);
    switch (c) {
      case 'y':
        if (run == 2) w.num(((d.year % 100) + 100) % 100, 2);
        else w.num(d.year, run);
        break;
      case 'M':
      case 'L': {
        Str name = c == 'L' && loc.months_standalone[m].len() ? loc.months_standalone[m] : loc.months[m];
        if (run <= 2) w.num(d.month, run);
        else if (run == 3) w.put(loc.months_short[m]);
        else if (run == 4) w.put(name);
        else w.initial(name);
        break;
      }
      case 'd':
        if (run == 1 && i + 1 < p.len() && p[i + 1] == 'o') {
          ordinal(w, d.day, loc.ordinal);
          run = 2;
        } else {
          w.num(d.day, run > 2 ? 2 : run);
        }
        break;
      case 'E':
      case 'c':
        if (run <= 3) w.put(loc.weekdays_short[wd]);
        else if (run == 4) w.put(loc.weekdays[wd]);
        else if (run == 5) w.initial(loc.weekdays[wd]);
        else w.put(loc.weekdays_min[wd]);
        break;
      case 'P': {
        Str sub_pattern = run == 1 ? loc.date_short : run == 2 ? loc.date_medium : run == 3 ? loc.date_long : loc.date_full;
        if (depth < 2) format(w, d, sub_pattern, loc, depth + 1);
        break;
      }
      default:
        for (u32 k = 0; k < run; k++) w.put(c);
        break;
    }
    i += run;
  }
}

}  // namespace date_detail

// Formats d with a date-fns style pattern into out (cap bytes, not null-terminated) and returns the
// length of the whole result (more than cap: it was cut). Tokens: y (year), yy (two digits), yyyy
// (padded); M MM (month number), MMM (short name), MMMM (name), MMMMM (initial), L.. (the same,
// standalone names); d dd (day), do (ordinal day); E EE EEE (short weekday), EEEE (weekday), EEEEE
// (initial), EEEEEE (shortest, "Su"), c.. (the same); P PP PPP PPPP (the locale's short, medium, long
// and full dates). 'text' is literal ('' a quote); other characters are copied.
inline usize date_format(Date d, Str pattern, const DateLocale& loc, char* out, usize cap) {
  date_detail::Writer w{out, cap};
  if (d.valid()) date_detail::format(w, d, pattern, loc, 0);
  return w.n;
}

// ---------------------------------------------------------------------------------------------
// Parsing

namespace date_detail {

inline bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (u8)c >= 0x80; }

// ASCII letters compared without case; a name's trailing '.' is optional ("janv" matches "janv.").
inline bool name_equal(Str word, Str name) {
  if (name.len() && name[name.len() - 1] == '.' && word.len() + 1 == name.len()) name = sub(name, 0, word.len());
  if (!word.len() || word.len() != name.len()) return false;
  for (usize i = 0; i < word.len(); i++) {
    char a = word[i], b = name[i];
    if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
    if (a != b) return false;
  }
  return true;
}

// Whether word is quoted text of a pattern ("de" in "d 'de' MMMM 'de' y").
inline bool pattern_literal(Str word, Str p) {
  for (usize i = 0; i < p.len(); i++) {
    if (p[i] != '\'') continue;
    usize start = ++i;
    while (i < p.len() && p[i] != '\'') i++;
    if (name_equal(word, sub(p, start, i - start))) return true;
  }
  return false;
}

inline bool ordinal_suffix(Str s) {
  const Str kSuffixes[] = {"st", "nd", "rd", "th", "er", "e", "\u00ba"};
  for (Str k : kSuffixes)
    if (name_equal(s, k)) return true;
  return false;
}

}  // namespace date_detail

// A date as a person types it in loc's conventions: "yyyy-MM-dd"; three numbers in the locale's
// short date order ("6/12/2025" in en-US, "12.6.2025" in de) or year first ("2025/6/12"); or a
// month name with a day and a year in any order ("Jun 12, 2025", "12 June 2025", "Thursday, June
// 12th, 2025"). Tokens are apart by spaces and at most one of ',', '/', '.' and '-' (a name's
// abbreviation dot aside); ordinals, weekday names and the locale's quoted words are allowed. Years
// have four digits. False for anything else, including days the month does not have; *out is
// written only on success. Allocation free.
inline bool date_parse(Str s, const DateLocale& loc, Date* out) {
  while (s.len() && (s[0] == ' ' || s[0] == '\t')) s = sub(s, 1, s.len() - 1);
  while (s.len() && (s[s.len() - 1] == ' ' || s[s.len() - 1] == '\t')) s = sub(s, 0, s.len() - 1);
  // date_parse_iso takes any year width; a typed year has four digits.
  if (s.len() == 10 && date_parse_iso(s, out)) return true;
  u32 nums[3] = {}, digits[3] = {}, n = 0, month = 0;
  // A month name that is also a weekday name (es "mar": martes, marzo) gives way to another month.
  bool month_is_weekday = false;
  u32 seps = 0;  // separators since the last token
  bool tokens = false, after_word = false;
  for (usize i = 0; i < s.len();) {
    char c = s[i];
    bool word_dot = after_word && c == '.';
    after_word = false;
    if (c >= '0' && c <= '9') {
      if (n == 3) return false;
      tokens = true, seps = 0;
      u32 v = 0, k = 0;
      for (; i < s.len() && s[i] >= '0' && s[i] <= '9'; i++, k++) {
        if (k == 4) return false;
        v = v * 10 + (u32)(s[i] - '0');
      }
      usize end = i;
      while (end < s.len() && date_detail::word_char(s[end])) end++;
      if (end > i && !date_detail::ordinal_suffix(sub(s, i, end - i))) return false;
      i = end;
      nums[n] = v;
      digits[n++] = k;
    } else if (date_detail::word_char(c)) {
      usize start = i;
      while (i < s.len() && date_detail::word_char(s[i])) i++;
      Str word = sub(s, start, i - start);
      tokens = true, seps = 0;
      // An abbreviation (a short name shorter than the name) may take its dot ("Do.", "Jun.").
      bool weekday = false;
      for (u32 k = 0; k < 7 && !weekday; k++) {
        bool short_name = date_detail::name_equal(word, loc.weekdays_short[k]);
        weekday = short_name || date_detail::name_equal(word, loc.weekdays[k]);
        after_word |= short_name && word.len() < loc.weekdays[k].len();
      }
      u32 m = 0;
      for (u32 k = 0; k < 12 && !m; k++) {
        bool short_name = date_detail::name_equal(word, loc.months_short[k]);
        if (short_name || date_detail::name_equal(word, loc.months[k]) ||
            date_detail::name_equal(word, loc.months_standalone[k]))
          m = k + 1;
        after_word |= short_name && word.len() < loc.months[k].len();
      }
      if (m) {
        if (month && !month_is_weekday) {
          if (weekday) continue;
          return false;
        }
        month = m;
        month_is_weekday = weekday;
        continue;
      }
      if (!weekday && !date_detail::pattern_literal(word, loc.date_long) && !date_detail::pattern_literal(word, loc.date_full))
        return false;
    } else if (c == ' ' || c == '\t') {
      i++;
    } else if (c == ',' || c == '/' || c == '.' || c == '-') {
      if (!tokens) return false;
      if (!word_dot && ++seps > 1) return false;
      i++;
    } else {
      return false;
    }
  }
  if (seps) return false;
  // Three numbers make the date: a name that is a weekday too is the weekday (es "mar, 12/08/2025").
  if (month && month_is_weekday && n == 3) month = 0;
  u32 y, m, d;
  if (month) {
    if (n != 2) return false;
    u32 yi = digits[0] == 4 ? 0 : 1;
    if (digits[yi] != 4 || digits[1 - yi] > 2) return false;
    y = nums[yi], m = month, d = nums[1 - yi];
  } else if (n == 3 && digits[0] == 4) {
    if (digits[1] > 2 || digits[2] > 2) return false;
    y = nums[0], m = nums[1], d = nums[2];
  } else {
    if (n != 3 || digits[2] != 4 || digits[0] > 2 || digits[1] > 2) return false;
    bool day_first = false;
    for (char c : loc.date_short) {
      if (c == 'd' || c == 'M') {
        day_first = c == 'd';
        break;
      }
    }
    y = nums[2], m = nums[day_first ? 1 : 0], d = nums[day_first ? 0 : 1];
  }
  if (m < 1 || m > 12 || d < 1 || d > days_in_month((i32)y, m)) return false;
  *out = Date{(i32)y, (u16)m, (u16)d};
  return true;
}

}  // namespace iw
