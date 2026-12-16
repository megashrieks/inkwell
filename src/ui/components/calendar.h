#pragma once
// Calendar: month grids for selecting one day, several days, or a range.
//   - Modes: single (pressing the selected day clears it unless required), multiple (presses toggle
//     days, within min and max), range (calendar's addToRange: a press starts a one-day
//     range, the next ones move its ends; min and max nights, exclude_disabled, reset_on_select).
//   - Months: one or several (number_of_months, paged_navigation, reverse_months), previous and next
//     buttons (disabled at start_month and end_month), a caption that is a label or month and year
//     dropdowns (caption_layout: the years span the last 100 years unless start_month and end_month
//     say otherwise), the first month owned by the parent (month, on_month_change) or not
//     (default_month).
//   - Days: outside days (shown by default, as inkwell ui does), six fixed weeks, week numbers (the
//     locale's or ISO weeks), disabled and hidden days (DayMatcher: dates, a range, before and after,
//     days of the week, a predicate), custom modifiers with their classes, today's marker, the first
//     day of the week (the locale's unless week_starts_on says otherwise).
//   - Keyboard: the grid is one tab stop (the focused day, else the selected one, else today, else
//     the first enabled day). Arrows move by a day and a week (Shift: a month and a year), PageUp and
//     PageDown by a month (Shift: a year), Home and End to the start and end of the week, Enter and
//     Space select. The months follow the focus; disabled and hidden days are skipped.
//   - Accessibility: a grid per month (aria-label "June 2025", aria-multiselectable), gridcells with
//     aria-selected, day buttons labelled "Thursday, June 12th, 2025" ("Today, ..." and
//     "..., selected"), weekday headers labelled with the full names, a live caption.
// A dropdown caption overlays its label with a combobox. Arrows change its value while closed;
// Space, Enter, Alt+Down and F4 open the list in the top layer.
//
//   StateHandle<Date> date = use_state(date_today());
//   Calendar({.mode = CalendarMode::Single,
//                 .single = {.value = date.get(),
//                            .on_value_change = [date](Date d) { date.set(d); }},
//                 .classes = "rounded-lg border"});
#include "base/date.h"
#include "ui/anim.h"
#include "ui/components/button.h"
#include "ui/icons.h"
#include "ui/overlay.h"

