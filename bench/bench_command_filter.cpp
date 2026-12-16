// Warm filter and rank only (no input dispatch, rendering, fixture setup or observation timed).
// On the reserved reference machine: build.bat bench, then
// build\release\bench\bench_command_filter.exe --filter command_filter_1000
#include "harness.h"
#include "../tests/data/command_scale.h"

using namespace iw;
using namespace iw::bench;

BENCH(command_filter_1000) {
  ui::command_scale::Fixture fixture;
  ui::components::detail::CommandMatches out;
  auto filter = [&](Str query) { ui::components::detail::command_filter(fixture.items(), query, out); };
  filter("x");
  filter("xy");
  bool broad = false;
  b.metric("items", fixture.items().len);
  b.run(steps([&] { broad = !broad; },
              [&] { filter(broad ? Str("x") : Str("xy")); },
              [&] {
                b.require_work(out.visible == (broad ? 100u : 10u), "wrong number of visible commands");
                b.count("matches", out.visible);
              }));
}

#include "unity_base.inc"
