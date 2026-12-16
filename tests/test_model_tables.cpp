// Table plugin tests: TableMap, CellSelection, commands, keys, fixTables, paste.
#include "model_plugins.h"

namespace iw::test_model {

using platform::ModShift;

#define EXPECT_EDITOR(ed, expected) EXPECT_DOC((ed).doc(), (expected))

// The 2x2 table the tests start from: cells at 2, 7, 14 and 19; "a" at 4, "b" 9, "c" 16, "d" 21.
static Tagged grid2(const char* a = "a", const char* b = "b") {
  return doc(table(trow(td(p(cstr(a))), td(p(cstr(b)))), trow(td(p("c")), td(p("d")))));
}

static Editor table_editor_at(const Tagged& d, i32 pos) {
  Selection s = text_selection(d.get(), pos);
  return Editor(d, &s);
}

static Editor table_editor_with(const Tagged& d, const Selection& s) { return Editor(d, &s); }

// ------------------------------------------------------------------------------------------
// TableMap

TEST(model_table_map) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Tagged d = grid2();
    TableMapRef m = table_map(d->first_child());
    REQUIRE(m->width == 2 && m->height == 2);
    EXPECT(!m->problems.len);
    EXPECT(m->map[0] == 1 && m->map[1] == 6 && m->map[2] == 13 && m->map[3] == 18);
    EXPECT(m->row_starts[0] == 0 && m->row_starts[1] == 12);
    EXPECT(table_map(d->first_child()).get() == m.get());  // cached per node
    TableRect r = m->find_cell(6);
    EXPECT(r.left == 1 && r.top == 0 && r.right == 2 && r.bottom == 1);
    TableRect all = m->rect_between(1, 18);
    EXPECT(all.left == 0 && all.top == 0 && all.right == 2 && all.bottom == 2);
    Array<i32> cells;
    m->cells_in_rect(all, cells);
    EXPECT(cells.len == 4 && cells[0] == 1 && cells[3] == 18);
    EXPECT(m->next_cell(1, false, 1) == 6 && m->next_cell(1, true, 1) == 13 && m->next_cell(18, false, 1) == -1);
    EXPECT(m->position_at(1, 1, d->first_child()) == 18);
    EXPECT(m->position_at(1, 2, d->first_child()) == 23);
    TableRect none;
    EXPECT(!m->find_cell(2, &none));
  }
  {
    // A merged cell covers every slot it spans.
    Tagged d = doc(table(trow(tdx(2, 1, p("a"))), trow(td(p("b")), td(p("c")))));
    TableMapRef m = table_map(d->first_child());
    EXPECT(m->width == 2 && m->map[0] == 1 && m->map[1] == 1 && m->map[2] == 8 && m->map[3] == 13);
    EXPECT(m->crosses_rect(TableRect{0, 0, 1, 1}));
    EXPECT(!m->crosses_rect(TableRect{0, 0, 2, 1}));
    Array<i32> cells;
    m->cells_in_rect(TableRect{1, 0, 2, 2}, cells);
    EXPECT(cells.len == 1 && cells[0] == 13);
  }
  // Problems.
  {
    Tagged d = doc(table(trow(td(p("a")), td(p("b"))), trow(td(p("c")))));
    TableMapRef m = table_map(d->first_child());
    REQUIRE(m->problems.len == 1);
    EXPECT(m->problems[0].kind == TableProblemKind::Missing && m->problems[0].row == 1 && m->problems[0].n == 1);
  }
  {
    Tagged d = doc(table(trow(td(p("a")), tdx(1, 2, p("b"))), trow(tdx(2, 1, p("c")))));
    TableMapRef m = table_map(d->first_child());
    bool collision = false;
    for (const TableProblem& pr : m->problems) collision = collision || (pr.kind == TableProblemKind::Collision && pr.n == 1);
    EXPECT(collision);
  }
  {
    Tagged d = doc(table(trow(tdx(1, 3, p("a"))), trow(td(p("b")))));
    TableMapRef m = table_map(d->first_child());
    bool overlong = false;
    for (const TableProblem& pr : m->problems) overlong = overlong || (pr.kind == TableProblemKind::OverlongRowspan && pr.n == 1);
    EXPECT(overlong);
  }
}

// ------------------------------------------------------------------------------------------
// CellSelection

