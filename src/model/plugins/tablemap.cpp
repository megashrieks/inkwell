// Table roles, TableMap and position helpers (port of inkwell-ts plugins/tables tablemap.ts,
// schema.ts and util.ts).
#include "model/plugins/tables.h"

namespace iw::model {

using namespace tables_detail;

// ------------------------------------------------------------------------------------------
// Roles and the per-schema cache

TableRole table_role(const Node* node) {
  Str r = node->type->role;
  if (!r.len()) return TableRole::None;
  if (r == Str("cell")) return TableRole::Cell;
  if (r == Str("row")) return TableRole::Row;
  if (r == Str("header_cell")) return TableRole::HeaderCell;
  if (r == Str("table")) return TableRole::Table;
  return TableRole::None;
}

void retain(const TableMap* m) { m->rc++; }
void release(const TableMap* m) {
  if (--m->rc == 0) heap_delete((TableMap*)m);
}

namespace {

// Derived table data of a schema: its table types, recently computed maps and tables known to be
// well formed. Both are keyed by node identity, so the cache holds the nodes (an address cannot be
// reused while it is a key) and drops the ones only it still holds whenever it changes: it never
// keeps more than a few dozen old tables alive.
struct TableCache {
  static constexpr u32 kMaps = 16;
  static constexpr u32 kGood = 32;
  TableTypes types;
  bool has_types = false;
  NodeRef map_keys[kMaps];
  TableMapRef maps[kMaps];
  u32 next_map = 0;
  NodeRef good[kGood];
  u32 next_good = 0;
};

const char kTableCacheKey = 0;

TableCache* table_cache(const Schema* schema) {
  TableCache* c = (TableCache*)schema->cached(&kTableCacheKey);
  if (c) return c;
  c = heap_new<TableCache>();
  for (const NodeType* t : schema->nodes) {
    Str r = t->role;
    if (r == Str("table") && !c->types.table) c->types.table = t;
    else if (r == Str("row") && !c->types.row) c->types.row = t;
    else if (r == Str("cell") && !c->types.cell) c->types.cell = t;
    else if (r == Str("header_cell") && !c->types.header_cell) c->types.header_cell = t;
  }
  c->has_types = c->types.table && c->types.row && c->types.cell && c->types.header_cell;
  schema->set_cached(&kTableCacheKey, c, [](void* d) { heap_delete((TableCache*)d); });
  return c;
}

// Drops entries whose table only the cache still holds.
void sweep_table_cache(TableCache* c) {
  for (u32 i = 0; i < TableCache::kMaps; i++) {
    if (c->map_keys[i] && c->map_keys[i]->rc == 1) {
      c->map_keys[i] = NodeRef();
      c->maps[i] = TableMapRef();
    }
  }
  for (NodeRef& g : c->good)
    if (g && g->rc == 1) g = NodeRef();
}

}  // namespace

bool table_types(const Schema* schema, TableTypes* out) {
  TableCache* c = table_cache(schema);
  if (out) *out = c->types;
  return c->has_types;
}

bool tables_detail::table_known_good(const Node* table) {
  TableCache* c = table_cache(table->type->schema);
  for (const NodeRef& g : c->good)
    if (g.get() == table) return true;
  return false;
}

void tables_detail::table_mark_good(const Node* table) {
  if (table_known_good(table)) return;
  TableCache* c = table_cache(table->type->schema);
  sweep_table_cache(c);
  c->good[c->next_good++ % TableCache::kGood] = NodeRef(table);
}

// ------------------------------------------------------------------------------------------
// TableMap

// Spans as the grid uses them: at least 1, and bounded, so untrusted attributes cannot ask for
// huge grids.
constexpr i32 kTableMaxSpan = 1000;
constexpr i64 kTableMaxSlots = 1 << 22;

i32 tables_detail::table_span(const Value& v) {
  if (!v.is_number() || !(v.num >= 1)) return 1;
  return v.num >= kTableMaxSpan ? kTableMaxSpan : (i32)v.num;
}

namespace {

// Attribute indexes of the cell types of a table: spans and widths are read for every cell when a
// map is computed, without looking the names up each time.
struct TableCellAttrIndex {
  const NodeType* type = nullptr;
  i32 colspan = -1, rowspan = -1, colwidth = -1;
};

struct TableCellReader {
  TableCellAttrIndex recent[2];

