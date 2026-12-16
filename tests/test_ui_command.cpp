#include "test.h"
#include "ui/components/command.h"
#include "ui/testing.h"

namespace iw::ui::test_command {
using namespace components;
using testing::Screen;
using testing::Role;
using platform::Key;

template<typename F, typename P> concept DeferrableCommand = requires(F& fn, const P& props) {
  component(fn, props);
};
static_assert(!DeferrableCommand<decltype(Command), CommandProps>);
static_assert(!DeferrableCommand<decltype(CommandDialog), CommandDialogProps>);

TEST(ui_command_immediate_snapshot) {
  const bool variants[] = {false, true};
  for (bool modal : variants) {
    Screen s;
    s.mount(+[](const bool& modal) -> Node* {
      static struct { char label[5], group[6], prompt[5], empty[5], trigger[5], title[6], hint[7]; } source;
      source = {"Find", "Tools", "Type", "None", "Show", "Panel", "Ctrl+F"};
      static CommandItem row;
      row = {cstr(source.label), cstr(source.group), cstr(source.hint)};
      CommandProps props{.items = {&row, 1}, .placeholder = cstr(source.prompt), .empty = cstr(source.empty)};
      Node* node = modal ? CommandDialog({.command = props, .trigger = cstr(source.trigger), .title = cstr(source.title)})
                         : Command(props);
      source = {"xxxx", "xxxxx", "xxxx", "xxxx", "xxxx", "xxxxx", "xxxxxx"};
      row.disabled = true;
      return node;
    }, modal);
    if (modal) {
      auto* open = s.get_by_role(Role::Button, "Show");
      REQUIRE(open);
      s.click(open);
      REQUIRE(s.query_by_role(Role::Dialog, "Panel"));
    }
    REQUIRE(s.query_by_role(Role::Group, "Tools"));
    auto* option = s.query_by_role(Role::Option, "Find", testing::Match::Substring);
    REQUIRE(option);
    EXPECT(!find_attr(option, "aria-disabled"));
    REQUIRE(option->first && option->first->next);
    EXPECT_EQ(testing::text_content(option->first->next).str(), "Ctrl+F");
    auto* input = s.get_by_role(Role::Combobox, "Type");
    REQUIRE(input);
    s.type(input, "z");
    EXPECT(s.query_by_text("None"));
  }
}

static u32 chosen;
static Node* scroll_page() {
  CommandItem rows[100];
  for (u32 i = 0; i < IW_COUNT(rows); ++i) rows[i].label = fmt("Action %u", i);
  return Command({.items = {rows, IW_COUNT(rows)}});
}

TEST(ui_command_scroll_notifies_owner_after_active_commit) {
  Screen s;
  s.mount(scroll_page);
  auto* input = s.get_by_role(Role::Combobox);
  auto* end = s.get_by_role(Role::Option, "Action 99");
  struct Observe { Element* input; Element* end; bool saw = false; } obs{input, end};
  u32 id = add_document_listener(&s.doc, EventType::Scroll, [o = &obs](Event&) {
    const auto* active = find_attr(o->input, "aria-activedescendant");
    const auto* id = find_attr(o->end, "id");
    if (active && id && active->value == id->value) o->saw = true;
  }, true);
  s.focus(input);
  s.key(Key::End);
  EXPECT(obs.saw);
  remove_document_listener(&s.doc, id);
}

TEST(ui_command_scroll_listener_unmounts_during_reveal) {
  // The reveal runs in a layout effect and dispatches Scroll synchronously; the listener's
  // unmount retires that effect while it runs (ASan reports any later write to it).
  Screen s;
  s.mount(scroll_page);
  auto* input = s.get_by_role(Role::Combobox);
  u32 id = add_document_listener(&s.doc, EventType::Scroll, [ui = &s.ui](Event&) { ui->unmount(); }, true);
  s.focus(input);
  s.key(Key::End);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(s.ui.memory().regions, 0u);
  remove_document_listener(&s.doc, id);
}

TEST(ui_command_filter_reveals_active_after_layout) {
  Screen s;
  s.mount(scroll_page);
  auto* input = s.get_by_role(Role::Combobox);
  auto* list = s.get_by_role(Role::ListBox);
  auto* first = s.get_by_role(Role::Option, "Action 0");
  s.focus(input);
  s.key(Key::End);
  REQUIRE(list->scroll().y > 0);
  s.rt.input({.kind = platform::EventKind::Text, .codepoint = 'a'});
  s.act();
  EXPECT_EQ(find_attr(input, "aria-activedescendant")->value, find_attr(first, "id")->value);
  EXPECT(s.box(first).y0 >= s.box(list).y0 && s.box(first).y1 <= s.box(list).y1);
}

TEST(ui_command_scaled_active_row_reveal) {
  const f32 scales[] = {0.5f, 2.0f};
  for (f32 scale : scales) {
    Screen s;
    s.mount(+[](const f32& scale) -> Node* {
      return div(scale < 1 ? Str("origin-top-left scale-50") : Str("origin-top-left scale-200"), scroll_page());
    }, scale);
    auto* list = s.get_by_role(Role::ListBox);
    auto rows = s.get_all_by_role(Role::Option);
    s.focus(s.get_by_role(Role::Combobox));
    Rect port = element_box(list, &s.doc).padding;
    u32 next = 1;
    while (next < rows.len && s.box(rows[next]).y1 <= port.y1) {
      s.key(Key::Down);
      ++next;
    }
    REQUIRE(next < rows.len);
    REQUIRE_EQ(list->scroll().y, 0.0f);
    s.key(Key::Down);
    EXPECTF(s.box(rows[next]).y1 == port.y1, "scale %g, Down: row bottom %g, port bottom %g",
            scale, s.box(rows[next]).y1, port.y1);

    // Put the preceding option 16 local pixels above the port, away from either scroll limit.
    auto* prev = rows[next - 1];
    f32 offset = list->scroll().y + (s.box(prev).y0 - port.y0) / scale + 16;
    REQUIRE(scroll_to(list, {0, offset}));
    REQUIRE_EQ(port.y0 - s.box(prev).y0, 16 * scale);
    s.key(Key::Up);
    EXPECTF(s.box(prev).y0 == port.y0, "scale %g, Up: row top %g, port top %g",
            scale, s.box(prev).y0, port.y0);
  }
}

TEST(ui_command_reveal_under_collapsed_ancestor) {
  Screen s;
  StateHandle<bool> restored;
  s.mount(+[](StateHandle<bool>* const& restored) -> Node* {
    *restored = use_state(false);
    return div(restored->get() ? Str("origin-top-left") : Str("origin-top-left scale-x-0"), component(scroll_page));
  }, &restored);
  auto* input = s.get_by_role(Role::Combobox);
  auto* list = s.get_by_role(Role::ListBox);
  auto* last = s.get_by_role(Role::Option, "Action 99");
  s.focus(input);
  REQUIRE_EQ(s.box(list).w(), 0.0f);
  s.key(Key::End);
  EXPECT_EQ(find_attr(input, "aria-activedescendant")->value, find_attr(last, "id")->value);
  f32 offset = list->scroll().y;
  EXPECT(offset > 0);
  restored.set(true);
  s.act();
  REQUIRE(s.box(list).w() > 0);
  EXPECT_EQ(list->scroll().y, offset);
  EXPECT_EQ(s.box(last).y1, element_box(list, &s.doc).padding.y1);
}

TEST(ui_command_already_visible_sticky_option_does_not_scroll) {
  Screen s;
  s.mount(scroll_page);
  auto* input = s.get_by_role(Role::Combobox);
  auto* list = s.get_by_role(Role::ListBox);
  auto* last = s.get_by_role(Role::Option, "Action 99");
  last->classes = "flex items-center px-2 py-1.5 text-sm sticky bottom-0";
  mark_dirty(last, DirtyStyle);
  s.focus(input);
  s.act();
  REQUIRE_EQ(list->scroll().y, 0.0f);
  REQUIRE_EQ(s.box(last).y1, element_box(list, &s.doc).padding.y1);
  REQUIRE_EQ(find_attr(last, "aria-selected")->value, Str("false"));
  s.key(Key::End);
  EXPECT_EQ(find_attr(input, "aria-activedescendant")->value, find_attr(last, "id")->value);
  EXPECT_EQ(list->scroll().y, 0.0f);
}

TEST(ui_command_navigation_reconciles_only_two_rows_and_input) {
  Screen s;
  s.mount(+[]() -> Node* {
    CommandItem* items = alloc<CommandItem>(10000);
    for (u32 i = 0; i < 10000; ++i) items[i] = {i < 9998 ? Str("Other") : i == 9998 ? Str("Find A") : Str("Find B")};
    return Command({.items = {items, 10000}});
  });
  auto* input = s.get_by_role(Role::Combobox);
  s.type(input, "find");
  REQUIRE_EQ(s.get_all_by_role(Role::Option).len, 2u);
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Down});
  s.rt.frame(nullptr);
  u32 touched = s.rt.stats.render.touched;
  EXPECT_EQ(find_attr(input, "aria-activedescendant")->value, find_attr(s.get_by_role(Role::Option, "Find B"), "id")->value);
  EXPECTF(touched <= 8u, "moving between two matches reconciled %u elements", touched);
  if (test::verbose()) printf("  10,000 rows, 2 matches: %u elements reconciled on Down\n", touched);
}
TEST(ui_command_mount_within_plain_row_budget) {
  constexpr u32 n = 10000;
  auto mounted = [](bool command) {
    Screen s;
    Array<CommandItem> items;
    items.resize(n);
    for (auto& row : items) row.label = "Action";
    struct Props { Slice<const CommandItem> items; bool command; };
    auto before = heap_use();
    s.mount(+[](const Props& p) -> Node* {
      if (p.command) return Command({.items = p.items});
      Str list_id = use_id();
      Node** rows = alloc<Node*>(p.items.len);
      for (u32 i = 0; i < p.items.len; ++i) {
        Str id = fmt("%.*s-%u", (int)list_id.len(), list_id.ptr, i);
        rows[i] = div("flex items-center px-2 py-1.5 text-sm rounded-sm aria-selected:bg-accent aria-disabled:opacity-50",
                         p.items[i].label)->key(i+1)->role("option")->tab_index(-1)
                    ->attr("id", id)->attr("data-slot", "command-item")
                    ->attr("aria-selected", i ? Str("false") : Str("true"));
      }
      return div("", Input({}), div("max-h-72 overflow-y-auto p-1", div("", Slice<Node*>(rows, p.items.len)))
                    ->role("listbox")->on_pointer_down([](Event& e) { e.prevent_default(); })->on_click([] {}),
                    div("hidden", "No results"));
    }, Props{{items.data, items.len}, command});
    auto after = heap_use();
    struct Mount { MemoryStats tree; u64 heap; };
    return Mount{s.ui.memory(), before.exact && after.exact ? after.live - before.live : 0};
  };
  mounted(false);  // warm process-wide text/style caches outside the paired measurements
  auto baseline_mount = mounted(false), command_mount = mounted(true);
  auto plain = baseline_mount.tree, cmd = command_mount.tree;
  u64 baseline = plain.pool_bytes + plain.cold_bytes, actual = cmd.pool_bytes + cmd.cold_bytes;
  EXPECTF(actual * 100 <= baseline * 105, "plain: %llu live bytes, Command: %llu",
          (unsigned long long)baseline, (unsigned long long)actual);
  EXPECT(cmd.components <= plain.components + 3 && cmd.regions <= plain.regions + 3);
  if (baseline_mount.heap) EXPECTF(command_mount.heap * 100 <= baseline_mount.heap * 105,
                                   "plain mount heap delta: %llu, Command: %llu",
                                   (unsigned long long)baseline_mount.heap, (unsigned long long)command_mount.heap);
  if (test::verbose()) printf("  10k live tree bytes: plain %llu, Command %llu; regions %u/%u\n",
                              (unsigned long long)baseline, (unsigned long long)actual, plain.regions, cmd.regions);
  if (test::verbose() && baseline_mount.heap)
    printf("  10k owned heap delta bytes: plain %llu, Command %llu\n",
           (unsigned long long)baseline_mount.heap, (unsigned long long)command_mount.heap);
}
static StateHandle<u32> status;
static Node* dispatch_page() {
  status = use_state(0u);
  const CommandItem rows[] = {{"Open"}, {"Print"}, {"Preview"}};
  return div("", fmt("Status %u", status.get()),
                Command({.items = {rows, IW_COUNT(rows)}, .on_select = [](u32 i) { chosen = i; }}));
}

