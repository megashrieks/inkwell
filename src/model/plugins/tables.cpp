// Tables: CellSelection, commands, fixTables, keys and the plugin (port of inkwell-ts
// plugins/tables cellselection.ts, commands.ts, fixtables.ts, keymap.ts and index.ts).
#include "model/plugins/tables.h"
#include "format/html.h"
#include "format/markdown_format.h"
#include "model/keymap.h"
#include "model/regex.h"

namespace iw::model {

using namespace tables_detail;

const PluginKey kTablesKey = {"tables"};

// ------------------------------------------------------------------------------------------
// Cell attributes

static const Value& cell_attr_of(const NodeType* type, const Attrs* attrs, Str name) {
  i32 i = type->attr_index(name);
  return i < 0 || !attrs ? kNullValue : attrs->values()[i];
}

// attrs with one attribute changed, when the type has it (and the value is valid).
static AttrsRef cell_attrs_with(const NodeType* type, const Attrs* attrs, Str name, const Value& value) {
  if (type->attr_index(name) < 0) return AttrsRef(attrs);
  AttrsRef a = type->with_attr(attrs, name, value);
  return a ? a : AttrsRef(attrs);
}

// Cell attributes with n spanned columns removed (added) at index pos of the cell; widths follow.
static AttrsRef remove_col_span(const NodeType* type, const Attrs* attrs, i32 pos, i32 n) {
  AttrsRef a = cell_attrs_with(type, attrs, "colspan", table_span(cell_attr_of(type, attrs, "colspan")) - n);
  const Value& colwidth = cell_attr_of(type, a.get(), "colwidth");
  if (colwidth.kind != ValueKind::Array) return a;
  Array<Value> widths;
  bool any = false;
  Slice<const Value> items = colwidth.items();
  for (i32 i = 0; i < (i32)items.len; i++) {
    if (i >= pos && i < pos + n) continue;
    widths.push(items[(u32)i]);
    any = any || items[(u32)i].number_or(0) > 0;
  }
  return cell_attrs_with(type, a.get(), "colwidth", any ? Value::array(widths.slice()) : Value());
}

static AttrsRef add_col_span(const NodeType* type, const Attrs* attrs, i32 pos, i32 n) {
  AttrsRef a = cell_attrs_with(type, attrs, "colspan", table_span(cell_attr_of(type, attrs, "colspan")) + n);
  const Value& colwidth = cell_attr_of(type, a.get(), "colwidth");
  if (colwidth.kind != ValueKind::Array) return a;
  Array<Value> widths;
  Slice<const Value> items = colwidth.items();
  pos = clamp(pos, 0, (i32)items.len);
  for (i32 i = 0; i <= (i32)items.len; i++) {
    if (i == pos)
      for (i32 k = 0; k < n; k++) widths.push(Value(0));
    if (i < (i32)items.len) widths.push(items[(u32)i]);
  }
  return cell_attrs_with(type, a.get(), "colwidth", Value::array(widths.slice()));
}

NodeRef tables_detail::empty_cell(const NodeType* type, const Attrs* attrs) {
  NodeRef cell = type->create_and_fill(attrs);
  IW_CHECK(cell);
  return cell;
}

AttrsRef tables_detail::single_cell_attrs(const Node* cell) {
  const NodeType* t = cell->type;
  AttrsRef a = cell_attrs_with(t, cell->attrs(), "colspan", 1);
  a = cell_attrs_with(t, a.get(), "rowspan", 1);
  return cell_attrs_with(t, a.get(), "colwidth", Value());
}

// colwidth [w] for column i of a colwidth attribute when that width is set, else null.
static Value single_width(const Value& colwidth, i32 i) {
  Slice<const Value> items = colwidth.kind == ValueKind::Array ? colwidth.items() : Slice<const Value>();
  if (i >= (i32)items.len || !items[(u32)i].truthy()) return Value();
  return Value::array({&items[(u32)i], 1});
}

i32 tables_detail::split_merged_cell(Transaction& tr, i32 table_start, i32 cell_pos) {
  const Node* table = tr.doc->node_at(table_start - 1);
  TableMapRef map = table_map(table);
  const Node* cell = table->node_at(cell_pos);
  TableRect rect = map->find_cell(cell_pos);
  AttrsRef base = single_cell_attrs(cell);
  const Value& widths = cell->attr("colwidth");
  u32 map_from = tr.steps.len;
  i32 last = -1;
  for (i32 row = rect.top; row < rect.bottom; row++) {
    i32 pos = map->position_at(row, rect.left, table);
    if (row == rect.top) pos += cell->node_size();
    for (i32 col = rect.left, i = 0; col < rect.right; col++, i++) {
      if (col == rect.left && row == rect.top) continue;
      last = tr.mapping.view(map_from).map(table_start + pos, 1);
      AttrsRef attrs = cell_attrs_with(cell->type, base.get(), "colwidth", single_width(widths, i));
      NodeRef fresh = empty_cell(cell->type, attrs.get());
      tr.insert(last, fresh.get());
    }
  }
  // The insertions all come after the cell itself.
  AttrsRef first = cell_attrs_with(cell->type, base.get(), "colwidth", single_width(widths, 0));
  tr.set_node_markup(table_start + cell_pos, nullptr, first.get());
  return last;
}

// ------------------------------------------------------------------------------------------
// CellSelection

static bool cell_rect_of(const ResolvedPos& anchor, const ResolvedPos& head, TableMapRef* map, TableRect* rect) {
  const Node* table = anchor.node(-1);
  i32 start = anchor.start(-1);
  *map = table_map(table);
  TableRect a, h;
  if (!(*map)->find_cell(anchor.pos - start, &a) || !(*map)->find_cell(head.pos - start, &h)) return false;
  *rect = TableRect{min(a.left, h.left), min(a.top, h.top), max(a.right, h.right), max(a.bottom, h.bottom)};
  return true;
}

// The cell selection, or a null selection when the positions are not cells of one mappable table.
// The ranges come from the map alone (offsets and sizes), without visiting the cells.
static Selection try_cell_selection(const ResolvedPos& anchor, const ResolvedPos& head) {
  if (!points_at_cell(anchor) || !points_at_cell(head) || !in_same_table(anchor, head)) return Selection();
  TableMapRef map;
  TableRect rect;
  if (!cell_rect_of(anchor, head, &map, &rect)) return Selection();
  i32 start = anchor.start(-1);
  Array<SelRange> ranges;
  map->each_cell_in_rect(rect, [&](const TableCell& c) {
    i32 from = start + c.pos + 1;
    ranges.push({from, from + c.size - 2});
  });
  if (!ranges.len) return Selection();
  return custom_selection(&kCellSelectionType, anchor, head, ranges.slice());
}

Selection cell_selection(const ResolvedPos& anchor_cell, const ResolvedPos& head_cell) {
  register_selection_type(&kCellSelectionType);
  Selection s = try_cell_selection(anchor_cell, head_cell);
  IW_CHECK(s);  // both must point at cells of the same table
  return s;
}

Selection cell_selection(const Node* doc, i32 anchor_cell, i32 head_cell) {
  ResolvedPos a = resolve(doc, anchor_cell);
  return cell_selection(a, head_cell < 0 || head_cell == anchor_cell ? a : resolve(doc, head_cell));
}

TableRect cell_selection_rect(const Selection& sel) {
  TableMapRef map;
  TableRect rect;
  IW_CHECK(cell_rect_of(sel.anchor_pos(), sel.head_pos(), &map, &rect));
  return rect;
}

void selected_cells(const Selection& sel, Array<SelectedCell>& out) {
  const ResolvedPos& anchor = sel.anchor_pos();
  const Node* table = anchor.node(-1);
  i32 start = anchor.start(-1);
  TableMapRef map;
  TableRect rect;
  if (!cell_rect_of(anchor, sel.head_pos(), &map, &rect)) return;
  map->each_cell_in_rect(rect, [&](const TableCell& c) { out.push({table->node_at(c.pos), start + c.pos}); });
}

bool is_col_selection(const Selection& sel) {
  const ResolvedPos& anchor = sel.anchor_pos();
  const ResolvedPos& head = sel.head_pos();
  i32 anchor_top = anchor.index(-1), head_top = head.index(-1);
  if (min(anchor_top, head_top) > 0) return false;
  i32 anchor_bottom = anchor_top + cell_span(anchor.child_after(), "rowspan");
  i32 head_bottom = head_top + cell_span(head.child_after(), "rowspan");
  return max(anchor_bottom, head_bottom) == head.node(-1)->child_count();
}

bool is_row_selection(const Selection& sel) {
  const ResolvedPos& anchor = sel.anchor_pos();
  TableMapRef map = table_map(anchor.node(-1));
  i32 start = anchor.start(-1);
  TableRect a, h;
  if (!map->find_cell(anchor.pos - start, &a) || !map->find_cell(sel.head() - start, &h)) return false;
  return min(a.left, h.left) == 0 && max(a.right, h.right) == map->width;
}

static Selection col_or_row_selection(ResolvedPos anchor, ResolvedPos head, bool cols) {
  if (!points_at_cell(anchor) || !points_at_cell(head) || !in_same_table(anchor, head)) return Selection();
  const Node* table = anchor.node(-1);
  TableMapRef map = table_map(table);
  i32 start = anchor.start(-1);
  TableRect a, h;
  if (!map->find_cell(anchor.pos - start, &a) || !map->find_cell(head.pos - start, &h)) return Selection();
  const Node* doc = anchor.doc();
  const Array<i32>& m = map->map;
  i32 w = map->width, ht = map->height;
  if (cols) {
    if (a.top <= h.top) {
      if (a.top > 0) anchor = resolve(doc, start + m[(u32)a.left]);
      if (h.bottom < ht) head = resolve(doc, start + m[(u32)(w * (ht - 1) + h.right - 1)]);
    } else {
      if (h.top > 0) head = resolve(doc, start + m[(u32)h.left]);
      if (a.bottom < ht) anchor = resolve(doc, start + m[(u32)(w * (ht - 1) + a.right - 1)]);
    }
  } else {
    if (a.left <= h.left) {
      if (a.left > 0) anchor = resolve(doc, start + m[(u32)(a.top * w)]);
      if (h.right < w) head = resolve(doc, start + m[(u32)(w * (h.top + 1) - 1)]);
    } else {
      if (h.left > 0) head = resolve(doc, start + m[(u32)(h.top * w)]);
      if (a.right < w) anchor = resolve(doc, start + m[(u32)(w * (a.top + 1) - 1)]);
    }
  }
  return try_cell_selection(anchor, head);
}

Selection col_selection(const ResolvedPos& anchor_cell, const ResolvedPos& head_cell) {
  Selection s = col_or_row_selection(anchor_cell, head_cell, true);
  return s ? s : cell_selection(anchor_cell, head_cell);
}

Selection row_selection(const ResolvedPos& anchor_cell, const ResolvedPos& head_cell) {
  Selection s = col_or_row_selection(anchor_cell, head_cell, false);
  return s ? s : cell_selection(anchor_cell, head_cell);
}

// Mapped through a change, a selection of whole rows (columns) of a changed table stays one; when
// its cells are gone it becomes a text selection between where they were.
static Selection cell_map(const Selection& sel, const Node* doc, const MapView& mapping) {
  ResolvedPos anchor = resolve(doc, mapping.map(sel.anchor()));
  ResolvedPos head = resolve(doc, mapping.map(sel.head()));
  if (points_at_cell(anchor) && points_at_cell(head) && in_same_table(anchor, head)) {
    bool table_changed = sel.anchor_pos().node(-1) != anchor.node(-1);
    Selection s;
    if (table_changed && is_row_selection(sel)) s = col_or_row_selection(anchor, head, false);
    else if (table_changed && is_col_selection(sel)) s = col_or_row_selection(anchor, head, true);
    if (!s) s = try_cell_selection(anchor, head);
    if (s) return s;
  }
  return text_between(anchor, head);
}

static Selection cell_from_positions(const Node* doc, i32 anchor, i32 head) {
  return try_cell_selection(resolve(doc, anchor), resolve(doc, head));
}

// The selected cells as a table slice; cells cut by the rectangle are trimmed to it.
static DocSlice cell_content(const Selection& sel) {
  const ResolvedPos& anchor = sel.anchor_pos();
  const Node* table = anchor.node(-1);
  TableMapRef map;
  TableRect rect;
  if (!cell_rect_of(anchor, sel.head_pos(), &map, &rect)) return DocSlice();
  const Array<i32>& m = map->map;
  i32 width = map->width;
  Array<NodeRef> rows;
  Array<NodeRef> cells;
  Array<const Node*> raw;
  for (i32 row = rect.top; row < rect.bottom; row++) {
    cells.clear();
    for (i32 col = rect.left; col < rect.right; col++) {
      u32 index = (u32)(row * width + col);
      i32 pos = m[index];
      // Each cell once, at its first slot inside the rectangle.
      if (pos < 0 || (col > rect.left && m[index - 1] == pos) || (row > rect.top && m[index - (u32)width] == pos)) continue;
      TableRect cell_rect = map->find_cell(pos);
      const Node* original = table->node_at(pos);
      const NodeType* type = original->type;
      AttrsRef attrs(original->attrs());
      i32 extra_left = rect.left - cell_rect.left, extra_right = cell_rect.right - rect.right;
      if (extra_left > 0) attrs = remove_col_span(type, attrs.get(), 0, extra_left);
      if (extra_right > 0)
        attrs = remove_col_span(type, attrs.get(), table_span(cell_attr_of(type, attrs.get(), "colspan")) - extra_right, extra_right);
      if (cell_rect.top < rect.top || cell_rect.bottom > rect.bottom) {
        i32 rowspan = min(cell_rect.bottom, rect.bottom) - max(cell_rect.top, rect.top);
        attrs = cell_attrs_with(type, attrs.get(), "rowspan", rowspan);
      }
      cells.push(attrs.get() == original->attrs() ? NodeRef(original) : type->create(attrs.get(), &original->content()));
    }
    raw.clear();
    for (const NodeRef& c : cells) raw.push(c.get());
    rows.push(table->child(row)->copy(Fragment::from_array(raw.slice())));
  }
  raw.clear();
  for (const NodeRef& r : rows) raw.push(r.get());
  NodeRef copy = table->copy(Fragment::from_array(raw.slice()));
  return DocSlice{Fragment::from_node(copy.get()), 0, 0};
}

// Resets every cell to the empty cell content (cells already empty are left alone). Cells come in
// document order and each change stays inside its cell, so a later cell has only moved by the size
// change so far (no mapping through every step). Returns the position of the first cell's content.
static i32 reset_cells(Transaction& tr, Slice<const SelectedCell> cells) {
  TableTypes types;
  table_types(tr.doc->type->schema, &types);
  NodeRef filled = types.cell->create_and_fill();
  const Fragment& base = filled->content();
  i32 size0 = tr.doc->content_size();
  i32 first = -1;
  for (const SelectedCell& c : cells) {
    i32 shift = tr.doc->content_size() - size0;
    i32 from = c.pos + 1 + shift, to = c.pos + c.cell->node_size() - 1 + shift;
    if (!c.cell->content().eq(base)) tr.replace(from, to, DocSlice{base, 0, 0});
    if (first < 0) first = from;
  }
  return first;
}

// Clears every selected cell. Returns the position inside the first cell's first textblock, where
// new content goes.
static i32 clear_selected_cells(Transaction& tr, const Selection& sel) {
  Array<SelectedCell> cells;
  selected_cells(sel, cells);
  i32 first = reset_cells(tr, cells.slice());
  ResolvedPos rfirst = resolve(tr.doc.get(), first);
  Selection inner = find_selection_from(rfirst, 1, true);
  return inner && inner.from() < rfirst.end() ? inner.from() : first;
}

static void caret_after_cell_insertion(Transaction& tr, u32 step_index, i32 pos) {
  i32 end = tr.mapping.view(step_index).map(pos, 1);
  tr.set_selection(selection_near(resolve(tr.doc.get(), end), -1));
}

static void cell_replace(const Selection& sel, Transaction& tr, const DocSlice& content) {
  i32 first = clear_selected_cells(tr, sel);
  if (content.size()) {
    u32 at = tr.steps.len;
    tr.replace(first, first, content);
    caret_after_cell_insertion(tr, at, first);
  } else {
    tr.set_selection(selection_near(resolve(tr.doc.get(), first)));
  }
}

static void cell_replace_with(const Selection& sel, Transaction& tr, const Node* node) {
  i32 first = clear_selected_cells(tr, sel);
  u32 at = tr.steps.len;
  tr.replace_range_with(first, first, node);
  caret_after_cell_insertion(tr, at, first);
}

const SelectionType kCellSelectionType = {
    .name = "cell",
    .map = cell_map,
    .from_positions = cell_from_positions,
    .content = cell_content,
    .replace = cell_replace,
    .replace_with = cell_replace_with,
};

// ------------------------------------------------------------------------------------------
// Commands

NodeRef create_table(const Schema* schema, i32 rows, i32 cols, bool header) {
  TableTypes types;
  if (!table_types(schema, &types)) return NodeRef();
  Array<NodeRef> row_nodes;
  Array<NodeRef> cells;
  Array<const Node*> raw;
  for (i32 r = 0; r < max(1, rows); r++) {
    const NodeType* type = header && r == 0 ? types.header_cell : types.cell;
    NodeRef cell = empty_cell(type);
    raw.clear();
    for (i32 c = 0; c < max(1, cols); c++) raw.push(cell.get());  // immutable: one node serves every cell
    Fragment content = Fragment::from_array(raw.slice());
    row_nodes.push(types.row->create(nullptr, &content));
  }
  raw.clear();
  for (const NodeRef& r : row_nodes) raw.push(r.get());
  Fragment content = Fragment::from_array(raw.slice());
  return types.table->create(nullptr, &content);
}

static bool column_is_header(const TableMap& map, const Node* table, i32 col) {
  for (i32 row = 0; row < map.height; row++) {
    i32 pos = map.map[(u32)(col + row * map.width)];
    if (pos < 0 || table_role(table->node_at(pos)) != TableRole::HeaderCell) return false;
  }
  return true;
}

static bool row_is_header(const TableMap& map, const Node* table, i32 row) {
  for (i32 col = 0; col < map.width; col++) {
    i32 pos = map.map[(u32)(col + row * map.width)];
    if (pos < 0 || table_role(table->node_at(pos)) != TableRole::HeaderCell) return false;
  }
  return true;
}

// The type of the cell at a map slot (a plain cell for holes).
static const NodeType* cell_type_at(const TableMap& map, const Node* table, i32 index, const TableTypes& types) {
  i32 pos = map.map[(u32)index];
  return pos < 0 ? types.cell : table->node_at(pos)->type;
}

// The row and column helpers change a table row by row, in document order, and every change stays
// inside its row: a position in a later row has only moved by the document's size change so far.

void add_column(Transaction& tr, i32 table_start, i32 col) {
  const Node* table = tr.doc->node_at(table_start - 1);
  TableMapRef mref = table_map(table);
  const TableMap& map = *mref;
  TableTypes types;
  table_types(table->type->schema, &types);
  bool has_ref = true;
  i32 ref_column = col > 0 ? -1 : 0;
  if (map.width && column_is_header(map, table, col + ref_column)) {
    if (col == 0 || col == map.width) has_ref = false;
    else ref_column = 0;
  }
  i32 size0 = tr.doc->content_size();
  for (i32 row = 0; row < map.height; row++) {
    i32 index = row * map.width + col;
    i32 shift = tr.doc->content_size() - size0;
    if (col > 0 && col < map.width && map.map[(u32)(index - 1)] == map.map[(u32)index] && map.map[(u32)index] >= 0) {
      // A merged cell crosses the insertion point: widen it.
      i32 pos = map.map[(u32)index];
      const Node* cell = table->node_at(pos);
      AttrsRef attrs = add_col_span(cell->type, cell->attrs(), col - map.col_count(pos), 1);
      tr.set_node_markup(table_start + pos + shift, nullptr, attrs.get());
      row += cell_span(cell, "rowspan") - 1;
    } else {
      const NodeType* type = has_ref && map.width ? cell_type_at(map, table, index + ref_column, types) : types.cell;
      NodeRef cell = empty_cell(type);
      tr.insert(table_start + map.position_at(row, col, table) + shift, cell.get());
    }
  }
}

void add_row(Transaction& tr, i32 table_start, i32 row) {
  const Node* table = tr.doc->node_at(table_start - 1);
  TableMapRef mref = table_map(table);
  const TableMap& map = *mref;
  TableTypes types;
  table_types(table->type->schema, &types);
  i32 row_pos = table_start + (row < map.height ? map.row_starts[(u32)row] : table->content_size());
  Array<NodeRef> cells;
  bool has_ref = true;
  i32 ref_row = row > 0 ? -1 : 0;
  if (map.height && row_is_header(map, table, row + ref_row)) {
    if (row == 0 || row == map.height) has_ref = false;
    else ref_row = 0;
  }
  // Attribute changes keep every position.
  for (i32 col = 0; col < map.width; col++) {
    i32 index = row * map.width + col;
    if (row > 0 && row < map.height && map.map[(u32)index] == map.map[(u32)(index - map.width)] && map.map[(u32)index] >= 0) {
      // A cell from above spans into this row: make it taller.
      i32 pos = map.map[(u32)index];
      const Node* cell = table->node_at(pos);
      AttrsRef attrs = cell_attrs_with(cell->type, cell->attrs(), "rowspan", cell_span(cell, "rowspan") + 1);
      tr.set_node_markup(table_start + pos, nullptr, attrs.get());
      col += cell_span(cell, "colspan") - 1;
    } else {
      const NodeType* type = has_ref ? cell_type_at(map, table, index + ref_row * map.width, types) : types.cell;
      // Empty cells are immutable: consecutive cells of one type share the node.
      if (cells.len && cells.last()->type == type) cells.push(cells.last());
      else cells.push(empty_cell(type));
    }
  }
  Array<const Node*> raw;
  for (const NodeRef& c : cells) raw.push(c.get());
  Fragment content = Fragment::from_array(raw.slice());
  NodeRef row_node = types.row->create(nullptr, &content);
  tr.insert(row_pos, row_node.get());
}

void remove_column(Transaction& tr, i32 table_start, i32 col) {
  const Node* table = tr.doc->node_at(table_start - 1);
  TableMapRef mref = table_map(table);
  const TableMap& map = *mref;
  i32 size0 = tr.doc->content_size();
  for (i32 row = 0; row < map.height;) {
    i32 index = row * map.width + col;
    i32 pos = map.map[(u32)index];
    if (pos < 0) {
      row++;
      continue;
    }
    const Node* cell = table->node_at(pos);
    i32 start = table_start + pos + tr.doc->content_size() - size0;
    if ((col > 0 && map.map[(u32)(index - 1)] == pos) || (col < map.width - 1 && map.map[(u32)(index + 1)] == pos)) {
      AttrsRef attrs = remove_col_span(cell->type, cell->attrs(), col - map.col_count(pos), 1);
      tr.set_node_markup(start, nullptr, attrs.get());
    } else {
      tr.delete_(start, start + cell->node_size());
    }
    row += cell_span(cell, "rowspan");
  }
}

void remove_row(Transaction& tr, i32 table_start, i32 row) {
  const Node* table = tr.doc->node_at(table_start - 1);
  TableMapRef mref = table_map(table);
  const TableMap& map = *mref;
  i32 row_pos = map.row_starts[(u32)row];
  i32 next_row = row_pos + table->child(row)->node_size();
  u32 map_from = tr.steps.len;
  tr.delete_(table_start + row_pos, table_start + next_row);
  for (i32 col = 0; col < map.width; col++) {
    i32 index = row * map.width + col;
    i32 pos = map.map[(u32)index];
    // Each cell once (its slots in a row are adjacent).
    if (pos < 0 || (col > 0 && map.map[(u32)(index - 1)] == pos)) continue;
    if (row > 0 && pos == map.map[(u32)(index - map.width)]) {
      // Starts above: one row shorter.
      const Node* cell = table->node_at(pos);
      AttrsRef attrs = cell_attrs_with(cell->type, cell->attrs(), "rowspan", cell_span(cell, "rowspan") - 1);
      tr.set_node_markup(tr.mapping.view(map_from).map(table_start + pos), nullptr, attrs.get());
    } else if (row < map.height - 1 && pos == map.map[(u32)(index + map.width)]) {
      // Starts here and continues below: move it down a row.
      const Node* cell = table->node_at(pos);
      AttrsRef attrs = cell_attrs_with(cell->type, cell->attrs(), "rowspan", cell_span(cell, "rowspan") - 1);
      NodeRef copy = cell->type->create(attrs.get(), &cell->content());
      i32 new_pos = map.position_at(row + 1, col, table);
      tr.insert(tr.mapping.view(map_from).map(table_start + new_pos), copy.get());
    }
  }
}

// Puts the cursor into the cell at (row, col) of the table starting at table_start.
static void select_cell_at(Transaction& tr, i32 table_start, i32 row, i32 col) {
  const Node* table = tr.doc->node_at(table_start - 1);
  if (!table) return;
  TableMapRef map = table_map(table);
  if (!map->width || !map->height) return;
  row = clamp(row, 0, map->height - 1);
  col = clamp(col, 0, map->width - 1);
  i32 cell = map->map[(u32)(row * map->width + col)];
  if (cell < 0) return;
  Selection inner = find_selection_from(resolve(tr.doc.get(), table_start + cell + 1), 1, true);
  if (inner) tr.set_selection(inner);
}

i32 find_next_cell(const ResolvedPos& cell, i32 dir) {
  const Node* table = cell.node(-1);
  i32 row_index = cell.index(-1);
  const Node* row = cell.parent();
  if (dir > 0) {
    if (cell.index() + 1 < row->child_count()) return cell.pos + cell.child_after()->node_size();
    i32 pos = cell.after();
    for (i32 i = row_index + 1; i < table->child_count(); i++) {
      const Node* next = table->child(i);
      if (next->child_count()) return pos + 1;
      pos += next->node_size();
    }
  } else {
    if (cell.index() > 0) return cell.pos - cell.child_before()->node_size();
    i32 pos = cell.before();
    for (i32 i = row_index - 1; i >= 0; i--) {
      const Node* prev = table->child(i);
      if (prev->child_count()) return pos - 1 - prev->last_child()->node_size();
      pos -= prev->node_size();
    }
  }
  return -1;
}

Selection cell_content_selection(const Node* doc, i32 cell_pos) {
  const Node* cell = doc->node_at(cell_pos);
  return text_between(resolve(doc, cell_pos + 1), resolve(doc, cell_pos + cell->node_size() - 1));
}

static bool is_empty_cell(const Node* cell) {
  const Node* first = cell->first_child();
  return cell->child_count() == 1 && first && first->is_textblock() && first->child_count() == 0;
}

bool set_cell_attr(const EditorState& state, const DispatchFn* dispatch, Str name, const Value& value) {
  if (!is_in_table(state)) return false;
  const Selection& sel = state.selection;
  Array<SelectedCell> cells;
  if (is_cell_selection(sel)) {
    selected_cells(sel, cells);
  } else {
    ResolvedPos cell;
    if (selection_cell(state, &cell) && cell.child_after()) cells.push({cell.child_after(), cell.pos});
  }
  if (!cells.len || cells[0].cell->type->attr_index(name) < 0) return false;
  bool all = true;
  for (const SelectedCell& c : cells) all = all && c.cell->attr(name) == value;
  if (all) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    for (const SelectedCell& c : cells) {
      if (c.cell->attr(name) == value) continue;
      AttrsRef attrs = c.cell->type->with_attr(c.cell->attrs(), name, value);
      if (!attrs || !tr.set_node_markup(c.pos, nullptr, attrs.get())) return false;
    }
    return true;
  });
}