  const TableCellAttrIndex& of(const NodeType* t) {
    if (recent[0].type == t) return recent[0];
    if (recent[1].type == t) {
      TableCellAttrIndex tmp = recent[1];
      recent[1] = recent[0];
      recent[0] = tmp;
      return recent[0];
    }
    recent[1] = recent[0];
    recent[0] = TableCellAttrIndex{t, t->attr_index("colspan"), t->attr_index("rowspan"), t->attr_index("colwidth")};
    return recent[0];
  }
  void read(const Node* cell, i32* colspan, i32* rowspan, const Value** colwidth) {
    const TableCellAttrIndex& ix = of(cell->type);
    const Attrs* a = cell->attrs();
    *colspan = ix.colspan >= 0 && a ? table_span(a->values()[ix.colspan]) : 1;
    *rowspan = ix.rowspan >= 0 && a ? table_span(a->values()[ix.rowspan]) : 1;
    if (colwidth) *colwidth = ix.colwidth >= 0 && a ? &a->values()[ix.colwidth] : &kNullValue;
  }
};

}  // namespace

// The widths of a colwidth attribute fitted to colspan (missing ones 0).
static Value fit_col_widths(const Value& colwidth, i32 colspan) {
  Array<Value> out;
  Slice<const Value> items = colwidth.items();
  for (i32 i = 0; i < colspan; i++) out.push(i < (i32)items.len ? items[(u32)i] : Value(0));
  return Value::array(out.slice());
}

static TableMapRef compute_table_map(const Node* table) {
  TableMap* m = heap_new<TableMap>();
  TableMapRef ref = TableMapRef::adopt(m);
  TableCellReader reader;
  i32 height = table->child_count();
  // Width: the widest row, counting cells that hang into it from rows above.
  Array<i64> hanging;
  hanging.resize((u32)height);
  for (i64& h : hanging) h = 0;
  i64 width = 0;
  i32 cell_count = 0;
  table->for_each([&](const Node* row_node, i32, i32 row) {
    i64 row_width = hanging[(u32)row];
    row_node->for_each([&](const Node* cell, i32, i32) {
      i32 colspan, rowspan;
      reader.read(cell, &colspan, &rowspan, nullptr);
      row_width += colspan;
      for (i32 k = 1; k < rowspan && row + k < height; k++) hanging[(u32)(row + k)] += colspan;
      cell_count++;
    });
    width = max(width, row_width);
  });
  if (width * height > kTableMaxSlots) {
    // Too large to map: no grid (commands do not apply, fix_tables leaves it alone).
    m->oversized = true;
    return ref;
  }
  m->width = (i32)width;
  m->height = height;
  m->map.resize((u32)(width * height));
  for (i32& slot : m->map) slot = -1;
  m->row_starts.reserve((u32)height);
  m->cells.reserve((u32)cell_count);
  i32* map = m->map.data;
  i32 w_all = m->width;
  i32 pos = 0;
  table->for_each([&](const Node* row_node, i32, i32 row) {
    m->row_starts.push(pos);
    pos++;
    i32 map_pos = row * w_all;
    i32 row_end = map_pos + w_all;
    row_node->for_each([&](const Node* cell, i32, i32) {
      while (map_pos < row_end && map[map_pos] >= 0) map_pos++;
      i32 colspan, rowspan;
      const Value* colwidth;
      reader.read(cell, &colspan, &rowspan, &colwidth);
      i32 size = cell->node_size();
      if (map_pos == row_end) {
        // No room left in the row (collisions).
        m->problems.push({.kind = TableProblemKind::Collision, .row = row, .pos = pos, .n = colspan});
        pos += size;
        return;
      }
      m->cells.push({pos, map_pos, size});
      for (i32 h = 0; h < rowspan; h++) {
        if (h + row >= height) {
          m->problems.push({.kind = TableProblemKind::OverlongRowspan, .pos = pos, .n = rowspan - h});
          break;
        }
        i32 start = map_pos + h * w_all;
        for (i32 w = 0; w < colspan; w++) {
          i32 slot = start + w;
          if (w + map_pos % w_all >= w_all || map[slot] >= 0) {
            m->problems.push({.kind = TableProblemKind::Collision, .row = row, .pos = pos, .n = colspan - w});
            break;
          }
          map[slot] = pos;
        }
      }
      if (colwidth->kind == ValueKind::Array && (i32)colwidth->items().len != colspan)
        m->problems.push({.kind = TableProblemKind::ColwidthMismatch, .pos = pos, .colwidth = fit_col_widths(*colwidth, colspan)});
      map_pos += colspan;
      pos += size;
    });
    i32 missing = 0;
    for (i32 i = row * w_all; i < row_end; i++) missing += map[i] < 0;
    if (missing) m->problems.push({.kind = TableProblemKind::Missing, .row = row, .n = missing});
    pos++;
  });
  return ref;
}

TableMapRef tables_detail::table_map_uncached(const Node* table) { return compute_table_map(table); }

TableMapRef table_map(const Node* table) {
  TableCache* c = table_cache(table->type->schema);
  for (u32 i = 0; i < TableCache::kMaps; i++)
    if (c->map_keys[i].get() == table) return c->maps[i];
  TableMapRef m = compute_table_map(table);
  sweep_table_cache(c);
  u32 slot = c->next_map++ % TableCache::kMaps;
  c->map_keys[slot] = NodeRef(table);
  c->maps[slot] = m;
  return m;
}

const TableCell* TableMap::cell_at(i32 pos) const {
  u32 lo = 0, hi = cells.len;
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (cells[mid].pos < pos) lo = mid + 1;
    else hi = mid;
  }
  return lo < cells.len && cells[lo].pos == pos ? &cells[lo] : nullptr;
}