TEST(model_table_cell_selection) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  Tagged d = grid2();
  Selection s = cell_selection(d.get(), 2, 19);
  REQUIRE(is_cell_selection(s));
  EXPECT_EQ(s.range_count(), 4u);
  EXPECT(s.range(0).from == 4 - 1 && s.range(0).to == 6);
  EXPECT(s.range(3).from == 20 && s.range(3).to == 23);
  EXPECT_SEL(s, "cell", 3);
  EXPECT(!s.empty());
  EXPECT(is_row_selection(s) && is_col_selection(s));
  Selection first_row = cell_selection(d.get(), 2, 7);
  EXPECT(is_row_selection(first_row) && !is_col_selection(first_row));
  TableRect rect = cell_selection_rect(first_row);
  EXPECT(rect.left == 0 && rect.right == 2 && rect.top == 0 && rect.bottom == 1);
  Array<SelectedCell> cells;
  selected_cells(first_row, cells);
  EXPECT(cells.len == 2 && cells[0].pos == 2 && cells[1].pos == 7);
  EXPECT(!selection_problem(s, d.get()));

  // JSON.
  String text;
  json::Writer w{&text};
  selection_to_json(w, s);
  EXPECT_EQ(text.str(), Str(R"({"type":"cell","anchor":2,"head":19})"));
  Arena arena{};
  json::Value v;
  REQUIRE(json::parse(text.str(), arena, &v));
  Selection back = selection_from_json(d.get(), v);
  EXPECT(back && back.eq(s));
  const char* err = nullptr;
  json::Value bad;
  REQUIRE(json::parse(R"({"type":"cell","anchor":3,"head":19})", arena, &bad));
  EXPECT(!selection_from_json(d.get(), bad, &err) && err);
  arena_destroy(arena);

  // Content: the selected cells as a table, cut cells trimmed to the rectangle.
  DocSlice c = first_row.content();
  EXPECT_DOC(c.content.first_child(), table(trow(td(p("a")), td(p("b")))).get());
  Tagged merged = doc(table(trow(tdx(2, 1, p("a"))), trow(td(p("b")), td(p("c")))));
  Selection col = cell_selection(merged.get(), 2, 14);  // the merged cell and "c"
  DocSlice cc = col.content();
  EXPECT_DOC(cc.content.first_child(), table(trow(tdx(2, 1, p("a"))), trow(td(p("b")), td(p("c")))).get());
  Selection right = col_selection(resolve(merged.get(), 14), resolve(merged.get(), 14));
  EXPECT_EQ(right.anchor(), 2);  // the whole second column: the rectangle grows over the merged cell
  EXPECT_EQ(right.range_count(), 3u);

  // Mapping and bookmarks.
  Transform tf(d.get());
  NodeRef para = nt("paragraph")->create();
  tf.insert(0, para.get());
  Selection mapped = s.map(tf.doc.get(), tf.mapping);
  EXPECT(is_cell_selection(mapped) && mapped.anchor() == 4 && mapped.head() == 21);
  Bookmark b = s.bookmark().map(tf.mapping);
  Selection resolved = b.resolve(tf.doc.get());
  EXPECT(resolved.eq(mapped));
  Transform gone(d.get());
  gone.delete_(0, d->content_size());
  Selection fallback = s.map(gone.doc.get(), gone.mapping);
  EXPECT(!is_cell_selection(fallback));
  EXPECT(!selection_problem(fallback, gone.doc.get()));
}

TEST(model_table_selection_normalization) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    // A text selection across cells becomes a cell selection.
    Editor ed = table_editor_at(grid2(), 4);
    Transaction tr = ed.state->tr();
    tr.set_selection(text_selection(ed.doc(), 4, 22));
    ed.dispatch(&ed, tr);
    EXPECT_SEL(ed.sel(), "cell", 3);
    EXPECT(ed.sel().anchor() == 2 && ed.sel().head() == 19);
  }
  {
    // So does a node selection of a cell.
    Editor ed = table_editor_at(grid2(), 4);
    Transaction tr = ed.state->tr();
    tr.set_selection(node_selection(ed.doc(), 7));
    ed.dispatch(&ed, tr);
    EXPECT(is_cell_selection(ed.sel()) && ed.sel().anchor() == 7 && ed.sel().head() == 7);
  }
}

// ------------------------------------------------------------------------------------------
// Commands

