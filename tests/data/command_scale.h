#pragma once
#include "ui/components/command.h"

#include <stdio.h>

namespace iw::ui::command_scale {

// 1,000 distinct labels across four runs of groups. Progressively typing x, xy, xyz, xyzq
// yields 100, 10, 1, 0 matches; the singleton is the very last source row.
struct Fixture {
  char labels[1000][24];
  components::CommandItem rows[1000];

  Fixture() {
    constexpr Str groups[] = {"Files", "Tools", "Tasks", "Views"};
    for (u32 i = 0; i < IW_COUNT(rows); ++i) {
      const char* token = i == 999 ? "xyz" : i % 100 == 99 ? "xy" : i % 10 == 9 ? "x" : "row";
      int n = i % 20 < 10 ? snprintf(labels[i], sizeof(labels[i]), "%s %03u", token, i)
                          : snprintf(labels[i], sizeof(labels[i]), "%03u %s", i, token);
      rows[i] = {.label = {labels[i], (usize)n}, .group = groups[i / 250]};
    }
  }

  Fixture(const Fixture&) = delete;  // label views point into this fixture
  Slice<const components::CommandItem> items() const { return {rows, IW_COUNT(rows)}; }
};

}  // namespace iw::ui::command_scale
