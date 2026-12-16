#pragma once
// Tables, state-level parts (port of inkwell-ts plugins/tables): table nodes found by role
// (NodeSpec::role "table", "row", "cell", "header_cell"), the TableMap grid, CellSelection (a
// custom selection type: a rectangle of cells), row and column commands, merging and splitting
// cells, header toggling, cell attributes and column widths, Tab navigation, arrow keys at cell
// edges, clearing selected cells, the fixTables normalization, cell paste and clipboard text, and
// the "|||" shortcut.
//
// Cells isolate their content: editing commands never cross a cell boundary (NodeSpec::isolating).
// View code: dragging column borders (it commits through set_column_widths), the table menu, the
// add buttons, painting selected cells (a CellSelection is not drawn as a text selection; the view
// paints the cells selected_cells lists), Shift-clicks into other cells (a drag across cells makes
// a text selection that the plugin turns into a cell selection), keeping the caret's x position
// when moving between cells, and entering a table from above or below at it.
#include "model/inputrules.h"

namespace iw::model {

struct TablesOptions {
  Str cell_content = "block+";  // content expression of cells (a static string)
  Str table_group = "block";    // group of the table node (a static string)
  bool input_rule = true;       // "|||"
};
// Keys (priority 110): Tab and Shift-Tab move between cells (Tab in the last cell adds a row),
// ArrowUp/ArrowDown move between cells at cell edges and leave the table at its top and bottom,
// Shift-Arrows grow a CellSelection, Backspace/Delete clear selected cells, Mod-Enter leaves the
// table. The caret_move hook grows cell selections horizontally.
PluginRef tables_plugin(const TablesOptions& options = {});
extern const PluginKey kTablesKey;

// ---------------------------------------------------------------------------------------------
// Schema roles

enum class TableRole : u8 { None, Table, Row, Cell, HeaderCell };
TableRole table_role(const Node* node);
inline bool is_cell_node(const Node* node) {
  TableRole r = node ? table_role(node) : TableRole::None;
  return r == TableRole::Cell || r == TableRole::HeaderCell;
}
struct TableTypes {
  const NodeType* table = nullptr;
  const NodeType* row = nullptr;
  const NodeType* cell = nullptr;
  const NodeType* header_cell = nullptr;
};
// The table node types of a schema by role (cached); false when it has none.
bool table_types(const Schema* schema, TableTypes* out);

// ---------------------------------------------------------------------------------------------
// TableMap: the grid of a table. map[row * width + col] is the offset of the cell covering that
// slot, relative to the start of the table's content; merged cells appear in every slot they
// cover. Computed once per table node (O(cells)) and cached per schema; cell lookups by offset are
// binary searches.

struct TableRect {
  i32 left = 0, top = 0, right = 0, bottom = 0;
};

enum class TableProblemKind : u8 { Collision, Missing, OverlongRowspan, ColwidthMismatch };
struct TableProblem {
  TableProblemKind kind;
  i32 row = 0;
  i32 pos = 0;
  i32 n = 0;
  Value colwidth;  // ColwidthMismatch: the widths fitted to the colspan
};

// A cell that covers slots of the grid.
struct TableCell {
  i32 pos;   // offset in the table's content
  i32 slot;  // its top-left slot (row * width + col)
  i32 size;  // node size
};

struct TableMap {
  mutable u32 rc = 1;
  i32 width = 0;
  i32 height = 0;
  Array<i32> map;         // width * height, -1 for slots no cell covers (a malformed table)
  Array<i32> row_starts;  // offset of each row (before its opening token)
  // The cells that cover slots, in document order (their top-left slots increase too). Cells of a
  // malformed table that found no room are left out.
  Array<TableCell> cells;
  Array<TableProblem> problems;
  bool oversized = false;  // too many slots to map (untrusted spans): no grid, left alone