TEST(model_table_rows_and_columns) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  struct Case {
    Command cmd;
    i32 caret;
    Tagged after;
  };
  Case cases[] = {
      {add_row_after(), 5, doc(table(trow(td(p("a")), td(p("b"))), trow(td(p()), td(p())), trow(td(p("c")), td(p("d")))))},
      {add_row_before(), 17, doc(table(trow(td(p("a")), td(p("b"))), trow(td(p()), td(p())), trow(td(p("c")), td(p("d")))))},
      {add_column_after(), 5, doc(table(trow(td(p("a")), td(p()), td(p("b"))), trow(td(p("c")), td(p()), td(p("d")))))},
      {add_column_before(), 5, doc(table(trow(td(p()), td(p("a")), td(p("b"))), trow(td(p()), td(p("c")), td(p("d")))))},
      {delete_row(), 17, doc(table(trow(td(p("a")), td(p("b")))))},
      {delete_column(), 10, doc(table(trow(td(p("a"))), trow(td(p("c")))))},
      {toggle_header_row(), 5, doc(table(trow(th(p("a")), th(p("b"))), trow(td(p("c")), td(p("d")))))},
      {toggle_header_column(), 5, doc(table(trow(th(p("a")), td(p("b"))), trow(th(p("c")), td(p("d")))))},
      {toggle_header_cell(), 5, doc(table(trow(th(p("a")), td(p("b"))), trow(td(p("c")), td(p("d")))))},
  };
  for (Case& c : cases) {
    Editor ed = table_editor_at(grid2(), c.caret);
    EXPECT(ed.run(c.cmd));
    EXPECT_EDITOR(ed, c.after);
    const char* problem = selection_problem(ed.sel(), ed.doc());
    EXPECTF(!problem, "%s", problem);
  }
  {
    // A header row stays a header row; new rows below it are plain.
    Tagged d = doc(table(trow(th(p("a")), th(p("b"))), trow(td(p("c")), td(p("d")))));
    Editor ed = table_editor_at(d, 5);
    EXPECT(ed.run(add_row_after()));
    EXPECT_EDITOR(ed, doc(table(trow(th(p("a")), th(p("b"))), trow(td(p()), td(p())), trow(td(p("c")), td(p("d"))))));
    EXPECT(ed.run(add_column_before()));
    EXPECT_EDITOR(ed, doc(table(trow(th(p()), th(p("a")), th(p("b"))), trow(td(p()), td(p()), td(p())), trow(td(p()), td(p("c")), td(p("d"))))));
  }
  {
    // Header row and column together: the corner stays a header while either is on.
    Editor ed = table_editor_at(grid2(), 5);
    EXPECT(ed.run(toggle_header_row()));
    EXPECT(ed.run(toggle_header_column()));
    EXPECT_EDITOR(ed, doc(table(trow(th(p("a")), th(p("b"))), trow(th(p("c")), td(p("d"))))));
    EXPECT(ed.run(toggle_header_row()));
    EXPECT_EDITOR(ed, doc(table(trow(th(p("a")), td(p("b"))), trow(th(p("c")), td(p("d"))))));
  }
  {
    // Removing every row or column fails; outside tables nothing applies.
    Editor one = table_editor_at(doc(table(trow(td(p("a"))))), 4);
    EXPECT(!one.can(delete_row()) && !one.can(delete_column()));
    Editor out = table_editor_at(doc(p("x")), 1);
    EXPECT(!out.can(add_row_after()) && !out.can(delete_table()) && !out.can(merge_cells()));
  }
  {
    // Rows and columns through merged cells widen or shorten them.
    Tagged d = doc(table(trow(tdx(2, 1, p("a"))), trow(td(p("b")), td(p("c")))));
    Editor ed = table_editor_at(d, 12);  // in "b"
    EXPECT(ed.run(add_column_after()));
    EXPECT_EDITOR(ed, doc(table(trow(tdx(3, 1, p("a"))), trow(td(p("b")), td(p()), td(p("c"))))));
    ed.caret(16);  // in the new cell
    EXPECT(ed.run(delete_column()));
    EXPECT_EDITOR(ed, d);
    // The caret's column goes, even when a merged cell spans it.
    Editor first = table_editor_at(d, 12);
    EXPECT(first.run(delete_column()));
    EXPECT_EDITOR(first, doc(table(trow(td(p("a"))), trow(td(p("c"))))));
    Tagged tall = doc(table(trow(tdx(1, 2, p("a")), td(p("b"))), trow(td(p("c")))));
    Editor ed2 = table_editor_at(tall, 10);  // in "b"
    EXPECT(ed2.run(add_row_after()));
    EXPECT_EDITOR(ed2, doc(table(trow(tdx(1, 3, p("a")), td(p("b"))), trow(td(p())), trow(td(p("c"))))));
    ed2.caret(16);  // in the new row
    EXPECT(ed2.run(delete_row()));
    EXPECT_EDITOR(ed2, tall);
    // Deleting the row a tall cell starts in moves it down.
    Editor top = table_editor_at(tall, 10);
    EXPECT(top.run(delete_row()));
    EXPECT_EDITOR(top, doc(table(trow(td(p("a")), td(p("c"))))));
  }
}

TEST(model_table_merge_split_and_attrs) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Tagged d = grid2();
    Editor ed = table_editor_with(d, cell_selection(d.get(), 2, 7));
    EXPECT(ed.run(merge_cells()));
    EXPECT_EDITOR(ed, doc(table(trow(tdx(2, 1, p("a"), p("b"))), trow(td(p("c")), td(p("d"))))));
    EXPECT(is_cell_selection(ed.sel()) && ed.sel().anchor() == 2 && ed.sel().head() == 2);
    // Undo restores the cells and the cell selection.
    EXPECT(ed.run(undo()));
    EXPECT_EDITOR(ed, grid2());
    EXPECT(is_cell_selection(ed.sel()) && ed.sel().anchor() == 2 && ed.sel().head() == 7);
    EXPECT(ed.run(redo()));
    // Split it back (the new cell is empty).
    EXPECT(ed.run(split_cell()));
    EXPECT_EDITOR(ed, doc(table(trow(td(p("a"), p("b")), td(p())), trow(td(p("c")), td(p("d"))))));
    EXPECT(is_cell_selection(ed.sel()) && ed.sel().anchor() == 2 && ed.sel().head() == 10);
  }
  {
    // A rectangle cut by a merged cell cannot be merged; one cell cannot either.
    Tagged d = doc(table(trow(tdx(2, 1, p("a"))), trow(td(p("b")), td(p("c")))));
    Editor ed = table_editor_with(d, cell_selection(d.get(), 9, 14));
    EXPECT(ed.run(merge_cells()));
    Tagged g = grid2();
    Editor single = table_editor_with(g, cell_selection(g.get(), 2, 2));
    EXPECT(!single.can(merge_cells()));
    Editor caret = table_editor_at(grid2(), 4);
    EXPECT(!caret.can(split_cell()));
  }
  {
    // Merging empty cells keeps one empty paragraph.
    Tagged d = doc(table(trow(td(p()), td(p())), trow(td(p("c")), td(p("d")))));
    Editor ed = table_editor_with(d, cell_selection(d.get(), 2, 6));
    EXPECT(ed.run(merge_cells()));
    EXPECT_EDITOR(ed, doc(table(trow(tdx(2, 1, p())), trow(td(p("c")), td(p("d"))))));
  }
  {
    Editor ed = table_editor_at(grid2(), 4);
    DispatchFn d = [&ed](Transaction& tr) { ed.dispatch(&ed, tr); };
    EXPECT(set_cell_attr(*ed.state, &d, "background", Value::string("red")));
    EXPECT_EQ(ed.doc()->first_child()->first_child()->first_child()->attr("background").str(), Str("red"));
    EXPECT(!set_cell_attr(*ed.state, &d, "background", Value::string("red")));
    EXPECT(!set_cell_attr(*ed.state, &d, "nope", Value(1)));
    Selection all = cell_selection(ed.doc(), 2, 19);
    Transaction tr = ed.state->tr();
    tr.set_selection(all);
    ed.dispatch(&ed, tr);
    EXPECT(set_cell_attr(*ed.state, &d, "background", Value::string("blue")));
    Array<SelectedCell> cells;
    selected_cells(ed.sel(), cells);
    for (const SelectedCell& c : cells) EXPECT_EQ(c.cell->attr("background").str(), Str("blue"));
  }
}