TEST(ui_command_dispatch_down_then_enter_without_frame) {
  Screen s;
  s.mount(dispatch_page);
  s.focus(s.get_by_role(Role::Combobox));
  chosen = 99;
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Down});
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Enter});
  EXPECT_EQ(chosen, 1u);
}

TEST(ui_command_dispatch_text_then_enter_without_frame) {
  Screen s;
  s.mount(dispatch_page);
  s.focus(s.get_by_role(Role::Combobox));
  chosen = 99;
  s.rt.input({.kind = platform::EventKind::Text, .codepoint = 'p'});
  s.rt.input({.kind = platform::EventKind::Text, .codepoint = 'r'});
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Enter});
  EXPECT_EQ(chosen, 1u);
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Down});
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Enter});
  EXPECT_EQ(chosen, 2u);
}

TEST(ui_command_preserves_active_across_parent_render) {
  Screen s;
  s.mount(dispatch_page);
  s.focus(s.get_by_role(Role::Combobox));
  s.key(Key::Down);
  status.set(1);
  s.act();
  REQUIRE(s.query_by_text("Status 1"));
  const auto* active = find_attr(s.get_by_role(Role::Combobox), "aria-activedescendant");
  REQUIRE(active);
  EXPECT_EQ(active->value, find_attr(s.get_by_role(Role::Option, "Print"), "id")->value);
  chosen = 99;
  s.key(Key::Enter);
  EXPECT_EQ(chosen, 1u);
}