u32 TableMap::first_cell_from(i32 slot) const {
  u32 lo = 0, hi = cells.len;
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (cells[mid].slot < slot) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

bool TableMap::find_cell(i32 pos, TableRect* out) const {
  const TableCell* c = cell_at(pos);
  if (!c) return false;
  u32 i = (u32)c->slot;
  i32 left = c->slot % width, top = c->slot / width;
  i32 right = left + 1, bottom = top + 1;
  while (right < width && map[i + (u32)(right - left)] == pos) right++;
  while (bottom < height && map[i + (u32)(width * (bottom - top))] == pos) bottom++;
  *out = TableRect{left, top, right, bottom};
  return true;
}

TableRect TableMap::find_cell(i32 pos) const {
  TableRect r;
  if (!find_cell(pos, &r)) IW_PANIC("no cell at offset %d", pos);
  return r;
}

i32 TableMap::col_count(i32 pos) const {
  const TableCell* c = cell_at(pos);
  if (!c) IW_PANIC("no cell at offset %d", pos);
  return c->slot % width;
}

i32 TableMap::next_cell(i32 pos, bool vertical, i32 dir) const {
  TableRect r;
  if (!find_cell(pos, &r)) return -1;
  if (!vertical) {
    if (dir < 0 ? r.left == 0 : r.right == width) return -1;
    return map[(u32)(r.top * width + (dir < 0 ? r.left - 1 : r.right))];
  }
  if (dir < 0 ? r.top == 0 : r.bottom == height) return -1;
  return map[(u32)(r.left + width * (dir < 0 ? r.top - 1 : r.bottom))];
}

TableRect TableMap::rect_between(i32 a, i32 b) const {
  TableRect ra = find_cell(a), rb = find_cell(b);
  return TableRect{min(ra.left, rb.left), min(ra.top, rb.top), max(ra.right, rb.right), max(ra.bottom, rb.bottom)};
}

void TableMap::cells_in_rect(const TableRect& rect, Array<i32>& out) const {
  // Cells that start outside the rectangle are not part of it.
  each_cell_in_rect(rect, [&](const TableCell& c) { out.push(c.pos); });
}

i32 TableMap::position_at(i32 row, i32 col, const Node* table) const {
  i32 row_start = row_starts[(u32)row];
  i32 row_end = row_start + table->child(row)->node_size();
  i32 end = (row + 1) * width;
  i32 index = row * width + col;
  // Skip cells hanging down from rows above.
  while (index < end && map[(u32)index] < row_start) index++;
  return index == end ? row_end - 1 : map[(u32)index];
}

bool TableMap::crosses_rect(const TableRect& rect) const {
  for (i32 row = rect.top; row < rect.bottom; row++) {
    i32 l = row * width + rect.left;
    i32 r = row * width + rect.right - 1;
    if ((rect.left > 0 && map[(u32)l] == map[(u32)(l - 1)]) || (rect.right < width && map[(u32)r] == map[(u32)(r + 1)])) return true;
  }
  for (i32 col = rect.left; col < rect.right; col++) {
    i32 t = rect.top * width + col;
    i32 b = (rect.bottom - 1) * width + col;
    if ((rect.top > 0 && map[(u32)t] == map[(u32)(t - width)]) || (rect.bottom < height && map[(u32)b] == map[(u32)(b + width)])) return true;
  }
  return false;
}

// ------------------------------------------------------------------------------------------
// Positions

bool cell_around(const ResolvedPos& pos, ResolvedPos* out) {
  for (i32 d = pos.depth - 1; d > 0; d--) {
    if (table_role(pos.node(d)) == TableRole::Row) {
      *out = resolve(pos.doc(), pos.before(d + 1));
      return true;
    }
  }
  return false;
}

bool points_at_cell(const ResolvedPos& pos) {
  return table_role(pos.parent()) == TableRole::Row && !pos.text_offset() && pos.child_after();
}

bool in_same_table(const ResolvedPos& a, const ResolvedPos& b) {
  return a.depth == b.depth && a.depth > 1 && a.pos >= b.start(-1) && a.pos <= b.end(-1);
}

bool is_in_table(const EditorState& state) {
  const Selection& sel = state.selection;
  if (is_cell_selection(sel)) return true;
  ResolvedPos cell;
  return cell_around(sel.head_pos(), &cell);
}

bool selection_cell(const EditorState& state, ResolvedPos* out) {
  const Selection& sel = state.selection;
  if (is_cell_selection(sel)) {
    *out = sel.head_pos();
    return true;
  }
  if (sel.is_node() && is_cell_node(sel.node()) && table_role(sel.from_pos().parent()) == TableRole::Row) {
    *out = sel.from_pos();
    return true;
  }
  return cell_around(sel.head_pos(), out) || cell_around(sel.anchor_pos(), out);
}

bool next_cell(const ResolvedPos& cell, bool vertical, i32 dir, ResolvedPos* out) {
  i32 start = cell.start(-1);
  TableMapRef map = table_map(cell.node(-1));
  i32 next = map->next_cell(cell.pos - start, vertical, dir);
  if (next < 0) return false;
  *out = resolve(cell.doc(), start + next);
  return true;
}

bool selected_rect(const EditorState& state, SelectedRect* out) {
  ResolvedPos cell;
  if (!selection_cell(state, &cell)) return false;
  const Selection& sel = state.selection;
  out->table = cell.node(-1);
  out->table_start = cell.start(-1);
  out->map = table_map(out->table);
  TableRect rect, other;
  if (!out->map->find_cell(cell.pos - out->table_start, &rect)) return false;
  if (is_cell_selection(sel)) {
    if (!out->map->find_cell(sel.anchor() - out->table_start, &other)) return false;
    rect = TableRect{min(rect.left, other.left), min(rect.top, other.top), max(rect.right, other.right), max(rect.bottom, other.bottom)};
  }
  out->left = rect.left;
  out->top = rect.top;
  out->right = rect.right;
  out->bottom = rect.bottom;
  return true;
}

}  // namespace iw::model