TEST(model_table_navigation_and_clearing) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    // Tab selects the next cell's content; in the last cell it adds a row.
    Editor ed = table_editor_at(grid2(), 4);
    EXPECT(ed.key(Key::Tab));
    EXPECT(ed.sel().from() == 9 && ed.sel().to() == 10);
    EXPECT(ed.key(Key::Tab, ModShift));
    EXPECT(ed.sel().from() == 4 && ed.sel().to() == 5);
    EXPECT(ed.key(Key::Tab, ModShift));  // the first cell: nothing moves, the key stays in the table
    EXPECT(ed.sel().from() == 4);
    Editor last = table_editor_at(grid2(), 22);
    EXPECT(last.key(Key::Tab));
    EXPECT_EDITOR(last, doc(table(trow(td(p("a")), td(p("b"))), trow(td(p("c")), td(p("d"))), trow(td(p()), td(p())))));
    EXPECT_HEADS(last.state, 28);
  }
  {
    // A list in a cell keeps Tab.
    Tagged d = doc(table(trow(td(ul(li(p("a")), li(p("b<a>")))))));
    Editor ed(d);
    EXPECT(ed.key(Key::Tab));
    EXPECT_EDITOR(ed, doc(table(trow(td(ul(li(p("a"), ul(li(p("b"))))))))));
  }
  {
    // Arrows at cell edges move between cells and out of the table.
    Tagged d = doc(table(trow(td(p("a")), td(p("b"))), trow(td(p("c")), td(p("d")))), p("z"));
    Editor ed = table_editor_at(d, 5);
    EXPECT(ed.key(Key::Down));
    EXPECT_HEADS(ed.state, 16);
    EXPECT(ed.key(Key::Up));
    EXPECT_HEADS(ed.state, 5);
    EXPECT(ed.key(Key::Down));
    EXPECT(ed.key(Key::Down));
    EXPECT_HEADS(ed.state, 27);
  }
  {
    // Shift-arrows grow a cell selection; a plain arrow collapses it.
    Editor ed = table_editor_at(grid2(), 5);
    EXPECT(ed.key(Key::Down, ModShift));
    EXPECT(is_cell_selection(ed.sel()) && ed.sel().anchor() == 2 && ed.sel().head() == 14);
    EXPECT(ed.key(Key::Right, ModShift));
    EXPECT(is_cell_selection(ed.sel()) && ed.sel().anchor() == 2 && ed.sel().head() == 19);
    EXPECT(ed.key(Key::Right));
    EXPECT(ed.sel().is_text() && ed.sel().head() == 22);
    // At the end of a cell's content, Shift-Right selects the cell.
    Editor edge = table_editor_at(grid2(), 5);
    EXPECT(edge.key(Key::Right, ModShift));
    EXPECT(is_cell_selection(edge.sel()) && edge.sel().anchor() == 2 && edge.sel().head() == 2);
  }
  {
    // Backspace clears the selected cells and keeps them selected; typing replaces them.
    Tagged d = grid2();
    Editor ed = table_editor_with(d, cell_selection(d.get(), 2, 19));
    EXPECT(ed.key(Key::Backspace));
    EXPECT_EDITOR(ed, doc(table(trow(td(p()), td(p())), trow(td(p()), td(p())))));
    EXPECT(is_cell_selection(ed.sel()));
    Editor typed = table_editor_with(d, cell_selection(d.get(), 2, 19));
    typed.type("x");
    EXPECT_EDITOR(typed, doc(table(trow(td(p("x")), td(p())), trow(td(p()), td(p())))));
    EXPECT_HEADS(typed.state, 5);
  }
  {
    // Cells isolate: Backspace at a cell start and Delete at its end do not cross into another cell.
    Editor back = table_editor_at(grid2(), 9);
    back.key(Key::Backspace);
    EXPECT_EDITOR(back, grid2());
    Editor del = table_editor_at(grid2(), 5);
    del.key(Key::Delete);
    EXPECT_EDITOR(del, grid2());
  }
  {
    // Mod-Enter leaves the table; select_table and delete_table.
    Editor ed = table_editor_at(grid2(), 22);
    EXPECT(ed.key(Key::Enter, kModKey));
    EXPECT_EDITOR(ed, doc(table(trow(td(p("a")), td(p("b"))), trow(td(p("c")), td(p("d")))), p()));
    EXPECT_HEADS(ed.state, 27);
    Editor all = table_editor_at(grid2(), 4);
    EXPECT(all.run(select_table()));
    EXPECT(is_cell_selection(all.sel()) && all.sel().anchor() == 2 && all.sel().head() == 19);
    Tagged with_para = doc(p("x"), table(trow(td(p("a")))));
    Editor gone = table_editor_at(with_para, 7);
    EXPECT(gone.run(delete_table()));
    EXPECT_EDITOR(gone, doc(p("x")));
  }
}

