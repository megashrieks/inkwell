#pragma once
// UI memory footprint: what a runtime holds, part by part (the element tree and component
// instances, interned styles and compiled classes, layout and paint caches, text layouts, the
// glyph atlas, the draw list, fonts, scratch memory), and how many elements use each of the
// element's optional fields (attributes, handlers, text, caches...): the data a decision about
// the element layout needs (hot fields in the element, cold ones on the side).
//
//   ui::Footprint f;
//   ui::footprint(&rt, &f);
//   String s;
//   ui::footprint_report(f, &s);
//
// Sizes are the memory held (allocation capacities), computed when asked by walking the elements:
// nothing is counted on the hot paths. One thread (the UI thread).
#include "ui/runtime.h"

namespace iw::ui {

// Elements using an optional field, and the bytes the field takes in every element.
struct FieldUse {
  const char* name = "";
  u32 used = 0;      // elements where the field is set
  u32 bytes = 0;     // bytes of Element it takes (in every element)
};

struct Footprint {
  u32 elements = 0;
  u32 components = 0;
  u32 text_elements = 0;  // Text elements (text nodes and spans)
  u32 element_size = 0;   // sizeof(Element)
  // Bytes held, by part.
  u64 tree = 0;            // elements with the tree's bookkeeping and cold blocks, components, hooks, regions
  u64 tree_reserved = 0;   // the tree's pool blocks obtained from the heap (free ones included), cold blocks
  u64 styles = 0;          // interned styles, scopes, variables, the resolution cache
  u64 classes = 0;         // compiled class strings
  u64 layout = 0;          // occupied layout pool slots and table-only storage
  u64 table_layout_bytes = 0;  // included in layout; outside the common cache pools
  u64 layout_reserved = 0; // the process-wide layout cache pools' chunks (free blocks included)
  u64 paint = 0;           // reserved paint and scroll records, container child indexes
  u64 text = 0;            // text layouts, reusable label buffers and text fields' blocks
  u64 atlas = 0;           // the glyph and icon atlas: coverage pixels, glyph map, plots
  u64 draw_list = 0;       // the frame's draw list (quads, batches, clips, damage)
  u64 scratch = 0;         // the UI thread's scratch arena, committed
  u32 style_count = 0, scope_count = 0, cache_entries = 0, class_sets = 0;
  u32 layout_caches = 0, paint_caches = 0, text_layouts = 0, child_indexes = 0;
  u32 layout_exts = 0;  // LayoutCacheExt blocks (more measure keys, out of flow, scroll containers)
  u32 text_fields = 0;  // inputs and text areas (their paragraphs' layouts count in text)
  u32 atlas_size = 0;      // atlas side, texels
  // How many elements use each optional field (see footprint_report).
  FieldUse fields[16];
  u32 field_count = 0;
  u32 attrs_total = 0;     // attributes over all elements
  u32 handlers_total = 0;
  MemoryStats tree_parts;  // the tree's own split (Ui::memory)
  u32 class_rules = 0, class_decls = 0;
  u64 class_stage = 0;     // the compiler's staging memory (in classes)
  // What this document's elements reference of the process-wide tables above (shared with other
  // documents and kept for reuse until sweeps): distinct class sets and computed styles.
  u64 classes_used = 0, styles_used = 0;
  u32 class_sets_used = 0, styles_count_used = 0;
  u64 style_held = 0, style_swept = 0, style_sweep_at = 0, style_sweeps = 0;  // cascade's sweep policy
  u64 text_parts[6] = {};  // text layouts: structs, text, chars, glyphs, faces + segments, lines
};

void footprint(Runtime* rt, Footprint* out);
// Bytes of everything above (the reserved pool counts, not in-use bytes).
u64 footprint_total(const Footprint& f);
// The same with only the styles and class sets this document uses (not the whole process-wide
// tables): what the document costs, whatever else the process holds.
u64 footprint_own(const Footprint& f);
// A readable report: totals by part, bytes per element, field use.
void footprint_report(const Footprint& f, String* out);

// The whole picture for --mem-report: the process (perf/memory.h: Task Manager's numbers, split by
// what holds the pages), our heap and arenas (live and peak), the GPU memory the driver charges
// (backend may be null), and the UI footprint. Walks the address space and the heaps: milliseconds.
void memory_report(Runtime* rt, gpu::Backend* backend, String* out);

}  // namespace iw::ui
