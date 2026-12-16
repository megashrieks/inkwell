#pragma once
// Flame graphs from collapsed stacks (perf/sampler.h writes them): a self-contained HTML page (the
// data and our own script inline, nothing fetched) with a zoomable flame graph, search, tooltips and
// a table of the functions with the most self time, plus text reports for the console and history.
//
//   perf::Flame f;
//   perf::flame_add(&f, folded_text);           // one or more profiles of the same workload
//   String html;
//   perf::flame_html(&html, f, "bench_cascade_hover");
//
// Differential graphs compare a baseline with a new profile: flame_add(&f, base, true) adds the
// baseline. Widths are the new profile's, colors the change per frame: red where the new one spends
// more time, blue where it spends less (intensity by the relative change). Profiles of different
// lengths are compared per iteration when both carry a "# ns_per_iteration T" metadata line (the
// benchmark's measured time per iteration, spread over the frames by their share of the samples),
// otherwise as shares of their totals.
#include "base/base.h"

namespace iw::perf {

struct FlameNode {
  u32 name = 0;
  u32 parent = 0;
  u32 first_child = 0;  // 0: none (node 0 is the root, never a child)
  u32 next = 0;         // next sibling, 0: none
  f64 value = 0;        // samples of the new profile in this subtree (scaled, see flame_finish)
  f64 self = 0;
  f64 base_value = 0;   // the baseline's (differential graphs)
  f64 base_self = 0;
};

struct Flame {
  Arena mem;  // names and metadata text: released with the Flame
  Array<Str> names;
  HashMap<Str, u32> ids;
  Array<FlameNode> nodes;  // nodes[0]: the root ("all")
  Array<Str> meta;         // "key value" lines of the new profile, then "base: key value" of the baseline
  f64 samples = 0, base_samples = 0;  // raw sample counts
  f64 ns_per_iteration = 0, base_ns_per_iteration = 0;  // from the metadata (0: unknown)
  bool diff = false;
  bool finished = false;
  Str unit = "samples";  // what values count after flame_finish: "samples", "ms/iter" or "%"

  Flame() = default;
  ~Flame() { arena_destroy(mem); }
  Flame(const Flame&) = delete;  // the names live in mem
  Flame& operator=(const Flame&) = delete;
};

// Adds collapsed stacks (lines "a;b;c 12"; "# key value" lines are metadata) to the new profile, or
// to the baseline when base is true. Returns false on a malformed line (the rest still loads).
bool flame_add(Flame* f, Str folded, bool base = false);
// Scales values to a common unit (ms per iteration when every profile has ns_per_iteration, shares of
// the total for differential graphs otherwise, else raw samples). Called by the writers.
void flame_finish(Flame* f);

// The interactive HTML page.
void flame_html(String* out, Flame& f, Str title);
// Functions by self time (summed over the stacks they appear in), most first: "  12.3%  ...  name".
// Differential: the largest increases and decreases of self time per function instead.
void flame_top(String* out, Flame& f, u32 top);

struct FlameEntry {
  Str name;
  f64 self = 0, total = 0;       // the new profile's (unit of the Flame), total counts a function once per stack
  f64 base_self = 0, base_total = 0;
};
// Functions with their self and total values, sorted by self (differential: by self increase).
void flame_functions(Flame& f, Array<FlameEntry>* out);

}  // namespace iw::perf