void set_column_widths(Transaction& tr, i32 table_start, Slice<const i32> widths) {
  const Node* table = tr.doc->node_at(table_start - 1);
  TableMapRef map = table_map(table);
  Array<Value> next;
  for (const TableCell& c : map->cells) {
    const Node* cell = table->node_at(c.pos);
    i32 left = c.slot % map->width;
    i32 colspan = cell_span(cell, "colspan");
    next.clear();
    bool any = false;
    for (i32 i = left; i < left + colspan && i < (i32)widths.len; i++) {
      next.push(Value(widths[(u32)i]));
      any = any || widths[(u32)i] > 0;
    }
    Value value = any ? Value::array(next.slice()) : Value();
    if (cell->attr("colwidth") == value) continue;
    AttrsRef attrs = cell->type->with_attr(cell->attrs(), "colwidth", value);
    // Attribute changes keep every position.
    if (attrs) tr.set_node_markup(table_start + c.pos, nullptr, attrs.get());
  }
}

namespace cmd {

bool insert_table(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const ResolvedPos& from = state.selection.from_pos();
  TableTypes types;
  if (!table_types(state.schema(), &types)) return false;
  i32 depth = from.depth;
  while (depth > 0 && !from.node(depth - 1)->can_replace_with(from.index(depth - 1), from.index_after(depth - 1), types.table)) depth--;
  if (depth == 0 && !state.doc->can_replace_with(from.index(0), from.index_after(0), types.table)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    NodeRef table = create_table(state.schema(), self.a, self.b, self.c != 0);
    i32 pos;
    const Node* block = depth > 0 ? from.node(depth) : nullptr;
    if (block && block->is_textblock() && block->content_size() == 0) {
      pos = from.before(depth);
      if (!tr.replace_with(pos, from.after(depth), table.get())) return false;
    } else if (block) {
      pos = from.after(depth);
      if (!tr.insert(pos, table.get())) return false;
    } else {
      pos = from.pos;
      tr.replace_selection_with(table.get());
      pos = tr.mapping.map(pos, -1);
    }
    i32 end = pos + table->node_size();
    // Keep a paragraph after a table that ends its parent, so there is always a place to type after it.
    ResolvedPos rend = resolve(tr.doc.get(), end);
    if (rend.index() == rend.parent()->child_count()) {
      const NodeType* para = rend.parent()->content_match_at(rend.index())->default_type();
      if (para && para->is_textblock) {
        NodeRef p = para->create();
        tr.insert(end, p.get());
      }
    }
    Selection inner = find_selection_from(resolve(tr.doc.get(), pos + 1), 1, true);
    if (inner) tr.set_selection(inner);
    return true;
  });
}

