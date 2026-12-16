#pragma once
// Theme Picker: the window's theme and mode, chosen among the 205 themes of ui/theme.h. A search
// field filters them by name (ASCII case folded: "lime" leaves 11) under the group headers "Light
// and dark (42)", "Dark only (105)" and "Light only (58)"; each row shows the name and 3 swatches
// (background, primary and foreground) of the row the theme shows under the current mode: under
// Graphite Lime (dark only) in Light mode, Blue's swatches are its light row's (#FAFAFA first).
// The window previews the highlighted theme while the input keeps the focus: Up, Down, Home and
// End move the highlight and preview it, and typing keeps the shown theme while it matches, else
// previews the first match ("li" from Inkwell shows Graphite Lime). Enter or a click commits the
// shown theme and calls on_value_change; Escape (left unprevented, so a dialog around the picker
// still closes) or unmounting puts the committed theme back. The Light, Dark and System control
// sets the mode at once and calls on_mode_change; under a theme with one mode it is disabled,
// beside a hint ("Graphite Lime has only a dark mode").
//
//   // Save the id ("graphite-lime"), never an index: a regenerated table can move a theme.
//   ThemePicker({.on_value_change = [s](const ThemeRow& r) { s->theme_id = r.id; },
//                    .on_mode_change = [s](ThemeMode mode) { s->mode = mode; }})
//
// The value is the Runtime's Theme (use_theme): rt.theme.row() and mode(), so the picker cannot
// disagree with the window, and a set_row made elsewhere becomes the committed theme. A Ui without
// a Runtime renders nothing (debug builds log why). The list is a VirtualList of 32 px rows: its
// 384 px render about 27 of the 208 rows (205 themes and 3 headers), and once warm a preview
// (Down, then Up) allocates nothing.
//
// Unity builds: an app that uses this header includes "ui/virtual_list.cpp".
#include "ui/components/input.h"
#include "ui/components/menu.h"
#include "ui/components/numeric_attr.h"
#include "ui/components/toggle_group.h"
#include "ui/icons.h"
#include "ui/runtime.h"
#include "ui/theme.h"
#include "ui/virtual_list.h"

namespace iw::ui::components {

struct ThemePickerProps {
  Fn<void(const ThemeRow&)> on_value_change;  // committed (Enter or a click): save row.id
  Fn<void(ThemeMode)> on_mode_change;         // the mode control: save theme_mode_name(mode)
};

namespace detail {

// A list row: a theme's index in themes(), or this bit and the group of a header.
inline constexpr u16 kThemePickerHeader = 0x8000;
inline constexpr const char* kThemePickerGroups[] = {"Light and dark", "Dark only", "Light only"};

inline char theme_picker_fold(char c) { return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c; }
// A substring of the name, ASCII case folded: "lime" is in "Graphite Lime".
inline bool theme_picker_match(const char* name, Str q) {
  for (const char* s = name;; ++s) {
    usize k = 0;
    while (k < q.len() && s[k] && theme_picker_fold(s[k]) == theme_picker_fold(q[k])) ++k;
    if (k == q.len()) return true;
    if (!*s) return false;
  }
}

struct ThemePickerModel {
  Theme* theme = nullptr;
  Str list_id;
  String query;
  Array<u16> rows;  // the matches of each group after its header; an empty group has no header
  u32 counts[3] = {};
  u32 header_at[3] = {kNoIndex, kNoIndex, kNoIndex};
  u32 matches = 0;
  const ThemeRow* committed = nullptr;  // what Escape and unmounting put back
  const ThemeRow* shown = nullptr;      // the window's theme: committed or a preview
  i32 cursor = -1;                      // shown among the matches, -1 when it does not match
  u64 version = 0;                      // the rows changed (a query edit)
  u64 stamp = 0;                        // the cursor or the committed theme changed
  bool placed = false;                  // the list started at the committed row
  Fn<void(const ThemeRow&)> on_value_change;
  Fn<void(ThemeMode)> on_mode_change;