namespace iw::ui::components {

// ---------------------------------------------------------------------------------------------
// Days and props

// A set of days (calendar's Matcher; one DayMatcher holds several of them: a day matches
// when any part does). Parts left unset match nothing.
struct DayMatcher {
  bool all = false;          // every day
  Slice<const Date> dates;   // these days
  DateRange range;           // from..to, both included (with `to` unset: the `from` day)
  Date before;               // the days before it; with `after` before it: the days between them
  Date after;                // the days after it; with `before` not after it: the days outside them
  u8 days_of_week = 0;       // bit d: weekday d (bit 0: Sunday)
  Fn<bool(Date)> fn;         // a predicate
  bool operator==(const DayMatcher& b) const {
    return all == b.all && dates.data == b.dates.data && dates.len == b.dates.len && range == b.range &&
           before == b.before && after == b.after && days_of_week == b.days_of_week && detail::callbacks_equal(fn, b.fn);
  }
};

// Whether range includes d (calendar's rangeIncludesDate): ends included unless
// exclude_ends; an inverted range counts from its earlier end.
inline bool range_includes(DateRange r, Date d, bool exclude_ends = false) {
  Date from = r.from, to = r.to;
  if (from.valid() && to.valid()) {
    if (to < from) swap(from, to);
    i32 e = exclude_ends ? 1 : 0;
    return days_between(d, from) >= e && days_between(to, d) >= e;
  }
  if (!exclude_ends && to.valid()) return to == d;
  if (!exclude_ends && from.valid()) return from == d;
  return false;
}

inline bool day_matches(const DayMatcher& m, Date d) {
  if (m.all) return true;
  for (Date x : m.dates)
    if (x == d) return true;
  if ((m.range.from.valid() || m.range.to.valid()) && range_includes(m.range, d)) return true;
  if (m.before.valid() && m.after.valid()) {
    bool before = d < m.before, after = d > m.after;
    if (m.after < m.before ? before && after : before || after) return true;
  } else if (m.before.valid() ? d < m.before : m.after.valid() && d > m.after) {
    return true;
  }
  if (m.days_of_week & (1u << weekday(d))) return true;
  return m.fn && m.fn(d);
}

// calendar's addToRange: range r after a press on d (min and max count nights; a half-open
// range with only `to` set is treated as `from = to`, and inverted bounds are normalized).
inline DateRange calendar_add_to_range(Date d, DateRange r, u32 min_nights, u32 max_nights, bool required) {
  if (!r.from.valid() && r.to.valid()) r = {r.to, {}};
  if (r.from.valid() && r.to.valid() && r.from > r.to) swap(r.from, r.to);
  DateRange out;
  if (!r.from.valid() && !r.to.valid()) {
    out = {d, min_nights > 0 ? Date{} : d};
  } else if (r.from.valid() && !r.to.valid()) {
    if (r.from == d) {
      if (min_nights == 0) out = {r.from, d};
      else if (required) out = {r.from, {}};
    } else {
      out = d < r.from ? DateRange{d, r.from} : DateRange{r.from, d};
    }
  } else if (r.from.valid() && r.to.valid()) {
    if (r.from == d && r.to == d) {
      if (required) out = r;
    } else if (r.from == d) {
      out = {r.from, min_nights > 0 ? Date{} : d};
    } else if (r.to == d) {
      out = {d, min_nights > 0 ? Date{} : d};
    } else if (d < r.from) {
      out = {d, r.to};
    } else {
      out = {r.from, d};
    }
  }
  if (out.from.valid() && out.to.valid()) {
    i64 nights = days_between(out.to, out.from);
    if ((max_nights > 0 && nights > max_nights) || (min_nights > 1 && nights < min_nights)) out = {d, {}};
  }
  return out;
}

enum class CalendarMode : u8 { None, Single, Multiple, Range };

// The month caption: a label ("June 2025"), or dropdowns for the month and the year, or for one of
// them (the other one a label).
enum class CaptionLayout : u8 { Label, Dropdown, DropdownMonths, DropdownYears };

// What a day is in the calendar (calendar's Modifiers).
struct DayModifiers {
  bool focused = false, disabled = false, hidden = false, outside = false, today = false;
  bool selected = false, range_start = false, range_end = false, range_middle = false;
  u32 custom = 0;  // bit i: CalendarProps::modifiers[i] matches
};

// A custom modifier (calendar's modifiers and modifiersClassNames).
struct CalendarModifier {
  Str name;
  DayMatcher match;
  Str classes;  // added to the classes of the matching days' cells
};

// Multiple selection emits a value, never a borrowed list. A parent can store the change, or
// apply it directly: .on_value_change = [days](DateChange c) { days.update([&](Array<Date>& a) { c.apply(a); }); }
struct DateChange {
  enum Kind : u8 { Add, Remove, Reset } kind;
  Date date;
  void apply(Array<Date>& dates) const {
    if (kind == Remove) {
      u32 keep = 0;
      for (Date x : dates) if (x != date) dates[keep++] = x;
      dates.resize(keep);
    } else {
      if (kind == Reset) dates.clear();
      dates.push(date);
    }
  }
};

template<typename F, typename V> concept AcceptsCalendarChange = requires(const F& f, V v) { f(v); };
template<typename V> struct CalendarListener : Fn<void(V)> {
  CalendarListener() = default;
  template<typename F> requires AcceptsCalendarChange<F,V>
  CalendarListener(F f) : Fn<void(V)>(f) {}
  template<typename F> requires (!AcceptsCalendarChange<F,V> && is_same<V, DateChange>)
  [[clang::unavailable("Calendar multiple.on_value_change takes DateChange by value; call change.apply(your_dates)")]]
  CalendarListener(F);
};

// A mode's selection. With value set the parent owns it: the calendar shows it and reports presses.
// Unset, the calendar keeps its own, starting at default_value. The three modes share one state
// rather than use_controllable_state: multiple reports each edit (a DateChange), not the list, and
// every press reports, one that keeps the selection included (the selected day of a required
// single calendar: DatePicker closes on it).
template<typename T, typename Change = T> struct CalendarControl {
  overlay::Controlled<T> value;  // set: controlled, the calendar shows it
  T default_value{};
  CalendarListener<Change> on_value_change;
  static bool same(const T& a, const T& b) {
    if constexpr (is_same<T, Slice<const Date>>) return a.data == b.data && a.len == b.len;
    else return a == b;
  }
  bool operator==(const CalendarControl& b) const {
    return value.set == b.value.set && (!value.set || same(value.value, b.value.value)) &&
           same(default_value, b.default_value) && detail::callbacks_equal(on_value_change, b.on_value_change);
  }
  const char* diagnostic() const {
    if (value.set && !same(default_value, T{}))
      return "Calendar: controlled selection ignores default_value; use value instead";
    return nullptr;
  }
};

struct CalendarProps {
  CalendarMode mode = CalendarMode::None;
  bool required = false;  // the selection cannot become empty
  // Listeners never change ownership. For example:
  // .mode = CalendarMode::Range, .range = {.default_value = {a,b}, .on_value_change = log_range}
  CalendarControl<Date> single;
  CalendarControl<Slice<const Date>, DateChange> multiple;
  CalendarControl<DateRange> range;
  u32 min = 0;                        // multiple: the fewest days kept; range: the fewest nights
  u32 max = 0;                        // multiple: the most days (one more starts over); range: nights; 0: none
  bool exclude_disabled = false;      // range: a range over a disabled day starts over at the pressed one
  bool reset_on_select = false;       // range: a press after a complete range starts a new one
  // Months. With `month` set the parent owns the first month shown (navigation calls
  // on_month_change); without, it starts at default_month, else today's month.
  Date month;
  Date default_month;
  Fn<void(Date)> on_month_change;
  u32 number_of_months = 1;           // 1 to 12
  Date start_month, end_month;        // navigation bounds (months)
  bool paged_navigation = false;      // the buttons move by number_of_months
  bool reverse_months = false;
  bool disable_navigation = false;
  bool hide_navigation = false;
  CaptionLayout caption_layout = CaptionLayout::Label;
  bool reverse_years = false;         // the year dropdown from the latest year
  Str month_dropdown_format = "LLL";  // the month dropdown's names (inkwell ui: short ones; "LLLL": full)
  // Grid.
  bool show_outside_days = true;
  bool fixed_weeks = true;            // always six weeks (constant height across months)
  bool show_week_number = false;
  bool hide_weekdays = false;
  bool iso_week = false;              // ISO weeks: from Monday, ISO week numbers
  i8 week_starts_on = -1;             // 0: Sunday .. 6: Saturday; -1: the locale's
  u8 first_week_contains_date = 0;    // week numbers (1..7); 0: the locale's
  // Days.
  Date today;                         // unset: date_today()
  DayMatcher disabled, hidden;
  Slice<const CalendarModifier> modifiers;  // at most 32
  // A day was pressed (any day with a button, disabled ones included when focused); also makes a
  // calendar without a mode interactive.
  Fn<void(Date, const DayModifiers&)> on_day_click;
  // Content after a day's number inside its button:
  // called while the calendar renders, its nodes built with the Ui given.
  Fn<Node*(Date, const DayModifiers&)> day_content;
  bool auto_focus = false;            // focus the grid's tab stop on mount
  // Look and identity.
  const DateLocale* locale = nullptr;  // null: en-US
  Str dir;                            // "rtl" or "ltr" (the dir attribute and the arrow keys)
  ButtonVariant button_variant = ButtonVariant::Ghost;  // the previous and next buttons
  Str classes;
  Str id;
  Str aria_label;
  // List/locale storage must outlive this render and its handlers. Increment revision after editing
  // a borrowed list, locale or predicate input in place; unchanged props skip the entire calendar.
  u64 revision = 0;
  static constexpr bool memo_equal_keeps_references = true;
  bool operator==(const CalendarProps& b) const {
    return revision == b.revision && mode == b.mode && required == b.required && single == b.single &&
      multiple == b.multiple && range == b.range && min == b.min && max == b.max && exclude_disabled == b.exclude_disabled &&
      reset_on_select == b.reset_on_select && month == b.month && default_month == b.default_month &&
      detail::callbacks_equal(on_month_change, b.on_month_change) && number_of_months == b.number_of_months &&
      start_month == b.start_month && end_month == b.end_month && paged_navigation == b.paged_navigation &&
      reverse_months == b.reverse_months && disable_navigation == b.disable_navigation && hide_navigation == b.hide_navigation &&
      caption_layout == b.caption_layout && reverse_years == b.reverse_years && detail::same_view(month_dropdown_format,b.month_dropdown_format) &&
      show_outside_days == b.show_outside_days && fixed_weeks == b.fixed_weeks && show_week_number == b.show_week_number &&
      hide_weekdays == b.hide_weekdays && iso_week == b.iso_week && week_starts_on == b.week_starts_on &&
      first_week_contains_date == b.first_week_contains_date && today == b.today && disabled == b.disabled && hidden == b.hidden &&
      modifiers.data == b.modifiers.data && modifiers.len == b.modifiers.len && detail::callbacks_equal(on_day_click, b.on_day_click) &&
      detail::callbacks_equal(day_content, b.day_content) && auto_focus == b.auto_focus && locale == b.locale && detail::same_view(dir,b.dir) &&
      button_variant == b.button_variant && detail::same_view(classes,b.classes) && detail::same_view(id,b.id) && detail::same_view(aria_label,b.aria_label);
  }
};

namespace detail {

// ---------------------------------------------------------------------------------------------
// inkwell ui calendar.tsx

constexpr Str kCalendarRoot =
    "w-fit group/calendar bg-background p-3 [--cell-size:--spacing(8)] [[data-slot=card-content]_&]:bg-transparent "
    "[[data-slot=popover-content]_&]:bg-transparent";
constexpr Str kCalendarMonths = "relative flex flex-col gap-4 md:flex-row";
constexpr Str kCalendarMonth = "flex w-full flex-col gap-4";
constexpr Str kCalendarNav = "absolute inset-x-0 top-0 flex w-full items-center justify-between gap-1";
inline constexpr Str kCalendarNavButton = "size-(--cell-size) p-0 select-none aria-disabled:opacity-50";
constexpr Str kCalendarMonthCaption = "flex h-(--cell-size) w-full items-center justify-center px-(--cell-size)";
constexpr Str kCalendarDropdowns = "flex h-(--cell-size) w-full items-center justify-center gap-1.5 text-sm font-medium";
constexpr Str kCalendarDropdownRoot =
    "relative rounded-none border-0 bg-transparent text-foreground transition-colors hover:text-primary-text "
    "has-focus:ring-1 has-focus:ring-ring";
constexpr Str kCalendarDropdown = "absolute inset-0 bg-popover opacity-0";
constexpr Str kCalendarCaptionLabel = "font-medium select-none text-sm";
constexpr Str kCalendarCaptionLabelDropdown =
    "font-medium select-none flex h-8 items-center gap-1 rounded-none px-1 text-sm [&>svg]:size-3.5 "
    "[&>svg]:opacity-70";
constexpr Str kCalendarMonthGrid = "w-full border-collapse";
constexpr Str kCalendarWeekdays = "flex";
constexpr Str kCalendarWeekday = "flex-1 rounded-none text-[0.8rem] font-normal text-muted-foreground select-none";
constexpr Str kCalendarWeek = "mt-2 flex w-full";
constexpr Str kCalendarWeekNumberHeader = "w-(--cell-size) select-none";
constexpr Str kCalendarWeekNumber = "text-[0.8rem] text-muted-foreground select-none";
constexpr Str kCalendarWeekNumberInner = "flex size-(--cell-size) items-center justify-center text-center";
inline constexpr Str kCalendarDay =
    "group/day relative aspect-square h-full w-full p-0 text-center select-none";
inline constexpr Str kCalendarDayFirst = "[&:first-child[data-selected=true]_button]:rounded-none";
inline constexpr Str kCalendarDayFirstWithWeekNumber = "[&:nth-child(2)[data-selected=true]_button]:rounded-none";
constexpr Str kCalendarRangeStart = "rounded-none bg-accent";
constexpr Str kCalendarRangeMiddle = "rounded-none";
constexpr Str kCalendarRangeEnd = "rounded-none bg-accent";
constexpr Str kCalendarToday = "rounded-none bg-accent text-accent-foreground";
constexpr Str kCalendarOutside = "text-muted-foreground aria-selected:text-muted-foreground";
constexpr Str kCalendarDisabled = "text-muted-foreground opacity-50";
constexpr Str kCalendarHidden = "invisible";
constexpr Str kCalendarChevron = "size-4";
inline constexpr Str kCalendarDayButton =
    "flex aspect-square size-auto w-full min-w-(--cell-size) flex-col gap-1 leading-none font-normal "
    "group-data-[focused=true]/day:relative group-data-[focused=true]/day:z-10 group-data-[focused=true]/day:border-ring "
    "group-data-[focused=true]/day:ring-1 group-data-[focused=true]/day:ring-ring "
    "data-[range-end=true]:rounded-none data-[range-end=true]:bg-primary "
    "data-[range-end=true]:text-primary-foreground data-[range-middle=true]:rounded-none "
    "data-[range-middle=true]:bg-accent data-[range-middle=true]:text-accent-foreground "
    "data-[range-start=true]:rounded-none data-[range-start=true]:bg-primary "
    "data-[range-start=true]:text-primary-foreground data-[selected-single=true]:bg-primary "
    "data-[selected-single=true]:text-primary-foreground [&>span]:text-xs "
    "[&>span]:opacity-70";

// The month and year combobox options share one anchored list style.
constexpr Str kCalendarListbox =
    "relative z-50 max-h-80 min-w-[8rem] origin-(--ui-select-content-transform-origin) overflow-x-hidden "
    "overflow-y-auto rounded-none border border-border bg-popover p-1 text-popover-foreground shadow-lg "
    "data-[side=bottom]:slide-in-from-top-2 data-[side=left]:slide-in-from-right-2 "
    "data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 data-[state=closed]:animate-out "
    "data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 data-[state=open]:animate-in "
    "data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95";
constexpr Str kCalendarOption =
    "group/option relative flex w-full cursor-default items-center gap-2 rounded-none py-1.5 pe-8 ps-2 text-sm outline-hidden "
    "select-none hover:bg-primary/10 hover:text-primary-text focus:bg-primary/10 focus:text-primary-text "
    "data-[disabled]:pointer-events-none data-[disabled]:opacity-50 [&_svg]:pointer-events-none [&_svg]:shrink-0 "
    "[&_svg:not([class*='size-'])]:size-4 [&_svg:not([class*='text-'])]:text-muted-foreground "
    "hover:[&_svg:not([class*='text-'])]:text-primary-text "
    "focus:[&_svg:not([class*='text-'])]:text-primary-text "
    "*:[span]:last:flex *:[span]:last:items-center *:[span]:last:gap-2";
constexpr Str kCalendarOptionIndicator =
    "absolute end-2 flex size-3.5 items-center justify-center text-primary-text "
    "group-hover/option:text-primary-text group-focus/option:text-primary-text";

// The day button: inkwell ui's Button (ghost, icon) with CalendarDayButton's classes.
inline Str calendar_day_button_classes() {
  return class_literals::join([] {
    return class_literals::parts(kButtonBase, kButtonVariants[(u32)ButtonVariant::Ghost],
                                 kButtonSizes[(u32)ButtonSize::Icon], kCalendarDayButton);
  });
}

inline constexpr auto kCalendarNavClasses = class_literals::table<IW_COUNT(kButtonVariants), 1>([](usize v, usize) {
  return class_literals::parts(kButtonBase, kButtonVariants[v], kButtonSizes[(u32)ButtonSize::Default],
                               kCalendarNavButton);
});
inline constexpr Str calendar_nav_classes(ButtonVariant v) {
  return kCalendarNavClasses[(u32)v][0];
}

// Custom modifier classes belong to the caller. Keep combinations only for this render;
// the tree already interns classes that reach an element.
inline Str calendar_join(const Str* parts, u32 n) {
  usize total = 0;
  for (u32 i = 0; i < n; i++) total += parts[i].len() + 1;
  char* buf = alloc<char>(total);
  usize k = 0;
  for (u32 i = 0; i < n; i++) {
    if (!parts[i].len()) continue;
    if (k) buf[k++] = ' ';
    memcpy(buf + k, parts[i].ptr, parts[i].len());
    k += parts[i].len();
  }
  return Str(buf, k);
}

// A date formatted into the render region.
inline Str calendar_format(Date d, Str pattern, const DateLocale& loc) {
  char buf[160];
  usize n = date_format(d, pattern, loc, buf, sizeof buf);
  return str(Str(buf, min(n, sizeof buf)));
}

// ---------------------------------------------------------------------------------------------
// The model

enum CalendarDayFlag : u16 {
  CalOutside = 1 << 0,
  CalDisabled = 1 << 1,
  CalHidden = 1 << 2,
  CalToday = 1 << 3,
  CalSelected = 1 << 4,
  CalRangeStart = 1 << 5,
  CalRangeEnd = 1 << 6,
  CalRangeMiddle = 1 << 7,
  CalFocused = 1 << 8,
};

// The calendar's own selection (when the parent does not own it).
struct CalendarSelection {
  Date single;
  Array<Date> dates;
  DateRange range;
};

// The focused day (calendar's focused CalendarDay: a date and the month it shows in, its own
// or the one it is an outside day of) and the one focused last (where the grid tabs back to).
struct CalendarFocus {
  Date day, month;
  Date last_day, last_month;
};

// What the event handlers read (a ref the render updates): the latest props and what the render
// computed from them.
struct CalendarCore {
  CalendarProps props;
  const DateLocale* locale = &kLocaleEnUS;
  Date today, nav_start, nav_end, first, previous, next;
  Date target;                // the grid's tab stop
  bool focused_shown = false; // the focused day is on a grid
  u32 week_starts_on = 0, shown = 1;
  StateHandle<Date> month;
  StateHandle<CalendarSelection> selection;
  StateHandle<CalendarFocus> focus;
  Ref<Element*> focus_el;     // the focused day's button
};

// The selection shown: the parent's when it owns it, else the calendar's.
struct CalendarSelectionView {
  Date single;
  Slice<const Date> dates;
  DateRange range;
};

inline CalendarSelectionView calendar_selection_view(const CalendarProps& p, const CalendarSelection& own) {
  return {p.single.value.set ? p.single.value.value : own.single,
          p.multiple.value.set ? p.multiple.value.value : own.dates.slice(),
          p.range.value.set ? p.range.value.value : own.range};
}

inline bool calendar_is_selected(CalendarMode mode, const CalendarSelectionView& v, Date d) {
  switch (mode) {
    case CalendarMode::Single: return v.single.valid() && v.single == d;
    case CalendarMode::Multiple:
      for (Date x : v.dates)
        if (x == d) return true;
      return false;
    case CalendarMode::Range: return range_includes(v.range, d);
    default: return false;
  }
}

// The flags of day d shown in month m (calendar's createGetModifiers and the selection
// modifiers DayPicker adds), without CalFocused.
inline u16 calendar_flags(const CalendarCore& c, const CalendarSelectionView& sel, Date d, Date m, u32* custom) {
  const CalendarProps& p = c.props;
  u16 f = 0;
  bool outside = !same_month(d, m);
  bool hidden = day_matches(p.hidden, d) || (c.nav_start.valid() && d < start_of_month(c.nav_start)) ||
                (c.nav_end.valid() && d > end_of_month(c.nav_end)) || (!p.show_outside_days && outside);
  if (outside) f |= CalOutside;
  if (day_matches(p.disabled, d)) f |= CalDisabled;
  if (hidden) f |= CalHidden;
  if (d == c.today) f |= CalToday;
  if (calendar_is_selected(p.mode, sel, d)) f |= CalSelected;
  if (p.mode == CalendarMode::Range && sel.range.from.valid() && sel.range.to.valid()) {
    Date from = min_date(sel.range.from, sel.range.to), to = max_date(sel.range.from, sel.range.to);
    if (d == from) f |= CalRangeStart;
    if (d == to) f |= CalRangeEnd;
    if (range_includes(sel.range, d, true)) f |= CalRangeMiddle;
  }
  u32 bits = 0;
  for (usize i = 0; i < p.modifiers.len && i < 32; i++)
    if (day_matches(p.modifiers[i].match, d)) bits |= 1u << i;
  if (custom) *custom = bits;
  return f;
}

inline DayModifiers calendar_modifiers(u16 f, u32 custom) {
  DayModifiers m;
  m.focused = f & CalFocused;
  m.disabled = f & CalDisabled;
  m.hidden = f & CalHidden;
  m.outside = f & CalOutside;
  m.today = f & CalToday;
  m.selected = f & CalSelected;
  m.range_start = f & CalRangeStart;
  m.range_end = f & CalRangeEnd;
  m.range_middle = f & CalRangeMiddle;
  m.custom = custom;
  return m;
}

// calendar's getInitialMonth: the month to start at, within the navigation bounds.
inline Date calendar_first_month(Date m, Date nav_start, Date nav_end, u32 n) {
  if (nav_end.valid() && months_between(nav_end, m) < (i32)n - 1) {
    m = add_months(nav_end, -((i32)n - 1));
    if (!m.valid()) m = Date{INT32_MIN, 1, 1};
  }
  if (nav_start.valid() && months_between(m, nav_start) < 0) m = nav_start;
  return start_of_month(m);
}

// calendar's goToMonth: shows month m first (within the bounds) and tells on_month_change.
inline void calendar_go_to_month(const CalendarCore& c, Date m) {
  if (c.props.disable_navigation) return;
  m = calendar_first_month(m, c.nav_start, c.nav_end, clamp(c.props.number_of_months, 1u, 12u));
  if (m == c.first) return;
  if (!c.props.month.valid()) c.month.set(m);
  if (c.props.on_month_change) c.props.on_month_change(m);
}

// Whether d shows as a day of its own month (calendar's isDayInCalendar).
inline bool calendar_in_view(const CalendarCore& c, Date d) {
  i64 k = months_between(d, c.first);
  return k >= 0 && k < (i32)c.shown;
}

enum class CalendarMove : u8 { Day, Week, Month, Year, StartOfWeek, EndOfWeek };

// calendar's getNextFocus: the day a key moves the focus to from `from`, skipping disabled
// and hidden days (up to a year of them), within the navigation bounds. Unset: none.
inline Date calendar_next_focus(const CalendarCore& c, CalendarMove by, bool after, Date from) {
  const CalendarProps& p = c.props;
  Date d = from;
  if (by == CalendarMove::StartOfWeek || by == CalendarMove::EndOfWeek) {
    bool start = by == CalendarMove::StartOfWeek;
    i64 ws = date_detail::start_of_week_days(day_number(from), c.week_starts_on);
    for (u32 i = 0; i < 7; i++) {
      d = civil_from_days(start ? ws + (i64)i : ws + 6 - (i64)i);
      if (!d.valid()) continue;
      if (c.nav_start.valid() && d < c.nav_start) continue;
      if (c.nav_end.valid() && d > c.nav_end) continue;
      if (!day_matches(p.disabled, d) && !day_matches(p.hidden, d)) return d;
    }
    return {};
  }
  for (u32 attempt = 0; attempt <= 365; attempt++) {
    i32 s = after ? 1 : -1;
    switch (by) {
      case CalendarMove::Day: d = add_days(d, s); break;
      case CalendarMove::Week: d = add_weeks(d, s); break;
      case CalendarMove::Month: d = add_months(d, s); break;
      case CalendarMove::Year: d = add_years(d, s); break;
      default: return {};
    }
    if (!d.valid()) return {};
    if (!after && c.nav_start.valid()) d = max_date(c.nav_start, d);
    else if (after && c.nav_end.valid()) d = min_date(c.nav_end, d);
    if (!day_matches(p.disabled, d) && !day_matches(p.hidden, d)) return d;
  }
  return {};
}

inline void calendar_move_focus(const CalendarCore& c, CalendarMove by, bool after) {
  CalendarFocus f = c.focus.get();
  if (!f.day.valid()) return;
  Date next = calendar_next_focus(c, by, after, f.day);
  if (!next.valid()) return;
  bool in_view = calendar_in_view(c, next);
  if (c.props.disable_navigation && !in_view) return;
  if (!in_view) calendar_go_to_month(c, next);
  f.day = next;
  f.month = start_of_month(next);
  c.focus.set(f);
}

// Whether a disabled day lies in from..to (calendar's rangeContainsModifiers).
inline bool calendar_range_has_disabled(const DayMatcher& m, DateRange r) {
  Date from = min_date(r.from, r.to), to = max_date(r.from, r.to);
  if (m.all) return true;
  for (Date x : m.dates) if (x >= from && x <= to) return true;
  Date a = m.range.from.valid() ? m.range.from : m.range.to;
  Date b = m.range.to.valid() ? m.range.to : a;
  if (a.valid() && max_date(a,b) >= from && min_date(a,b) <= to) return true;
  if (m.before.valid() && m.after.valid() && m.after < m.before) {
    if (days_between(m.before,m.after) > 1 && from < m.before && to > m.after) return true;
  } else if ((m.before.valid() && from < m.before) || (m.after.valid() && to > m.after)) return true;
  if (m.days_of_week) {
    u32 wd = weekday(from);
    for (i32 i = 0; i <= min<i64>(6, days_between(to, from)); ++i)
      if (m.days_of_week & (1u << ((wd+i)%7))) return true;
  }
  if (m.fn) for (Date x = from;; x = add_days(x, 1)) {
    if (m.fn(x)) return true;
    if (x == to) break;
  }
  return false;
}

// The listener can replace or destroy the props that supplied it. Invoke a value copy.
template<typename T> inline void calendar_notify_selection(CalendarListener<T> notify, T value) {
  if (notify) notify(value);
}

// A press on a day (calendar's select of the mode's selection hook).
inline void calendar_select(const CalendarCore& c, Date d) {
  const CalendarProps& p = c.props;
  CalendarSelectionView v = calendar_selection_view(p, c.selection.get());
  switch (p.mode) {
    case CalendarMode::Single: {
      Date next = !p.required && v.single.valid() && v.single == d ? Date{} : d;
      if (!p.single.value.set) c.selection.update([&](CalendarSelection& s) { s.single = next; });
      calendar_notify_selection(p.single.on_value_change, next);
      break;
    }
    case CalendarMode::Multiple: {
      bool remove = calendar_is_selected(p.mode, v, d);
      if (remove && (v.dates.len <= p.min || (p.required && v.dates.len == 1))) return;
      bool reset = !remove && p.max && v.dates.len >= p.max;
      DateChange change{remove ? DateChange::Remove : reset ? DateChange::Reset : DateChange::Add, d};
      if (!p.multiple.value.set) c.selection.update([&](CalendarSelection& s) { change.apply(s.dates); });
      calendar_notify_selection(p.multiple.on_value_change, change);
      break;
    }
    case CalendarMode::Range: {
      DateRange r = v.range, next;
      if (!r.from.valid() && r.to.valid()) r = {r.to, {}};
      if (r.from.valid() && r.to.valid() && r.from > r.to) swap(r.from, r.to);
      bool full = r.from.valid() && r.to.valid();
      if (p.reset_on_select && (full || !r.from.valid())) {
        bool single_day = full && r.from == r.to && d == r.from;
        if (p.required || !single_day) next = {d, {}};
      } else {
        next = calendar_add_to_range(d, r, p.min, p.max, p.required);
      }
      if (p.exclude_disabled && next.from.valid() && next.to.valid() && calendar_range_has_disabled(p.disabled, next))
        next = {d, {}};
      if (!p.range.value.set) c.selection.update([&](CalendarSelection& s) { s.range = next; });
      calendar_notify_selection(p.range.on_value_change, next);
      break;
    }
    default: break;
  }
}

// The day of an event in a month grid: the day button it happened on (or inside) and the date in
// its cell's data-day.
inline bool calendar_event_day(const Event& e, Date* day) {
  for (Element* el = e.target; el && el != e.current; el = el->parent) {
    if (el->tag != Tag::Button) continue;
    Element* td = el->parent;
    if (!td || td->tag != Tag::Td) return false;
    const Attr* a = find_attr(td, "data-day");
    return a && date_parse_iso(a->value, day);
  }
  return false;
}

// calendar's handleDayClick: the pressed day takes the focus state, then (unless disabled)
// the selection changes.
inline void calendar_day_click(Ref<CalendarCore> core, Date d, Date m) {
  const CalendarCore& c = core.get();
  CalendarFocus f = c.focus.get();
  f.day = d;
  f.month = m;
  c.focus.set(f);
  u32 custom = 0;
  u16 flags = calendar_flags(c, calendar_selection_view(c.props, c.selection.get()), d, m, &custom) | CalFocused;
  if (flags & CalDisabled) return;
  calendar_select(c, d);
  // Selection can synchronously unmount the calendar.
  if (const CalendarCore* current = core.ptr()) {
    auto click = current->props.on_day_click;
    if (click) click(d, calendar_modifiers(flags, custom));
  }
}

// calendar's handleDayKeyDown.
inline void calendar_day_key(const CalendarCore& c, Event& e) {
  using platform::Key;
  bool shift = (e.mods & platform::ModShift) != 0;
  bool rtl = ui::detail::is_rtl(e.current);  // props.dir is on the root, else an ancestor's
  CalendarMove by;
  bool after;
  switch (e.key) {
    case Key::Left:
    case Key::Right:
      by = shift ? CalendarMove::Month : CalendarMove::Day;
      after = (e.key == Key::Right) != rtl;
      break;
    case Key::Down:
    case Key::Up:
      by = shift ? CalendarMove::Year : CalendarMove::Week;
      after = e.key == Key::Down;
      break;
    case Key::PageUp:
    case Key::PageDown:
      by = shift ? CalendarMove::Year : CalendarMove::Month;
      after = e.key == Key::PageDown;
      break;
    case Key::Home:
      by = CalendarMove::StartOfWeek;
      after = false;
      break;
    case Key::End:
      by = CalendarMove::EndOfWeek;
      after = true;
      break;
    default: return;
  }
  e.prevent_default();
  e.stop_propagation();
  calendar_move_focus(c, by, after);
}

// ---------------------------------------------------------------------------------------------
// The dropdowns: native select elements, emulated

struct CalendarOption {
  i32 value = 0;
  Str label;
  bool disabled = false;
};

struct CalendarDropdownProps {
  Slice<const CalendarOption> options;
  i32 value = 0;
  Str aria_label;
  Str select_classes;
  bool disabled = false;
  Fn<void(i32)> on_change;
};

// Typing on the closed select picks the next option starting with what was typed (in the last second).
struct CalendarTypeahead {
  char text[32] = {};
  u32 len = 0;
  u64 at = 0;
};

inline i32 calendar_option_index(Slice<const CalendarOption> options, i32 value) {
  for (usize i = 0; i < options.len; i++)
    if (options[i].value == value) return (i32)i;
  return -1;
}

// The enabled option `step` options from index `at` (clamped to the ends, skipping disabled ones in
// the direction of the step), or -1.
inline i32 calendar_option_step(Slice<const CalendarOption> options, i32 at, i32 step) {
  i32 n = (i32)options.len;
  if (!n) return -1;
  i32 dir = step < 0 ? -1 : 1;
  i32 i = clamp(at + step, 0, n - 1);
  for (i32 j = i; j >= 0 && j < n; j += dir)
    if (!options[j].disabled) return j;
  for (i32 j = i - dir; j >= 0 && j < n; j -= dir)
    if (!options[j].disabled) return j;
  return -1;
}

inline char calendar_lower(char ch) { return ch >= 'A' && ch <= 'Z' ? (char)(ch - 'A' + 'a') : ch; }

inline i32 calendar_typeahead(Slice<const CalendarOption> options, i32 at, CalendarTypeahead& t, Str typed, u64 now) {
  if (now - t.at > 1000000000ull) t.len = 0;
  t.at = now;
  for (char ch : typed)
    if (t.len < sizeof t.text) t.text[t.len++] = calendar_lower(ch);
  bool repeat = t.len > 1;
  for (u32 i = 1; i < t.len; i++) repeat &= t.text[i] == t.text[0];
  Str key = repeat ? Str(t.text, 1) : Str(t.text, t.len);
  i32 n = (i32)options.len;
  for (i32 k = 1; k <= n; k++) {
    i32 i = ((at < 0 ? -1 : at) + (repeat || t.len == 1 ? k : k - 1) + n) % n;
    const CalendarOption& o = options[i];
    if (o.disabled || o.label.len() < key.len()) continue;
    bool match = true;
    for (usize j = 0; j < key.len() && match; j++) match = calendar_lower(o.label[j]) == key[j];
    if (match) return i;
  }
  return -1;
}

inline bool calendar_contains(const Element* ancestor, const Element* el) {
  for (const Element* p = el; p && ancestor; p = p->parent)
    if (p == ancestor) return true;
  return false;
}

// calendar's Dropdown: the dropdown root holding the select (transparent, over the label)
// and the label showing the selected option with a chevron. The select is a combobox: pressed, or
// with Space, Enter, Alt+Down or F4, it opens its listbox in the top layer, below it, with the
// selected option focused (arrows, Home, End, PageUp, PageDown and typing move between options,
// Enter, Space or a press pick one, Escape or a press outside close it, the focus returns to the
// select); closed, arrows, Home, End, PageUp, PageDown and typing change the value directly, as a
// native select does on Windows.
inline Node* CalendarDropdown(const CalendarDropdownProps& p) {
  using platform::Key;
  StateHandle<bool> open = use_state(false);
  Ref<Element*> select = use_ref<Element*>(nullptr);
  Ref<Element*> current = use_ref<Element*>(nullptr);
  Ref<V2> pointer = use_ref(V2{});
  Ref<CalendarDropdownProps> latest = use_ref(CalendarDropdownProps{});
  latest.set(p);
  Ref<CalendarTypeahead> typeahead = use_ref(CalendarTypeahead{});
  Str list_id = use_id();
  bool is_open = open.get() && !p.disabled;
  PresenceState pr = use_presence(is_open);
  overlay::Layer* layer = overlay::use_dismissable_layer(
      pr.ref,
      {.open = pr.open,
       // A press on the select toggles the list rather than dismissing it.
       .on_interact_outside = [select](Event& e) {
         if (calendar_contains(select.get(), e.target)) e.prevent_default();
       },
       .on_dismiss = [open] { open.set(false); }});
  overlay::use_focus_scope(pr.ref, {.active = pr.open, .trapped = true, .initial_focus = current, .return_focus = select});
  i32 at = calendar_option_index(p.options, p.value);
  Str label = at >= 0 ? p.options[(usize)at].label : Str();
  Document* doc = document();
  Ui* u = &current_ui();
  // The value changes from the closed select (calendar's onChange).
  auto change = [latest](i32 index) {
    const CalendarDropdownProps& q = latest.get();
    if (index < 0 || (usize)index >= q.options.len || q.options[(usize)index].value == q.value) return;
    if (q.on_change) q.on_change(q.options[(usize)index].value);
  };
  Node* sel = div(p.select_classes, label)
                  ->role("combobox")
                  ->aria("label", p.aria_label)
                  ->aria("expanded", is_open ? Str("true") : Str("false"))
                  ->aria("haspopup", "listbox")
                  ->tab_index(0)
                  ->ref(select)
                  ->on(EventType::PointerDown,
                       [open, latest](Event& e) {
                         if (e.button != platform::MouseButton::Left || latest.get().disabled) return;
                         open.set(!open.get());
                       })
                  ->on(EventType::KeyDown,
                       [open, latest, change](Event& e) {
                         const CalendarDropdownProps& q = latest.get();
                         if (q.disabled) return;
                         bool alt = (e.mods & platform::ModAlt) != 0;
                         i32 i = calendar_option_index(q.options, q.value);
                         i32 to = -2;
                         switch (e.key) {
                           case Key::Space:
                           case Key::Enter:
                           case Key::F4: open.set(true); break;
                           case Key::Up:
                           case Key::Left:
                             if (alt) open.set(true);
                             else to = calendar_option_step(q.options, i < 0 ? 0 : i, -1);
                             break;
                           case Key::Down:
                           case Key::Right:
                             if (alt) open.set(true);
                             else to = calendar_option_step(q.options, i, 1);
                             break;
                           case Key::Home: to = calendar_option_step(q.options, -1, 1); break;
                           case Key::End: to = calendar_option_step(q.options, (i32)q.options.len, -1); break;
                           case Key::PageUp: to = calendar_option_step(q.options, i < 0 ? 0 : i, -10); break;
                           case Key::PageDown: to = calendar_option_step(q.options, i, 10); break;
                           default: return;
                         }
                         e.prevent_default();
                         if (to >= 0) change(to);
                       })
                  ->on(EventType::Text, [latest, typeahead, change, u](Event& e) {
                    const CalendarDropdownProps& q = latest.get();
                    if (q.disabled || !e.text.len() || e.text[0] == ' ') return;
                    i32 to = calendar_typeahead(q.options, calendar_option_index(q.options, q.value), typeahead.get(),
                                                e.text, u->now());
                    if (to >= 0) change(to);
                  });
  if (is_open) sel->aria("controls", list_id);
  if (p.disabled) sel->disabled();
  Node* popup = nullptr;
  if (pr.mounted) {
    Node* items = repeat((u32)p.options.len, [&](u32 i) {
      const CalendarOption& o = p.options[i];
      bool selected = (i32)i == at;
      i32 v = o.value;
      Node* item = div(kCalendarOption,
                          el(Tag::Span, kCalendarOptionIndicator, selected ? icon("size-4 text-inherit", icons::Check) : nullptr)
                              ->data("slot", "select-item-indicator"),
                          el(Tag::Span, "", o.label))
                       ->role("option")
                       ->aria("selected", selected ? Str("true") : Str("false"))
                       ->data("slot", "select-item")
                       ->tab_index(-1)
                       ->on_click([latest, open, v] {
                         const CalendarDropdownProps& q = latest.get();
                         open.set(false);
                         if (v != q.value && q.on_change) q.on_change(v);
                       });
      if (selected) item->data("state", "checked")->ref(current);
      if (o.disabled) item->data("disabled", "")->aria("disabled", "true");
      return item;
    });
    Node* list = div(kCalendarListbox, items)
                     ->ref(pr.ref)
                     ->role("listbox")
                     ->attr("id", list_id)
                     ->aria("label", p.aria_label)
                     ->tab_index(-1)
                     ->data("slot", "select-content")
                     ->data("state", overlay::data_state(pr.open))
                     ->on(EventType::PointerLeave, [pointer](Event& e) { pointer.set(e.pos); })
                     ->on(EventType::PointerMove, [doc, pointer](Event& e) {
                       if (e.pos == pointer.get()) return;
                       pointer.set(e.pos);
                       Element* item = e.target;
                       while (item && item != e.current && item->parent != e.current) item = item->parent;
                       if (item && item != e.current && doc->focus != item) focus(doc, item, false);
                     })
                     ->on(EventType::KeyDown,
                          [doc, u, open, latest](Event& e) {
                            Element* list = e.current;
                            if (e.key == Key::Tab || ((e.key == Key::Up || e.key == Key::Down) && (e.mods & platform::ModAlt)) ||
                                e.key == Key::F4) {
                              // Like a native select: these pick the focused option and close.
                              e.prevent_default();
                              Element* f = doc->focus;
                              if (f && f != list && calendar_contains(list, f)) click(doc, f);
                              else open.set(false);
                              return;
                            }
                            if (e.key == Key::PageUp || e.key == Key::PageDown) {
                              e.prevent_default();
                              Element* f = doc->focus;
                              for (u32 k = 0; k < 10 && f; k++) {
                                Element* n = e.key == Key::PageDown ? f->next : f->prev;
                                while (n && find_attr(n, "data-disabled")) n = e.key == Key::PageDown ? n->next : n->prev;
                                if (!n) break;
                                f = n;
                              }
                              if (f && f != doc->focus && f->parent == list) focus_into_view(doc, f, list);
                              return;
                            }
                            (void)latest;
                            overlay::menu_key(doc, list, e, u->now(), {.role = "option", .loop = false});
                          })
                     ->on(EventType::Text, [doc, u](Event& e) {
                       overlay::menu_key(doc, e.current, e, u->now(), {.role = "option", .loop = false});
                     })
                     ->on(EventType::FocusIn, [pointer](Event& e) {
                       // Opening or navigating the list can put a different option under a resting pointer.
                       pointer.set(e.pos);
                       // The selected option takes the focus as the list opens: show it.
                       if (e.target && e.target != e.current) scroll_into_view(e.target);
                     });
    popup = overlay::Portal(
        {.open = pr.open, .slot = "select-portal"},
        overlay::layer_scope(layer,
                             overlay::AnchoredContent({.anchor = select,
                                                       .side = SideBottom,
                                                       .align = overlay::AnchoredAlign::Start,
                                                       .side_offset = 4,
                                                       .name = "select"},
                                                      list)));
  }
  Node* root = el(Tag::Span, kCalendarDropdownRoot, sel,
                     el(Tag::Span, kCalendarCaptionLabelDropdown, label, icon(kCalendarChevron, icons::ChevronDown))
                         ->aria("hidden", "true"),
                     popup);
  if (p.disabled) root->data("disabled", "true");
  return root;
}

// What a month grid's handlers capture: the core and the month the grid shows.
struct CalendarGridArgs {
  Ref<CalendarCore> core;
  Date month;
};

// <Calendar>: see the top of the file.
inline Node* Calendar(const CalendarProps& p) {
  const DateLocale& loc = p.locale ? *p.locale : kLocaleEnUS;
  Date today = p.today.valid() ? p.today : date_today();
  u32 wso = p.iso_week ? 1 : p.week_starts_on >= 0 ? (u32)p.week_starts_on % 7 : loc.week_starts_on;
  u32 fwcd = p.first_week_contains_date ? p.first_week_contains_date : loc.first_week_contains_date;
  u32 n = clamp(p.number_of_months, 1u, 12u);
  bool month_dd = p.caption_layout == CaptionLayout::Dropdown || p.caption_layout == CaptionLayout::DropdownMonths;
  bool year_dd = p.caption_layout == CaptionLayout::Dropdown || p.caption_layout == CaptionLayout::DropdownYears;
  // calendar's getNavMonths: the year dropdown spans the last 100 years by default.
  Date fallback_start = add_years(today, -100);
  if (!fallback_start.valid()) fallback_start = Date{INT32_MIN, 1, 1};
  Date nav_start = p.start_month.valid() ? start_of_month(p.start_month) : year_dd ? start_of_year(fallback_start) : Date{};
  Date nav_end = p.end_month.valid() ? end_of_month(p.end_month) : year_dd ? end_of_year(today) : Date{};
  if (nav_start.valid() && nav_end.valid() && nav_start > nav_end) nav_end = end_of_month(nav_start);
#if IW_DEBUG
  if (const char* message = p.single.diagnostic()) IW_PANIC("%s (single)", message);
  if (const char* message = p.range.diagnostic()) IW_PANIC("%s (range)", message);
  if (const char* message = p.multiple.diagnostic()) IW_PANIC("%s (multiple)", message);
#endif
  StateHandle<Date> month = use_state(start_of_month(p.default_month.valid() ? p.default_month : today));
  StateHandle<CalendarSelection> selection = use_state_with([&] {
    CalendarSelection s;
    s.single = p.single.default_value;
    s.dates.append(p.multiple.default_value.data, (u32)p.multiple.default_value.len);
    s.range = p.range.default_value;
    return s;
  });
  StateHandle<CalendarFocus> focus = use_state(CalendarFocus{});
  Ref<CalendarCore> core = use_ref(CalendarCore{});
  Ref<Element*> focus_el = use_ref<Element*>(nullptr);

  Date first = calendar_first_month(p.month.valid() ? p.month : month.get(), nav_start, nav_end, n);
  if (!p.month.valid() && month.get() != first)
    use_layout_effect([month, first] { month.set(first); }, first);
  // The months shown (calendar's getDisplayMonths) and the previous and next ones the
  // buttons go to (getPreviousMonth, getNextMonth).
  Date months[12];
  u32 shown = 0;
  for (u32 i = 0; i < n; i++) {
    Date m = add_months(first, (i32)i);
    if (!m.valid() || (nav_end.valid() && m > nav_end)) break;
    months[shown++] = m;
  }
  u32 step = p.paged_navigation ? n : 1;
  Date previous, next;
  if (!p.disable_navigation) {
    Date p_raw = add_months(first, -(i32)step);
    Date n_raw = add_months(first, (i32)step);
    previous = calendar_first_month(p_raw.valid() ? p_raw : Date{INT32_MIN, 1, 1}, nav_start, nav_end, n);
    next = calendar_first_month(n_raw.valid() ? n_raw : Date{INT32_MAX, 12, 1}, nav_start, nav_end, n);
    if (previous == first) previous = {};
    if (next == first) next = {};
  }

  CalendarCore& c = core.get();
  c.props = p;
  c.locale = &loc;
  c.today = today;
  c.nav_start = nav_start;
  c.nav_end = nav_end;
  c.first = first;
  c.previous = previous;
  c.next = next;
  c.week_starts_on = wso;
  c.shown = shown;
  c.month = month;
  c.selection = selection;
  c.focus = focus;
  c.focus_el = focus_el;

  CalendarSelectionView sel = calendar_selection_view(p, selection.get());
  CalendarFocus fs = focus.get();
  bool interactive = p.mode != CalendarMode::None || p.on_day_click;

  // The days of each month, six weeks at most (calendar's getDates and getMonths).
  struct Day {
    Date date;
    u16 flags;
    u32 custom;
  };
  struct MonthView {
    Date month;
    i64 start_day;  // day number of the first cell of the first week (may lie outside Date)
    u32 weeks;
  };
  MonthView views[12];
  Day* days = alloc<Day>((usize)shown * 42);
  for (u32 i = 0; i < shown; i++) {
    Date m = months[p.reverse_months ? shown - 1 - i : i];
    i64 start_day = date_detail::start_of_week_days(day_number(m), wso);
    i64 end_day = date_detail::start_of_week_days(day_number(end_of_month(m)), wso) + 6;
    u32 count = (u32)min<i64>(end_day - start_day + 1, 42);
    if (p.fixed_weeks && count < 42) count = 42;
    views[i] = {m, start_day, count / 7};
    for (u32 k = 0; k < count; k++) {
      Date d = civil_from_days(start_day + (i64)k);
      Day& day = days[i * 42 + k];
      day.date = d;
      if (!d.valid()) {
        day.flags = CalHidden | CalDisabled;
        day.custom = 0;
        continue;
      }
      day.flags = calendar_flags(c, sel, d, m, &day.custom);
      if (!(day.flags & (CalHidden | CalDisabled)) && fs.day.valid() && fs.day == d && fs.month == m) day.flags |= CalFocused;
    }
  }
  // The grid's tab stop: the day focused last, else the
  // selected one, else today, else the first enabled day of the month.
  i32 target = -1, fallback = -1;
  u32 best = 0;
  bool focused_shown = false;
  for (u32 i = 0; i < shown; i++) {
    for (u32 k = 0; k < views[i].weeks * 7; k++) {
      const Day& day = days[i * 42 + k];
      if (interactive && (day.flags & CalFocused)) focused_shown = true;
      if (day.flags & (CalDisabled | CalHidden | CalOutside)) continue;
      if (fallback < 0) fallback = (i32)(i * 42 + k);
      u32 rank = (day.flags & CalFocused) ? 4
                 : fs.last_day.valid() && day.date == fs.last_day && views[i].month == fs.last_month ? 3
                 : (day.flags & CalSelected)                                                     ? 2
                 : (day.flags & CalToday)                                                        ? 1
                                                                                                 : 0;
      if (rank > best) best = rank, target = (i32)(i * 42 + k);
    }
  }
  if (target < 0) target = fallback;
  Date tdate = target >= 0 ? days[target].date : Date{};
  c.target = tdate;
  c.focused_shown = focused_shown;

  Ui* u = &current_ui();
  // Focus the active day or, if it has gone out of view, hand focus to the grid's tab stop.
  use_layout_effect(
      [u, core] {
        const CalendarCore& cc = core.get();
        CalendarFocus f = cc.focus.get();
        if (!f.day.valid()) return;
        if (!cc.focused_shown) {
          if (cc.target.valid()) {
            f.day = cc.target;
            f.month = start_of_month(cc.target);
            cc.focus.set(f);
          }
          return;
        }
        Element* el = cc.focus_el.get();
        if (el && u->document()->focus != el) u->focus(el);
      },
      fs.day, fs.month, focused_shown, tdate);
  if (p.auto_focus) {
    use_layout_effect([focus, tdate] {
      if (!tdate.valid()) return;
      CalendarFocus f = focus.get();
      f.day = tdate;
      f.month = start_of_month(tdate);
      focus.set(f);
    });
  }

  // Previous and next.
  Node* nav = nullptr;
  if (!p.hide_navigation) {
    auto nav_button = [&](bool is_next) {
      Date to = is_next ? next : previous;
      Node* b = el(Tag::Button, calendar_nav_classes(p.button_variant),
                      icon("size-4 rtl:rotate-180", is_next ? icons::ChevronRight : icons::ChevronLeft))
                    ->attr("type", "button")
                    ->aria("label", is_next ? Str("Go to the Next Month") : Str("Go to the Previous Month"))
                    ->on_click([core, is_next] {
                      const CalendarCore& cc = core.get();
                      Date d = is_next ? cc.next : cc.previous;
                      if (d.valid()) calendar_go_to_month(cc, d);
                    });
      if (!to.valid()) b->aria("disabled", "true")->tab_index(-1);
      return b;
    };
    nav = el(Tag::Nav, kCalendarNav, nav_button(false), nav_button(true))->aria("label", "");
  }

  Str day_base = p.show_week_number ? class_literals::joined<kCalendarDay, kCalendarDayFirstWithWeekNumber>
                                    : class_literals::joined<kCalendarDay, kCalendarDayFirst>;
  Str button_classes = calendar_day_button_classes();
  // The classes of a day cell for its flags and custom modifiers, in calendar's order
  // (getClassNamesForModifiers), joined once per render per distinct combination.
  struct ClassMemo {
    u64 key;
    Str classes;
  };
  ClassMemo memo[32];
  u32 memo_len = 0;
  auto day_classes = [&](u16 f, u32 custom) {
    u64 key = (u64)(f & ~CalFocused) | (u64)custom << 16;
    for (u32 i = 0; i < memo_len; i++)
      if (memo[i].key == key) return memo[i].classes;
    Str parts[48];
    u32 k = 0;
    parts[k++] = day_base;
    if (f & CalDisabled) parts[k++] = kCalendarDisabled;
    if (f & CalHidden) parts[k++] = kCalendarHidden;
    if (f & CalOutside) parts[k++] = kCalendarOutside;
    if (f & CalToday) parts[k++] = kCalendarToday;
    for (usize i = 0; i < p.modifiers.len && i < 32; i++)
      if (custom & (1u << i)) parts[k++] = p.modifiers[i].classes;
    if (f & CalRangeStart) parts[k++] = kCalendarRangeStart;
    if (f & CalRangeEnd) parts[k++] = kCalendarRangeEnd;
    if (f & CalRangeMiddle) parts[k++] = kCalendarRangeMiddle;
    Str s = k == 1 ? day_base : calendar_join(parts, k);
    if (memo_len < IW_COUNT(memo)) memo[memo_len++] = {key, s};
    return s;
  };

  auto month_node = [&](u32 vi) -> Node* {
    const MonthView& mv = views[vi];
    Date m = mv.month;
    u32 offset = p.reverse_months ? shown - 1 - vi : vi;
    Str caption = calendar_format(m, "LLLL y", loc);
    // The caption: a label, or the dropdowns with a live region announcing the month.
    Node* cap;
    if (month_dd || year_dd) {
      Node* month_control;
      Node* year_control;
      Ref<CalendarCore> cr = core;
      if (month_dd) {
        CalendarOption* opts = alloc<CalendarOption>(12);
        for (u32 k = 0; k < 12; k++) {
          Date om = Date{m.year, (u16)(k + 1), 1};
          opts[k] = {(i32)k, calendar_format(om, p.month_dropdown_format, loc),
                     (nav_start.valid() && om < start_of_month(nav_start)) || (nav_end.valid() && om > start_of_month(nav_end))};
        }
        month_control = component(CalendarDropdown,
                             CalendarDropdownProps{.options = {opts, 12},
                                                   .value = (i32)m.month - 1,
                                                   .aria_label = "Choose the Month",
                                                   .select_classes = "absolute inset-0 bg-popover opacity-0",
                                                   .disabled = p.disable_navigation,
                                                   .on_change = [cr, m, offset](i32 v) {
                                                     Date to = add_months(Date{m.year, (u16)(v + 1), 1}, -(i32)offset);
                                                     if (const CalendarCore* cc = cr.ptr(); cc && to.valid())
                                                       calendar_go_to_month(*cc, to);
                                                   }});
      } else {
        month_control = el(Tag::Span, "", calendar_format(m, p.month_dropdown_format, loc));
      }
      if (year_dd && nav_start.valid() && nav_end.valid()) {
        // Bound the option list for extreme caller-supplied bounds without overflowing i32.
        constexpr i64 kMaxYearOptions = 1001;
        i64 lo = nav_start.year, hi = nav_end.year;
        if (hi - lo + 1 > kMaxYearOptions) {
          i64 center = clamp<i64>(m.year, lo, hi);
          lo = max(lo, center - kMaxYearOptions / 2);
          hi = min(hi, lo + kMaxYearOptions - 1);
          lo = max((i64)nav_start.year, hi - kMaxYearOptions + 1);
        }
        u32 count = (u32)(hi - lo + 1);
        CalendarOption* opts = alloc<CalendarOption>(count);
        for (u32 k = 0; k < count; k++) {
          i32 y = (i32)(p.reverse_years ? hi - (i64)k : lo + (i64)k);
          opts[k] = {y, calendar_format(Date{y, 1, 1}, "yyyy", loc), false};
        }
        year_control = component(CalendarDropdown,
                            CalendarDropdownProps{.options = {opts, count},
                                                  .value = m.year,
                                                  .aria_label = "Choose the Year",
                                                  .select_classes = "absolute inset-0 bg-popover opacity-0",
                                                  .disabled = p.disable_navigation,
                                                  .on_change = [cr, m, offset](i32 v) {
                                                    Date to = add_months(Date{v, m.month, 1}, -(i32)offset);
                                                    if (const CalendarCore* cc = cr.ptr(); cc && to.valid())
                                                      calendar_go_to_month(*cc, to);
                                                  }});
      } else {
        year_control = el(Tag::Span, "", calendar_format(m, "yyyy", loc));
      }
      Node* live = el(Tag::Span, "sr-only", caption)->role("status")->aria("live", "polite");
      cap = div(kCalendarDropdowns, loc.year_first ? year_control : month_control,
                   loc.year_first ? month_control : year_control, live);
    } else {
      cap = el(Tag::Span, kCalendarCaptionLabel, caption)->role("status")->aria("live", "polite");
    }
    // Weekday headers.
    Node* head = nullptr;
    if (!p.hide_weekdays) {
      Node* wn_header = p.show_week_number
                            ? el(Tag::Th, kCalendarWeekNumberHeader)->aria("label", "Week Number")->attr("scope", "col")
                            : nullptr;
      Node* names = repeat(7, [&](u32 i) {
        u32 wd = (wso + i) % 7;
        return el(Tag::Th, kCalendarWeekday, loc.weekdays_min[wd])->aria("label", loc.weekdays[wd])->attr("scope", "col");
      });
      head = el(Tag::THead, "", el(Tag::Tr, kCalendarWeekdays, wn_header, names))->aria("hidden", "true");
    }
    // Weeks.
    Node* weeks = repeat(mv.weeks, [&](u32 w) {
      Node* wn = nullptr;
      if (p.show_week_number) {
        Date d0;
        for (u32 k = 0; k < 7 && !d0.valid(); k++) d0 = days[vi * 42 + w * 7 + k].date;
        if (d0.valid()) {
          u32 number = p.iso_week ? iso_week(d0) : week_of_year(d0, wso, fwcd);
          wn = el(Tag::Td, kCalendarWeekNumber, div(kCalendarWeekNumberInner, fmt("%02u", number)))
                   ->attr("scope", "row")
                   ->role("rowheader")
                   ->aria("label", fmt("Week %u", number));
        } else {
          wn = el(Tag::Td, kCalendarWeekNumber)->attr("scope", "row")->role("rowheader");
        }
      }
      Node* cells = repeat(7, [&](u32 k) {
        const Day& day = days[vi * 42 + w * 7 + k];
        Date d = day.date;
        u16 f = day.flags;
        bool hidden = f & CalHidden;
        DayModifiers mods = calendar_modifiers(f, day.custom);
        Node* content = nullptr;
        if (!hidden && interactive) {
          bool single = (f & CalSelected) && !(f & (CalRangeStart | CalRangeEnd | CalRangeMiddle));
          char label[192];
          usize ln = date_format(d, loc.date_full, loc, label, sizeof label);
          Str lab = Str(label, min(ln, sizeof label));
          Str aria = (f & CalToday) && (f & CalSelected) ? fmt("Today, %.*s, selected", (int)lab.len(), lab.ptr)
                     : (f & CalToday)                    ? fmt("Today, %.*s", (int)lab.len(), lab.ptr)
                     : (f & CalSelected)                 ? fmt("%.*s, selected", (int)lab.len(), lab.ptr)
                                                         : str(lab);
          Node* extra = p.day_content ? p.day_content(d, mods) : nullptr;
          Node* b = el(Tag::Button, button_classes, fmt("%u", (u32)d.day), extra)
                        ->data("slot", "button")
                        ->attr("type", "button")
                        ->data("day", calendar_format(d, loc.date_numeric, loc))
                        ->data("selected-single", single ? Str("true") : Str("false"))
                        ->tab_index((i32)(vi * 42 + w * 7 + k) == target ? 0 : -1)
                        ->aria("label", aria);
          if (p.mode == CalendarMode::Range && (sel.range.from.valid() || sel.range.to.valid())) {
            b->data("range-start", (f & CalRangeStart) ? Str("true") : Str("false"))
                ->data("range-end", (f & CalRangeEnd) ? Str("true") : Str("false"))
                ->data("range-middle", (f & CalRangeMiddle) ? Str("true") : Str("false"));
          }
          if (f & CalDisabled) b->disabled();
          if (f & CalFocused) b->ref(focus_el);
          content = b;
        } else if (!hidden) {
          content = txt("", fmt("%u", (u32)d.day));
        }
        Node* td = el(Tag::Td, day_classes(f, day.custom), content)->role("gridcell");
        if (d.valid()) td->data("day", calendar_format(d, "yyyy-MM-dd", loc));
        if (f & CalSelected) td->aria("selected", "true");
        if (!interactive && !hidden) {
          char label[192];
          usize ln = date_format(d, loc.date_full, loc, label, sizeof label);
          Str lab = Str(label, min(ln, sizeof label));
          td->aria("label", (f & CalToday) ? fmt("Today, %.*s", (int)lab.len(), lab.ptr) : str(lab));
        }
        if (f & CalOutside) td->data("month", calendar_format(d, "yyyy-MM", loc));
        if (f & CalSelected) td->data("selected", "true");
        if (f & CalDisabled) td->data("disabled", "true");
        if (hidden) td->data("hidden", "true");
        if (f & CalOutside) td->data("outside", "true");
        if (f & CalFocused) td->data("focused", "true");
        if (f & CalToday) td->data("today", "true");
        return td;
      });
      return el(Tag::Tr, kCalendarWeek, wn, cells);
    });
    CalendarGridArgs ga{core, m};
    Node* grid = el(Tag::Table, kCalendarMonthGrid, head, el(Tag::TBody, "", weeks))
                     ->role("grid")
                     ->aria("multiselectable",
                            p.mode == CalendarMode::Multiple || p.mode == CalendarMode::Range ? Str("true") : Str("false"))
                     ->aria("label", caption);
    if (interactive) {
      grid->on(EventType::Click,
               [ga](Event& e) {
                 Date d;
                 if (!calendar_event_day(e, &d)) return;
                 e.prevent_default();
                 e.stop_propagation();
                 calendar_day_click(ga.core, d, ga.month);
               })
          ->on(EventType::KeyDown,
               [ga, u](Event& e) {
                 Date d;
                 if (!calendar_event_day(e, &d)) return;
                 using platform::Key;
                 const CalendarCore& cc = ga.core.get();
                 if (e.key == Key::Enter || e.key == Key::KpEnter || e.key == Key::Space) {
                   // Before layout moves DOM focus, native activation would click the old button.
                   CalendarFocus f = cc.focus.get();
                   if (f.day.valid() && (f.day != d || f.month != ga.month)) {
                     e.prevent_default();
                     e.stop_propagation();
                     if (e.key == Key::Space && e.repeat) return;
                     if (cc.props.month.valid() && !calendar_in_view(cc, f.month)) {
                       // Only the parent can accept this month. Reconcile its pending props
                       // before selecting, using the same tab stop as the focus effect.
                       auto handle = ga.core;
                       u->render();
                       const CalendarCore* current = handle.ptr();
                       if (current && current->target.valid()) {
                         Date target = current->target;
                         calendar_day_click(handle, target, start_of_month(target));
                       }
                     } else {
                       calendar_day_click(ga.core, f.day, f.month);
                     }
                   }
                   return;
                 }
                 calendar_day_key(cc, e);
               })
          ->on(EventType::FocusIn,
               [ga](Event& e) {
                 Date d;
                 if (!calendar_event_day(e, &d)) return;
                 const CalendarCore& cc = ga.core.get();
                 CalendarFocus f = cc.focus.get();
                 f.day = d;
                 f.month = ga.month;
                 cc.focus.set(f);
               })
          ->on(EventType::FocusOut, [ga](Event& e) {
            Date d;
            if (!calendar_event_day(e, &d)) return;
            const CalendarCore& cc = ga.core.get();
            CalendarFocus f = cc.focus.get();
            f.last_day = f.day;
            f.last_month = f.month;
            f.day = f.month = Date{};
            cc.focus.set(f);
          });
    }
    return div(kCalendarMonth, div(kCalendarMonthCaption, cap), grid);
  };

  Node* root = div(detail::merge(kCalendarRoot, p.classes),
                      div(kCalendarMonths, nav, repeat(shown, [&](u32 i) { return month_node(i); })))
                   ->data("slot", "calendar")
                   ->attr("lang", loc.code);
  if (p.dir.len()) root->attr("dir", p.dir);
  if (p.id.len()) root->attr("id", p.id);
  if (p.aria_label.len()) root->aria("label", p.aria_label);
  switch (p.mode) {
    case CalendarMode::Single: root->data("mode", "single"); break;
    case CalendarMode::Multiple: root->data("mode", "multiple"); break;
    case CalendarMode::Range: root->data("mode", "range"); break;
    default: break;
  }
  if (p.required) root->data("required", "true");
  if (n > 1) root->data("multiple-months", "true");
  if (p.show_week_number) root->data("week-numbers", "true");
  return root;
}

}  // namespace detail

inline constexpr LibraryComponent<detail::Calendar> Calendar{};

}  // namespace iw::ui::components
