// Pasting cells into tables and the text form of copied cells (port of inkwell-ts plugins/tables
// paste.ts).
#include "model/plugins/tables.h"

namespace iw::model {

using namespace tables_detail;

// content cut out with open edges, closed inside a node of type: cells cut at the slice's edges
// become whole cells with valid content. Empty when it cannot fit.
static Fragment close_open_cells(const NodeType* type, const Fragment& content, i32 open_start, i32 open_end) {
  NodeRef node = type->create_and_fill();
  if (!node) return Fragment();
  Transform tf(node.get());
  if (!tf.replace(0, node->content_size(), DocSlice{content, open_start, open_end})) return Fragment();
  return tf.doc->content();
}

// The rows of cells in a slice: a whole table, some rows, or some cells of one row. Cells cut by
// the slice's open edges are closed.
static bool table_rows_in_slice(const DocSlice& slice, const TableTypes& types, Array<Fragment>& rows) {
  Fragment content = slice.content;
  i32 open_start = slice.open_start, open_end = slice.open_end;
  // Into a table, or a single node open on both sides around the cells.
  while (content.child_count() == 1 &&
         ((open_start > 0 && open_end > 0) || table_role(content.first_child()) == TableRole::Table)) {
    open_start = max(0, open_start - 1);
    open_end = max(0, open_end - 1);
    Fragment inner = content.first_child()->content();
    content = move(inner);
  }
  if (content.child_count() == 0) return false;
  bool all_rows = true, all_cells = true;
  content.for_each([&](const Node* node, i32, i32) {
    all_rows = all_rows && table_role(node) == TableRole::Row;
    all_cells = all_cells && is_cell_node(node);
  });
  if (all_rows) {
    i32 n = content.child_count();
    content.for_each([&](const Node* row, i32, i32 i) {
      i32 left = i ? 0 : max(0, open_start - 1), right = i < n - 1 ? 0 : max(0, open_end - 1);
      rows.push(left || right ? close_open_cells(types.row, row->content(), left, right) : row->content());
    });
    return true;
  }
  if (all_cells) {
    rows.push(open_start || open_end ? close_open_cells(types.row, content, open_start, open_end) : content);
    return true;
  }
  return false;
}

bool pasted_cells(const DocSlice& slice, CellGrid* out) {
  TableTypes types;
  if (!slice.content.child_count() || !table_types(slice.content.first_child()->type->schema, &types)) return false;
  Array<Fragment> rows;
  if (!table_rows_in_slice(slice, types, rows) || !rows.len) return false;
  Array<NodeRef> row_nodes;
  Array<const Node*> raw;
  for (const Fragment& cells : rows) {
    row_nodes.push(types.row->create(nullptr, &cells));
    raw.push(row_nodes.last().get());
  }
  Fragment content = Fragment::from_array(raw.slice());
  NodeRef table = types.table->create(nullptr, &content);
  TableMapRef map = table_map_uncached(table.get());
  if (!map->width) return false;
  out->width = map->width;
  out->height = map->height;
  out->cells.clear();
  for (i32 row = 0; row < map->height; row++) {
    for (i32 col = 0; col < map->width; col++) {
      i32 pos = map->map[(u32)(row * map->width + col)];
      const Node* cell = pos >= 0 ? table->node_at(pos) : nullptr;
      bool own = cell && (col == 0 || map->map[(u32)(row * map->width + col - 1)] != pos) &&
                 (row == 0 || map->map[(u32)((row - 1) * map->width + col)] != pos);
      const NodeType* type = cell ? cell->type : types.cell;
      AttrsRef attrs = cell ? single_cell_attrs(cell) : AttrsRef();
      NodeRef made = own ? type->create(attrs.get(), &cell->content()) : type->create_and_fill(attrs.get());
      IW_CHECK(made);
      out->cells.push(move(made));
    }
  }
  return true;
}

// Splits every merged cell that overlaps rect, so each slot of the rectangle has its own cell.
static void split_cells_in(Transaction& tr, i32 table_start, const TableRect& rect) {
  for (i32 guard = 0; guard < 1000; guard++) {
    const Node* table = tr.doc->node_at(table_start - 1);
    TableMapRef map = table_map(table);
    i32 target = -1;
    for (i32 row = rect.top; row < rect.bottom && target < 0; row++) {
      for (i32 col = rect.left; col < rect.right; col++) {
        i32 pos = map->map[(u32)(row * map->width + col)];
        if (pos < 0) continue;
        const Node* cell = table->node_at(pos);
        if (cell_span(cell, "colspan") > 1 || cell_span(cell, "rowspan") > 1) {
          target = pos;
          break;
        }
      }
    }
    if (target < 0) return;
    split_merged_cell(tr, table_start, target);
  }
}

void insert_cells(Transaction& tr, i32 table_start, i32 top, i32 left, const CellGrid& grid) {
  for (;;) {
    TableMapRef map = table_map(tr.doc->node_at(table_start - 1));
    if (map->width >= left + grid.width) break;
    add_column(tr, table_start, map->width);
  }
  for (;;) {
    TableMapRef map = table_map(tr.doc->node_at(table_start - 1));
    if (map->height >= top + grid.height) break;
    add_row(tr, table_start, map->height);
  }
  TableRect rect{left, top, left + grid.width, top + grid.height};
  split_cells_in(tr, table_start, rect);
  const Node* table = tr.doc->node_at(table_start - 1);
  TableMapRef map = table_map(table);
  // Every slot of the rectangle now has its own cell, so row by row the cells come in document
  // order and each one has only moved by the size change of the cells filled before it.
  i32 size0 = tr.doc->content_size();
  for (i32 row = 0; row < grid.height; row++) {
    for (i32 col = 0; col < grid.width; col++) {
      i32 pos = map->map[(u32)((top + row) * map->width + left + col)];
      const Node* cell = table->node_at(pos);
      i32 shift = tr.doc->content_size() - size0;
      i32 from = table_start + pos + 1 + shift, to = table_start + pos + cell->node_size() - 1 + shift;
      tr.replace_with(from, to, grid.at(row, col)->content());
    }
  }
  TableMapRef done = table_map(tr.doc->node_at(table_start - 1));
  i32 anchor = table_start + done->map[(u32)(top * done->width + left)];
  i32 head = table_start + done->map[(u32)((rect.bottom - 1) * done->width + rect.right - 1)];
  tr.set_selection(cell_selection(tr.doc.get(), anchor, head));
}

// The grid repeated to cover at least width x height cells.
static void tile_cell_grid(const CellGrid& grid, i32 width, i32 height, CellGrid* out) {
  out->width = max(width, grid.width);
  out->height = max(height, grid.height);
  out->cells.clear();
  for (i32 row = 0; row < out->height; row++)
    for (i32 col = 0; col < out->width; col++) out->cells.push(NodeRef(grid.at(row % grid.height, col % grid.width)));
}

bool table_paste(const EditorState& state, const DocSlice& slice, Transaction* out) {
  const Selection& sel = state.selection;
  bool cells_selected = is_cell_selection(sel);
  ResolvedPos cell;
  if (cells_selected) cell = sel.anchor_pos();
  else if (!cell_around(sel.from_pos(), &cell)) return false;
  CellGrid grid;
  if (!pasted_cells(slice, &grid)) {
    if (!cells_selected) return false;
    // Other content over selected cells: clear them and put it into the first one.
    *out = state.tr();
    out->replace_selection(slice);
    out->scroll_into_view();
    out->set_meta_ptr(&kMetaUiEvent, "paste");
    return true;
  }
  *out = state.tr();
  if (grid.width == 1 && grid.height == 1 && !cells_selected) {
    // One cell into a cell: its content.
    out->replace_selection(DocSlice{grid.at(0, 0)->content(), 1, 1});
    out->scroll_into_view();
    out->set_meta_ptr(&kMetaUiEvent, "paste");
    return true;
  }
  i32 table_start = cell.start(-1);
  TableMapRef map = table_map(cell.node(-1));
  i32 top, left;
  const CellGrid* fill = &grid;
  CellGrid tiled;
  if (cells_selected) {
    TableRect rect = cell_selection_rect(sel);
    top = rect.top;
    left = rect.left;
    i32 width = rect.right - rect.left, height = rect.bottom - rect.top;
    // Like spreadsheets: a selection that is a multiple of the copied block is filled by repeating it.
    if (width % grid.width == 0 && height % grid.height == 0 && (width > grid.width || height > grid.height)) {
      tile_cell_grid(grid, width, height, &tiled);
      fill = &tiled;
    }
  } else {
    TableRect rect;
    if (!map->find_cell(cell.pos - table_start, &rect)) return false;
    top = rect.top;
    left = rect.left;
  }
  insert_cells(*out, table_start, top, left, *fill);
  out->scroll_into_view();
  out->set_meta_ptr(&kMetaUiEvent, "paste");
  return true;
}

String table_text(const DocSlice& slice) {
  String out;
  TableTypes types;
  if (!slice.content.child_count() || !table_types(slice.content.first_child()->type->schema, &types)) return out;
  Array<Fragment> rows;
  if (!table_rows_in_slice(slice, types, rows)) return out;
  for (u32 r = 0; r < rows.len; r++) {
    if (r) out.append('\n');
    bool first = true;
    rows[r].for_each([&](const Node* cell, i32, i32) {
      if (!first) out.append('\t');
      first = false;
      String text = cell->text_between(0, cell->content_size(), " ");
      bool in_run = false;
      for (char c : text.str()) {
        if (c == '\t' || c == '\n') {
          if (!in_run) out.append(' ');
          in_run = true;
        } else {
          out.append(c);
          in_run = false;
        }
      }
    });
  }
  return out;
}

bool table_from_text(Str text, const ResolvedPos& context, DocSlice* out) {
  ResolvedPos cell;
  if (find(text, '\t') < 0 || !cell_around(context, &cell)) return false;
  const Schema* schema = context.doc()->type->schema;
  TableTypes types;
  if (!table_types(schema, &types)) return false;
  // Lines (\r\n and \r are newlines; trailing newlines dropped), split at tabs.
  String normalized;
  for (usize i = 0; i < text.len(); i++) {
    if (text[i] == '\r') {
      normalized.append('\n');
      if (i + 1 < text.len() && text[i + 1] == '\n') i++;
    } else {
      normalized.append(text[i]);
    }
  }
  Str all = normalized.str();
  while (all.len() && all[all.len() - 1] == '\n') all = sub(all, 0, all.len() - 1);
  Array<Str> lines;
  for (;;) {
    isize nl = find(all, '\n');
    lines.push(nl < 0 ? all : sub(all, 0, (usize)nl));
    if (nl < 0) break;
    all = sub(all, (usize)nl + 1);
  }
  Array<Array<Str>> values;
  i32 width = 0;
  for (Str line : lines) {
    Array<Str>& row = values.emplace();
    for (;;) {
      isize tab = find(line, '\t');
      row.push(tab < 0 ? line : sub(line, 0, (usize)tab));
      if (tab < 0) break;
      line = sub(line, (usize)tab + 1);
    }
    width = max(width, (i32)row.len);
  }
  NodeRef empty = types.cell->create_and_fill();
  const Node* block = empty ? empty->first_child() : nullptr;
  Array<NodeRef> rows;
  for (const Array<Str>& line : values) {
    Array<NodeRef> cells;
    for (i32 i = 0; i < width; i++) {
      Str value = i < (i32)line.len ? line[(u32)i] : Str();
      if (value.len() && block && block->is_textblock()) {
        NodeRef t = text_node(schema, value);
        NodeRef para = block->type->create_with(nullptr, t.get());
        cells.push(types.cell->create_with(nullptr, para.get()));
      } else {
        cells.push(types.cell->create_and_fill());
      }
    }
    Array<const Node*> raw;
    for (const NodeRef& c : cells) raw.push(c.get());
    Fragment content = Fragment::from_array(raw.slice());
    rows.push(types.row->create(nullptr, &content));
  }
  Array<const Node*> raw;
  for (const NodeRef& r : rows) raw.push(r.get());
  Fragment content = Fragment::from_array(raw.slice());
  NodeRef table = types.table->create(nullptr, &content);
  *out = DocSlice{Fragment::from_node(table.get()), 0, 0};
  return true;
}

}  // namespace iw::model