bool delete_table(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  ResolvedPos cell;
  if (!selection_cell(state, &cell)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    i32 d = cell.depth - 1;
    i32 from = cell.before(d), to = cell.after(d);
    tr.delete_(from, to);
    tr.set_selection(selection_near(resolve(tr.doc.get(), min(from, tr.doc->content_size())), 1));
    return true;
  });
}

bool table_row_col(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  if (!is_in_table(state)) return false;
  SelectedRect rect;
  if (!selected_rect(state, &rect)) return false;
  TableOp op = (TableOp)self.a;
  // Deleting every row or column fails.
  if (op == TableOp::DeleteColumn && rect.left == 0 && rect.right == rect.map->width) return false;
  if (op == TableOp::DeleteRow && rect.top == 0 && rect.bottom == rect.map->height) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    switch (op) {
      case TableOp::AddColumnBefore: add_column(tr, rect.table_start, rect.left); break;
      case TableOp::AddColumnAfter: add_column(tr, rect.table_start, rect.right); break;
      case TableOp::AddRowBefore: add_row(tr, rect.table_start, rect.top); break;
      case TableOp::AddRowAfter: add_row(tr, rect.table_start, rect.bottom); break;
      case TableOp::DeleteColumn:
        for (i32 col = rect.right - 1; col >= rect.left; col--) remove_column(tr, rect.table_start, col);
        select_cell_at(tr, rect.table_start, rect.top, rect.left > 0 ? rect.left - 1 : 0);
        break;
      case TableOp::DeleteRow:
        for (i32 row = rect.bottom - 1; row >= rect.top; row--) remove_row(tr, rect.table_start, row);
        select_cell_at(tr, rect.table_start, rect.top > 0 ? rect.top - 1 : 0, rect.left);
        break;
    }
    return true;
  });
}