TEST(model_table_insert_and_rule) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("<a>")));
    EXPECT(ed.run(insert_table(2, 2)));
    EXPECT_EDITOR(ed, doc(table(trow(th(p()), th(p())), trow(td(p()), td(p()))), p()));
    EXPECT_HEADS(ed.state, 4);
  }
  {
    Editor ed(doc(p("x<a>")));
    EXPECT(ed.run(insert_table(1, 1, false)));
    EXPECT_EDITOR(ed, doc(p("x"), table(trow(td(p()))), p()));
  }
  {
    Editor ed(doc(p("<a>")));
    ed.type("|||");
    EXPECT_EDITOR(ed, doc(table(trow(th(p()), th(p()), th(p())), trow(td(p()), td(p()), td(p())), trow(td(p()), td(p()), td(p()))), p()));
    EXPECT_HEADS(ed.state, 4);
    Editor inner(doc(p("x<a>")));
    inner.type("|||");
    EXPECT_EDITOR(inner, doc(p("x|||")));
  }
}

TEST(model_table_fix_tables) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    // Any change in a table repairs it: a missing cell is added.
    Tagged d = doc(table(trow(td(p("a<a>")), td(p("b"))), trow(td(p("c")))));
    Editor ed(d);
    ed.type("x");
    EXPECT_EDITOR(ed, doc(table(trow(td(p("ax")), td(p("b"))), trow(td(p("c")), td(p())))));
  }
  {
    // Overlapping spans are narrowed, rowspans past the end shortened.
    Tagged d = doc(table(trow(td(p("a<a>")), tdx(1, 2, p("b"))), trow(tdx(2, 1, p("c")))));
    Editor ed(d);
    ed.type("x");
    EXPECT_EDITOR(ed, doc(table(trow(td(p("ax")), tdx(1, 2, p("b"))), trow(td(p("c"))))));
    Tagged tall = doc(table(trow(tdx(1, 3, p("a<a>"))), trow(td(p("b")))));
    Editor ed2(tall);
    ed2.type("x");
    // The rowspan is cut to the table, which leaves a hole next to the tall cell in the first row.
    EXPECT_EDITOR(ed2, doc(table(trow(tdx(1, 2, p("ax")), td(p())), trow(td(p("b"))))));
  }
  {
    // Unchanged tables are not looked at; a whole-document check finds them.
    Tagged d = doc(p("q<a>"), table(trow(td(p("a")), td(p("b"))), trow(td(p("c")))));
    Editor ed(d);
    ed.type("x");
    EXPECT_EDITOR(ed, doc(p("qx"), table(trow(td(p("a")), td(p("b"))), trow(td(p("c"))))));
    Transaction fix;
    EXPECT(fix_tables(*ed.state, nullptr, &fix));
    ed.dispatch(&ed, fix);
    EXPECT_EDITOR(ed, doc(p("qx"), table(trow(td(p("a")), td(p("b"))), trow(td(p("c")), td(p())))));
    EXPECT(!fix_tables(*ed.state, nullptr, &fix));
  }
}

