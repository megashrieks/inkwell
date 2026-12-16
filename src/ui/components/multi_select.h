#pragma once
// MultiSelect: pill-based multi-select combobox with inline search, Backspace pill removal,
// optional custom tag creation (Enter or comma), max selection limit, and controlled/uncontrolled
// selection.
//
//   static constexpr MultiSelectOption tags[] = {
//       {"ui", "UI"}, {"layout", "Layout"}, {"paint", "Paint"}};
//   return MultiSelect({.options = {tags, IW_COUNT(tags)}, .placeholder = "Add tags..."});
#include "ui/components/common.h"
#include "ui/components/numeric_attr.h"
#include "ui/icons.h"
#include "ui/overlay.h"
#include "ui/text_input.h"

namespace iw::ui::components {

struct MultiSelectOption {
  Str value;
  Str label;  // empty: value
  bool disabled = false;
};

struct MultiSelectProps {
  Slice<const MultiSelectOption> options;       // snapshotted before returning
  overlay::Controlled<Slice<const Str>> value;  // set: controlled selection
  Slice<const Str> default_value;               // uncontrolled initial selection
  bool creatable = false;                       // Enter or comma turns typed text into a custom pill
  bool disabled = false;
  bool invalid = false;                         // aria-invalid
  u32 max_selected = 0;                         // 0: unlimited
  Str placeholder = "Select items...";
  Str empty = "No matching items.";
  Str label;                                    // aria-label
  Str id;                                       // for <label htmlFor>
  Str classes;                                  // merged onto the outer control container
  // Valid during the call only: copy strings to keep them.
  Fn<void(Slice<const Str>)> on_value_change;
  Site site = {__builtin_FILE(), __builtin_LINE(), __builtin_COLUMN()};
};

namespace detail {
inline constexpr Str kMultiSelectControl =
    "relative flex min-h-8 w-full flex-wrap items-center gap-1.5 rounded-none border border-input bg-background "
    "px-2 py-1 text-sm text-foreground transition-colors outline-none "
    "focus-within:border-ring focus-within:ring-1 focus-within:ring-ring "
    "aria-invalid:border-destructive data-[disabled]:cursor-not-allowed data-[disabled]:bg-muted "
    "data-[disabled]:text-muted-foreground";
inline constexpr Str kMultiSelectPill =
    "inline-flex h-6 max-w-full items-center gap-1 rounded-none border border-border bg-secondary px-1.5 "
    "text-xs font-medium text-secondary-foreground";
inline constexpr Str kMultiSelectRemove =
    "inline-flex size-4 shrink-0 items-center justify-center rounded-none text-muted-foreground transition-colors "
    "hover:bg-selection hover:text-selection-foreground focus-visible:outline-none focus-visible:ring-1 "
    "focus-visible:ring-ring disabled:pointer-events-none";
inline constexpr Str kMultiSelectInput =
    "h-6 min-w-[6rem] flex-1 border-0 bg-transparent p-0 text-sm text-foreground outline-none "
    "placeholder:text-muted-foreground disabled:cursor-not-allowed";
inline constexpr Str kMultiSelectContent =
    "relative z-50 min-w-(--ui-multi-select-trigger-width) max-h-(--ui-multi-select-content-available-height) "
    "overflow-x-hidden overflow-y-auto rounded-none border border-border bg-popover p-1 text-popover-foreground shadow-lg";
inline constexpr Str kMultiSelectItem =
    "group/option relative flex w-full cursor-default items-center gap-2 rounded-none py-1.5 ps-2 pe-8 text-sm select-none "
    "hover:bg-selection hover:text-selection-foreground data-[highlighted]:bg-selection "
    "data-[highlighted]:text-selection-foreground data-[disabled]:pointer-events-none data-[disabled]:opacity-50";
inline constexpr Str kMultiSelectIndicator =
    "absolute end-2 flex size-4 items-center justify-center text-primary-text "
    "group-hover/option:text-selection-foreground group-data-[highlighted]/option:text-selection-foreground";

inline Str multi_select_label(const MultiSelectOption& o) { return o.label.len() ? o.label : o.value; }

inline char multi_select_lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c; }

inline bool multi_select_iequal(Str a, Str b) {
  if (a.len() != b.len()) return false;
  for (usize i = 0; i < a.len(); ++i)
    if (multi_select_lower(a[i]) != multi_select_lower(b[i])) return false;
  return true;
}

inline bool multi_select_contains_ci(Str haystack, Str needle) {
  if (!needle.len()) return true;
  if (needle.len() > haystack.len()) return false;
  for (usize i = 0; i + needle.len() <= haystack.len(); ++i) {
    bool match = true;
    for (usize j = 0; j < needle.len(); ++j) {
      if (multi_select_lower(haystack[i + j]) != multi_select_lower(needle[j])) {
        match = false;
        break;
      }
    }
    if (match) return true;
  }
  return false;
}

inline Str multi_select_trim(Str s) {
  usize start = 0, end = s.len();
  while (start < end && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) ++start;
  while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) --end;
  return {s.ptr + start, end - start};
}