bool merge_cells(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  if (!is_cell_selection(sel) || sel.anchor() == sel.head()) return false;
  SelectedRect rect;
  if (!selected_rect(state, &rect) || rect.map->crosses_rect(rect)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    const TableMap& map = *rect.map;
    Fragment content;
    i32 merged_pos = -1;
    const Node* merged = nullptr;
    // Every cell lies inside the rectangle (none crosses it), so the cells come in document order:
    // the deleted ones after the merged one, each moved only by the deletions before it.
    i32 deleted = 0;
    map.each_cell_in_rect(rect, [&](const TableCell& c) {
      const Node* cell = rect.table->node_at(c.pos);
      if (!merged) {
        merged_pos = c.pos;
        merged = cell;
        return;
      }
      if (!is_empty_cell(cell)) content = content.append(cell->content());
      i32 at = rect.table_start + c.pos - deleted;
      tr.delete_(at, at + c.size);
      deleted += c.size;
    });
    if (!merged) return false;
    i32 colspan = cell_span(merged, "colspan");
    AttrsRef attrs = add_col_span(merged->type, merged->attrs(), colspan, rect.right - rect.left - colspan);
    attrs = cell_attrs_with(merged->type, attrs.get(), "rowspan", rect.bottom - rect.top);
    if (!tr.set_node_markup(rect.table_start + merged_pos, nullptr, attrs.get())) return false;
    if (content.size()) {
      i32 end = merged_pos + 1 + merged->content_size();
      i32 start = is_empty_cell(merged) ? merged_pos + 1 : end;
      tr.replace_with(rect.table_start + start, rect.table_start + end, content);
    }
    tr.set_selection(cell_selection(resolve(tr.doc.get(), rect.table_start + merged_pos)));
    return true;
  });
}

bool split_cell(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  ResolvedPos cell_pos;
  if (is_cell_selection(sel)) {
    if (sel.anchor() != sel.head()) return false;
    cell_pos = sel.anchor_pos();
  } else if (!cell_around(sel.from_pos(), &cell_pos)) {
    return false;
  }
  const Node* cell = cell_pos.child_after();
  if (!cell) return false;
  if (cell_span(cell, "colspan") == 1 && cell_span(cell, "rowspan") == 1) return false;
  i32 table_start = cell_pos.start(-1);
  TableRect rect;
  if (!table_map(cell_pos.node(-1))->find_cell(cell_pos.pos - table_start, &rect)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    i32 last = split_merged_cell(tr, table_start, cell_pos.pos - table_start);
    if (is_cell_selection(sel) && last >= 0)
      tr.set_selection(cell_selection(resolve(tr.doc.get(), cell_pos.pos), resolve(tr.doc.get(), last)));
    return true;
  });
}

bool toggle_header(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  if (!is_in_table(state)) return false;
  SelectedRect rect;
  TableTypes types;
  if (!selected_rect(state, &rect) || !table_types(state.schema(), &types)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    const TableMap& map = *rect.map;
    // Type changes keep every position.
    auto set_type = [&](i32 pos, bool header) {
      const Node* cell = rect.table->node_at(pos);
      const NodeType* type = header ? types.header_cell : types.cell;
      if (cell->type != type) tr.set_node_markup(rect.table_start + pos, type, cell->attrs());
    };
    Array<i32> cells;
    HeaderKind kind = (HeaderKind)self.a;
    if (kind == HeaderKind::Cell) {
      map.cells_in_rect(rect, cells);
      bool all_header = true;
      for (i32 pos : cells) all_header = all_header && table_role(rect.table->node_at(pos)) == TableRole::HeaderCell;
      for (i32 pos : cells) set_type(pos, !all_header);
    } else {
      bool row_on = row_is_header(map, rect.table, 0);
      bool col_on = column_is_header(map, rect.table, 0);
      if (kind == HeaderKind::Row) {
        map.cells_in_rect(TableRect{0, 0, map.width, 1}, cells);
        for (i32 pos : cells) set_type(pos, !row_on || (col_on && map.col_count(pos) == 0));
      } else {
        map.cells_in_rect(TableRect{0, 0, 1, map.height}, cells);
        for (i32 pos : cells) set_type(pos, !col_on || (row_on && map.find_cell(pos).top == 0));
      }
    }
    return true;
  });
}

bool go_to_next_cell(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  i32 dir = self.a;
  ResolvedPos cell;
  if (!selection_cell(state, &cell)) return false;
  i32 next = find_next_cell(cell, dir);
  if (next < 0) {
    if (dir < 0) return false;
    return commit(state, dispatch, [&](Transaction& tr) {
      i32 table_start = cell.start(-1);
      TableMapRef map = table_map(cell.node(-1));
      add_row(tr, table_start, map->height);
      const Node* table = tr.doc->node_at(table_start - 1);
      const Node* last_row = table->last_child();
      i32 first_cell = table_start + table->content_size() - last_row->node_size() + 1;
      if (last_row->child_count()) tr.set_selection(cell_content_selection(tr.doc.get(), first_cell));
      return true;
    });
  }
  return commit(state, dispatch, [&](Transaction& tr) {
    tr.set_selection(cell_content_selection(state.doc.get(), next));
    return true;
  });
}