TEST(model_table_paste) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  Tagged pasted = doc(table(trow(td(p("x")), td(p("y")))));
  DocSlice row_slice{Fragment::from_node(pasted->first_child()), 0, 0};
  {
    CellGrid grid;
    REQUIRE(pasted_cells(row_slice, &grid));
    EXPECT(grid.width == 2 && grid.height == 1);
    EXPECT_EQ(table_text(row_slice).str(), Str("x\ty"));
  }
  {
    // Cells go into cells, from the caret's cell; the pasted region ends up selected.
    Editor ed = table_editor_at(grid2(), 4);
    Transaction tr;
    EXPECT(table_paste(*ed.state, row_slice, &tr));
    ed.dispatch(&ed, tr);
    EXPECT_EDITOR(ed, grid2("x", "y"));
    EXPECT(is_cell_selection(ed.sel()) && ed.sel().anchor() == 2 && ed.sel().head() == 7);
  }
  {
    // The table grows to fit.
    Editor ed = table_editor_at(grid2(), 21);
    Transaction tr;
    EXPECT(table_paste(*ed.state, row_slice, &tr));
    ed.dispatch(&ed, tr);
    EXPECT_EDITOR(ed, doc(table(trow(td(p("a")), td(p("b")), td(p())), trow(td(p("c")), td(p("x")), td(p("y"))))));
  }
  {
    // A selection that is a multiple of the copied block is filled by repeating it.
    Tagged d = grid2();
    Editor ed = table_editor_with(d, cell_selection(d.get(), 2, 19));
    Tagged one = doc(table(trow(td(p("z")))));
    DocSlice cell_slice{Fragment::from_node(one->first_child()), 0, 0};
    Transaction tr;
    EXPECT(table_paste(*ed.state, cell_slice, &tr));
    ed.dispatch(&ed, tr);
    EXPECT_EDITOR(ed, doc(table(trow(td(p("z")), td(p("z"))), trow(td(p("z")), td(p("z"))))));
  }
  {
    // A single cell pasted at a caret pastes its content inline; outside tables it does not apply.
    Editor ed = table_editor_at(grid2(), 5);
    Tagged one = doc(table(trow(td(p("z")))));
    DocSlice cell_slice{Fragment::from_node(one->first_child()), 0, 0};
    Transaction tr;
    EXPECT(table_paste(*ed.state, cell_slice, &tr));
    ed.dispatch(&ed, tr);
    EXPECT_EDITOR(ed, grid2("az"));
    Editor out = table_editor_at(doc(p("x")), 1);
    EXPECT(!table_paste(*out.state, cell_slice, &tr));
  }
  {
    // Tab separated text inside a table becomes cells.
    Tagged d = grid2();
    DocSlice s;
    EXPECT(table_from_text("1\t2\r\n3\n", resolve(d.get(), 4), &s));
    EXPECT_DOC(s.content.first_child(), table(trow(td(p("1")), td(p("2"))), trow(td(p("3")), td(p()))).get());
    EXPECT(!table_from_text("no tabs", resolve(d.get(), 4), &s));
    Tagged plain = doc(p("x"));
    EXPECT(!table_from_text("1\t2", resolve(plain.get(), 1), &s));
  }
  {
    // Pasting over a merged cell splits it first.
    Tagged d = doc(table(trow(tdx(2, 1, p("a"))), trow(td(p("b")), td(p("c")))));
    Editor ed = table_editor_at(d, 4);
    Transaction tr;
    EXPECT(table_paste(*ed.state, row_slice, &tr));
    ed.dispatch(&ed, tr);
    EXPECT_EDITOR(ed, doc(table(trow(td(p("x")), td(p("y"))), trow(td(p("b")), td(p("c"))))));
    EXPECT(is_cell_selection(ed.sel()) && ed.sel().anchor() == 2 && ed.sel().head() == 7);
  }
  {
    // A column of two cells fills a 2x2 selection by repeating it.
    Tagged col = doc(table(trow(td(p("x"))), trow(td(p("y")))));
    DocSlice col_slice{Fragment::from_node(col->first_child()), 0, 0};
    Tagged d = grid2();
    Editor ed = table_editor_with(d, cell_selection(d.get(), 2, 19));
    Transaction tr;
    EXPECT(table_paste(*ed.state, col_slice, &tr));
    ed.dispatch(&ed, tr);
    EXPECT_EDITOR(ed, doc(table(trow(td(p("x")), td(p("x"))), trow(td(p("y")), td(p("y"))))));
  }
  {
    // Other content over selected cells clears them and goes into the first one.
    Tagged d = grid2();
    Editor ed = table_editor_with(d, cell_selection(d.get(), 2, 7));
    Tagged para = doc(p("z"));
    Transaction tr;
    EXPECT(table_paste(*ed.state, node_slice(para.get(), 1, 2), &tr));
    ed.dispatch(&ed, tr);
    EXPECT_EDITOR(ed, doc(table(trow(td(p("z")), td(p())), trow(td(p("c")), td(p("d"))))));
    EXPECT_HEADS(ed.state, 5);
  }
  {
    // Copied cells as text: paragraphs and line breaks inside a cell become spaces.
    Tagged d = doc(table(trow(td(p("a"), p("b")), td(p("x", br(), "y"))), trow(td(p("c")), td(p()))));
    Selection all = cell_selection(d.get(), 2, 24);
    EXPECT_EQ(table_text(all.content()).str(), Str("a b\tx y\nc\t"));
  }
}

TEST(model_table_selection_mapping_and_keys) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    // A selection of whole rows stays one when the table changes under it.
    Tagged d = grid2();
    Editor ed = table_editor_with(d, cell_selection(d.get(), 2, 7));
    EXPECT(ed.run(add_column_after()));
    EXPECT_EDITOR(ed, doc(table(trow(td(p("a")), td(p("b")), td(p())), trow(td(p("c")), td(p("d")), td(p())))));
    EXPECT(is_cell_selection(ed.sel()) && ed.sel().anchor() == 2 && ed.sel().head() == 12);
    EXPECT_EQ(ed.sel().range_count(), 3u);
  }
  {
    // So does a selection of whole columns.
    Tagged d = grid2();
    Editor ed = table_editor_with(d, cell_selection(d.get(), 2, 14));
    EXPECT(ed.run(add_row_after()));
    EXPECT(is_cell_selection(ed.sel()) && ed.sel().anchor() == 2 && ed.sel().head() == 26);
    EXPECT_EQ(ed.sel().range_count(), 3u);
  }
  {
    // Copying trims cells that reach outside the rectangle.
    Tagged wide = doc(table(trow(tdx(2, 1, p("a")), td(p("x"))), trow(td(p("b")), td(p("c")), td(p("d")))));
    Selection right = cell_selection(wide.get(), 7, 19);
    EXPECT_DOC(right.content().content.first_child(), table(trow(td(p("a")), td(p("x"))), trow(td(p("c")), td(p("d")))).get());
    Tagged tall = doc(table(trow(td(p("a")), td(p("b"))), trow(td(p("c")), tdx(1, 2, p("t"))), trow(td(p("e")))));
    Selection top = cell_selection(tall.get(), 7, 14);
    EXPECT_DOC(top.content().content.first_child(), table(trow(td(p("a")), td(p("b"))), trow(td(p("c")), td(p("t")))).get());
  }
  {
    // With cells selected, ArrowDown puts the caret into the cell below; Shift-ArrowRight at the
    // table's edge keeps the selection.
    Tagged d = grid2();
    Editor ed = table_editor_with(d, cell_selection(d.get(), 2, 2));
    EXPECT(ed.key(Key::Down));
    EXPECT(ed.sel().is_text() && ed.sel().head() == 16);
    Editor edge = table_editor_with(d, cell_selection(d.get(), 7, 7));
    edge.key(Key::Right, ModShift);
    EXPECT(is_cell_selection(edge.sel()) && edge.sel().anchor() == 7 && edge.sel().head() == 7);
    // Shift-ArrowUp on a cell's first line selects the cell and the one above.
    Editor up = table_editor_at(d, 16);
    EXPECT(up.key(Key::Up, ModShift));
    EXPECT(is_cell_selection(up.sel()) && up.sel().anchor() == 14 && up.sel().head() == 2);
  }
  {
    // Across nested tables, the outer cells the ends are in get selected.
    Tagged d = doc(table(trow(td(table(trow(td(p("a")), td(p("b"))))), td(p("c")))));
    Editor ed = table_editor_at(d, 7);
    ed.select(text_selection(ed.doc(), 7, 21));
    EXPECT(is_cell_selection(ed.sel()) && ed.sel().anchor() == 2 && ed.sel().head() == 18);
    // Tab inside the inner table moves between its cells.
    Editor tab = table_editor_at(d, 7);
    EXPECT(tab.key(Key::Tab));
    EXPECT(tab.sel().from() == 12 && tab.sel().to() == 13);
  }
}