inline bool multi_select_inside(const Element* ancestor, const Element* el) {
  for (const Element* p = el; p && ancestor; p = p->parent)
    if (p == ancestor) return true;
  return false;
}

inline bool multi_select_has(const Array<String>& values, Str v) {
  for (const auto& item : values)
    if (item.str() == v) return true;
  return false;
}

inline bool multi_select_has_slice(Slice<const Str> values, Str v) {
  for (Str item : values)
    if (item == v) return true;
  return false;
}

inline MultiSelectProps multi_select_snapshot(MultiSelectProps p) {
  usize opt_bytes = p.options.len * sizeof(MultiSelectOption);
  for (const auto& o : p.options) opt_bytes += o.value.len() + o.label.len();
  auto* opts = opt_bytes ? (MultiSelectOption*)current_ui().alloc_bytes(opt_bytes, alignof(MultiSelectOption)) : nullptr;
  char* text = opts ? (char*)(opts + p.options.len) : nullptr;
  auto copy_to = [](char*& dst, Str s) -> Str {
    if (!s.len()) return {};
    memcpy(dst, s.ptr, s.len());
    Str out(dst, s.len());
    dst += s.len();
    return out;
  };
  for (usize i = 0; i < p.options.len; ++i)
    opts[i] = {copy_to(text, p.options[i].value), copy_to(text, p.options[i].label), p.options[i].disabled};
  p.options = {opts, p.options.len};

  auto snap_strs = [&](Slice<const Str> src) -> Slice<const Str> {
    if (!src.len) return {};
    usize bytes = src.len * sizeof(Str);
    for (Str s : src) bytes += s.len();
    auto* arr = (Str*)current_ui().alloc_bytes(bytes, alignof(Str));
    char* cur = (char*)(arr + src.len);
    for (usize i = 0; i < src.len; ++i) arr[i] = copy_to(cur, src[i]);
    return {arr, src.len};
  };
  if (p.value.set) p.value.value = snap_strs(p.value.value);
  p.default_value = snap_strs(p.default_value);
  p.placeholder = str(p.placeholder);
  p.empty = str(p.empty);
  p.label = str(p.label);
  p.id = str(p.id);
  p.classes = str(p.classes);
  return p;
}

struct MultiSelectRow {
  Str value;
  Str label;
  bool selected = false;
  bool disabled = false;
  bool create = false;
};

struct MultiSelectValues {
  Array<String> items;
  bool operator==(const MultiSelectValues& o) const {
    if (items.len != o.items.len) return false;
    for (u32 i = 0; i < items.len; ++i)
      if (items[i].str() != o.items[i].str()) return false;
    return true;
  }
};