bool delete_cell_selection(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  if (!is_cell_selection(sel)) return false;
  // Swallowed even when every cell is already empty.
  if (!dispatch && !state.config->has_guard()) return true;
  Array<SelectedCell> cells;
  selected_cells(sel, cells);
  Transaction tr = state.tr();
  reset_cells(tr, cells.slice());
  if (!tr.doc_changed()) return true;
  tr.set_selection(sel.map(tr.doc.get(), tr.mapping));
  return commit_built(state, dispatch, tr);
}

bool exit_table(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  ResolvedPos cell;
  if (!selection_cell(state, &cell)) return false;
  i32 after = cell.after(-1);
  ResolvedPos rafter = resolve(state.doc.get(), after);
  const NodeType* type = rafter.parent()->content_match_at(rafter.index())->default_type();
  if (!type || !type->is_textblock || !rafter.parent()->can_replace_with(rafter.index(), rafter.index(), type)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    NodeRef block = type->create();
    if (!tr.insert(after, block.get())) return false;
    tr.set_selection(text_selection(tr.doc.get(), after + 1));
    return true;
  });
}

bool select_table(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  ResolvedPos cell;
  if (!selection_cell(state, &cell)) return false;
  TableMapRef map = table_map(cell.node(-1));
  if (!map->map.len || map->map[0] < 0 || map->map.last() < 0) return false;
  i32 start = cell.start(-1);
  Selection s = try_cell_selection(resolve(state.doc.get(), start + map->map[0]), resolve(state.doc.get(), start + map->map.last()));
  if (!s) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    tr.set_selection(s);
    return true;
  });
}

// ------------------------------------------------------------------------------------------
// Keys

// Whether a list item sits between the cell and the cursor (Tab belongs to the list then).
static bool list_inside_cell(const EditorState& state, const ResolvedPos& cell) {
  const ResolvedPos& head = state.selection.head_pos();
  for (i32 d = head.depth; d > cell.depth; d--) {
    Str name = head.node(d)->type->name;
    if (find(name, Str("list_item")) >= 0 || find(name, Str("task_item")) >= 0) return true;
  }
  return false;
}

bool table_tab(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const Selection& sel = state.selection;
  ResolvedPos cell;
  if (is_cell_selection(sel)) cell = sel.head_pos();
  else if (!cell_around(sel.head_pos(), &cell) || list_inside_cell(state, cell)) return false;
  // At the first cell Shift-Tab does nothing, but the key stays in the editor.
  go_to_next_cell(model::go_to_next_cell(self.a), state, dispatch, view);
  return true;
}

}  // namespace cmd

// The first (dir 1) or last caret position inside a cell.
static Selection cell_edge_caret(const EditorState& state, const ResolvedPos& cell, i32 dir) {
  i32 from = cell.pos + 1, to = cell.pos + cell.child_after()->node_size() - 1;
  const Node* doc = state.doc.get();
  Selection found = dir > 0 ? find_selection_from(resolve(doc, from), 1, true) : find_selection_from(resolve(doc, to), -1, true);
  if (found && found.from() >= from && found.to() <= to) return found;
  return selection_near(resolve(doc, dir > 0 ? from : to), dir);
}

static bool dispatch_table_selection(const EditorState& state, const DispatchFn* dispatch, const Selection& sel) {
  return commit(state, dispatch, [&](Transaction& tr) {
    tr.set_selection(sel);
    return true;
  });
}

namespace cmd {

// ArrowUp/ArrowDown (and Shift): inside a cell the default movement runs until the caret would
// leave the cell; then it moves to the cell above or below, leaves the table at its top or bottom,
// or (with Shift) starts a cell selection. Entering a table from outside keeps the default motion.
bool table_vertical_arrow(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  i32 dir = self.a;
  bool extend = self.b != 0;
  const Selection& sel = state.selection;
  ResolvedPos next;
  if (is_cell_selection(sel)) {
    bool has = next_cell(sel.head_pos(), true, dir, &next);
    if (extend) {
      if (has) dispatch_table_selection(state, dispatch, cell_selection(sel.anchor_pos(), next));
      return true;
    }
    dispatch_table_selection(state, dispatch, cell_edge_caret(state, has ? next : sel.head_pos(), dir));
    return true;
  }
  if (!sel.is_text()) return false;
  ResolvedPos cell;
  if (!cell_around(sel.head_pos(), &cell)) return false;
  i32 from = cell.pos + 1, to = cell.pos + cell.child_after()->node_size() - 1;
  Selection probe = text_selection(sel.head_pos());
  Selection moved = view && view->vertical_move && is_caret_pos(sel.head_pos()) ? view->vertical_move(view, state, probe, dir, false)
                                                                                 : vertical_step(probe, dir, false);
  // Still inside this cell: the default movement handles it.
  if (moved && moved.head() >= from && moved.head() <= to && moved.head() != sel.head()) return false;
  if (extend) {
    ResolvedPos anchor_cell;
    if (!cell_around(sel.anchor_pos(), &anchor_cell) || anchor_cell.pos != cell.pos) return false;
    bool has = next_cell(cell, true, dir, &next);
    return dispatch_table_selection(state, dispatch, cell_selection(cell, has ? next : cell));
  }
  if (next_cell(cell, true, dir, &next)) return dispatch_table_selection(state, dispatch, cell_edge_caret(state, next, dir));
  // Top or bottom row: leave the table.
  i32 table_depth = cell.depth - 1;
  ResolvedPos out = resolve(state.doc.get(), dir > 0 ? cell.after(table_depth) : cell.before(table_depth));
  Selection stop = block_stop(out, dir, false, false);
  if (!stop) return false;
  return dispatch_table_selection(state, dispatch, stop);
}

}  // namespace cmd

// Shift-ArrowLeft/Right at the edge of a cell selects the cell and grows a cell selection from
// there; a plain arrow collapses a cell selection. Vertical units go through the keymap.
static CaretDecision table_caret_move(const Plugin*, const EditorState& state, const Selection& sel, i32 dir, CaretUnit unit, bool extend,
                                      const CaretNext&) {
  CaretDecision undecided;
  if (unit != CaretUnit::Char && unit != CaretUnit::Word) return undecided;
  if (is_cell_selection(sel)) {
    if (!extend) return CaretDecision{CaretDecision::Move, cell_edge_caret(state, sel.head_pos(), -dir)};
    ResolvedPos next;
    if (next_cell(sel.head_pos(), false, dir, &next)) return CaretDecision{CaretDecision::Move, cell_selection(sel.anchor_pos(), next)};
    return CaretDecision{CaretDecision::Block, Selection()};
  }
  if (!extend || !sel.is_text()) return undecided;
  ResolvedPos cell, anchor_cell;
  if (!cell_around(sel.head_pos(), &cell)) return undecided;
  if (!cell_around(sel.anchor_pos(), &anchor_cell) || anchor_cell.pos != cell.pos) return undecided;
  Selection edge = cell_edge_caret(state, cell, -dir);
  if (edge.head() != sel.head()) return undecided;
  return CaretDecision{CaretDecision::Move, cell_selection(cell)};
}

// ------------------------------------------------------------------------------------------
// fixTables: only the part of the document that changed is looked at (unchanged children are
// skipped through shared fragment prefixes and suffixes, O(log n)), and a changed table whose rows
// kept the shape of a known good table (typing in a cell) is not even mapped.

// Whether two rows have the same cells as far as the grid is concerned.
static bool same_row_shape(const Node* a, const Node* b) {
  if (a->child_count() != b->child_count()) return false;
  for (i32 i = 0; i < a->child_count(); i++) {
    const Node* x = a->child(i);
    const Node* y = b->child(i);
    if (x == y) continue;
    const Value& xw = x->attr("colwidth");
    const Value& yw = y->attr("colwidth");
    usize xn = xw.kind == ValueKind::Array ? xw.items().len : 0, yn = yw.kind == ValueKind::Array ? yw.items().len : 0;
    if (cell_span(x, "colspan") != cell_span(y, "colspan") || cell_span(x, "rowspan") != cell_span(y, "rowspan") || xn != yn) return false;
  }
  return true;
}

// Whether table has the grid of the known good table old, comparing only the rows that changed.
static bool same_table_shape(const Node* old, const Node* table) {
  if (!table_known_good(old) || old->child_count() != table->child_count()) return false;
  i32 prefix = table->content().shared_prefix(old->content());
  i32 suffix = table->content().shared_suffix(old->content(), table->child_count() - prefix);
  for (i32 i = prefix; i < table->child_count() - suffix; i++)
    if (!same_row_shape(old->child(i), table->child(i))) return false;
  return true;
}

struct TableFixer {
  const EditorState* state;
  Transaction* tr;
  bool started;
};