// New items that keep the query (here a hidden row renamed, then a hidden row put first) keep the
// highlighted row while it still shows: Enter runs it at its new index. A query edit starts over.
static StateHandle<u32> sort_rows;
static Node* sort_page() {
  sort_rows = use_state(0u);
  u32 v = sort_rows.get();
  CommandItem rows[5];
  u32 n = 0;
  if (v >= 2) rows[n++] = {"Newest first"};
  rows[n++] = {"Sort by name"};
  rows[n++] = {"Sort by size"};
  rows[n++] = {"Sort by type"};
  rows[n++] = {v >= 1 ? Str("Hide preview") : Str("Show preview")};
  return Command({.items = {rows, n}, .on_select = [](u32 i) { chosen = i; }});
}

TEST(ui_command_new_items_keep_active) {
  Screen s;
  s.mount(sort_page);
  Element* input = s.get_by_role(Role::Combobox);
  s.type(input, "sort by");
  s.key(Key::Down);
  auto active_is = [&](Str label) {
    const Attr* active = find_attr(s.get_by_role(Role::Combobox), "aria-activedescendant");
    Element* option = s.query_by_role(Role::Option, label);
    return active && option && active->value == find_attr(option, "id")->value;
  };
  REQUIRE(active_is("Sort by size"));
  sort_rows.set(1);
  s.act();
  EXPECT(active_is("Sort by size"));
  chosen = 99;
  s.key(Key::Enter);
  EXPECT_EQ(chosen, 1u);
  sort_rows.set(2);
  s.act();
  EXPECT(active_is("Sort by size"));
  chosen = 99;
  s.key(Key::Enter);
  EXPECT_EQ(chosen, 2u);
  s.type(s.get_by_role(Role::Combobox), " ");
  EXPECT(active_is("Sort by name"));
}