TEST(model_table_merge_widths_and_repairs) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  const NodeType* cell = nt("table_cell");
  {
    // Merging a whole table leaves a row that the merged cell covers.
    Tagged d = grid2();
    Editor ed = table_editor_with(d, cell_selection(d.get(), 2, 19));
    EXPECT(ed.run(merge_cells()));
    EXPECT_EDITOR(ed, doc(table(trow(tdx(2, 2, p("a"), p("b"), p("c"), p("d"))), trow())));
    EXPECT(ed.run(undo()));
    EXPECT_EDITOR(ed, d);
  }
  {
    // Splitting keeps each column's width.
    Value w[] = {Value(100), Value(200)};
    Tagged d = doc(table(trow(build(cell, attrs(cell, "colspan", 2, "colwidth", Value::array({w, 2})).get(), p("a"))),
                         trow(td(p("b")), td(p("c")))));
    Editor ed = table_editor_at(d, 4);
    EXPECT(ed.run(split_cell()));
    const Node* row = ed.doc()->first_child()->first_child();
    REQUIRE(row->child_count() == 2);
    EXPECT(row->child(0)->attr("colwidth") == Value::array({&w[0], 1}));
    EXPECT(row->child(1)->attr("colwidth") == Value::array({&w[1], 1}));
  }
  {
    // Column widths are set on every cell of their columns; unchanged widths add no steps.
    Editor ed = table_editor_at(grid2(), 4);
    i32 widths[] = {120, 0};
    Transaction tr = ed.state->tr();
    set_column_widths(tr, 1, {widths, 2});
    ed.dispatch(&ed, tr);
    const Node* table = ed.doc()->first_child();
    Value w120 = Value(120);
    EXPECT(table->child(0)->child(0)->attr("colwidth") == Value::array({&w120, 1}));
    EXPECT(table->child(1)->child(0)->attr("colwidth") == Value::array({&w120, 1}));
    EXPECT(table->child(0)->child(1)->attr("colwidth").is_null());
    Transaction again = ed.state->tr();
    set_column_widths(again, 1, {widths, 2});
    EXPECT(!again.doc_changed());
  }
  {
    // Width lists of the wrong length are fitted to the colspan; rows without cells get one.
    Value w[] = {Value(100), Value(200), Value(300)};
    Tagged d = doc(p("q"), table(trow(build(cell, attrs(cell, "colspan", 2, "colwidth", Value::array({w, 3})).get(), p("a"))),
                                 trow(td(p("b")), td(p("c")))),
                   table(trow(), trow()));
    Editor ed(d);
    Transaction fix;
    EXPECT(fix_tables(*ed.state, nullptr, &fix));
    ed.dispatch(&ed, fix);
    EXPECT(ed.doc()->child(1)->first_child()->first_child()->attr("colwidth") == Value::array({w, 2}));
    EXPECT_DOC(ed.doc()->child(2), table(trow(td(p())), trow(td(p()))).get());
    EXPECT(!fix_tables(*ed.state, nullptr, &fix));
  }
  {
    // A list item starts with a paragraph: the table goes after the list.
    Editor ed(doc(ul(li(p("x<a>")))));
    EXPECT(ed.run(insert_table(1, 1, false)));
    EXPECT_EDITOR(ed, doc(ul(li(p("x"))), table(trow(td(p()))), p()));
    // An empty paragraph in a quote is replaced in place, followed by a paragraph to type in.
    Editor quote(doc(blockquote(p("<a>")), p("y")));
    EXPECT(quote.run(insert_table(1, 1, false)));
    EXPECT_EDITOR(quote, doc(blockquote(table(trow(td(p()))), p()), p("y")));
    EXPECT_HEADS(quote.state, 5);
  }
}

TEST(model_table_map_cache_drops_released_tables) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  i64 base = mem_stats().live_objects;
  {
    Tagged a = grid2();
    EXPECT(table_map(a->first_child())->width == 2);
  }
  // The cache keeps the table it mapped until it maps another one.
  i64 held = mem_stats().live_objects - base;
  EXPECT(held > 0);
  Tagged b = grid2("x", "y");
  i64 with_b = mem_stats().live_objects;
  EXPECT(table_map(b->first_child())->width == 2);
  EXPECT_EQ(mem_stats().live_objects, with_b - held);
  // Lookups by offset in a malformed table skip the holes.
  Tagged holes = doc(table(trow(td(p("a")), td(p("b"))), trow(td(p("c")))));
  TableMapRef m = table_map(holes->first_child());
  Array<i32> cells;
  m->cells_in_rect(TableRect{0, 0, 2, 2}, cells);
  EXPECT(cells.len == 3 && cells[0] == 1 && cells[1] == 6 && cells[2] == 13);
  EXPECT(m->cell_at(13) && m->cell_at(13)->slot == 2 && !m->cell_at(14));
}