struct MultiSelectLive {
  Array<char> text_buf;
  String query_buf;
  Array<MultiSelectOption> options;
  Array<String> selected;
  Array<MultiSelectRow> visible;
  bool controlled = false;
  bool creatable = false;
  bool disabled = false;
  u32 max_selected = 0;
  Fn<void(Slice<const Str>)> on_value_change;
  StateHandle<MultiSelectValues> own;
  StateHandle<bool> open;
  StateHandle<String> query;
  StateHandle<i32> highlight;
  Ref<Element*> input;
  Ui* ui = nullptr;

  const MultiSelectOption* resolve_option(Str tok) const {
    if (!tok.len()) return nullptr;
    for (const auto& o : options)
      if (multi_select_iequal(o.value, tok)) return &o;
    for (const auto& o : options)
      if (multi_select_iequal(multi_select_label(o), tok)) return &o;
    return nullptr;
  }

  void rebuild_visible(Str current_query) {
    query_buf = String(multi_select_trim(current_query));
    Str trimmed = query_buf.str();
    bool at_max = max_selected > 0 && selected.len >= max_selected;
    visible.clear();
    bool exact_match = false;
    for (const auto& o : options) {
      Str lbl = multi_select_label(o);
      if (trimmed.len() && (multi_select_iequal(o.value, trimmed) || multi_select_iequal(lbl, trimmed)))
        exact_match = true;
      if (trimmed.len() && !multi_select_contains_ci(lbl, trimmed) && !multi_select_contains_ci(o.value, trimmed))
        continue;
      bool sel = multi_select_has(selected, o.value);
      bool dis = o.disabled || (!sel && at_max);
      visible.push({o.value, lbl, sel, dis, false});
    }
    if (creatable && trimmed.len() && !exact_match && !multi_select_has(selected, trimmed))
      visible.push({trimmed, trimmed, false, at_max, true});
  }

  void sync(const MultiSelectProps& p, Slice<const Str> active_values, Str current_query) {
    controlled = p.value.set;
    creatable = p.creatable;
    disabled = p.disabled;
    max_selected = p.max_selected;
    on_value_change = p.on_value_change;

    text_buf.clear();
    usize bytes = 0;
    for (const auto& o : p.options) bytes += o.value.len() + o.label.len();
    text_buf.reserve((u32)bytes);
    options.clear();
    options.reserve((u32)p.options.len);
    auto stash = [&](Str s) -> Str {
      if (!s.len()) return {};
      u32 at = text_buf.len;
      for (char c : s) text_buf.push(c);
      return {text_buf.data + at, s.len()};
    };
    for (const auto& o : p.options) options.push({stash(o.value), stash(o.label), o.disabled});

    selected.clear();
    selected.reserve((u32)active_values.len);
    for (Str v : active_values) selected.push(String(v));

    rebuild_visible(current_query);
  }

  i32 first_enabled() const {
    for (u32 i = 0; i < visible.len; ++i)
      if (!visible[i].disabled) return (i32)i;
    return -1;
  }

  i32 clamped_highlight() const {
    i32 hl = highlight.get();
    if (hl < 0 || hl >= (i32)visible.len || visible[(u32)hl].disabled) hl = first_enabled();
    return hl;
  }

  i32 step_enabled(i32 from, i32 dir) const {
    i32 n = (i32)visible.len;
    if (!n) return -1;
    i32 start = from < 0 ? (dir > 0 ? 0 : n - 1) : from + dir;
    for (i32 i = start; i >= 0 && i < n; i += dir)
      if (!visible[(u32)i].disabled) return i;
    return from >= 0 && from < n && !visible[(u32)from].disabled ? from : first_enabled();
  }

  i32 edge_enabled(bool end) const {
    i32 n = (i32)visible.len;
    if (!n) return -1;
    if (!end) return first_enabled();
    for (i32 i = n - 1; i >= 0; --i)
      if (!visible[(u32)i].disabled) return i;
    return -1;
  }