// The highlighted row turning disabled gives the highlight to the first result, not to an enabled
// twin further down (the same label in the same group).
static StateHandle<bool> apply_off;
static Node* twin_page() {
  apply_off = use_state(false);
  const CommandItem rows[] = {{"Open"}, {.label = "Apply", .disabled = apply_off.get()}, {"Apply"}};
  return Command({.items = {rows, IW_COUNT(rows)}, .on_select = [](u32 i) { chosen = i; }});
}

TEST(ui_command_disabled_active_skips_twin) {
  Screen s;
  s.mount(twin_page);
  s.focus(s.get_by_role(Role::Combobox));
  s.key(Key::Down);
  auto applies = s.get_all_by_role(Role::Option, "Apply");
  REQUIRE_EQ(applies.len, 2u);
  const Attr* active = find_attr(s.get_by_role(Role::Combobox), "aria-activedescendant");
  REQUIRE(active && active->value == find_attr(applies[0], "id")->value);
  apply_off.set(true);
  s.act();
  chosen = 99;
  s.key(Key::Enter);
  EXPECT_EQ(chosen, 0u);
}

TEST(ui_command_dispatch_ignores_row_filtered_since_last_frame) {
  Screen s;
  s.mount(dispatch_page);
  s.focus(s.get_by_role(Role::Combobox));
  auto* old = s.get_by_role(Role::Option, "Open");
  chosen = 99;
  s.rt.input({.kind = platform::EventKind::Text, .codepoint = 'r'});
  Event click{.type = EventType::Click, .target = old};
  dispatch(&s.doc, click);
  EXPECT_EQ(chosen, 99u);
}
#if IW_DEBUG
TEST(ui_command_unnamed_action_diagnostic) {
  Screen s;
  static u32 warnings;
  warnings = 0;
  auto previous = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "Command item 0") && strstr(msg, "provide a label")) ++warnings;
  };
  s.mount(+[]() -> Node* {
    const CommandItem unnamed[] = {{}};
    return Command({.items = {unnamed, 1}});
  });
  iw_test_log_observer = previous;
  EXPECT_EQ(warnings, 1u);
}
// A shortcut hint is not a name: a row with only a hint still asks for a label.
TEST(ui_command_hint_without_label_diagnostic) {
  Screen s;
  static u32 warnings;
  warnings = 0;
  auto previous = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "Command item 1") && strstr(msg, "provide a label")) ++warnings;
  };
  s.mount(+[]() -> Node* {
    const CommandItem rows[] = {{"Open", "", "Ctrl+O"}, {"", "", "Ctrl+N"}};
    return Command({.items = {rows, IW_COUNT(rows)}});
  });
  iw_test_log_observer = previous;
  EXPECT_EQ(warnings, 1u);
}
#endif
static u32 selections;
static Node* page(const bool& modal) {
  const CommandItem rows[] = {{"Reopen", "Files"}, {"Open folder", "Files"}, {"OPEN", "Files"},
                              {.label = "Open recent", .group = "Files", .disabled = true}, {"Print", "Output"}};
  CommandProps p{.items = {rows, IW_COUNT(rows)}, .on_select = [](u32 i) { ++selections; chosen = i; }};
  return modal ? CommandDialog({.command = p}) : Command(p);
}