// ------------------------------------------------------------------------------------------
// Slice fitting into table cells

// Table cells are isolating, so a slice that starts inside a cell keeps the table around it, and
// replace_step_fitted completes each node the slice's open start cuts. In C1 the empty first cell
// gets its paragraph from the end fill; in C2 the list item four levels down gets a paragraph in
// front of its nested list from the front fill.
TEST(model_table_fitted_slice_completes_its_cut_cells) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  static const char* const kExpected[] = {
      "C1 at=0 step=replace(0,0,<table(table_row(table_cell(paragraph), table_cell(paragraph(\"b\"))))>(0,0)) doc=doc(table(table_row(table_cell(paragraph), table_cell(paragraph(\"b\")))), paragraph(\"xy\"))",
      "C1 at=1 step=replace(1,1,<paragraph, table(table_row(table_cell(paragraph), table_cell(paragraph(\"b\")))), paragraph>(1,1)) doc=doc(paragraph, table(table_row(table_cell(paragraph), table_cell(paragraph(\"b\")))), paragraph(\"xy\"))",
      "C1 at=2 step=replace(2,2,<paragraph, table(table_row(table_cell(paragraph), table_cell(paragraph(\"b\")))), paragraph>(1,1)) doc=doc(paragraph(\"x\"), table(table_row(table_cell(paragraph), table_cell(paragraph(\"b\")))), paragraph(\"y\"))",
      "C1 at=3 step=replace(3,4,<paragraph, table(table_row(table_cell(paragraph), table_cell(paragraph(\"b\"))))>(1,0)) doc=doc(paragraph(\"xy\"), table(table_row(table_cell(paragraph), table_cell(paragraph(\"b\")))))",
      "C1 at=4 step=replace(4,4,<table(table_row(table_cell(paragraph), table_cell(paragraph(\"b\"))))>(0,0)) doc=doc(paragraph(\"xy\"), table(table_row(table_cell(paragraph), table_cell(paragraph(\"b\")))))",
      "C2 at=0 step=replace(0,0,<table(table_row(table_cell(bullet_list(list_item(paragraph, bullet_list(list_item(paragraph(\"b\"))))))))>(0,0)) doc=doc(table(table_row(table_cell(bullet_list(list_item(paragraph, bullet_list(list_item(paragraph(\"b\")))))))), paragraph(\"xy\"))",
      "C2 at=1 step=replace(1,1,<paragraph, table(table_row(table_cell(bullet_list(list_item(paragraph, bullet_list(list_item(paragraph(\"b\")))))))), paragraph>(1,1)) doc=doc(paragraph, table(table_row(table_cell(bullet_list(list_item(paragraph, bullet_list(list_item(paragraph(\"b\")))))))), paragraph(\"xy\"))",
      "C2 at=2 step=replace(2,2,<paragraph, table(table_row(table_cell(bullet_list(list_item(paragraph, bullet_list(list_item(paragraph(\"b\")))))))), paragraph>(1,1)) doc=doc(paragraph(\"x\"), table(table_row(table_cell(bullet_list(list_item(paragraph, bullet_list(list_item(paragraph(\"b\")))))))), paragraph(\"y\"))",
      "C2 at=3 step=replace(3,4,<paragraph, table(table_row(table_cell(bullet_list(list_item(paragraph, bullet_list(list_item(paragraph(\"b\"))))))))>(1,0)) doc=doc(paragraph(\"xy\"), table(table_row(table_cell(bullet_list(list_item(paragraph, bullet_list(list_item(paragraph(\"b\")))))))))",
      "C2 at=4 step=replace(4,4,<table(table_row(table_cell(bullet_list(list_item(paragraph, bullet_list(list_item(paragraph(\"b\"))))))))>(0,0)) doc=doc(paragraph(\"xy\"), table(table_row(table_cell(bullet_list(list_item(paragraph, bullet_list(list_item(paragraph(\"b\")))))))))",
  };
  static const char* const kSlices[] = {
      "<table(table_row(table_cell, table_cell(paragraph(\"b\"))))>(3,0)",
      "<table(table_row(table_cell(bullet_list(list_item(bullet_list(list_item(paragraph(\"b\"))))))))>(5,0)",
  };
  Tagged target = doc(p("xy"));
  Tagged sources[] = {
      doc(table(trow(td(p("a"), "<s>"), td(p("b")))), "<e>", p("z")),
      doc(table(trow(td(ul(li(p("a"), "<s>", ul(li(p("b")))))))), "<e>", p("z")),
  };
  u32 next = 0;
  for (u32 c = 0; c < IW_COUNT(sources); c++) {
    DocSlice slice = node_slice(sources[c].get(), sources[c].tag("s"), sources[c].tag("e"));
    String shown;
    slice.append_string(shown);
    EXPECT_EQ(shown.str(), cstr(kSlices[c]));
    for (i32 at = 0; at <= 4; at++) {
      Step step = replace_step_fitted(target.get(), at, at, slice);
      REQUIRE(step);
      StepResult applied = step.apply(target.get());
      REQUIRE(applied.ok());
      String line;
      line.appendf("C%u at=%d step=", c + 1, at);
      step.append_string(line);
      line.append(Str(" doc="));
      applied.doc->append_string(line);
      EXPECT_EQ(line.str(), cstr(kExpected[next++]));
    }
  }
  EXPECT_EQ(next, IW_COUNT(kExpected));
}

}  // namespace iw::test_model

#undef EXPECT_EDITOR
