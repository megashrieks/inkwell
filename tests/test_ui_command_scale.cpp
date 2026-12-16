#include "data/command_scale.h"
#include "test.h"
#include "ui/testing.h"

namespace iw::ui::command_scale {

using platform::EventKind;
using platform::Key;
using testing::Role;
using testing::Screen;

struct ScaleProps { Slice<const components::CommandItem> items; };

TEST(ui_command_linear_substring_comparisons) {
  char label[512], hit[512], query[256];
  memset(label, 'a', sizeof(label));
  memset(hit, 'A', sizeof(hit));
  hit[sizeof(hit) - 1] = 'B';
  for (usize i = 0; i < sizeof(query); ++i) query[i] = i % 2 ? 'a' : 'A';
  query[sizeof(query) - 1] = 'b';
  components::CommandItem rows[8]{};
  for (auto& row : rows) row.label = {label, sizeof(label)};
  rows[7].label = {hit, sizeof(hit)};
  components::detail::CommandMatches matches;
  auto before = iw_test_command_byte_comparisons;
  components::detail::command_filter({rows, IW_COUNT(rows)}, {query, sizeof(query)}, matches);
  auto comparisons = iw_test_command_byte_comparisons - before;
  REQUIRE_EQ(matches.visible, 1u);
  REQUIRE_EQ(matches.order[0], 7u);
  REQUIRE_EQ(matches.ranks[7], 2u);
  constexpr usize bound = 2 * (sizeof(label) * IW_COUNT(rows) + sizeof(query));
  EXPECTF(comparisons > 0 && comparisons <= bound, "%llu byte comparisons, bound %zu", comparisons, bound);
  if (test::verbose()) printf("  %llu byte comparisons, bound %zu\n", comparisons, bound);
}

static Node* ScalePage(const ScaleProps& p) {
  return components::Command({.items = p.items, .placeholder = "Filter commands"});
}

TEST(ui_command_scale_warm_typing_1000) {
  Fixture fixture;
  Screen s;
  // Undo is bounded per input (1,000 records by default). A smaller real limit lets this
  // fixture cross the first array growth AND turn the pool over without 500 frames of setup.
  constexpr u32 history_limit = 11;
  s.rt.text_input.options.undo_records = history_limit;
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  s.mount(ScalePage, ScaleProps{fixture.items()});
  Element* input = s.get_by_role(Role::Combobox);
  REQUIRE(input);
  s.focus(input);

  // Real focused key/text dispatch and every consequent frame. Query helpers allocate their
  // result arrays, so observe the DOM only after each edit's allocation window.
  auto edit = [&](Key key, u32 cp) {
    if (!cp) { s.key(key); return; }
    EventResult down = s.rt.input({.kind = EventKind::KeyDown, .key = key, .time = s.clock});
    s.act();
    if (!down.prevented) {
      s.rt.input({.kind = EventKind::Text, .codepoint = cp, .time = s.clock});
      s.act();
    }
    s.rt.input({.kind = EventKind::KeyUp, .key = key, .time = s.clock});
    s.act();
  };
  edit(Key::X, 'x');
  REQUIRE_EQ(s.query_all_by_role(Role::Option).len, 100u);
  struct Step { Key key; u32 cp; Str query; u32 matches; };
  constexpr Step steps[] = {
      {Key::Y, 'y', "xy", 10}, {Key::Z, 'z', "xyz", 1}, {Key::Q, 'q', "xyzq", 0},
      {Key::Unknown, 0x1f469, "xyzq\U0001f469", 0}, {Key::Unknown, 0x200d, "xyzq\U0001f469\u200d", 0},
      {Key::Unknown, 0x1f4bb, "xyzq\U0001f469\u200d\U0001f4bb", 0}, {Key::Backspace, 0, "xyzq", 0},
      {Key::Backspace, 0, "xyz", 1}, {Key::Backspace, 0, "xy", 10}, {Key::Backspace, 0, "x", 100}};
  // Each round creates one typing and one Backspace record. At the end of round six, 11
  // are live and one has been recycled; all have held this workload's payload. Larger
  // histories, queries or graphemes can allocate again: only repeats inside these bounds
  // are a zero-allocation claim. No history is reset between setup and measurement.
  constexpr u32 fill_rounds = (history_limit + 1) / 2, warm_rounds = 6;
  u64 fill_allocs = 0, warm_allocs = 0, warm_candidates = 0;
  for (u32 round = 0; round < fill_rounds + warm_rounds; ++round) {
    for (const Step& step : steps) {
      u64 candidates = iw_test_command_candidates, allocs = heap_alloc_count();
      edit(step.key, step.cp);
      allocs = heap_alloc_count() - allocs;
      EXPECT_EQ(iw_test_command_candidates - candidates, IW_COUNT(fixture.rows));
      if (round < fill_rounds) {
        fill_allocs += allocs;
      } else {
        warm_allocs += allocs;
        warm_candidates += iw_test_command_candidates - candidates;
        EXPECTF(allocs == 0, "warm edit to %.*s: %llu allocations",
                (int)step.query.len(), step.query.ptr, (unsigned long long)allocs);
      }
      REQUIRE_EQ(testing::value(s.doc.focus), step.query);
      REQUIRE_EQ(s.query_all_by_role(Role::Option).len, step.matches);
    }
    // Prove the edit history filled and continues recording even while the allocation count
    // stays flat. Checking text alone would pass if the editor stopped keeping undo records.
    const auto& history = s.doc.focus->text_field()->edit;
    REQUIRE_EQ(history.undo.len, min(history_limit, 2 * (round + 1)));
    REQUIRE_EQ(history.records_made, 2 * (round + 1));
  }
  if (test::verbose())
    printf("  11 retained undo records, 15-byte peak query, 11-byte grapheme: "
           "%llu allocations filling; %u warm edits, %llu candidates, %llu allocations\n",
           (unsigned long long)fill_allocs, (unsigned)(warm_rounds * IW_COUNT(steps)),
           (unsigned long long)warm_candidates, (unsigned long long)warm_allocs);
}

}  // namespace iw::ui::command_scale