TEST(ui_command_empty_placeholder_keeps_accessible_names) {
  Screen s;
  s.mount(+[]() -> Node* { return Command({.placeholder = ""}); });
  EXPECT(s.query_by_role(Role::Combobox, "Search commands"));
  EXPECT(s.query_by_role(Role::ListBox, "Search commands"));
}

TEST(ui_command_rank_group_empty) {
  Screen s;
  s.mount(page, false);
  Element* input = s.query_by_role(Role::Combobox);
  REQUIRE(input);
  s.type(input, "open");
  auto rows = s.get_all_by_role(Role::Option);
  REQUIRE_EQ(rows.len, 4u);
  EXPECT(rows[0] == s.get_by_role(Role::Option, "OPEN"));
  EXPECT(rows[1] == s.get_by_role(Role::Option, "Open folder"));
  EXPECT(rows[3] == s.get_by_role(Role::Option, "Reopen"));
  EXPECT(!s.query_by_role(Role::Group, "Output"));
  s.type(input, "x");
  EXPECT(s.query_by_text("No results"));
  EXPECT(!s.query_by_role(Role::Option));
  s.key(Key::Backspace);
  EXPECT(s.query_by_role(Role::Option, "OPEN"));
}

// A shortcut hint ends its row in the menus' shortcut style; rows without one keep a single text
// child, and search ignores hints.
TEST(ui_command_shortcut_hint) {
  Screen s;
  s.mount(+[]() -> Node* {
    const CommandItem rows[] = {{"Open file", "Files", "Ctrl+O"}, {"Print", "Files"}};
    return Command({.items = {rows, IW_COUNT(rows)}});
  });
  Element* open = s.get_by_role(Role::Option, "Open file", testing::Match::Substring);
  REQUIRE(open && open->first && open->first->next);
  Element* hint = open->first->next;
  EXPECT(!hint->next);
  EXPECT_EQ(testing::text_content(open->first).str(), "Open file");
  EXPECT_EQ(testing::text_content(hint).str(), "Ctrl+O");
  const Attr* slot = find_attr(hint, "data-slot");
  REQUIRE(slot);
  EXPECT_EQ(slot->value, Str("command-shortcut"));
  Element* print = s.get_by_role(Role::Option, "Print");
  REQUIRE(print && print->first);
  EXPECT(!print->first->next);
  s.type(s.get_by_role(Role::Combobox), "ctrl");
  EXPECT(!s.query_by_role(Role::Option));
  EXPECT(s.query_by_text("No results"));
}
// The disabled flag follows the hint: a flag in the third position, where it was before the hint,
// does not compile (write .disabled = true).
template<class T> concept CommandItemFlagThird = requires { T{Str("Archive"), Str("Files"), true}; };
template<class T> concept CommandItemFlagFourth = requires { T{Str("Archive"), Str("Files"), Str("Ctrl+A"), true}; };
static_assert(!CommandItemFlagThird<CommandItem> && CommandItemFlagFourth<CommandItem>);

