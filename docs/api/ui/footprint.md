# `ui/footprint.h`

On-demand UI memory footprint inspection and process-wide memory reporting in `namespace iw::ui`. Public signatures share `u32` and `u64` (`base/core.h`), `String` (`base/str.h`), `gpu::Backend` (`gpu/gpu.h`), `MemoryStats` (`ui/tree.h`), and `Runtime` (`ui/runtime.h`).

All measurements run on demand on the UI thread by inspecting pool capacities and walking the live `Element` tree, adding zero accounting overhead to frame hot paths. Sizes reflect held allocation capacities (bytes obtained or committed) rather than logical item counts.

```cpp
struct FieldUse {
  const char* name = "";
  u32 used = 0;
  u32 bytes = 0;
};
```

Per-field occupancy record stored in `Footprint::fields`: `const char* name = ""` (static label for an optional `Element` field such as `"classes"`, `"attrs"`, `"text_layout"`, or `"cold block (ElementCold)"`), `u32 used = 0` (number of elements in the document where that field is set), and `u32 bytes = 0` (inline byte size on `Element` for inline fields such as `"classes"` and `"text_layout"`, the cold-block accessor/value size in `ElementCold` for `"attrs"`, `"handlers"`, `"pseudo (::before/::after)"`, and `"scroll, scroll_size"`, or `sizeof(ElementCold)` for `"cold block (ElementCold)"`).

Example (`type_FieldUse.inc`):

```cpp
#include "ui/footprint.h"

using namespace iw;
using namespace iw::ui;

auto example(const FieldUse& value) { return value.name; }
```

Reads the field label `value.name` from a `const FieldUse& value` entry. Pair `name` with `used` and `bytes` when auditing which optional fields belong inline on `Element` versus in cold storage.

```cpp
struct Footprint {
  u32 elements = 0;
  u32 components = 0;
  u32 text_elements = 0;
  u32 element_size = 0;
  u64 tree = 0;
  u64 tree_reserved = 0;
  u64 styles = 0;
  u64 classes = 0;
  u64 layout = 0;
  u64 table_layout_bytes = 0;
  u64 layout_reserved = 0;
  u64 paint = 0;
  u64 text = 0;
  u64 atlas = 0;
  u64 draw_list = 0;
  u64 scratch = 0;
  u32 style_count = 0, scope_count = 0, cache_entries = 0, class_sets = 0;
  u32 layout_caches = 0, paint_caches = 0, text_layouts = 0, child_indexes = 0;
  u32 layout_exts = 0;
  u32 text_fields = 0;
  u32 atlas_size = 0;
  FieldUse fields[16];
  u32 field_count = 0;
  u32 attrs_total = 0;
  u32 handlers_total = 0;
  MemoryStats tree_parts;
  u32 class_rules = 0, class_decls = 0;
  u64 class_stage = 0;
  u64 classes_used = 0, styles_used = 0;
  u32 class_sets_used = 0, styles_count_used = 0;
  u64 style_held = 0, style_swept = 0, style_sweep_at = 0, style_sweeps = 0;
  u64 text_parts[6] = {};
};
```

Aggregate memory snapshot populated by `footprint(rt, out)`: holds element/component/text counts and `element_size = sizeof(Element)`; held byte totals by subsystem (`tree` in-use vs `tree_reserved` heap pools, process-wide `styles` and `classes` including `class_stage`, occupied `layout` slots including `table_layout_bytes` vs process-wide `layout_reserved` in `64 KiB` chunks, `paint`, `text` with its 6-entry `text_parts` breakdown `[structs, text, chars, glyphs, faces+segments, lines]`, `atlas` and `atlas_size`, `draw_list`, and committed UI `scratch`); cache and table counts; up to `16` `FieldUse` entries (`fields`, `field_count`); `attrs_total`, `handlers_total`, and `tree_parts` (`MemoryStats`); document-local subsets (`classes_used`, `styles_used`, `class_sets_used`, `styles_count_used`); and cascade sweep telemetry (`style_held`, `style_swept`, `style_sweep_at`, `style_sweeps`).

Example (`type_Footprint.inc`):

```cpp
#include "ui/footprint.h"

using namespace iw;
using namespace iw::ui;

auto example(const Footprint& f) {
  return footprint_own(f);
}
```