  void commit(Array<String> next) const {
    Array<String> kept;
    if (on_value_change) {
      kept.reserve(next.len);
      for (const auto& s : next) kept.push(String(s.str()));
    }
    Fn<void(Slice<const Str>)> cb = on_value_change;
    if (!controlled && own.alive()) own.set(MultiSelectValues{move(next)});
    if (cb) {
      Array<Str> view;
      view.reserve(kept.len);
      for (const auto& s : kept) view.push(s.str());
      cb(view.slice());
    }
  }

  void toggle_value(Str v) const {
    if (disabled || !v.len()) return;
    Array<String> next;
    next.reserve(selected.len + 1);
    bool removed = false;
    for (const auto& s : selected) {
      if (s.str() == v) {
        removed = true;
        continue;
      }
      next.push(String(s.str()));
    }
    if (!removed) {
      if (max_selected > 0 && next.len >= max_selected) return;
      next.push(String(v));
    }
    commit(move(next));
  }

  void remove_value(Str v) const {
    if (disabled || !v.len()) return;
    Array<String> next;
    next.reserve(selected.len);
    bool removed = false;
    for (const auto& s : selected) {
      if (!removed && s.str() == v) {
        removed = true;
        continue;
      }
      next.push(String(s.str()));
    }
    if (removed) commit(move(next));
  }

  void remove_last() const {
    if (disabled || !selected.len) return;
    Array<String> next;
    next.reserve(selected.len - 1);
    for (u32 i = 0; i + 1 < selected.len; ++i) next.push(String(selected[i].str()));
    commit(move(next));
  }

  void add_tokens(Str raw, String& remainder) const {
    Array<String> next;
    next.reserve(selected.len + 4);
    for (const auto& s : selected) next.push(String(s.str()));
    bool added = false;
    usize seg_start = 0;
    for (usize i = 0; i < raw.len(); ++i) {
      if (raw[i] != ',') continue;
      Str tok = multi_select_trim({raw.ptr + seg_start, i - seg_start});
      if (tok.len()) {
        Str canonical = tok;
        bool blocked = false;
        if (const MultiSelectOption* opt = resolve_option(tok)) {
          if (opt->disabled) blocked = true;
          else canonical = opt->value;
        }
        if (!blocked && !multi_select_has(next, canonical) && (!max_selected || next.len < max_selected)) {
          next.push(String(canonical));
          added = true;
        }
      }
      seg_start = i + 1;
    }
    remainder.clear();
    if (seg_start < raw.len()) remainder.append(Str{raw.ptr + seg_start, raw.len() - seg_start});
    if (added) commit(move(next));
  }

  Str display_for(Str v) const {
    for (const auto& o : options)
      if (o.value == v) return multi_select_label(o);
    return v;
  }
};

