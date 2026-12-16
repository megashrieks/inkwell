#pragma once
#include "ui/components/dialog.h"
#include "ui/components/input.h"
#include "ui/components/menu.h"
#include "ui/text_input.h"

namespace iw::ui::components {

struct CommandItem {
  Str label, group;
  Str shortcut;  // a hint at the row's end, such as "Ctrl+O"; search ignores it
  bool disabled = false;
};
// Consecutive items with the same group form a section. Within each section, search ranks
// exact matches before prefixes and other substrings; ties retain source order. ASCII folds
// case, other UTF-8 bytes match literally. on_select receives the original source index.
// A query edit highlights the first result; new items or a new rank keep the highlighted row
// while it still shows, enabled (the row with its label in its group nearest its old index: a
// twin does not take the place of a row disabled or hidden since), else the first.
//   const CommandItem actions[] = {{"Open file", "Files", "Ctrl+O"}, {"Print", "Files"},
//                                  {.label = "Archive", .group = "Files", .disabled = true}};
//   return Command({.items = {actions, IW_COUNT(actions)}, .on_select = run_action});
// Call these builders directly, not through component: they snapshot borrowed rows and strings
// in the caller's render before scheduling the component.
//
// A rank function replaces that ranking for non-empty queries: it returns First, Second or Third
// to show a label (earlier tiers first within its section, ties in source order) and Hidden to
// hide it. It runs once per item each time the query changes: keep it allocation-free, and do not
// keep the strings.
//   CommandRank starts(Str label, Str q) {  // case-sensitive prefixes
//     return starts_with(label, q) ? CommandRank::First : CommandRank::Hidden;
//   }
//   return Command({.items = {actions, IW_COUNT(actions)}, .rank = starts});
enum class CommandRank : u8 { First, Second, Third, Hidden };
using CommandRanker = CommandRank (*)(Str label, Str query);
struct CommandProps {
  Slice<const CommandItem> items;
  Str placeholder = "Search commands";
  Str empty = "No results";
  Fn<void(u32)> on_select;
  CommandRanker rank = nullptr;
  i32 selected = -1;  // source index of the currently selected item (-1: none); highlighted on open and shown with a check
};
struct CommandDialogProps {
  CommandProps command;
  Str trigger = "Open commands";
  Str title = "Commands";
};
namespace detail {
struct CommandMatches {
  Array<u32> order;
  Array<u32> enabled;
  Array<u8> ranks;
  Array<u32> prefix;
  u32 visible = 0;
};
inline char command_fold(char c) { return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c; }
inline bool command_byte_equal(char a, char b) {
#ifdef IW_TEST_COMMAND_BYTE_COMPARE
  IW_TEST_COMMAND_BYTE_COMPARE();
#endif
  return command_fold(a) == command_fold(b);
}
// On mismatch, keep the longest proper prefix that is also a suffix of the bytes matched.
inline u32 command_advance(Str q, const u32* prefix, u32 matched, char next) {
  for (;;) {
    if (command_byte_equal(next, q[matched])) return matched + 1;
    if (!matched) return 0;
    matched = prefix[matched - 1];
  }
}
inline u8 command_rank(Str label, Str q, const u32* prefix) {
  if (!q.len()) return 0;
  if (q.len() > label.len()) return 3;
  u32 matched = 0;
  for (usize i = 0; i < label.len(); ++i) {
    matched = command_advance(q, prefix, matched, label[i]);
    if (matched == q.len()) return i + 1 != q.len() ? 2 : label.len() == q.len() ? 0 : 1;
  }
  return 3;
}
inline void command_filter(Slice<const CommandItem> items, Str q, CommandMatches& out, CommandRanker rank = nullptr) {
  out.order.clear();
  out.ranks.clear();
  out.enabled.clear();
  out.visible = 0;
  out.prefix.clear();
  bool custom = rank && q.len();
  if (!custom && q.len() > 1 && items.len) {
    IW_CHECK(q.len() <= UINT32_MAX);
    auto* prefix = out.prefix.push_uninit((u32)q.len());
    prefix[0] = 0;
    for (usize i = 1; i < q.len(); ++i)
      prefix[i] = command_advance(q, prefix, prefix[i - 1], q[i]);
  }
#if IW_DEBUG
  bool warned = false;
#endif
  auto* order = out.order.push_uninit((u32)items.len);
  auto* ranks = out.ranks.push_uninit((u32)items.len);
  for (u32 first = 0; first < items.len;) {
    u32 offsets[4]{}, end = first;
    do {
#ifdef IW_TEST_COMMAND_CANDIDATE
      IW_TEST_COMMAND_CANDIDATE();
#endif
      u8 r;
      if (custom) {
        // A value cast past Hidden would index past the four tiers below: hide it.
        r = (u8)rank(items[end].label, q);
        if (r > (u8)CommandRank::Hidden) {
#if IW_DEBUG
          if (!warned)
            log_info("warning: Command rank %u for \"%.*s\" (item %u) is out of range; "
                     "return First, Second or Third to show it or Hidden to hide it",
                     (unsigned)r, (int)items[end].label.len(), items[end].label.ptr, end);
          warned = true;
#endif
          r = (u8)CommandRank::Hidden;
        }
      } else {
        r = command_rank(items[end].label, q, out.prefix.data);
      }
      ranks[end++] = r;
      ++offsets[r];
      out.visible += r != 3;
    } while (end < items.len && items[end].group == items[first].group);
    u32 at = first;
    for (auto& offset : offsets) { u32 count = offset; offset = at; at += count; }
    for (u32 i = first; i < end; ++i) order[offsets[ranks[i]]++] = i;
    first = end;
  }
  for (u32 i : out.order) if (ranks[i] < 3 && !items[i].disabled) out.enabled.push(i);
}
struct CommandModel {
  CommandMatches matches;
  String query;
  Slice<const CommandItem> source;
  CommandRanker rank = nullptr;
  Array<Element*> rows;
  u32 projection = 0, bound_projection = 0, painted = ~0u;
  i32 cursor = -1;
  i32 last_selected = -1;
  void filter() {
    command_filter(source, query.str(), matches, rank);
    cursor = matches.enabled.len ? 0 : -1;
  }
  void focus_index(i32 index) {
    if (index < 0) return;
    for (u32 k = 0; k < matches.enabled.len; ++k)
      if (matches.enabled[k] == (u32)index) {
        cursor = (i32)k;
        return;
      }
  }
  // New items or a new rank keep the highlighted row while it still shows, enabled: the row with the
  // same label in the same group nearest its old index, among all rows (a twin does not stand in
  // for a row disabled or hidden since). Only a query edit (filter) highlights the first.
  void refilter(Str label, Str group, u32 index) {
    filter();
    if (index == ~0u) return;
    u32 best = ~0u, best_gap = ~0u;
    for (u32 i = 0; i < source.len; ++i) {
      if (source[i].label != label || source[i].group != group) continue;
      u32 gap = i > index ? i - index : index - i;
      if (gap < best_gap) best = i, best_gap = gap;
    }
    for (u32 k = 0; k < matches.enabled.len; ++k)
      if (matches.enabled[k] == best) cursor = (i32)k;
  }
  u32 active() const { return cursor < 0 ? ~0u : matches.enabled[(u32)cursor]; }
  void select(u32 index, Fn<void(u32)> action) const {
    if (index < source.len && matches.ranks[index] < 3 && !source[index].disabled && action) action(index);
  }
};
inline CommandProps command_snapshot(CommandProps p) {
  IW_CHECK(p.items.len < UINT32_MAX && (!p.items.len || p.items.data));
  usize bytes = p.items.len * sizeof(CommandItem);
  for (const auto& item : p.items) bytes += item.label.len() + item.group.len() + item.shortcut.len();
  auto* rows = (CommandItem*)current_ui().alloc_bytes(bytes, alignof(CommandItem));
  char* next = (char*)(rows + p.items.len);
  auto copy = [&](Str s) {
    if (!s.len()) return Str{};
    memcpy(next, s.ptr, s.len());
    Str out(next, s.len());
    next += s.len();
    return out;
  };
  for (u32 i = 0; i < p.items.len; ++i) {
#if IW_DEBUG
    if (!p.items[i].label.len()) log_info("warning: Command item %u has no accessible name; provide a label", i);
#endif
    rows[i] = {copy(p.items[i].label), copy(p.items[i].group), copy(p.items[i].shortcut), p.items[i].disabled};
  }
  p.items = {rows, p.items.len};
  p.placeholder = str(p.placeholder);
  p.empty = str(p.empty);
  return p;
}
struct CommandPart {
  Ref<CommandModel> model;
  Ref<Element*> list;
  Str list_id;
  u32 index;
};
inline Str command_row_id(Str list, u32 index) {
  return fmt("%.*s-%u", (int)list.len(), list.ptr, index);
}
inline const Element* command_event_option(const Event& e) {
  for (auto* row = e.target; row && row != e.current; row = row->parent)
    if (row->parent && row->parent->parent == e.current && find_attr(row, "aria-selected"))
      return row;
  return nullptr;
}
inline void command_selected(Element* row, bool selected) {
  // This is a tree-owned plain option. Only replace its existing value with a static
  // string; normal reconciliation still compares against the live attribute on filter.
  auto* cold = row->cold;
  for (u32 i = 0; i < cold->attrs.len; ++i) {
    Attr& a = cold->attr_buf[i];
    if (a.name == Str("aria-selected")) {
      a.value = selected ? Str("true") : Str("false");
      mark_dirty(row, DirtyStyle);
      return;
    }
  }
}
inline Node* command_editor(const CommandPart& p) {
  auto revision = use_state(0u);
  auto& m = p.model.get();
  u32 active = m.active();
  Node* input = clone(children()[0]);
  if (active != ~0u) input->aria("activedescendant", command_row_id(p.list_id, active));
  input->on_key_down([model = p.model, revision](Event& e) {
    if (e.current->text_field() && e.current->text_field()->ime.active) return;
    auto& m = model.get();
    i32 next = menu_editable_destination(e, m.cursor, (i32)m.matches.enabled.len);
    if (next < 0 || next == m.cursor) return;
    m.cursor = next;
    revision.set(revision.get() + 1);
  });
  use_layout_effect([model = p.model, list = p.list, doc = document()] {
    auto& m = model.get();
    auto* box = list.get();
    if (!box) return;
    u32 active = m.active();
    if (m.bound_projection != m.projection) {
      // Resolve the new projection after reconciliation, never from a previous layout.
      u32 j = 0;
      m.rows.resize(m.matches.order.len);
      for (auto* group = box->first; group; group = group->next)
        for (auto* option = group->first; option; option = option->next)
          if (find_attr(option, "aria-selected")) m.rows[m.matches.order[j++]] = option;
      IW_ASSERT(j == m.rows.len);
      m.bound_projection = m.projection;
    } else if (active != m.painted) {
      if (m.painted != ~0u) command_selected(m.rows[m.painted], false);
      if (active != ~0u) command_selected(m.rows[active], true);
    }
    m.painted = active;
    bool in_command = false;
    for (auto* anc = doc->focus; anc; anc = anc->parent)
      if (anc == box->parent) { in_command = true; break; }
    if (active == ~0u || !in_command) return;
    auto* row = m.rows[active];
    Rect item = paint_detail::border_in_scrollport(row, box);
    f32 start = box->style->layout.border[SideTop], end = box->rect.h() - box->style->layout.border[SideBottom];
    f32 dy = item.y0 < start || item.h() > end - start ? item.y0 - start : max(0.0f, item.y1 - end);
    // Reveal only in this palette. Observers may change it during this call.
    if (dy) scroll_to(box, box->scroll() + V2{0, dy});
  }, active, p.index, revision.get());
  return input;
}
inline Node* command_view(const CommandProps& p) {
  auto model = use_ref(CommandModel{});
  auto revision = use_state(0u);
  auto list = use_ref((Element*)nullptr);
  auto& m = model.get();
  Str list_id = use_id();
  bool initial = m.projection == 0;
  bool refilter = m.rank != p.rank;
  m.rank = p.rank;
  // The highlighted row, read from the old snapshot while it is still valid.
  u32 kept = m.active();
  Str kept_label, kept_group;
  if (kept != ~0u) kept_label = m.source[kept].label, kept_group = m.source[kept].group;
  if (m.source.data != p.items.data || m.source.len != p.items.len) {
    // Both snapshots are valid during reconciliation. The model must keep the new snapshot
    // even when it can keep the old projection: the old parent render is about to be released.
    bool same = m.source.len == p.items.len;
    for (u32 i = 0; same && i < p.items.len; ++i) {
      const auto& a = m.source[i];
      const auto& b = p.items[i];
      same = a.label == b.label && a.group == b.group && a.disabled == b.disabled;
    }
    m.source = p.items;
    refilter |= !same;
  }
  if (refilter) m.refilter(kept_label, kept_group, kept);
  if ((initial || p.selected != m.last_selected) && m.query.len() == 0) m.focus_index(p.selected);
  m.last_selected = p.selected;
  if (!iw::ui::detail::verifying(current_ui())) ++m.projection;
  Str accessible_label = p.placeholder.len() ? p.placeholder : Str("Search commands");
  Node* input = Input({.classes = "h-9 border-0 bg-transparent px-0 py-0 hover:border-transparent focus:border-transparent",
                           .placeholder = p.placeholder, .on_input = [model, revision](Event& e) {
    auto& m = model.get();
    m.query.clear();
    m.query.append(e.text);
    m.filter();
    revision.set(revision.get() + 1);
  }})->role("combobox")->aria("label", accessible_label)->aria("controls", list_id)
     ->aria("expanded", "true")->aria("autocomplete", "list");
  input->on_key_down([model, select = &p.on_select](Event& e) {
    if (e.prevented || e.mods || (e.current->text_field() && e.current->text_field()->ime.active)) return;
    auto& m = model.get();
    if (menu_editable_accept(e)) {
      m.select(m.active(), *select);
      return;
    }
  });
  input = component(command_editor, CommandPart{model, list, list_id, m.projection}, input);
  Node* header = div("flex items-center gap-2 border-b border-border px-3",
                        icon("size-4 shrink-0 text-muted-foreground", icons::Search)->aria("hidden", "true"),
                        input)
                     ->data("slot", "command-input-wrapper");
  u32 group_count = p.items.len ? 1 : 0;
  for (u32 i = 1; i < p.items.len; ++i) group_count += p.items[i].group != p.items[i-1].group;
  Node** groups = alloc<Node*>(group_count);
  u32 count = 0;
  for (u32 first = 0; first < p.items.len;) {
    u32 end = first + 1;
    Str group = p.items[first].group;
    while (end < p.items.len && p.items[end].group == group) ++end;
    Node** rows = alloc<Node*>(end - first);
    for (u32 j = first; j < end; ++j) {
      u32 i = m.matches.order[j];
      bool hidden = m.matches.ranks[i] == 3;
      auto& item = p.items[i];
      Str id = command_row_id(list_id, i);
      Str classes = hidden ? Str("hidden") : Str("group/command-item flex items-center gap-2 px-2 py-1.5 text-sm rounded-sm hover:bg-accent hover:text-accent-foreground aria-selected:bg-accent aria-selected:text-accent-foreground aria-disabled:opacity-50");
      bool checked = p.selected >= 0 && i == (u32)p.selected;
      // Rows without a hint or check keep their single text child.
      Str check_cls = item.shortcut.len()
                          ? Str("size-4 shrink-0 text-primary-text")
                          : Str("size-4 ms-auto shrink-0 text-primary-text");
      Node* check = checked ? icon(check_cls, icons::Check)->aria("hidden", "true") : nullptr;
      Node* row = item.shortcut.len()
          ? div(classes, item.label, el(Tag::Span, kMenuShortcut, item.shortcut)->data("slot", "command-shortcut"), check)
          : check ? div(classes, item.label, check) : div(classes, item.label);
      row->role("option")->tab_index(-1)->attr("id", id)->attr("data-slot", "command-item")
          ->attr("aria-selected", i == m.active() ? Str("true") : Str("false"));
      if (checked) row->data("checked", "true");
      if (hidden) row->attr("aria-hidden", "true");
      if (item.disabled) row->attr("aria-disabled", "true");
      rows[j-first] = row->key(i+1);
    }
    bool shown = m.matches.ranks[m.matches.order[first]] != 3;
    Node* block = div(shown ? Str("") : Str("hidden"),
                         group.len() ? txt("px-2 py-1 text-[10px] font-semibold uppercase text-muted-foreground", group) : nullptr,
                         Slice<Node*>(rows, end-first));
    if (group.len()) block->role("group")->aria("label", group);
    if (!shown) block->aria("hidden", "true");
    groups[count++] = block;
    first = end;
  }
  Node* results = div("max-h-72 overflow-y-auto p-1", Slice<Node*>(groups, count))->role("listbox")
      ->attr("id", list_id)->aria("label", accessible_label)->ref(list)
      ->on_pointer_down([](Event& e) {
        auto* row = command_event_option(e);
        if (row && !find_attr(row, "aria-hidden")) e.prevent_default();
      })->on_click([model, select = &p.on_select](Event& e) {
        auto* row = command_event_option(e);
        if (!row || find_attr(row, "aria-hidden") || find_attr(row, "aria-disabled")) return;
        // The last segment of the generated option ID is its source index, not its rank.
        Str id = find_attr(row, "id")->value;
        usize start = id.len();
        while (start && id[start-1] != '-') --start;
        u32 index = 0;
        for (usize j = start; j < id.len(); ++j) index = index * 10 + u32(id[j] - '0');
        model.get().select(index, *select);
      });
  Node* empty = div(m.matches.visible ? Str("hidden") : Str("px-3 py-4 text-sm text-muted-foreground"), p.empty)->role("status");
  if (m.matches.visible) empty->aria("hidden", "true");
  return div("flex flex-col rounded-md border border-border bg-popover text-popover-foreground shadow-lg "
                "[[data-slot=dialog-content]_&]:border-0 [[data-slot=dialog-content]_&]:shadow-none "
                "[[data-slot=popover-content]_&]:border-0 [[data-slot=popover-content]_&]:shadow-none",
                header, results, empty)
      ->data("slot", "command");
}
inline Node* command_dialog_body(const CommandProps& p) {
  const auto& dialog = use_context(kDialogContext);
  // Keep the search visible during exit; remount only the search if a new open interrupts it.
  struct Session { bool open, key; };
  auto session = use_ref(Session{dialog.open, false});
  if (dialog.open && !session.get().open) session.get().key = !session.get().key;
  session.get().open = dialog.open;
  auto close = dialog.set;
  auto select = &p.on_select;
  auto command = p;
  command.on_select = [close, select](u32 i) {
    // CommandDialog owns its open state. The editor can still receive input until the next frame.
    if (!close.own.alive() || !close.own.get()) return;
    auto action = *select;
    close(false);
    if (action) action(i);
  };
  return component(command_view, command)->key(session.get().key);
}
}  // namespace detail

inline constexpr struct CommandBuilder {
  Node* operator()(const CommandProps& p) const {
    return component(detail::command_view, detail::command_snapshot(p));
  }
} Command{};

// CommandDialog({.command = {.items = actions}, .trigger = "Find action", .title = "Actions"})
inline constexpr struct CommandDialogBuilder {
  Node* operator()(const CommandDialogProps& p) const {
    return Dialog({},
                  DialogTrigger({}, Button({.variant = ButtonVariant::Outline}, str(p.trigger))),
                  DialogContent({.classes = "overflow-hidden p-0 gap-0 max-w-lg", .show_close_button = false,
                                .on_escape_key_down = [](Event& e) {
                                  auto* field = e.target ? e.target->text_field() : nullptr;
                                  if (field && field->ime.active) e.prevent_default();
                                }},
                                DialogTitle({.classes = "sr-only"}, str(p.title)),
                                DialogDescription({.classes = "sr-only"}, "Type to filter and use the arrow keys to choose."),
                                component(detail::command_dialog_body, detail::command_snapshot(p.command))));
  }
} CommandDialog{};

}  // namespace iw::ui::components