// Repairs the table at table_pos (in the state's document), adding steps to the fixer's transaction.
static void tables_fix_table(TableFixer& fx, const Node* table, i32 table_pos) {
  TableMapRef map = table_map(table);
  if (map->oversized) return;
  if (!map->problems.len && map->width > 0) {
    table_mark_good(table);
    return;
  }
  if (!fx.started) {
    *fx.tr = fx.state->tr();
    fx.started = true;
  }
  Transaction& tr = *fx.tr;
  TableTypes types;
  table_types(fx.state->schema(), &types);
  i32 from = tr.mapping.map(table_pos, 1);
  for (i32 pass = 0; pass < 4; pass++) {
    table = tr.doc->node_at(from);
    map = table_map(table);
    if (map->oversized) return;
    if (map->width == 0) {
      // Only empty rows: give each one a cell.
      for (i32 row = table->child_count() - 1; row >= 0; row--) {
        NodeRef cell = empty_cell(types.cell);
        tr.insert(from + 2 + table->content().offset_at(row), cell.get());
      }
      continue;
    }
    if (!map->problems.len) break;
    i32 start = from + 1;
    struct Change {
      i32 pos;
      AttrsRef attrs;
    };
    Array<Change> changes;
    Array<i32> remove;
    bool missing = false;
    auto find_change = [&](i32 pos) -> Change* {
      for (Change& c : changes)
        if (c.pos == pos) return &c;
      return nullptr;
    };
    auto attrs_at = [&](i32 pos) -> const Attrs* {
      Change* c = find_change(pos);
      return c ? c->attrs.get() : table->node_at(pos)->attrs();
    };
    auto set_change = [&](i32 pos, AttrsRef attrs) {
      if (Change* c = find_change(pos)) c->attrs = move(attrs);
      else changes.push({pos, move(attrs)});
    };
    for (const TableProblem& prob : map->problems) {
      const NodeType* type = prob.kind == TableProblemKind::Missing ? nullptr : table->node_at(prob.pos)->type;
      switch (prob.kind) {
        case TableProblemKind::Collision: {
          const Attrs* attrs = attrs_at(prob.pos);
          i32 colspan = table_span(cell_attr_of(type, attrs, "colspan"));
          if (colspan - prob.n < 1) remove.push(prob.pos);
          else set_change(prob.pos, remove_col_span(type, attrs, colspan - prob.n, prob.n));
          break;
        }
        case TableProblemKind::OverlongRowspan: {
          const Attrs* attrs = attrs_at(prob.pos);
          set_change(prob.pos, cell_attrs_with(type, attrs, "rowspan", max(1, table_span(cell_attr_of(type, attrs, "rowspan")) - prob.n)));
          break;
        }
        case TableProblemKind::ColwidthMismatch:
          if (!find_change(prob.pos)) set_change(prob.pos, cell_attrs_with(type, attrs_at(prob.pos), "colwidth", prob.colwidth));
          break;
        case TableProblemKind::Missing: missing = true; break;
      }
    }
    if (changes.len || remove.len) {
      // Attribute changes keep positions; removals go last to first.
      for (const Change& c : changes) {
        bool removed = false;
        for (i32 r : remove) removed = removed || r == c.pos;
        if (!removed) tr.set_node_markup(start + c.pos, nullptr, c.attrs.get());
      }
      for (u32 i = 1; i < remove.len; i++)
        for (u32 j = i; j > 0 && remove[j - 1] < remove[j]; j--) {
          i32 v = remove[j];
          remove[j] = remove[j - 1];
          remove[j - 1] = v;
        }
      for (u32 i = 0; i < remove.len; i++) {
        if (i && remove[i] == remove[i - 1]) continue;
        tr.delete_(start + remove[i], start + remove[i] + table->node_at(remove[i])->node_size());
      }
      continue;
    }
    if (missing) {
      // Holes are always after a row's own cells, so appending cells at the row end fills them.
      for (i32 row = map->height - 1; row >= 0; row--) {
        i32 holes = 0;
        for (i32 i = row * map->width, e = i + map->width; i < e; i++) holes += map->map[(u32)i] < 0;
        if (!holes) continue;
        const Node* row_node = table->child(row);
        bool header = row_node->child_count() > 0;
        row_node->for_each([&](const Node* cell, i32, i32) { header = header && table_role(cell) == TableRole::HeaderCell; });
        NodeRef cell = empty_cell(header ? types.header_cell : types.cell);
        Array<const Node*> raw;
        for (i32 i = 0; i < holes; i++) raw.push(cell.get());
        tr.insert(start + map->row_starts[(u32)row] + row_node->node_size() - 1, Fragment::from_array(raw.slice()));
      }
    }
  }
  const Node* fixed = tr.doc->node_at(from);
  if (fixed && table_role(fixed) == TableRole::Table && !table_map(fixed)->problems.len) table_mark_good(fixed);
}

static void tables_fix_check(TableFixer& fx, const Node* table, i32 pos, const Node* old) {
  if (old && same_table_shape(old, table)) {
    table_mark_good(table);
    return;
  }
  tables_fix_table(fx, table, pos);
}

static void tables_fix_visit(TableFixer& fx, const Node* node, i32 pos, const Node* old);

static void tables_fix_walk(TableFixer& fx, const Fragment& old, const Fragment& cur, i32 start) {
  i32 prefix = cur.shared_prefix(old);
  i32 suffix = cur.shared_suffix(old, min(cur.child_count(), old.child_count()) - prefix);
  i32 cur_end = cur.child_count() - suffix, old_end = old.child_count() - suffix;
  // Changed children pair up by index when their number did not change; otherwise the first and
  // the last changed ones pair with the old first and last (a list split around a lifted item
  // shares most of its items with the old list on both sides). Pairing only lets the walk skip
  // shared content: a table is judged by its own rows, whatever old node it pairs with.
  bool paired = cur_end - prefix == old_end - prefix;
  i32 pos = start + cur.offset_at(prefix);
  for (i32 i = prefix; i < cur_end; i++) {
    const Node* child = cur.child(i);
    const Node* was = nullptr;
    if (paired) was = old.child(i);
    else if (i == prefix && prefix < old_end) was = old.child(prefix);
    else if (i == cur_end - 1 && old_end > prefix) was = old.child(old_end - 1);
    tables_fix_visit(fx, child, pos, was);
    pos += child->node_size();
  }
}

static void tables_fix_visit(TableFixer& fx, const Node* node, i32 pos, const Node* old) {
  if (node->is_textblock() || node->is_leaf()) return;
  const Node* same = old && old->type == node->type ? old : nullptr;
  if (table_role(node) == TableRole::Table) tables_fix_check(fx, node, pos, same);
  if (same) {
    tables_fix_walk(fx, same->content(), node->content(), pos + 1);
  } else {
    node->descendants([&](const Node* child, i32 p, const Node*, i32) {
      if (table_role(child) == TableRole::Table) tables_fix_check(fx, child, pos + 1 + p, nullptr);
      return !child->is_textblock();
    });
  }
}

bool fix_tables(const EditorState& state, const EditorState* old_state, Transaction* out) {
  TableTypes types;
  if (!table_types(state.schema(), &types)) return false;
  TableFixer fx{&state, out, false};
  if (!old_state) {
    state.doc->descendants([&](const Node* node, i32 pos, const Node*, i32) {
      if (table_role(node) == TableRole::Table) tables_fix_check(fx, node, pos, nullptr);
      return !node->is_textblock();
    });
  } else if (old_state->doc.get() != state.doc.get()) {
    tables_fix_walk(fx, old_state->doc->content(), state.doc->content(), 0);
  }
  return fx.started && out->doc_changed();
}

// ------------------------------------------------------------------------------------------
// Plugin

// A text selection whose ends are in different cells of one table becomes a cell selection (this
// is how dragging across cells works); a node selection of a cell becomes a one-cell selection.
static Selection normalize_table_selection(const Selection& sel) {
  if (sel.is_text() && !sel.empty()) {
    const ResolvedPos& anchor = sel.anchor_pos();
    const ResolvedPos& head = sel.head_pos();
    ResolvedPos a, h;
    if (!cell_around(anchor, &a) || !cell_around(head, &h) || a.pos == h.pos) return Selection();
    if (in_same_table(a, h)) return try_cell_selection(a, h);
    // Different depths (nested tables): the innermost row both ends share, else their table.
    for (i32 d = min(anchor.depth, head.depth) - 1; d > 0; d--) {
      if (table_role(anchor.node(d)) != TableRole::Row || anchor.node(d) != head.node(d) || anchor.before(d) != head.before(d)) continue;
      if (anchor.index(d) == head.index(d)) return Selection();
      return try_cell_selection(resolve(anchor.doc(), anchor.before(d + 1)), resolve(head.doc(), head.before(d + 1)));
    }
    for (i32 d = min(anchor.depth, head.depth) - 1; d > 0; d--) {
      if (table_role(anchor.node(d)) != TableRole::Table || anchor.before(d) != head.before(d)) continue;
      if (d + 2 > anchor.depth || d + 2 > head.depth) return Selection();
      return try_cell_selection(resolve(anchor.doc(), anchor.before(d + 2)), resolve(head.doc(), head.before(d + 2)));
    }
    return Selection();
  }
  if (sel.is_node() && is_cell_node(sel.node()) && table_role(sel.from_pos().parent()) == TableRole::Row)
    return try_cell_selection(sel.from_pos(), sel.from_pos());
  return Selection();
}