static u32 rank_calls;
// For the query "rank", a label's leading digit picks its rank (0 First to 3 Hidden); other
// queries hide every row.
static CommandRank digit_rank(Str label, Str q) {
  ++rank_calls;
  const CommandRank ranks[] = {CommandRank::First, CommandRank::Second, CommandRank::Third, CommandRank::Hidden};
  bool digit = q == Str("rank") && label.len() && label[0] >= '0' && label[0] <= '3';
  return digit ? ranks[label[0] - '0'] : CommandRank::Hidden;
}
static String option_labels(Screen& s) {
  String out;
  for (Element* option : s.query_all_by_role(Role::Option)) {
    if (out.len()) out.append('|');
    out.append(testing::text_content(option).str());
  }
  return out;
}

// A rank function orders and hides rows within their sections, ties in source order; an empty
// query shows every row without calling it.
TEST(ui_command_rank_hook) {
  Screen s;
  rank_calls = 0;
  s.mount(+[]() -> Node* {
    const CommandItem rows[] = {{"2 Copy", "Edit"}, {"0 Cut", "Edit"}, {"3 Paste", "Edit"},
                                {"1 Undo", "Edit"}, {"0 Redo", "Edit"}, {"1 Print", "File"}};
    return Command({.items = {rows, IW_COUNT(rows)}, .rank = digit_rank});
  });
  EXPECT_EQ(option_labels(s).str(), "2 Copy|0 Cut|3 Paste|1 Undo|0 Redo|1 Print");
  EXPECT_EQ(rank_calls, 0u);
  Element* input = s.get_by_role(Role::Combobox);
  s.type(input, "rank");
  EXPECT_EQ(rank_calls, 4u * 6u);  // once per row for each of "r", "ra", "ran", "rank"
  EXPECT_EQ(option_labels(s).str(), "0 Cut|0 Redo|1 Undo|2 Copy|1 Print");
  const Attr* active = find_attr(input, "aria-activedescendant");
  REQUIRE(active);
  EXPECT_EQ(active->value, find_attr(s.get_by_role(Role::Option, "0 Cut"), "id")->value);
  s.key(Key::Backspace);
  EXPECT_EQ(option_labels(s).str(), "");
  EXPECT(s.query_by_text("No results"));
  for (int i = 0; i < 3; ++i) s.key(Key::Backspace);
  EXPECT_EQ(rank_calls, 7u * 6u);  // "ran", "ra" and "r"; not the empty query
  EXPECT_EQ(option_labels(s).str(), "2 Copy|0 Cut|3 Paste|1 Undo|0 Redo|1 Print");
}
// A rank is a CommandRank, not a number: neither an int nor a function returning u8 converts.
static_assert(!__is_convertible(int, CommandRank));
static_assert(!__is_convertible(u8 (*)(Str, Str), CommandRanker));

static CommandRank broken_rank(Str label, Str) { return label == Str("Print") ? CommandRank(7) : CommandRank::First; }
// A value cast past Hidden hides the row; debug builds say which label and the valid ranks.
TEST(ui_command_rank_out_of_range) {
  Screen s;
#if IW_DEBUG
  static u32 warnings;
  warnings = 0;
  auto previous = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "Command rank 7 for \"Print\" (item 1) is out of range") &&
        strstr(msg, "return First, Second or Third to show it or Hidden to hide it"))
      ++warnings;
  };
#endif
  s.mount(+[]() -> Node* {
    const CommandItem rows[] = {{"Open"}, {"Print"}};
    return Command({.items = {rows, IW_COUNT(rows)}, .rank = broken_rank});
  });
  s.type(s.get_by_role(Role::Combobox), "p");
#if IW_DEBUG
  iw_test_log_observer = previous;
  EXPECT_EQ(warnings, 1u);
#endif
  EXPECT_EQ(option_labels(s).str(), "Open");
}

TEST(ui_command_disabled_click_preserves_typing) {
  Screen s;
  s.mount(page, false);
  Element* input = s.get_by_role(Role::Combobox);
  s.type(input, "open ");
  Element* disabled = s.get_by_role(Role::Option, "Open recent");
  REQUIRE(disabled);
  chosen = 99;
  s.click(disabled);
  EXPECT_EQ(s.errors, 0u);
  EXPECT_EQ(chosen, 99u);
  EXPECT(s.doc.focus == input);
  // Send text to the current focus; Screen::type would click the editor again.
  s.rt.input({.kind = platform::EventKind::Text, .codepoint = 'r'});
  s.act();
  EXPECT_EQ(testing::value(input), Str("open r"));
  EXPECT(!s.query_by_role(Role::Option, "Open folder"));
}

