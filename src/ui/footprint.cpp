// UI memory footprint (ui/footprint.h). Comes after the modules in unity builds: it reads their
// private types (LayoutCache, ChildIndex) to size what they hold.
#include "ui/footprint.h"
#include "ui/row_pool_internal.h"
#include "perf/memory.h"
#include "text/text_layout.h"
#include "text/label_store.h"

#include <stdio.h>

namespace iw::ui {

namespace footprint_detail {

template<typename T> u64 cap_bytes(const Array<T>& a) { return (u64)a.cap * sizeof(T); }

u64 text_layout_bytes(const TextLayout* t) { return text::text_layout_bytes(t); }

u64 child_index_bytes(const ChildIndex* ix) {
  return sizeof(ChildIndex) + (u64)ix->cap * (sizeof(Element*) + sizeof(u32) + 2 * sizeof(f32)) + (u64)ix->side_cap * sizeof(u32);
}

struct FieldCounter {
  Footprint* f;
  void add(const char* name, u32 bytes, bool used) {
    for (u32 i = 0; i < f->field_count; i++)
      if (f->fields[i].name == name) {
        f->fields[i].used += used;
        return;
      }
    if (f->field_count == IW_COUNT(f->fields)) return;
    f->fields[f->field_count++] = {name, used ? 1u : 0u, bytes};
  }
};

}  // namespace footprint_detail

void footprint(Runtime* rt, Footprint* out) {
  using namespace footprint_detail;
  Footprint& f = *out;
  f = {};
  f.element_size = sizeof(Element);
  const transient_detail::RowPool* rows = transient_detail::row_pool(&rt->doc);
  if (const auto* labels = rt->doc.transient_labels)
    f.text = sizeof(*labels) + labels->buffers.bytes + cap_bytes(labels->popups);
  if (rows) f.text += sizeof(*rows) + rows->text.held();
  MemoryStats ms = rt->ui.memory();
  f.components = ms.components;
  f.tree_parts = ms;
  f.tree = ms.pool_bytes + ms.cold_bytes;
  f.tree_reserved = ms.pool_reserved + ms.cold_bytes;
  if (rows) {  // idle blocks of the rows that left
    f.tree += (u64)rows->colds.count * sizeof(ElementCold);
    f.tree_reserved += (u64)rows->colds.count * sizeof(ElementCold);
    f.paint += (u64)rows->scrolls.count * sizeof(ScrollPainted);
  }
  StyleMemoryStats sm = style_memory_stats();
  f.class_stage = classes_impl::g_stage.bytes;
  f.classes = sm.class_bytes + f.class_stage;
  f.styles = sm.bytes > sm.class_bytes ? sm.bytes - sm.class_bytes : 0;
  f.style_count = sm.styles;
  f.scope_count = sm.scopes;
  f.cache_entries = sm.cache_entries;
  f.class_sets = sm.class_sets;
  f.style_held = sm.bytes;
  f.style_swept = sm.swept_bytes;
  f.style_sweep_at = sm.sweep_at;
  f.style_sweeps = sm.sweeps;
  ClassStats cs = classes_stats();
  f.class_rules = cs.rules;
  f.class_decls = cs.decls;
  const text::GlyphAtlas& a = rt->atlas;
  f.atlas_size = (u32)a.size;
  f.atlas = (u64)a.size * (u64)a.size + (u64)a.glyphs.cap * (sizeof(u32) + sizeof(u64) + sizeof(text::GlyphBitmap));
  for (const text::GlyphAtlas::Plot& p : a.plots) f.atlas += sizeof(p) + cap_bytes(p.skyline) + cap_bytes(p.keys);
  const gpu::DrawList& dl = rt->dl;
  f.draw_list = cap_bytes(dl.quads) + cap_bytes(dl.batches) + cap_bytes(dl.clips) + cap_bytes(dl.gradients) + cap_bytes(dl.damage);
  f.scratch = scratch().committed;
  HashMap<const void*, u8> seen;  // label stores, class sets and styles counted
  auto count_store = [&](const text::label_internal::LabelStore* s) {
    bool added;
    seen.get_or_add(s, &added);
    if (added) f.text += sizeof(*s) + s->pool.reserved + cap_bytes(s->pool.chunks);
  };
  if (rt->label_store) count_store(rt->label_store);
  if (rt->doc.paint_state) {
    const PaintState& ps = *rt->doc.paint_state;
    f.paint += ps.caches.bytes + sizeof(PaintState);
    if (ps.spare_scroll) f.paint += sizeof(ScrollPainted);
  }
  // The element walk: caches, text layouts, field use.
  FieldCounter fc{&f};
  Array<Element*> stack;
  if (rt->doc.root) stack.push(rt->doc.root);
  while (stack.len) {
    Element* el = stack.last();
    stack.pop();
    for (Element* c = el->first; c; c = c->next) stack.push(c);
    f.elements++;
    if (el->tag == Tag::Text) f.text_elements++;
    if (el->layout_cache) {
      f.layout_caches++;
      if (LayoutCacheExt* x = el->layout_cache->ext) {
        f.layout_exts++;
        if (x->scroll) f.layout += lay::scroll_slots.stride;
      }
    }
    if (const auto* t = el->table_layout()) {
      f.table_layout_bytes += sizeof(TableBoxLayout);
      auto storage = [&](const TableBorders* b) {
        f.table_layout_bytes += cap_bytes(b->segments) + cap_bytes(b->backgrounds) + cap_bytes(b->bounds) +
                                (u64)b->row_ranges.cap * (sizeof(u32) + sizeof(const Element*) + sizeof(TableBorders::Range)) +
                                cap_bytes(b->tile_x) + cap_bytes(b->tile_y) +
                                (u64)b->tiles.cap * (sizeof(u32) + sizeof(u64) + sizeof(TableBorders::Tile)) +
                                (u64)b->overflow_owners.cap * (sizeof(u32) + sizeof(const Element*) + sizeof(Rect));
      };
      if (const auto* b = t->borders) {
        f.table_layout_bytes += sizeof(TableBorders);
        storage(b);
      }
      if (const auto* runs = t->runs) {
        f.table_layout_bytes += sizeof(*runs) + cap_bytes(runs->grids);
        for (const auto& grid : runs->grids) storage(&grid);
      }
    }
    if (el->paint_cache) {
      f.paint_caches++;
      f.paint += scroll_painted_bytes(el->paint_cache->scrolled);
      if (el->paint_cache->index) {
        f.child_indexes++;
        f.paint += child_index_bytes(el->paint_cache->index);
      }
    }
    if (const TextLayout* t = el->text_layout) {
      f.text_layouts++;
      f.text += text_layout_bytes(t);
      if (t->label_store) {
        // An external element can retain another runtime's pool.
        if (t->label_store != rt->label_store) count_store(t->label_store);
        f.text -= sizeof(TextLayout);
        if (!t->label_block_on_heap) f.text -= t->block_size;
      }
      f.text_parts[0] += sizeof(TextLayout);
      f.text_parts[1] += cap_bytes(t->text.buf);
      f.text_parts[2] += cap_bytes(t->chars);
      f.text_parts[3] += cap_bytes(t->glyphs);
      f.text_parts[4] += cap_bytes(t->faces) + cap_bytes(t->segments);
      f.text_parts[5] += cap_bytes(t->lines);
    }
    if (const TextField* tf = el->text_field()) {
      f.text_fields++;
      f.text += text::text_block_bytes(&tf->block);
    }
    if (el->class_set && !seen.contains(el->class_set)) {
      seen.set(el->class_set, 1);
      f.classes_used += el->class_set->memory.bytes;
      f.class_sets_used++;
    }
    if (const Style* cs = computed_style(el); cs && !seen.contains(cs)) {
      seen.set(cs, 1);
      f.styles_used += sizeof(Style);
      f.styles_count_used++;
    }
    f.attrs_total += (u32)el->attrs().len;
    f.handlers_total += (u32)el->handlers().len;
    // Optional fields: how many elements need each (sizes from the struct layout).
    fc.add("classes", sizeof(el->classes), el->classes.len() > 0);
    fc.add("attrs", sizeof(el->attrs()), el->attrs().len > 0);
    fc.add("text", sizeof(el->text), el->text.len() > 0);
    fc.add("icon", sizeof(el->icon), el->icon != 0);
    fc.add("handlers", sizeof(el->handlers()), el->handlers().len > 0);
    fc.add("pseudo (::before/::after)", sizeof(el->pseudo()), el->pseudo() != nullptr);
    fc.add("scroll, scroll_size", sizeof(el->scroll()) + sizeof(el->scroll_size()), el->scroll_size().x > 0 || el->scroll_size().y > 0);
    fc.add("text_layout", sizeof(el->text_layout), el->text_layout != nullptr);
    fc.add("children (first, last, dirty list)", sizeof(el->first) + sizeof(el->last) + sizeof(el->dirty_first),
           el->first != nullptr);
    fc.add("state bits", sizeof(el->state), el->state != 0);
    fc.add("tab_index, focusable", sizeof(el->tab_index) + sizeof(el->focusable), el->tab_index != -1 || el->focusable);
    fc.add("cold block (ElementCold)", sizeof(ElementCold), el->cold != nullptr);
  }
  f.layout += (u64)f.layout_caches * lay::cache_slots.stride + (u64)f.layout_exts * lay::ext_slots.stride + f.table_layout_bytes;
  f.layout_reserved = (u64)(lay::pool.chunks + lay::ext_pool.chunks) * 64 * 1024;
}

u64 footprint_total(const Footprint& f) {
  return f.tree_reserved + f.styles + f.classes + f.layout + f.paint + f.text + f.atlas + f.draw_list + f.scratch;
}

u64 footprint_own(const Footprint& f) {
  return footprint_total(f) - f.styles - f.classes + f.styles_used + f.classes_used;
}

void footprint_report(const Footprint& f, String* out) {
  auto kb = [](u64 b) { return (f64)b / 1024.0; };
  u32 n = max(1u, f.elements);
  out->appendf("UI footprint: %u elements (%u text), %u components, %.1f KB in all (%.0f bytes per element)\n", f.elements,
               f.text_elements, f.components, kb(footprint_total(f)), (f64)footprint_total(f) / n);
  struct Row {
    const char* name;
    u64 bytes;
    const char* what;
  };
  char styles[96], tree[96], text[96], layout[96], paint[96], atlas[96];
  snprintf(tree, sizeof tree, "elements (%u B each with the tree's own), components, hooks, regions", f.element_size);
  snprintf(styles, sizeof styles, "%u styles, %u scopes, %u cache entries", f.style_count, f.scope_count, f.cache_entries);
  snprintf(text, sizeof text, "%u text layouts, %u text fields", f.text_layouts, f.text_fields);
  snprintf(layout, sizeof layout, "%u caches of %zu B, %u extensions of %zu B plus scroll state, %.1f KB table data",
           f.layout_caches, lay::cache_slots.stride, f.layout_exts, lay::ext_slots.stride, kb(f.table_layout_bytes));
  snprintf(paint, sizeof paint, "%u caches of %zu B, %u child indexes", f.paint_caches, sizeof(PaintCache), f.child_indexes);
  snprintf(atlas, sizeof atlas, "%u x %u coverage texels", f.atlas_size, f.atlas_size);
  const Row rows[] = {{"tree (pool)", f.tree_reserved, tree},
                      {"styles", f.styles, styles},
                      {"class sets", f.classes, "compiled class strings"},
                      {"layout caches", f.layout, layout},
                      {"paint caches", f.paint, paint},
                      {"text layouts", f.text, text},
                      {"glyph atlas", f.atlas, atlas},
                      {"draw list", f.draw_list, "quads, batches, clips, damage (capacity)"},
                      {"scratch arena", f.scratch, "committed"}};
  for (const Row& r : rows)
    out->appendf("  %-16s %9.1f KB  %6.0f B/element  %s\n", r.name, kb(r.bytes), (f64)r.bytes / n, r.what);
  out->appendf("  tree pool in use %.1f KB of %.1f KB obtained; %u attributes, %u handlers over all elements\n", kb(f.tree),
               kb(f.tree_reserved), f.attrs_total, f.handlers_total);
  out->appendf("  layout caches in use %.1f KB; the process's layout pools obtained %.1f KB\n", kb(f.layout),
               kb(f.layout_reserved));
  const MemoryStats& m = f.tree_parts;
  out->appendf("  tree parts: elements %.1f KB (%u B each), components %.1f KB (%u, %u hooks), regions %.1f KB (%u), other %.1f KB "
               "(%u interned class strings), element cold blocks %.1f KB\n",
               kb(m.element_bytes), m.element_size, kb(m.component_bytes), m.components, m.hooks, kb(m.region_bytes), m.regions,
               kb(m.other_bytes), m.interned, kb(m.cold_bytes));
  out->appendf("  class sets: %u strings, %u rules, %u declarations (%.0f B per string, %.1f KB compile staging)\n",
               f.class_sets, f.class_rules, f.class_decls, (f64)(f.classes - f.class_stage) / max(1u, f.class_sets), kb(f.class_stage));
  out->appendf("  styles and classes held %.1f KB: %.1f KB after the last of %llu sweeps, the next sweep above %.1f KB\n",
               kb(f.style_held), kb(f.style_swept), (unsigned long long)f.style_sweeps, kb(f.style_sweep_at));
  out->appendf("  this document uses %u class sets (%.1f KB) and %u computed styles (%.1f KB) of them\n", f.class_sets_used,
               kb(f.classes_used), f.styles_count_used, kb(f.styles_used));
  out->appendf("  text layouts: structs %.1f KB (%zu B each), text %.1f KB, chars %.1f KB, glyphs %.1f KB, faces+segments %.1f KB, "
               "lines %.1f KB\n",
               kb(f.text_parts[0]), sizeof(TextLayout), kb(f.text_parts[1]), kb(f.text_parts[2]), kb(f.text_parts[3]),
               kb(f.text_parts[4]), kb(f.text_parts[5]));
  out->appendf("Element fields (sizeof(Element) %u B): elements using each optional field\n", f.element_size);
  for (u32 i = 0; i < f.field_count; i++) {
    const FieldUse& u = f.fields[i];
    out->appendf("  %-36s %3u B  %6u of %u (%5.1f%%)\n", u.name, u.bytes, u.used, f.elements, 100.0 * u.used / n);
  }
}

void memory_report(Runtime* rt, gpu::Backend* backend, String* out) {
  auto mb = [](u64 b) { return (f64)b / (1024.0 * 1024.0); };
  const text::GlyphAtlas* color = rt->atlas.color ? &rt->atlas.color->atlas : nullptr;
  const perf::MemLabel labels[] = {{rt->atlas.pixels, (u64)rt->atlas.size * (u64)rt->atlas.size, "glyph atlas pixels"},
                                   {scratch().base, scratch().committed, "scratch arena (UI thread)"},
                                   {rt->dl.quads.data, (u64)rt->dl.quads.cap * sizeof(gpu::Quad), "draw list quads"},
                                   {color ? color->pixels : nullptr, color ? (u64)color->size * (u64)color->size * 4 : 0,
                                    "color glyph atlas pixels"}};
  perf::ProcessMemory* pm = heap_new<perf::ProcessMemory>();
  perf::process_memory(pm, Slice<const perf::MemLabel>(labels, IW_COUNT(labels) - (color && color->pixels ? 0 : 1)), 16);
  perf::process_memory_report(*pm, out);
  HeapUse hu = heap_use();
  out->appendf("Ours: heap %.2f MB in blocks, %.2f MB held%s; arenas %.2f MB committed (peak %.2f MB)\n", mb(hu.live),
               mb(hu.committed), hu.exact ? "" : " (the C heap of the whole process)", mb(arena_committed_bytes()),
               mb(arena_peak_committed_bytes()));
  if (backend) {
    gpu::GpuMemory g = backend->memory();
    if (g.local || g.non_local)
      out->appendf("GPU (%.*s): %.2f MB local (budget %.0f MB), %.2f MB non-local (budget %.0f MB)\n", (int)backend->name().len(),
                   backend->name().ptr, mb(g.local), mb(g.local_budget), mb(g.non_local), mb(g.non_local_budget));
  }
  Footprint* f = heap_new<Footprint>();
  footprint(rt, f);
  footprint_report(*f, out);
  heap_delete(f);
  heap_delete(pm);
}

}  // namespace iw::ui
