#pragma once
// A button and anchored Calendar. Enter, Space or ArrowDown opens at the selection (otherwise
// today); a completed selection or Escape returns focus to the button. A range publishes its first
// end immediately and stays open for the second end. The Input variant is a text field with a
// calendar button: a typed date ("Jun 12, 2025", "6/12/2025", "2025-06-12"; date_parse in the
// picker's locale) selects that date, a date it cannot read or a disabled day marks the field
// aria-invalid and keeps the value, and an empty field clears it. A date ending in a one digit day
// ("2025-02-3") waits for the commit (Enter, leaving the field or opening the calendar), since the
// next digit may change it. ArrowDown in the field opens the calendar; closing it returns focus to
// the field. Presets and typed dates follow `disabled` as the calendar does.
//   DatePicker({.variant = DatePickerVariant::Range,
//                   .range = {.value = dates.get(),
//                             .on_value_change = [dates](DateRange r) { dates.set(r); }}});
//   DatePicker({.variant = DatePickerVariant::Input, .disabled = {.before = date_today()},
//                   .id = "due"});
#include "ui/components/calendar.h"
#include "ui/components/input.h"
#include "ui/components/popover.h"

namespace iw::ui::components {

enum class DatePickerVariant : u8 { Single, Range, Presets, DateOfBirth, Input };

struct DatePickerProps {
  DatePickerVariant variant = DatePickerVariant::Single;
  CalendarControl<Date> single;
  CalendarControl<DateRange> range;
  Date today;
  Str placeholder;
  // Days that cannot be picked or typed (Calendar's disabled). DateOfBirth adds the days after today.
  // Its lists and predicate inputs must outlive the picker's renders and handlers.
  DayMatcher disabled;
  const DateLocale* locale = nullptr;  // null: en-US (the calendar, the labels and typed dates)
  Str id;                              // Input: the text field's id (for a Label)