static bool tables_append(const Plugin*, Slice<const Transaction* const> trs, const EditorState& old_state, const EditorState& state,
                          Transaction* out) {
  bool doc_changed = false, selection_set = false;
  for (const Transaction* t : trs) {
    doc_changed = doc_changed || t->doc_changed();
    selection_set = selection_set || t->selection_set();
  }
  bool have = doc_changed && fix_tables(state, &old_state, out);
  if (have || selection_set) {
    Selection fixed = normalize_table_selection(have ? out->selection() : state.selection);
    if (fixed) {
      if (!have) *out = state.tr();
      out->set_selection(fixed);
      have = true;
    }
  }
  return have;
}

// "|||" typed in an empty paragraph (outside tables) becomes a 3x3 table with a header row.
static bool table_rule(const InputRule*, const EditorState& state, Str, const RegexMatch&, i32 start, i32 end, Transaction* out) {
  ResolvedPos rstart = resolve(state.doc.get(), start);
  i32 d = rstart.depth;
  ResolvedPos inside;
  if (d < 1 || start != rstart.start() || end != rstart.end() || !rstart.parent()->is_textblock() || cell_around(rstart, &inside)) return false;
  i32 before = rstart.before(d);
  ResolvedPos block = resolve(state.doc.get(), before);
  NodeRef table = create_table(state.schema(), 3, 3, true);
  if (!table || !block.parent()->can_replace_with(block.index(), block.index() + 1, table->type)) return false;
  Transaction tr = state.tr();
  if (!tr.replace_with(before, rstart.after(d), table.get())) return false;
  i32 after = before + table->node_size();
  ResolvedPos rafter = resolve(tr.doc.get(), after);
  if (rafter.index() == rafter.parent()->child_count()) {
    const NodeType* para = rafter.parent()->content_match_at(rafter.index())->default_type();
    if (para && para->is_textblock) {
      NodeRef p = para->create();
      tr.insert(after, p.get());
    }
  }
  // table > row > cell > paragraph
  tr.set_selection(text_selection(tr.doc.get(), before + 4));
  *out = move(tr);
  return true;
}

namespace {

struct TablesData {
  OwnedRules rules;
  AttrSpec cell_attrs[4];
  NodeSpec nodes[4];
};

}  // namespace

// HTML: <table><tbody><tr><td colspan rowspan data-colwidth data-background>.
static void tables_table_dom(const Node*, format::DomWriter& w) {
  w.open("table");
  w.attr("class", "ink-tables-table");
  w.wrap("tbody");
  w.close();
}
static void tables_row_dom(const Node*, format::DomWriter& w) {
  w.open("tr");
  w.attr("class", "ink-tables-row");
  w.hole();
  w.close();
}
static void tables_cell_dom_attrs(const Node* n, format::DomWriter& w, Str cls) {
  w.attr("class", cls);
  const Value& colspan = n->attr("colspan");
  const Value& rowspan = n->attr("rowspan");
  if (!(colspan.is_number() && colspan.num == 1)) w.attr_value("colspan", colspan);
  if (!(rowspan.is_number() && rowspan.num == 1)) w.attr_value("rowspan", rowspan);
  const Value& widths = n->attr("colwidth");
  bool any = false;
  for (const Value& v : widths.items()) any = any || (v.is_number() && v.num > 0);
  if (any) {
    String list;
    for (const Value& v : widths.items()) {
      if (list.len()) list.append(',');
      format::value_text(list, v);
    }
    w.attr("data-colwidth", list.str());
  }
  Str background = n->attr("background").str();
  if (background.len()) {
    w.attr("data-background", background);
    String style("background-color: ");
    style.append(background);
    w.attr("style", style.str());
  }
}
static void tables_cell_dom(const Node* n, format::DomWriter& w) {
  w.open("td");
  tables_cell_dom_attrs(n, w, "ink-tables-cell");
  w.hole();
  w.close();
}
static void tables_header_dom(const Node* n, format::DomWriter& w) {
  w.open("th");
  tables_cell_dom_attrs(n, w, "ink-tables-header-cell");
  w.hole();
  w.close();
}
// A span attribute: a whole number of at least 1 (anything else is 1).
static f64 tables_span(const Str* v) {
  f64 n = 0;
  if (!v || !v->len()) return 1;
  for (char c : *v)
    if (c < '0' || c > '9') return 1;
  format::parse_int(*v, &n);
  return n >= 1 ? n : 1;
}
static bool tables_cell_attrs(const format::DomNode* el, Str, Array<AttrInit>& out) {
  f64 colspan = tables_span(el->attr("colspan"));
  f64 rowspan = tables_span(el->attr("rowspan"));
  Value colwidth;
  Str widths = el->attr_or("data-colwidth");
  if (widths.len()) {
    // "120,80": digits separated by single commas, one width per spanned column.
    Array<Value> list;
    bool ok = true;
    for (usize i = 0; i <= widths.len() && ok;) {
      usize j = i;
      while (j < widths.len() && widths[j] >= '0' && widths[j] <= '9') j++;
      f64 n = 0;
      ok = j > i && format::parse_int(sub(widths, i, j - i), &n) && (j == widths.len() || widths[j] == ',');
      if (ok) list.push(Value(n));
      if (j == widths.len()) break;
      i = j + 1;
    }
    if (ok && (f64)list.len == colspan) colwidth = Value::array(list.slice());
  }
  Str background = el->attr_or("data-background");
  if (!background.len()) {
    background = format::style_value(el, "background-color");
    if (!background.len()) background = format::style_value(el, "background");
  }
  out.push({"colspan", Value(colspan)});
  out.push({"rowspan", Value(rowspan)});
  out.push({"colwidth", move(colwidth)});
  out.push({"background", background.len() ? Value::string(background) : Value()});
  return true;
}
static const ParseRule kTablesTableParse[] = {{.tag = "table"}};
static const ParseRule kTablesRowParse[] = {{.tag = "tr"}};
static const ParseRule kTablesCellParse[] = {{.tag = "td", .get_attrs = tables_cell_attrs}};
static const ParseRule kTablesHeaderParse[] = {{.tag = "th", .get_attrs = tables_cell_attrs}};

// Markdown: GFM pipe tables. GFM cells hold one line of inline content and the first row is the
// header, so a table is only written this way when its first row is all header cells, the other rows
// all plain cells, every cell spans one row and column and holds exactly one paragraph. Anything
// else (merged cells, lists or nested tables in cells) falls back to JSON. Column widths and cell
// backgrounds have no syntax and are dropped with a loss.
static const NodeType* tables_md_role(const Schema* schema, Str role) {
  for (const NodeType* t : schema->nodes)
    if (t->role == role) return t;
  return nullptr;
}

// The pipes the inline writer left bare (code spans) escaped, so they do not split the cell.
static void tables_md_escape_pipes(Str text, String& out) {
  for (usize i = 0; i < text.len(); i++) {
    char c = text[i];
    if (c == '\\' && i + 1 < text.len()) {
      out.append(c);
      out.append(text[++i]);
      continue;
    }
    if (c == '|') out.append('\\');
    out.append(c);
  }
}

static bool tables_md_cell(const Node* cell, format::MdWriter& w, String& out) {
  const Value& colspan = cell->attr("colspan");
  const Value& rowspan = cell->attr("rowspan");
  if (!(colspan.is_number() && colspan.num == 1) || !(rowspan.is_number() && rowspan.num == 1) || cell->child_count() != 1) return false;
  const Node* para = cell->first_child();
  if (para->type->name != Str("paragraph") || !w.defaults_except(para, {})) return false;
  if (!cell->attr("colwidth").is_null()) w.loss(cell->type->name, "Column widths have no markdown syntax", "default");
  if (!cell->attr("background").is_null()) w.loss(cell->type->name, "Cell backgrounds have no markdown syntax", "default");
  String text;
  w.inline_content(para, text, {.hard_break = "<br>"});
  tables_md_escape_pipes(text.str(), out);
  return true;
}

static bool tables_md_write(const Node* node, format::MdWriter& w, const Node*, i32, String& out) {
  i32 rows = node->child_count();
  i32 cols = rows ? node->first_child()->child_count() : 0;
  if (!cols) return false;
  for (i32 r = 0; r < rows; r++) {
    const Node* row = node->child(r);
    if (row->child_count() != cols) return false;
    if (r) out.append('\n');
    out.append('|');
    for (i32 c = 0; c < cols; c++) {
      const Node* cell = row->child(c);
      if (cell->type->role != (r ? Str("cell") : Str("header_cell"))) return false;
      String text;
      if (!tables_md_cell(cell, w, text)) return false;
      if (text.len()) {
        out.append(' ');
        out.append(text.str());
        out.append(" |");
      } else {
        out.append("  |");
      }
    }
    if (!r) {
      out.append("\n|");
      for (i32 c = 0; c < cols; c++) out.append(" --- |");
    }
  }
  return true;
}

// A table line split into cell sources; \| becomes | (GFM unescapes it before inline parsing).
static void tables_md_split_row(Str line, Array<String>& cells) {
  Str s = js_trim(line);
  if (s.len() && s[0] == '|') s = sub(s, 1);
  String cell;
  bool closed = false;
  for (usize i = 0; i < s.len(); i++) {
    char c = s[i];
    if (c == '\\' && i + 1 < s.len()) {
      if (s[i + 1] != '|') cell.append(c);
      cell.append(s[i + 1]);
      i++;
      closed = false;
    } else if (c == '|') {
      cells.emplace(js_trim(cell.str()));
      cell.clear();
      closed = true;
    } else {
      cell.append(c);
      if (c != ' ' && c != '\t') closed = false;
    }
  }
  if (!closed || js_trim(cell.str()).len()) cells.emplace(js_trim(cell.str()));
}