TEST(ui_command_no_eligible_enter_does_not_submit_form) {
  Screen s;
  static u32 submits;
  submits = 0;
  chosen = 99;
  s.mount(+[]() -> Node* {
    const CommandItem rows[] = {{"Print", "File"}, {.label = "Archive", .group = "File", .disabled = true}};
    return el(Tag::Form, "", Command({.items = {rows, IW_COUNT(rows)},
                                             .on_select = [](u32 i) { chosen = i; }}),
                 Button({}, "Save")->attr("type", "submit"))
        ->on_submit([] { ++submits; });
  });
  Element* input = s.get_by_role(Role::Combobox);
  s.type(input, "arch");
  REQUIRE(s.query_by_role(Role::Option, "Archive"));
  for (int pass = 0; pass < 2; ++pass) {
    if (pass) {
      s.type(input, "x");
      REQUIRE(!s.query_by_role(Role::Option));
    }
    const Key keys[] = {Key::Enter, Key::KpEnter};
    for (Key key : keys) {
      s.key(key);
      EXPECT_EQ(submits, 0u);
      EXPECT_EQ(chosen, 99u);
      EXPECT(s.doc.focus == input);
    }
  }
  s.click(s.get_by_role(Role::Button, "Save"));
  EXPECT_EQ(submits, 1u);
}

TEST(ui_command_keys_keep_editing_focus_and_select_source) {
  Screen s;
  s.mount(page, false);
  Element* input = s.query_by_role(Role::Combobox);
  REQUIRE(input);
  s.type(input, "op");
  auto expect_active = [&](Str label) {
    Element* row = s.get_by_role(Role::Option, label);
    REQUIRE(row);
    const Attr* id = find_attr(row, "id");
    const Attr* active = find_attr(input, "aria-activedescendant");
    REQUIRE(id && id->value.len() && active);
    EXPECT_EQ(active->value, id->value);
    for (Element* option : s.get_all_by_role(Role::Option)) {
      const Attr* selected = find_attr(option, "aria-selected");
      REQUIRE(selected);
      EXPECT_EQ(selected->value, option == row ? Str("true") : Str("false"));
    }
  };
  selections = 0;
  expect_active("Open folder");
  s.key(Key::End);
  expect_active("Reopen");
  s.key(Key::Up);
  expect_active("OPEN");
  EXPECT_EQ(selections, 0u);
  chosen = 99;
  s.key(Key::Enter);
  EXPECT_EQ(chosen, 2u);
  EXPECT_EQ(selections, 1u);
  s.key(Key::Home);
  expect_active("Open folder");
  s.key(Key::Down);
  expect_active("OPEN");
  EXPECT_EQ(selections, 1u);
  s.key(Key::Enter);
  EXPECT_EQ(chosen, 2u);
  EXPECT_EQ(selections, 2u);
  EXPECT(s.doc.focus == input);
  s.type(input, "en");
  expect_active("OPEN");
  s.key(Key::Enter);
  EXPECT_EQ(chosen, 2u);
  EXPECT_EQ(selections, 3u);
  s.click(s.get_by_role(Role::Option, "Reopen"));
  EXPECT_EQ(chosen, 0u);
  EXPECT_EQ(selections, 4u);
}

TEST(ui_command_dialog_escape_during_preedit) {
  Screen s;
  s.mount(page, true);
  Element* trigger = s.get_by_role(Role::Button, "Open commands");
  s.click(trigger);
  Element* input = s.get_by_role(Role::Combobox);
  s.rt.input({.kind = platform::EventKind::CompositionStart});
  s.rt.input({.kind = platform::EventKind::CompositionUpdate, .text = "pr", .caret = 2});
  REQUIRE(text_field_state(&s.rt.text_input, input).composing);
  s.key(Key::Escape);
  REQUIRE(s.query_by_role(Role::Dialog, "Commands"));
  EXPECT(s.doc.focus == input);
  s.rt.input({.kind = platform::EventKind::CompositionEnd});
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog, "Commands"));
  EXPECT(s.doc.focus == trigger);
}

TEST(ui_command_dialog_reopen_during_animated_exit) {
  Screen s({.animate = true});
  s.mount(page, true);
  Element* trigger = s.get_by_role(Role::Button, "Open commands");
  s.click(trigger);
  s.advance(300);
  Element* dialog = s.get_by_role(Role::Dialog, "Commands");
  s.type(s.get_by_role(Role::Combobox), "print");
  REQUIRE_EQ(s.get_all_by_role(Role::Option).len, 1u);
  s.key(Key::Escape);
  s.advance(50);
  REQUIRE(s.query_by_role(Role::Dialog, "Commands") == dialog);
  EXPECT_EQ(testing::value(s.get_by_role(Role::Combobox)), "print");
  s.click(trigger);
  EXPECT(s.query_by_role(Role::Dialog, "Commands") == dialog);
  Element* input = s.get_by_role(Role::Combobox);
  EXPECT_EQ(testing::value(input), Str());
  EXPECT_EQ(s.get_all_by_role(Role::Option).len, 5u);
  EXPECT(s.doc.focus == input);
}