  // The cell at offset pos, or null.
  const TableCell* cell_at(i32 pos) const;
  // The rectangle of the cell at offset pos; false when no cell starts there.
  bool find_cell(i32 pos, TableRect* out) const;
  TableRect find_cell(i32 pos) const;  // pos must be a cell offset
  // The left column of the cell at pos.
  i32 col_count(i32 pos) const;
  // The cell next to the one at pos along an axis (horizontal or vertical), or -1 at the edge.
  i32 next_cell(i32 pos, bool vertical, i32 dir) const;
  // The smallest rectangle covering both cells.
  TableRect rect_between(i32 a, i32 b) const;
  // Offsets of the cells whose top-left corner lies in rect, in document order.
  void cells_in_rect(const TableRect& rect, Array<i32>& out) const;
  // Calls f(const TableCell&) for every cell whose top-left corner lies in rect, in document order.
  template<typename F> void each_cell_in_rect(const TableRect& rect, F&& f) const;
  // The offset at which a cell starting at (row, col) would be inserted.
  i32 position_at(i32 row, i32 col, const Node* table) const;
  // Whether a cell crosses the rectangle's border.
  bool crosses_rect(const TableRect& rect) const;
  // Index in cells of the first cell whose top-left slot is at or after slot.
  u32 first_cell_from(i32 slot) const;
};

template<typename F> void TableMap::each_cell_in_rect(const TableRect& rect, F&& f) const {
  if (rect.left >= rect.right || rect.top >= rect.bottom) return;
  // Top-left slots in row-major order are in document order, so one forward pass over cells
  // finds them all.
  u32 ci = first_cell_from(rect.top * width + rect.left);
  for (i32 row = rect.top; row < rect.bottom; row++) {
    for (i32 col = rect.left; col < rect.right; col++) {
      i32 index = row * width + col;
      i32 pos = map[(u32)index];
      if (pos < 0 || (col > 0 && map[(u32)(index - 1)] == pos) || (row > 0 && map[(u32)(index - width)] == pos)) continue;
      while (ci < cells.len && cells[ci].slot < index) ci++;
      IW_ASSERT(ci < cells.len && cells[ci].slot == index);
      f(cells[ci]);
    }
  }
}

void retain(const TableMap* m);
void release(const TableMap* m);
using TableMapRef = Ref<const TableMap>;
TableMapRef table_map(const Node* table);

// ---------------------------------------------------------------------------------------------
// Positions

// The position before the innermost cell around pos, or false outside tables.
bool cell_around(const ResolvedPos& pos, ResolvedPos* out);
// Whether pos points directly at a cell (its parent is a row).
bool points_at_cell(const ResolvedPos& pos);
// Whether two cell positions are in the same table.
bool in_same_table(const ResolvedPos& a, const ResolvedPos& b);
bool is_in_table(const EditorState& state);
// The cell the selection is in (the head cell of a cell selection).
bool selection_cell(const EditorState& state, ResolvedPos* out);
// The cell next to the cell at cell along an axis (vertical or horizontal, dir -1 or 1); false at
// the table's edge.
bool next_cell(const ResolvedPos& cell, bool vertical, i32 dir, ResolvedPos* out);

// The selected rectangle (the selection's cell for other selections) and its table.
struct SelectedRect : TableRect {
  TableMapRef map;
  const Node* table = nullptr;
  i32 table_start = 0;  // position of the table's content
};
bool selected_rect(const EditorState& state, SelectedRect* out);

// ---------------------------------------------------------------------------------------------
// CellSelection: a rectangle of cells. Its anchor and head are the positions before the anchor
// and head cells; its ranges cover the content of every selected cell, in document order.
// Replacing it clears every cell and puts the new content into the first one. JSON:
// {"type":"cell","anchor":...,"head":...}.

extern const SelectionType kCellSelectionType;
// Both positions must point at cells of the same table (points_at_cell, in_same_table).
Selection cell_selection(const ResolvedPos& anchor_cell, const ResolvedPos& head_cell);
inline Selection cell_selection(const ResolvedPos& cell) { return cell_selection(cell, cell); }
Selection cell_selection(const Node* doc, i32 anchor_cell, i32 head_cell = -1);
// Whole columns (rows) from the column (row) of the anchor cell to that of the head cell.
Selection col_selection(const ResolvedPos& anchor_cell, const ResolvedPos& head_cell);
Selection row_selection(const ResolvedPos& anchor_cell, const ResolvedPos& head_cell);
inline bool is_cell_selection(const Selection& sel) { return sel.custom_type() == &kCellSelectionType; }
// The selected rectangle in table coordinates.
TableRect cell_selection_rect(const Selection& sel);
bool is_col_selection(const Selection& sel);
bool is_row_selection(const Selection& sel);
// Every selected cell with its document position.
struct SelectedCell {
  const Node* cell;
  i32 pos;
};
void selected_cells(const Selection& sel, Array<SelectedCell>& out);

// ---------------------------------------------------------------------------------------------
// Commands and transforms

// A table of empty cells (the first row header cells with header).
NodeRef create_table(const Schema* schema, i32 rows = 3, i32 cols = 3, bool header = true);
// Adds a column at index col (a row at index row) of the table at table_start in tr's document.
void add_column(Transaction& tr, i32 table_start, i32 col);
void add_row(Transaction& tr, i32 table_start, i32 row);
// Removes column col (row row); cells spanning across are shrunk, cells spanning into other rows kept.
void remove_column(Transaction& tr, i32 table_start, i32 col);
void remove_row(Transaction& tr, i32 table_start, i32 row);
// The cell after (dir 1) or before (dir -1) the cell at cell in document order, or -1.
i32 find_next_cell(const ResolvedPos& cell, i32 dir);
// A text selection over the whole content of the cell at cell_pos.
Selection cell_content_selection(const Node* doc, i32 cell_pos);
// Sets an attribute (background, or any cell attribute) on the selected cells.
bool set_cell_attr(const EditorState& state, const DispatchFn* dispatch, Str name, const Value& value);
// Sets colwidth on every cell of the table at table_start so that column i gets widths[i] px (0:
// no width). Column resizing in the view commits through it.
void set_column_widths(Transaction& tr, i32 table_start, Slice<const i32> widths);
// A transaction repairing the tables that changed since old_state (every table without it):
// missing cells, overlapping spans, rowspans past the end, colwidth arrays of the wrong length.
bool fix_tables(const EditorState& state, const EditorState* old_state, Transaction* out);

namespace cmd {
bool insert_table(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool delete_table(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool table_row_col(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool merge_cells(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool split_cell(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool toggle_header(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool go_to_next_cell(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool delete_cell_selection(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool exit_table(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool select_table(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool table_tab(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool table_vertical_arrow(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
}  // namespace cmd

// Inserts a table: an empty textblock is replaced by it, else it goes after the textblock around
// the cursor. The cursor moves into the first cell.
constexpr Command insert_table(i32 rows = 3, i32 cols = 3, bool header = true) {
  return Command{.run = cmd::insert_table, .a = rows, .b = cols, .c = header};
}
constexpr Command delete_table() { return Command{.run = cmd::delete_table}; }
enum class TableOp : u8 { AddColumnBefore, AddColumnAfter, AddRowBefore, AddRowAfter, DeleteColumn, DeleteRow };
constexpr Command add_column_before() { return Command{.run = cmd::table_row_col, .a = (i32)TableOp::AddColumnBefore}; }
constexpr Command add_column_after() { return Command{.run = cmd::table_row_col, .a = (i32)TableOp::AddColumnAfter}; }
constexpr Command add_row_before() { return Command{.run = cmd::table_row_col, .a = (i32)TableOp::AddRowBefore}; }
constexpr Command add_row_after() { return Command{.run = cmd::table_row_col, .a = (i32)TableOp::AddRowAfter}; }
// Deletes the selected columns (rows); fails when that would remove every one.
constexpr Command delete_column() { return Command{.run = cmd::table_row_col, .a = (i32)TableOp::DeleteColumn}; }
constexpr Command delete_row() { return Command{.run = cmd::table_row_col, .a = (i32)TableOp::DeleteRow}; }
// Merges the selected cells into one (their content concatenated).
constexpr Command merge_cells() { return Command{.run = cmd::merge_cells}; }
// Splits a merged cell back into single cells (the new ones empty).
constexpr Command split_cell() { return Command{.run = cmd::split_cell}; }
enum class HeaderKind : u8 { Row, Column, Cell };
// Toggles header cells: the first row, the first column (the corner stays a header while the
// other one is on), or the selected cells.
constexpr Command toggle_header(HeaderKind kind) { return Command{.run = cmd::toggle_header, .a = (i32)kind}; }
constexpr Command toggle_header_row() { return toggle_header(HeaderKind::Row); }
constexpr Command toggle_header_column() { return toggle_header(HeaderKind::Column); }
constexpr Command toggle_header_cell() { return toggle_header(HeaderKind::Cell); }
// Moves to the next (dir 1) or previous cell and selects its content; Tab in the last cell adds a row.
constexpr Command go_to_next_cell(i32 dir) { return Command{.run = cmd::go_to_next_cell, .a = dir}; }
// Resets the content of every selected cell, keeping the cell selection.
constexpr Command delete_cell_selection() { return Command{.run = cmd::delete_cell_selection}; }
// Leaves the table: a new paragraph after it gets the cursor.
constexpr Command exit_table() { return Command{.run = cmd::exit_table}; }
// Selects the whole table as a cell selection.
constexpr Command select_table() { return Command{.run = cmd::select_table}; }
// The keymap's Tab (dir 1) and Shift-Tab: cell navigation (not inside a list in a cell; the key is
// kept inside tables even at the first cell).
constexpr Command table_tab(i32 dir) { return Command{.run = cmd::table_tab, .a = dir}; }
// The keymap's ArrowUp (dir -1) and ArrowDown, extend with Shift.
constexpr Command table_vertical_arrow(i32 dir, bool extend) { return Command{.run = cmd::table_vertical_arrow, .a = dir, .b = extend}; }

// ---------------------------------------------------------------------------------------------
// Paste and clipboard text

// Pasted cells as a grid of 1x1 cells, row by row.
struct CellGrid {
  i32 width = 0, height = 0;
  Array<NodeRef> cells;  // height * width
  const Node* at(i32 row, i32 col) const { return cells[(u32)(row * width + col)].get(); }
};
// The cells of a slice holding a table, rows or cells; false for other content.
bool pasted_cells(const DocSlice& slice, CellGrid* out);
// Pastes a grid into the table at table_start with its top-left at (top, left), growing the table
// to fit; the pasted region ends up selected.
void insert_cells(Transaction& tr, i32 table_start, i32 top, i32 left, const CellGrid& grid);
// The view's paste handler for tables: cells pasted into a table go into the cells (a single cell's
// content is pasted inline; a cell selection that is a multiple of the copied block is filled by
// repeating it); other content over selected cells replaces them. False when it does not apply.
bool table_paste(const EditorState& state, const DocSlice& slice, Transaction* out);
// text/plain of copied cells: tab separated values, one line per row (empty for other slices).
String table_text(const DocSlice& slice);
// Tab separated text pasted inside a table becomes cells; false elsewhere or without tabs.
bool table_from_text(Str text, const ResolvedPos& context, DocSlice* out);

// ---------------------------------------------------------------------------------------------
// Internals shared by the tables sources (tablemap.cpp, tables.cpp, tables_paste.cpp)

namespace tables_detail {
// A colspan or rowspan value as the grid uses it: at least 1 and bounded.
i32 table_span(const Value& v);
inline i32 cell_span(const Node* cell, Str name) { return table_span(cell->attr(name)); }
// A table map that is not cached (tables that only exist for a moment, like pasted ones).
TableMapRef table_map_uncached(const Node* table);
// Tables known to be well formed (fix_tables skips changed tables with the shape of a good one).
bool table_known_good(const Node* table);
void table_mark_good(const Node* table);
// An empty cell of type (attrs null: the defaults).
NodeRef empty_cell(const NodeType* type, const Attrs* attrs = nullptr);
// Cell attributes for a single (1x1) cell: no spans and no widths.
AttrsRef single_cell_attrs(const Node* cell);
// Splits the merged cell at offset pos of the table at table_start back into 1x1 cells (the new
// ones empty, each keeping its column's width). Returns the position of the last cell added, or -1.
i32 split_merged_cell(Transaction& tr, i32 table_start, i32 pos);
}  // namespace tables_detail

}  // namespace iw::model