  const char* diagnostic() const {
    if (variant == DatePickerVariant::Range) {
      if (!(single == CalendarControl<Date>{})) return "DatePicker: use range, not single, for a range picker";
      return range.diagnostic();
    }
    if (!(range == CalendarControl<DateRange>{})) return "DatePicker: use single unless variant is Range";
    return single.diagnostic();
  }
};

namespace detail {

// What the Input variant's field shows while it differs from the formatted value.
struct DatePickerDraft {
  String text;
  Date shown;  // the value the text stands for: a different value replaces it with its own label
  bool active = false, invalid = false;
  bool pending = false;  // a date that one more digit may change: the commit takes it
};

// What the handlers read when they run rather than when they were made.
struct DatePickerLive {
  DayMatcher caller;    // the props' disabled
  DayMatcher disabled;  // the days the calendar, the presets and typed text refuse
  const DateLocale* locale = &kLocaleEnUS;
  StateHandle<bool> open;
  StateHandle<DatePickerDraft> draft;
  overlay::ControllableSetter<Date> set;  // the Input variant's selection
  u32 version = 0;     // counts changes of caller (DateOfBirth's predicate compares equal by it)
  bool stale = false;  // the value moved off the draft's since the last input: the draft is gone
  bool restore_input = false;  // closing returns focus to the field, not the button
};

template<typename T> T controllable_value(const overlay::ControllableSetter<T>& set) {
  const overlay::ControllableSlot<T>* s = set.slot.ptr();
  return s && s->prop.set ? s->prop.value : set.own.get();
}

inline bool date_picker_blank(Str s) {
  for (char c : s)
    if (c != ' ' && c != '\t') return false;
  return true;
}

// Text ending in a one digit number ("2025-02-3"), which the next key may make another date.
inline bool date_picker_unfinished(Str s) {
  auto digit = [](char c) { return c >= '0' && c <= '9'; };
  return s.len() && digit(s[s.len() - 1]) && (s.len() == 1 || !digit(s[s.len() - 2]));
}

// Commits a readable draft: a pending date is published, and the field shows the value in the
// picker's format. Enter, leaving the field and opening the calendar commit whether or not the
// field's text differs from its last commit. May unmount the picker.
inline void date_picker_settle(Ref<DatePickerLive> live) {
  DatePickerLive* l = live.ptr();
  if (!l) return;
  const DatePickerDraft& x = l->draft.get();
  if (!x.active || x.invalid || l->stale) return;
  if (!x.pending) {
    l->draft.update([](DatePickerDraft& y) { y.active = false; });
    return;
  }
  Date d;
  bool ok = date_parse(x.text.str(), *l->locale, &d) && !day_matches(l->disabled, d);
  overlay::ControllableSetter<Date> set = l->set;
  // Cleared before the notification, so the Change or blur that follows finds nothing to publish.
  l->draft.update([ok](DatePickerDraft& y) {
    y.active = !ok;
    y.invalid = !ok;
    y.pending = false;
  });
  if (ok) set(d);
}

// Whether a calendar under root has a day to focus (its grid's tab stop).
inline bool date_picker_day_stop(const Element* root) {
  for (const Element* el = root; el;) {
    if (el->tab_index == 0 && !(el->state & StateDisabled) && find_attr(el, "data-day")) return true;
    if (el->first) {
      el = el->first;
      continue;
    }
    while (el && el != root && !el->next) el = el->parent;
    if (!el || el == root) break;
    el = el->next;
  }
  return false;
}

inline Node* DatePicker(const DatePickerProps& p) {
#if IW_DEBUG
  if (const char* msg = p.diagnostic()) IW_PANIC("%s", msg);
#endif
  using platform::Key;
  const bool range = p.variant == DatePickerVariant::Range;
  const bool typed = p.variant == DatePickerVariant::Input;
  const Date today = p.today.valid() ? p.today : date_today();
  const DateLocale& loc = p.locale ? *p.locale : kLocaleEnUS;
  auto open = use_state(false);
  auto session = use_ref(u32{0});
  auto input = use_ref<Element*>(nullptr);
  auto draft = use_state_with([] { return detail::DatePickerDraft{}; });
  auto live = use_ref(detail::DatePickerLive{});
  detail::DatePickerLive& lv = live.get();
  if (!(lv.caller == p.disabled)) {
    lv.caller = p.disabled;
    lv.version++;
  }
  lv.locale = &loc;
  lv.open = open;
  lv.draft = draft;
  CalendarProps cal{.mode = range ? CalendarMode::Range : CalendarMode::Single,
                    .required = true, .caption_layout = CaptionLayout::Dropdown,
                    .today = today, .disabled = p.disabled, .auto_focus = true, .locale = p.locale};
  if (p.variant == DatePickerVariant::DateOfBirth) {
    cal.end_month = today;
    // The days after today, besides the caller's days whatever their shape.
    cal.disabled = {.fn = [live, today, version = lv.version](Date d) {
      (void)version;
      return d > today || day_matches(live.get().caller, d);
    }};
  }
  lv.disabled = cal.disabled;
  Str label = p.placeholder.len() ? p.placeholder : range ? Str("Pick a date range") : Str("Pick a date");
  auto format = [&](Date d) { return detail::calendar_format(d, "PP", loc); };
  // Keep the outgoing calendar intact while it animates, but start a fresh one on reopen.
  auto set_open = [open, session, live](bool v) {
    if (v && !open.get()) {
      detail::date_picker_settle(live);  // the calendar opens at a pending typed date
      if (!open.alive()) return;
      ++session.get();
      live.get().restore_input = false;
    }
    open.set(v);
  };
  Node* presets = nullptr;
  Node* field = nullptr;
  if (range) {
    auto selection = overlay::use_controllable_state(p.range.value, p.range.default_value,
        static_cast<const Fn<void(DateRange)>&>(p.range.on_value_change));
    DateRange r = selection.value;
    if (r.from.valid()) {
      label = format(r.from);
      if (r.to.valid()) {
        const Str parts[] = {label, "-", format(r.to)};
        label = detail::calendar_join(parts, IW_COUNT(parts));
      }
    }
    cal.default_month = r.from;
    cal.reset_on_select = true;
    // Let the mounted calendar advance an uncontrolled range between renders.
    if (p.range.value.set) cal.range.value = r;
    else cal.range.default_value = r;
    // Disarm the outgoing calendar during exit, even if a reopen is requested before its replacement mounts.
    if (open.get()) {
      cal.range.on_value_change = [open, set = selection.set](DateRange next) {
        if (!open.get()) return;  // A prior input can complete the range before the next render.
        if (next.to.valid()) open.set(false);
        set(next);
      };
    }
  } else {
    auto selection = overlay::use_controllable_state(p.single.value, p.single.default_value,
        static_cast<const Fn<void(Date)>&>(p.single.on_value_change));
    if (selection.value.valid()) label = format(selection.value);
    cal.default_month = selection.value;
    cal.single = {.value = selection.value};
    // As with a range, the outgoing calendar is disarmed, and a pick queued after the first closed it is dropped.
    if (open.get()) {
      cal.single.on_value_change = [open, draft, set = selection.set](Date d) {
        if (!open.get()) return;
        open.set(false);
        if (draft.get().active) draft.update([](detail::DatePickerDraft& x) { x.active = false; });
        set(d);
      };
    }
    if (p.variant == DatePickerVariant::Presets && open.get()) {
      auto preset = [&](Str name, Date d) {
        return Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm,
                           .disabled = day_matches(cal.disabled, d),
                           .on_click = [live, set = selection.set, d] {
                             const detail::DatePickerLive& l = live.get();
                             if (!l.open.get() || day_matches(l.disabled, d)) return;
                             l.open.set(false);
                             set(d);
                           }}, name);
      };
      presets = div("flex flex-wrap gap-2 border-t p-2", preset("Today", today),
                       preset("Tomorrow", add_days(today, 1)), preset("In a week", add_days(today, 7)));
    }
    if (typed) {
      lv.set = selection.set;
      const detail::DatePickerDraft& dr = draft.get();
      if (dr.active && dr.shown != selection.value) lv.stale = true;
      bool drafting = dr.active && !lv.stale;
      Str text = drafting ? str(dr.text.str()) : selection.value.valid() ? label : Str();
      auto on_input = [draft, live, set = selection.set](Event& e) {
        detail::DatePickerLive& l = live.get();
        bool blank = detail::date_picker_blank(e.text);
        Date d;
        bool read = !blank && date_parse(e.text, *l.locale, &d) && !day_matches(l.disabled, d);
        bool pending = read && detail::date_picker_unfinished(e.text);
        bool ok = read && !pending;
        Date shown = ok ? d : blank ? Date{} : detail::controllable_value(set);
        l.stale = false;
        draft.update([&](detail::DatePickerDraft& x) {
          x.text.clear();
          x.text.append(e.text);
          x.shown = shown;
          x.active = true;
          x.invalid = !read && !blank;
          x.pending = pending;
        });
        if (ok || blank) set(shown);  // may unmount the picker
      };
      auto on_change = [live](Event&) { detail::date_picker_settle(live); };
      Node* box = Input({.classes = "bg-background pe-10", .placeholder = label, .id = p.id, .value = text,
                             .invalid = drafting && dr.invalid,
                             .on_input = on_input, .on_change = on_change})
                      ->ref(input)
                      // Change skips a text equal to the last commit: Enter and blur settle a draft themselves.
                      ->on(EventType::KeyDown, [set_open, live](Event& e) {
                        if (e.key == Key::Enter || e.key == Key::KpEnter) return detail::date_picker_settle(live);
                        if (e.key != Key::Down) return;
                        e.prevent_default();
                        set_open(true);
                        if (detail::DatePickerLive* l = live.ptr()) l->restore_input = true;
                      })
                      ->on(EventType::Blur, [live](Event&) { detail::date_picker_settle(live); });
      Node* button = Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Icon,
                                 .classes = "absolute top-1/2 end-2 size-6 -translate-y-1/2"},
                            icon("size-3.5", icons::Calendar))
                         ->aria("label", "Choose date");
      field = components::PopoverAnchor({},
                                        div("relative w-60", box, components::PopoverTrigger({}, button)));
    }
  }
  if (p.variant != DatePickerVariant::DateOfBirth) {
    Date lo = add_years(start_of_year(today), -100);
    Date hi = add_years(end_of_year(today), 50);
    if (cal.default_month.valid()) {
      Date def_lo = start_of_year(cal.default_month);
      Date def_hi = end_of_year(cal.default_month);
      if (lo.valid() && def_lo < lo) lo = def_lo;
      if (hi.valid() && def_hi > hi) hi = def_hi;
    }
    cal.start_month = lo;
    cal.end_month = hi;
  }
  Node* trigger = nullptr;
  if (!typed) {
    trigger = components::PopoverTrigger(
        {}, Button({.variant = ButtonVariant::Outline}, label)->on(EventType::KeyDown, [set_open](Event& e) {
          if (e.key != Key::Down) return;
          e.prevent_default();
          set_open(true);
        }));
  }
  Document* doc = document();
  return components::Popover(
      {.open = open.get(), .on_open_change = set_open}, trigger, field,
      components::PopoverContent({.classes = "w-auto p-0",
                                      .align = typed ? overlay::AnchoredAlign::End : overlay::AnchoredAlign::Start,
                                      // The calendar focuses its day; with none to take it, the popover's own focus goes in.
                                      .on_open_auto_focus = [](Event& e) {
                                        if (detail::date_picker_day_stop(e.target)) e.prevent_default();
                                      },
                                      .on_close_auto_focus = [live, input, doc](Event& e) {
                                        Element* el = input.get();
                                        if (!live.get().restore_input || !el) return;
                                        live.get().restore_input = false;
                                        e.prevent_default();
                                        ui::focus(doc, el, last_input_keyboard(doc));
                                      },
                                      .on_interact_outside = [live](Event&) { live.get().restore_input = false; }},
                                 components::Calendar(cal)->key(session.get()), presets));
}

}  // namespace detail

inline constexpr LibraryComponent<detail::DatePicker> DatePicker{};

}  // namespace iw::ui::components