TEST(ui_command_dialog_dismiss_and_restore) {
  Screen s;
  s.mount(page, true);
  Element* trigger = s.query_by_role(Role::Button, "Open commands");
  REQUIRE(trigger);
  s.click(trigger);
  REQUIRE(s.query_by_role(Role::Dialog, "Commands"));
  EXPECT(s.doc.focus == s.get_by_role(Role::Combobox));
  s.key(Key::Escape);
  EXPECT(s.doc.focus == trigger);
  s.click(trigger);
  s.type(s.get_by_role(Role::Combobox), "print");
  chosen = 99;
  s.key(Key::Enter);
  EXPECT_EQ(chosen, 4u);
  EXPECT(s.doc.focus == trigger);
  s.click(trigger);
  EXPECT_EQ(testing::value(s.get_by_role(Role::Combobox)), Str());
}

TEST(ui_command_selected_row_uses_accent_foreground) {
  Screen s;
  s.mount(+[]() -> Node* {
    static constexpr CommandItem rows[] = {{"Open", "Files"}, {"Print", "Files"}};
    return div("[--popover-foreground:#112233] [--accent-foreground:#eeddcc] text-popover-foreground",
                  Command({.items = {rows, IW_COUNT(rows)}, .selected = 1}));
  });
  Element* input = s.get_by_role(Role::Combobox);
  Element* open = s.get_by_role(Role::Option, "Open");
  Element* print = s.get_by_role(Role::Option, "Print");
  REQUIRE(input && open && print);
  // Selected row (index 1) starts highlighted with a checkmark icon.
  EXPECT_EQ(print->style->text.color, rgb(0xeeddcc));
  EXPECT_EQ(open->style->text.color, rgb(0x112233));
  EXPECT(print->last && print->last->tag == Tag::Icon && print->last->icon == icons::Check);
  s.focus(input);
  s.key(Key::Up);
  EXPECT_EQ(open->style->text.color, rgb(0xeeddcc));
  EXPECT_EQ(print->style->text.color, rgb(0x112233));
}

TEST(ui_command_selected_shortcut_stays_right_aligned) {
  Screen s({.viewport = {420, 240}});
  s.mount(+[]() -> Node* {
    static constexpr CommandItem rows[] = {
        {"Open", "Files", "Ctrl+O"},
        {"Save", "Files", "Ctrl+S"},
        {"Plain", "Files"},
    };
    return div("w-96", Command({.items = {rows, IW_COUNT(rows)}, .selected = 0}));
  });
  Element* open_shortcut = s.get_by_text("Ctrl+O");
  Element* save_shortcut = s.get_by_text("Ctrl+S");
  REQUIRE(open_shortcut && save_shortcut);
  Element* open = open_shortcut->parent;
  Element* save = save_shortcut->parent;
  REQUIRE(open && save);
  Element* check = open->last;
  REQUIRE(open_shortcut && save_shortcut && check && check->tag == Tag::Icon && check->icon == icons::Check);
  // Shortcut on a selected row sits directly beside the checkmark (gap-2 = 8 px), not pulled left by a second ms-auto.
  EXPECT_NEAR(check->rect.x0 - open_shortcut->rect.x1, 8.0f, 1.0f);
  EXPECT_NEAR(save_shortcut->rect.x1 - open_shortcut->rect.x1, check->rect.w() + 8.0f, 1.0f);

  // Selected row without a shortcut keeps its checkmark right-aligned.
  Screen s2({.viewport = {420, 240}});
  s2.mount(+[]() -> Node* {
    static constexpr CommandItem rows[] = {{"Plain", "Files"}};
    return div("w-96", Command({.items = {rows, IW_COUNT(rows)}, .selected = 0}));
  });
  Element* plain = s2.get_by_role(Role::Option, "Plain");
  REQUIRE(plain && plain->last && plain->last->tag == Tag::Icon);
  EXPECT_NEAR(plain->rect.x1 - plain->last->rect.x1, 8.0f, 1.0f);
}
}  // namespace iw::ui::test_command