  void start(Theme* t, Str id) {
    theme = t;
    list_id = id;
    rows.reserve((u32)themes().len + 3);
    filter();
    committed = shown = &t->row();
    cursor = ordinal_of(shown);
  }
  void filter() {
    rows.clear();
    matches = 0;
    Slice<const ThemeRow> all = themes();
    for (u32 g = 0; g < 3; ++g) {
      header_at[g] = rows.len;
      rows.push(u16(kThemePickerHeader | g));
      counts[g] = 0;
      for (u32 i = 0; i < all.len; ++i) {
        if (all[i].group != g || !theme_picker_match(all[i].name, query.str())) continue;
        rows.push((u16)i);
        ++counts[g];
      }
      if (!counts[g]) {
        rows.pop();
        header_at[g] = kNoIndex;
      }
      matches += counts[g];
    }
    ++version;
  }
  // The list row of match k: after its group's header.
  u32 row_of(i32 k) const {
    u32 at = 0;
    for (u32 g = 0; g < 3; ++g) {
      if (!counts[g]) continue;
      if ((u32)k < counts[g]) return at + 1 + (u32)k;
      k -= (i32)counts[g];
      at += 1 + counts[g];
    }
    return kNoIndex;
  }
  // The match at list row i, -1 for a header or past the rows.
  i32 ordinal_at(u32 i) const {
    if (i >= rows.len || (rows[i] & kThemePickerHeader)) return -1;
    u32 headers = 0;
    for (u32 at : header_at) headers += at != kNoIndex && at < i;
    return (i32)(i - headers);
  }
  i32 ordinal_of(const ThemeRow* t) const {
    i32 k = 0;
    for (u16 r : rows) {
      if (r & kThemePickerHeader) continue;
      if (&themes()[r] == t) return k;
      ++k;
    }
    return -1;
  }
  void preview(i32 k) {
    cursor = k;
    shown = &themes()[rows[row_of(k)]];
    ++stamp;
    theme->set_row(*shown);
  }
  void commit() {
    committed = shown;
    ++stamp;
  }
  // False when the committed theme shows already.
  bool restore() {
    if (shown == committed) return false;
    shown = committed;
    cursor = ordinal_of(shown);
    ++stamp;
    theme->set_row(*shown);
    return true;
  }
  // After a query edit: the shown theme stays while it matches, else the first match shows.
  void retarget() {
    cursor = ordinal_of(shown);
    if (cursor < 0 && matches) preview(0);
    else ++stamp;
  }
  // The window's theme changed elsewhere (a set_row the picker did not make): it is committed.
  void adopt() {
    committed = shown = &theme->row();
    cursor = ordinal_of(shown);
    ++stamp;
  }
};

inline Node* theme_picker_row(const ThemePickerModel& m, u32 i) {
  u16 entry = m.rows[i];
  if (entry & kThemePickerHeader) {
    u32 g = entry & 3u;
    return div("flex h-8 items-center bg-background px-2 text-xs font-medium text-muted-foreground",
                  fmt("%s (%u)", kThemePickerGroups[g], m.counts[g]))
        ->role("none");
  }
  const ThemeRow& t = themes()[entry];
  u16 palette = m.theme->dark(t) ? t.dark : t.light;
  auto swatch = [&](u32 column) {
    return div("h-4 w-3 bg-(--swatch)")->var("--swatch", iw::ui::detail::theme_palette_text(palette, column));
  };
  bool committed = &t == m.committed;
  Node* n = div("group/theme-item flex h-8 items-center gap-2 px-2 text-sm hover:bg-selection hover:text-selection-foreground "
                   "aria-selected:bg-selection aria-selected:text-selection-foreground",
                   div("flex shrink-0 overflow-hidden rounded-none border border-border", swatch(0), swatch(6), swatch(1))
                       ->aria("hidden", "true"),
                   div("min-w-0 flex-1 truncate", cstr(t.name)),
                   committed ? icon("size-4 shrink-0 text-primary-text group-hover/theme-item:text-selection-foreground "
                                       "group-aria-selected/theme-item:text-selection-foreground",
                                       icons::Check)
                             : nullptr)
                ->attr("id", decimal_attr_value(entry, m.list_id, "-"))
                ->data("slot", "theme-picker-item")
                ->aria("posinset", decimal_attr_value((u32)m.ordinal_at(i) + 1))
                ->aria("setsize", decimal_attr_value(m.matches));
  if (committed) n->aria("current", "true");
  return n;
}

inline Node* theme_picker_view(const ThemePickerProps& p) {
  Theme* theme = use_theme();
  if (!theme) {
#if IW_DEBUG
    log_info("warning: ThemePicker needs a Runtime: this Ui has none, so it renders nothing; mount it in a "
             "window's Runtime or a testing::Screen");
#endif
    return nullptr;
  }
  auto tick = use_state(0u);
  auto model = use_ref(ThemePickerModel{});
  Str list_id = use_id();
  VirtualListHandle list = use_virtual_list();
  ThemePickerModel& m = model.get();
  if (!m.theme) m.start(theme, list_id);
  else if (&theme->row() != m.shown) m.adopt();
  m.on_value_change = p.on_value_change;
  m.on_mode_change = p.on_mode_change;
  const ThemeRow& row = theme->row();
  u32 cursor_row = m.cursor >= 0 ? m.row_of(m.cursor) : kNoIndex;

  Node* input = Input({.placeholder = "Search themes", .on_input = [model, tick](Event& e) {
                             ThemePickerModel& m = model.get();
                             m.query.clear();
                             m.query.append(e.text);
                             m.filter();
                             m.retarget();
                             tick.set(tick.get() + 1);
                           }})
                    ->role("combobox")
                    ->aria("label", "Search themes")
                    ->aria("expanded", "true")
                    ->aria("autocomplete", "list");
  if (cursor_row != kNoIndex) input->aria("activedescendant", decimal_attr_value(m.rows[cursor_row], list_id, "-"));
  input->on_key_down([model, tick](Event& e) {
    if (e.current->text_field() && e.current->text_field()->ime.active) return;
    ThemePickerModel& m = model.get();
    if (menu_editable_accept(e)) {
      if (m.cursor < 0) return;
      m.commit();
      tick.set(tick.get() + 1);
      Fn<void(const ThemeRow&)> done = m.on_value_change;  // last: it may unmount the picker
      if (done) done(*m.committed);
      return;
    }
    if (e.key == platform::Key::Escape && !e.mods && !e.prevented) {
      if (m.restore()) tick.set(tick.get() + 1);
      return;
    }
    i32 next = menu_editable_destination(e, m.cursor, (i32)m.matches);
    if (next < 0 || next == m.cursor) return;
    m.preview(next);
    tick.set(tick.get() + 1);
  });

  bool one_mode = row.modes() != ThemeGroup::Both;
  Str shown_mode = !one_mode ? theme_mode_name(theme->mode())
                   : row.modes() == ThemeGroup::DarkOnly ? Str("dark")
                                                         : Str("light");
  constexpr Str kModeItem =
      "hover:bg-accent hover:text-accent-foreground "
      "data-[state=on]:bg-selection data-[state=on]:text-selection-foreground "
      "data-[state=on]:border-input data-[state=on]:hover:bg-selection "
      "data-[state=on]:hover:text-selection-foreground "
      "disabled:data-[state=on]:bg-muted disabled:data-[state=on]:text-muted-foreground "
      "disabled:data-[state=on]:border-input";
  Node* modes = components::ToggleGroup(
      {.value = shown_mode,
       .disabled = one_mode,
       .variant = ToggleVariant::Outline,
       .size = ToggleSize::Sm,
       .label = "Mode",
       .on_value_change =
           [theme, model](Str value) {
             ThemeMode mode = ThemeMode::System;
             if (!theme_mode_parse(value, &mode)) return;  // the pressed item again
             theme->set_mode(mode);
             Fn<void(ThemeMode)> changed = model.get().on_mode_change;
             if (changed) changed(mode);
           }},
      components::ToggleGroupItem({.value = "light", .classes = kModeItem}, icon("size-3.5", icons::Sun), "Light"),
      components::ToggleGroupItem({.value = "dark", .classes = kModeItem}, icon("size-3.5", icons::Moon), "Dark"),
      components::ToggleGroupItem({.value = "system", .classes = kModeItem}, icon("size-3.5", icons::Monitor), "System"));
  Node* hint = one_mode ? div("min-w-0 flex-1 truncate text-xs text-muted-foreground",
                                 fmt("%s has only a %s mode", row.name,
                                        row.modes() == ThemeGroup::DarkOnly ? "dark" : "light"))
                        : nullptr;

  Node* results = VirtualList(
      {.count = m.rows.len,
           .focusable = false,
           .keyboard = false,
           .initial_align = ScrollAlign::Center,
           .row = [model](u32 i) { return theme_picker_row(model.get(), i); },
           .row_height = 32,
           .initial_index = cursor_row != kNoIndex ? cursor_row : 0,
           // The swatches of the themes with both modes follow the mode and, in System mode, the system.
           .version = (m.version << 1) | (u64)theme->dark(themes()[0]),
           .classes = "h-96 rounded-none border border-border bg-background",
           .handle = list,
           .row_state = [model](u32 i) -> u32 {
             const ThemePickerModel& m = model.get();
             if (m.rows[i] & kThemePickerHeader) return 0;
             const ThemeRow* t = &themes()[m.rows[i]];
             return (t == m.shown && m.cursor >= 0 ? kRowStateSelected | kRowStateCursor : 0u) |
                    (t == m.committed ? kRowStateApp : 0u);
           },
           .row_state_version = m.stamp,
           .group_header = [model](u32 i) {
             u32 header = kNoIndex;
             for (u32 at : model.get().header_at)
               if (at != kNoIndex && at <= i) header = at;
             return header;
           },
           .aria_label = "Themes"});
  Node* empty = div(m.matches ? Str("hidden")
                                 : Str("absolute inset-0 flex items-center justify-center text-sm text-muted-foreground"),
                       "No themes match")
                    ->role("status");
  if (m.matches) empty->aria("hidden", "true");
  Node* body = div("relative", results, empty)
                   ->on_pointer_down([list](Event& e) {
                     if (list.index_of(e.target) != kNoIndex) e.prevent_default();  // the input keeps the focus
                   })
                   ->on_click([model, list, tick](Event& e) {
                     ThemePickerModel& m = model.get();
                     i32 k = m.ordinal_at(list.index_of(e.target));
                     if (k < 0) return;
                     if (k != m.cursor) m.preview(k);
                     m.commit();
                     tick.set(tick.get() + 1);
                     Fn<void(const ThemeRow&)> done = m.on_value_change;
                     if (done) done(*m.committed);
                   });

  // Moves after the first render keep the cursor's row in view, below its group's pinned header.
  use_layout_effect([model, list] {
    ThemePickerModel& m = model.get();
    if (!m.placed) {
      m.placed = true;
      return;
    }
    if (m.cursor >= 0) list.scroll_to_index(m.row_of(m.cursor), ScrollAlign::Nearest);
  }, m.version, m.stamp);
  use_effect([model] {
    return [model] {
      if (ThemePickerModel* m = model.ptr()) m->restore();  // unmounted during a preview
    };
  });
  return div("flex w-full flex-col gap-2", input, div("flex items-center gap-2", modes, hint), body)
      ->data("slot", "theme-picker");
}

}  // namespace detail

inline Node* ThemePicker(const ThemePickerProps& p) { return component(detail::theme_picker_view, p); }

}  // namespace iw::ui::components