// ^ {0,3}\|?[ \t]*:?-+:?[ \t]*(?:\|[ \t]*:?-+:?[ \t]*)*\|?[ \t]*$
static bool tables_md_delimiter(Str line) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  if (k < line.len() && line[k] == '|') k++;
  auto cell = [&]() {
    while (k < line.len() && (line[k] == ' ' || line[k] == '\t')) k++;
    if (k < line.len() && line[k] == ':') k++;
    usize d = k;
    while (k < line.len() && line[k] == '-') k++;
    if (k == d) return false;
    if (k < line.len() && line[k] == ':') k++;
    while (k < line.len() && (line[k] == ' ' || line[k] == '\t')) k++;
    return true;
  };
  if (!cell()) return false;
  for (;;) {
    if (k == line.len()) return true;
    if (line[k] != '|') return false;
    k++;
    usize save = k;
    while (k < line.len() && (line[k] == ' ' || line[k] == '\t')) k++;
    if (k == line.len()) return true;
    k = save;
    if (!cell()) return false;
  }
}

static bool tables_md_start(Str line, format::MdBlockParser& p) {
  if (find(line, '|') < 0 || p.pos + 1 >= p.lines.len) return false;
  Str next = p.lines[p.pos + 1];
  return find(next, '|') >= 0 && tables_md_delimiter(next);
}

static bool tables_md_parse(format::MdBlockParser& p, Array<NodeRef>& out) {
  const Schema* schema = p.schema;
  const NodeType* table = tables_md_role(schema, "table");
  const NodeType* row_type = tables_md_role(schema, "row");
  const NodeType* header = tables_md_role(schema, "header_cell");
  const NodeType* cell_type = tables_md_role(schema, "cell");
  if (!table || !row_type || !header || !cell_type) return false;
  Array<String> head, delims;
  tables_md_split_row(p.lines[p.pos], head);
  tables_md_split_row(p.lines[p.pos + 1], delims);
  u32 cols = delims.len;
  if (head.len != cols) return false;
  auto make_row = [&](Array<String>& cells, const NodeType* type) {
    if (cells.len > cols) p.loss(type->name, "Cells beyond the header width");
    Array<NodeRef> row;
    for (u32 c = 0; c < cols; c++) {
      Array<NodeRef> content;
      if (c < cells.len) p.parse_inline(cells[c].str(), content);
      NodeRef para = p.paragraph(content.slice());
      NodeRef cell = para ? p.make(type, {}, {&para, 1}) : NodeRef();
      if (cell) row.push(move(cell));
    }
    return p.make(row_type, {}, row.slice());
  };
  Array<NodeRef> rows;
  NodeRef first = make_row(head, header);
  if (first) rows.push(move(first));
  p.pos += 2;
  while (p.pos < p.lines.len) {
    Str line = p.lines[p.pos];
    if (format::md_blank(line) || p.interrupts(line)) break;
    Array<String> cells;
    tables_md_split_row(line, cells);
    NodeRef row = make_row(cells, cell_type);
    if (row) rows.push(move(row));
    p.pos++;
  }
  NodeRef node = p.make(table, {}, rows.slice());
  if (!node) return false;
  out.push(move(node));
  return true;
}

static usize tables_md_escape(Str text, usize i, const void*) { return text[i] == '|' ? 1 : 0; }

static bool tables_md_hint(Str text) {
  for (usize i = 0; i < text.len();) {
    isize nl = find(text, '\n', i);
    if (nl < 0) return false;
    Str line = sub(text, i, (usize)nl - i);
    i = (usize)nl + 1;
    if (find(line, '|') < 0) continue;
    isize nl2 = find(text, '\n', i);
    Str next = sub(text, i, (nl2 < 0 ? text.len() : (usize)nl2) - i);
    usize k = 0;
    while (k < next.len() && k < 3 && next[k] == ' ') k++;
    if (k < next.len() && next[k] == '|') k++;
    while (k < next.len() && (next[k] == ' ' || next[k] == '\t')) k++;
    if (k < next.len() && next[k] == ':') k++;
    usize d = k;
    while (k < next.len() && next[k] == '-') k++;
    if (k == d) continue;
    if (k < next.len() && next[k] == ':') k++;
    while (k < next.len() && (next[k] == ' ' || next[k] == '\t')) k++;
    if (k < next.len() && next[k] == '|') return true;
  }
  return false;
}

static const format::MdNodeSyntax kTablesMdNodes[] = {{"table", tables_md_write}};
static const format::MdBlockRule kTablesMdBlocks[] = {{.name = "table", .priority = 5, .start = tables_md_start, .interrupts = false, .parse = tables_md_parse}};
static const format::MdHintFn kTablesMdHints[] = {tables_md_hint};
static const format::MarkdownContribution kTablesMarkdown = {
    .nodes = {kTablesMdNodes, 1}, .blocks = {kTablesMdBlocks, 1}, .escape = tables_md_escape, .hints = {kTablesMdHints, 1}};
static const PluginExtension kTablesExtensions[] = {{&format::kMarkdownKey, &kTablesMarkdown}};

PluginRef tables_plugin(const TablesOptions& options) {
  register_selection_type(&kCellSelectionType);
  TablesData* data = heap_new<TablesData>();
  data->cell_attrs[0] = {.name = "colspan", .default_value = 1, .validate = "number"};
  data->cell_attrs[1] = {.name = "rowspan", .default_value = 1, .validate = "number"};
  data->cell_attrs[2] = {.name = "colwidth", .default_value = Value()};
  data->cell_attrs[3] = {.name = "background", .default_value = Value(), .validate = "string|null"};
  data->nodes[0] = {.name = "table", .content = "table_row+", .group = options.table_group, .isolating = true, .role = "table"};
  data->nodes[1] = {.name = "table_row", .content = "(table_cell | table_header)*", .role = "row"};
  data->nodes[2] = {.name = "table_cell", .content = options.cell_content, .attrs = {data->cell_attrs, 4}, .isolating = true, .role = "cell"};
  data->nodes[3] = {.name = "table_header",
                    .content = options.cell_content,
                    .attrs = {data->cell_attrs, 4},
                    .isolating = true,
                    .role = "header_cell"};
  data->nodes[0].to_dom = tables_table_dom;
  data->nodes[0].parse_dom = {kTablesTableParse, 1};
  data->nodes[1].to_dom = tables_row_dom;
  data->nodes[1].parse_dom = {kTablesRowParse, 1};
  data->nodes[2].to_dom = tables_cell_dom;
  data->nodes[2].parse_dom = {kTablesCellParse, 1};
  data->nodes[3].to_dom = tables_header_dom;
  data->nodes[3].parse_dom = {kTablesHeaderParse, 1};
  static const KeyBinding keys[] = {
      {"Tab", table_tab(1)},
      {"Shift-Tab", table_tab(-1)},
      {"ArrowUp", table_vertical_arrow(-1, false)},
      {"ArrowDown", table_vertical_arrow(1, false)},
      {"Shift-ArrowUp", table_vertical_arrow(-1, true)},
      {"Shift-ArrowDown", table_vertical_arrow(1, true)},
      {"Backspace", delete_cell_selection()},
      {"Delete", delete_cell_selection()},
      {"Mod-Backspace", delete_cell_selection()},
      {"Mod-Delete", delete_cell_selection()},
      {"Mod-Enter", exit_table()},
  };
  static const NamedCommand commands[] = {
      {"insertTable", insert_table()},
      {"addRowBefore", add_row_before()},
      {"addRowAfter", add_row_after()},
      {"addColumnBefore", add_column_before()},
      {"addColumnAfter", add_column_after()},
      {"deleteRow", delete_row()},
      {"deleteColumn", delete_column()},
      {"deleteTable", delete_table()},
      {"mergeCells", merge_cells()},
      {"splitCell", split_cell()},
      {"toggleHeaderRow", toggle_header_row()},
      {"toggleHeaderColumn", toggle_header_column()},
      {"toggleHeaderCell", toggle_header_cell()},
      {"goToNextCell", go_to_next_cell(1)},
      {"goToPreviousCell", go_to_next_cell(-1)},
      {"selectTable", select_table()},
      {"exitTable", exit_table()},
      {"deleteCellSelection", delete_cell_selection()},
  };
  PluginRef keymap = keymap_plugin({keys, IW_COUNT(keys)}, {.name = "tablesKeymap", .priority = 110});
  PluginSpec spec{.name = "tables", .key = &kTablesKey, .plugins = {&keymap, 1}, .commands = {commands, IW_COUNT(commands)}};
  spec.schema.nodes = {data->nodes, 4};
  spec.extensions = {kTablesExtensions, 1};
  spec.append_transaction = tables_append;
  spec.props.caret_move = table_caret_move;
  if (options.input_rule) {
    InputRuleRef rules[] = {input_rule(R"re(^\|\|\|$)re", table_rule)};
    data->rules.contribute(spec, {rules, 1});
  }
  spec.data = data;
  spec.destroy_data = [](void* d) { heap_delete((TablesData*)d); };
  return plugin_create(spec);
}

}  // namespace iw::model