Passes a populated `const Footprint& f` to `footprint_own(f)` to obtain the document's own byte footprint excluding styles and compiled class sets owned solely by other documents in the process.

```cpp
void footprint(Runtime* rt, Footprint* out);
```

Clears `*out` and walks `rt->doc.root` on the UI thread to measure held capacity across the element tree, row/label pools, process-wide style and class tables, layout and table caches, paint caches and child indexes, text layouts and text fields, glyph atlas, draw list, and committed UI scratch arena. Deduplicates shared label stores, class sets, and computed styles while recording `FieldUse` occupancy across `12` optional fields. Both `rt` and `out` must be non-null.

Example (`footprint.inc`):

```cpp
#include "ui/footprint.h"

using namespace iw;
using namespace iw::ui;

auto example(Runtime* rt, Footprint* out) {
  return footprint(rt, out);
}
```

Calls `footprint(rt, out)` to snapshot all UI subsystem capacities and element field occupancy from `Runtime* rt` into caller-owned `Footprint* out` without perturbing hot-path rendering counters.

```cpp
u64 footprint_total(const Footprint& f);
```

Returns the sum `f.tree_reserved + f.styles + f.classes + f.layout + f.paint + f.text + f.atlas + f.draw_list + f.scratch` in bytes. Counts reserved tree pool blocks (`tree_reserved`), occupied layout slots plus table storage (`layout`, not process-wide `layout_reserved`), and the entire process-wide `styles` and `classes` tables.

Example (`footprint_total.inc`):

```cpp
#include "ui/footprint.h"

using namespace iw;
using namespace iw::ui;

auto example(const Footprint& f) {
  return footprint_total(f);
}
```

Computes the total byte footprint of a `Footprint` snapshot via `footprint_total(f)`, combining reserved tree pools, process-wide style/class tables, caches, text layouts, glyph atlas, draw list, and committed scratch memory.

```cpp
u64 footprint_own(const Footprint& f);
```

Returns `footprint_total(f) - f.styles - f.classes + f.styles_used + f.classes_used` in bytes, substituting the document's referenced distinct styles (`styles_used`) and class sets (`classes_used`) for the process-wide cascade and class tables. Useful for isolating a single document's memory cost when multiple runtimes or prior documents share the process.

Example: `type_Footprint.inc`, above.

```cpp
void footprint_report(const Footprint& f, String* out);
```

Appends a multi-line human-readable report of `f` to `*out` (without clearing existing content in `*out`). Prints total KB and bytes per element, a per-subsystem table, tree and layout pool utilization, `tree_parts` breakdown, class-set and cascade sweep statistics, this document's referenced styles and class sets, the 6-part `TextLayout` breakdown, and the percentage `FieldUse` table.

Example (`footprint_report.inc`):

```cpp
#include "ui/footprint.h"

using namespace iw;
using namespace iw::ui;

auto example(const Footprint& f, String* out) {
  return footprint_report(f, out);
}
```

Formats a populated `const Footprint& f` into caller-owned `String* out` via `footprint_report(f, out)`, appending structured subsystem totals and optional `Element` field usage percentages for logging or diagnostics.

```cpp
void memory_report(Runtime* rt, gpu::Backend* backend, String* out);
```

Appends a full process-and-UI memory report to `*out` (without clearing `*out`). Labels the glyph atlas pixels, UI scratch arena, draw-list quad buffer, and optional color glyph atlas pixels; walks the OS address space and heaps via `perf::process_memory` (taking milliseconds); prints heap and arena live/committed/peak totals; prints `backend->memory()` GPU local and non-local usage/budgets when `backend` is non-null and reports non-zero bytes; and appends `footprint(rt, ...)` plus `footprint_report(...)`.

Example (`memory_report.inc`):

```cpp
#include "ui/footprint.h"

using namespace iw;
using namespace iw::ui;

auto example(Runtime* rt, gpu::Backend* backend, String* out) {
  return memory_report(rt, backend, out);
}
```

Appends a complete diagnostic memory report for `rt` and optional `gpu::Backend* backend` (`nullptr` allowed to omit GPU driver figures) into `String* out` via `memory_report(rt, backend, out)`.