inline Node* multi_select_view(const MultiSelectProps& p) {
  using platform::Key;
  auto own = use_state_with([&] {
    MultiSelectValues init;
    init.items.reserve((u32)p.default_value.len);
    for (Str v : p.default_value) {
      if (!v.len() || multi_select_has(init.items, v)) continue;
      if (p.max_selected && init.items.len >= p.max_selected) break;
      init.items.push(String(v));
    }
    return init;
  });
  auto open = use_state(false);
  auto query = use_state_with([] { return String(); });
  auto highlight = use_state(i32{-1});
  auto container = use_ref<Element*>(nullptr);
  auto input = use_ref<Element*>(nullptr);
  auto popup_el = use_ref<Element*>(nullptr);
  auto live = use_ref(MultiSelectLive{});
  Str base_id = use_id();
  Str list_id = fmt("%.*s-list", (int)base_id.len(), base_id.ptr);

  const Array<String>& own_ref = own.get().items;
  u32 sel_count = p.value.set ? (u32)p.value.value.len : own_ref.len;
  Str* sel_ptrs = sel_count ? alloc<Str>(sel_count) : nullptr;
  u32 unique_count = 0;
  for (u32 i = 0; i < sel_count; ++i) {
    Str v = p.value.set ? p.value.value[i] : own_ref[i].str();
    if (!v.len() || multi_select_has_slice({sel_ptrs, unique_count}, v)) continue;
    sel_ptrs[unique_count++] = v;
  }
  Slice<const Str> active_values{sel_ptrs, unique_count};

  bool is_open = open.get() && !p.disabled;
  Str cur_query = query.get().str();
  MultiSelectLive& lv = live.get();
  lv.own = own;
  lv.open = open;
  lv.query = query;
  lv.highlight = highlight;
  lv.input = input;
  lv.ui = &current_ui();
  lv.sync(p, active_values, cur_query);

  i32 hl = is_open ? lv.clamped_highlight() : -1;

  overlay::Layer* layer = overlay::use_dismissable_layer(
      popup_el,
      {.open = is_open,
       .on_interact_outside =
           [container](Event& e) {
             if (multi_select_inside(container.get(), e.target)) e.prevent_default();
           },
       .on_dismiss = [open] { open.set(false); }});

  Node** pills = active_values.len ? alloc<Node*>(active_values.len) : nullptr;
  for (u32 i = 0; i < active_values.len; ++i) {
    Str val = active_values[i];
    Str lbl = lv.display_for(val);
    Node* remove = el(Tag::Button, kMultiSelectRemove, icon("size-3", icons::X)->aria("hidden", "true"))
                       ->attr("type", "button")
                       ->data("slot", "multi-select-remove")
                       ->aria("label", fmt("Remove %.*s", (int)lbl.len(), lbl.ptr))
                       ->on_pointer_down([](Event& e) {
                         e.prevent_default();
                         e.stop_propagation();
                       })
                       ->on_click([live, i](Event& e) {
                         e.stop_propagation();
                         if (MultiSelectLive* cur = live.ptr(); cur && i < cur->selected.len) {
                           String chosen(cur->selected[i].str());
                           cur->remove_value(chosen.str());
                           cur = live.ptr();
                           if (!cur) return;
                         }
                       });
    if (p.disabled) remove->disabled();
    pills[i] = el(Tag::Span, kMultiSelectPill, el(Tag::Span, "truncate", lbl), remove)
                   ->data("slot", "multi-select-pill")
                   ->key(hash_of(val) | 1);
  }

  Str accessible_label = p.label.len() ? p.label : p.placeholder.len() ? p.placeholder : Str("Multi-select");
  Node* field =
      el(Tag::Input, kMultiSelectInput)
          ->ref(input)
          ->attr("type", "text")
          ->data("slot", "multi-select-input")
          ->role("combobox")
          ->aria("label", accessible_label)
          ->aria("expanded", is_open ? Str("true") : Str("false"))
          ->aria("autocomplete", "list")
          ->value(cur_query)
          ->on(EventType::Focus,
               [live](Event&) {
                 if (MultiSelectLive* cur = live.ptr(); cur && !cur->disabled && cur->open.alive() && !cur->open.get()) {
                   cur->open.set(true);
                   if (cur->highlight.alive()) cur->highlight.set(cur->first_enabled());
                 }
               })
          ->on(EventType::Input,
               [live](Event& e) {
                 MultiSelectLive* cur = live.ptr();
                 if (!cur || cur->disabled) return;
                 bool has_comma = false;
                 if (cur->creatable) {
                   for (char c : e.text)
                     if (c == ',') { has_comma = true; break; }
                 }
                 if (has_comma) {
                   String rem;
                   cur->add_tokens(e.text, rem);
                   cur = live.ptr();
                   if (!cur) return;
                   if (cur->query.alive()) cur->query.set(move(rem));
                 } else {
                   if (cur->query.alive()) cur->query.set(String(e.text));
                 }
                 if (cur->open.alive() && !cur->open.get()) cur->open.set(true);
                 cur->rebuild_visible(cur->query.get().str());
                 if (cur->highlight.alive()) cur->highlight.set(cur->first_enabled());
               })
          ->on(EventType::KeyDown, [live](Event& e) {
            MultiSelectLive* cur = live.ptr();
            if (!cur || cur->disabled) return;
            if (e.current->text_field() && e.current->text_field()->ime.active) return;
            Key k = e.key;
            if (k == Key::Backspace && cur->query.get().len() == 0 && cur->selected.len) {
              e.prevent_default();
              cur->remove_last();
              cur = live.ptr();
              if (!cur) return;
              return;
            }
            if (k == Key::Escape) {
              if (cur->open.get()) {
                e.prevent_default();
                cur->open.set(false);
              }
              return;
            }
            if (k == Key::Down || k == Key::Up) {
              e.prevent_default();
              if (!cur->open.get()) {
                cur->open.set(true);
                cur->highlight.set(cur->first_enabled());
                return;
              }
              i32 cur_hl = cur->clamped_highlight();
              i32 next = cur->step_enabled(cur_hl, k == Key::Down ? 1 : -1);
              cur->highlight.set(next);
              return;
            }
            if (k == Key::Home || k == Key::End) {
              if (!cur->open.get()) return;
              e.prevent_default();
              cur->highlight.set(cur->edge_enabled(k == Key::End));
              return;
            }
            if (k == Key::Enter || k == Key::KpEnter) {
              e.prevent_default();
              if (cur->open.get()) {
                i32 idx = cur->clamped_highlight();
                if (idx >= 0 && idx < (i32)cur->visible.len && !cur->visible[(u32)idx].disabled) {
                  Str val = cur->visible[(u32)idx].value;
                  if (const MultiSelectOption* opt = cur->resolve_option(val)) {
                    if (opt->disabled) return;
                    val = opt->value;
                  }
                  String chosen(val);
                  bool clear_query = cur->query.get().len() > 0;
                  cur->toggle_value(chosen.str());
                  cur = live.ptr();
                  if (!cur) return;
                  if (clear_query && cur->query.alive()) cur->query.set(String());
                  return;
                }
              }
              if (cur->creatable) {
                Str trimmed = multi_select_trim(cur->query.get().str());
                if (trimmed.len()) {
                  Str canonical = trimmed;
                  bool blocked = false;
                  if (const MultiSelectOption* opt = cur->resolve_option(trimmed)) {
                    if (opt->disabled) blocked = true;
                    else canonical = opt->value;
                  }
                  if (!blocked && !multi_select_has(cur->selected, canonical) &&
                      (!cur->max_selected || cur->selected.len < cur->max_selected)) {
                    String chosen(canonical);
                    cur->toggle_value(chosen.str());
                    cur = live.ptr();
                    if (!cur) return;
                    if (cur->query.alive()) cur->query.set(String());
                  }
                }
              }
            }
          });
  if (!active_values.len && p.placeholder.len()) field->placeholder(p.placeholder);
  if (p.id.len()) field->attr("id", p.id);
  if (p.disabled) field->disabled();
  if (p.invalid) field->aria("invalid", "true");
  if (is_open) {
    field->aria("controls", list_id);
    if (hl >= 0 && hl < (i32)lv.visible.len)
      field->aria("activedescendant", decimal_attr_value((u32)hl, base_id, "-opt-"));
  }

  Node* control = div(merge(kMultiSelectControl, p.classes), Slice<Node*>(pills, active_values.len), field)
                      ->ref(container)
                      ->data("slot", "multi-select")
                      ->on_pointer_down([live](Event& e) {
                        if (e.button != platform::MouseButton::Left) return;
                        MultiSelectLive* cur = live.ptr();
                        if (!cur || cur->disabled) return;
                        if (Element* inp = cur->input.get(); inp && e.target != inp) {
                          e.prevent_default();
                          focus(cur->ui->document(), inp, false);
                          cur = live.ptr();
                          if (!cur) return;
                        }
                        if (cur->open.alive() && !cur->open.get()) {
                          cur->open.set(true);
                          if (cur->highlight.alive()) cur->highlight.set(cur->first_enabled());
                        }
                      });
  if (p.disabled) control->data("disabled", "");
  if (p.invalid) control->aria("invalid", "true");

  Node* popup = nullptr;
  if (is_open) {
    Node* body = nullptr;
    if (lv.visible.len) {
      Node** rows = alloc<Node*>(lv.visible.len);
      for (u32 i = 0; i < lv.visible.len; ++i) {
        const MultiSelectRow& r = lv.visible[i];
        bool is_hl = (i32)i == hl;
        Node* lead = r.create ? icon("size-3.5 shrink-0 text-primary-text group-hover/option:text-selection-foreground "
                                        "group-data-[highlighted]/option:text-selection-foreground",
                                        icons::Plus)->aria("hidden", "true")
                              : nullptr;
        Node* text = r.create ? el(Tag::Span, "truncate",
                                      fmt("Create \"%.*s\"", (int)r.label.len(), r.label.ptr))
                              : el(Tag::Span, "truncate", r.label);
        Node* mark = r.selected
                         ? el(Tag::Span, kMultiSelectIndicator, icon("size-4", icons::Check))->aria("hidden", "true")
                         : nullptr;
        Node* row = div(kMultiSelectItem, lead, text, mark)
                        ->role("option")
                        ->attr("id", decimal_attr_value(i, base_id, "-opt-"))
                        ->aria("selected", r.selected ? Str("true") : Str("false"))
                        ->data("slot", "multi-select-option")
                        ->data("state", r.selected ? Str("checked") : Str("unchecked"));
        if (is_hl) row->data("highlighted", "");
        if (r.disabled) {
          row->data("disabled", "")->aria("disabled", "true");
        } else {
          i32 idx = (i32)i;
          row->on_pointer_enter([live, idx] {
               if (MultiSelectLive* cur = live.ptr(); cur && cur->highlight.alive()) cur->highlight.set(idx);
             })
              ->on_click([live, idx] {
                MultiSelectLive* cur = live.ptr();
                if (!cur || idx < 0 || idx >= (i32)cur->visible.len) return;
                const MultiSelectRow& picked = cur->visible[(u32)idx];
                if (picked.disabled) return;
                String chosen(picked.value);
                bool clear_query = picked.create || cur->query.get().len() > 0;
                cur->toggle_value(chosen.str());
                cur = live.ptr();
                if (!cur) return;
                if (clear_query && cur->query.alive()) cur->query.set(String());
              });
        }
        rows[i] = row->key(i + 1);
      }
      body = div("flex flex-col", Slice<Node*>(rows, lv.visible.len));
    } else {
      body = div("px-2 py-3 text-sm text-muted-foreground", p.empty)->role("status");
    }
    Node* list = div(kMultiSelectContent, body)
                     ->ref(popup_el)
                     ->attr("id", list_id)
                     ->role("listbox")
                     ->aria("label", accessible_label)
                     ->aria("multiselectable", "true")
                     ->data("slot", "multi-select-content")
                     ->data("state", "open")
                     ->on_pointer_down([](Event& e) { e.prevent_default(); });
    popup = overlay::Portal(
        {.slot = "multi-select-portal"},
        overlay::layer_scope(layer,
                             overlay::AnchoredContent({.anchor = container,
                                                       .align = overlay::AnchoredAlign::Start,
                                                       .side_offset = 4,
                                                       .collision_padding = 8,
                                                       .name = "multi-select"},
                                                      list)));
  }
  return div("relative w-full", control, popup)->data("slot", "multi-select-root");
}

}  // namespace detail

inline Node* MultiSelect(const MultiSelectProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, p.on_value_change || p.disabled,
                                    "MultiSelect: .value with no on_value_change drops every change; "
                                    "use .default_value for a starting value");
#endif
  return component(detail::multi_select_view, detail::multi_select_snapshot(p));
}

}  // namespace iw::ui::components
