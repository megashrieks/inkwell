// bench_model_table_ops: table commands of the editor model on a 50 x 50 table between paragraphs,
// with every plugin and the history: adding a row and a column next to the caret's cell and undoing
// it (command, state apply, table repair check, history), typing in a cell, and mapping a cell
// selection of all 2500 cells through an edit inside the table.
#include "harness.h"
#include "../tests/model_fixture.h"

using namespace iw;
using namespace iw::bench;
using namespace iw::test_model;

namespace {

struct TableDoc {
  const Schema* s = nullptr;
  Array<PluginRef> plugins;
  StateRef st;
  i32 table_start = 0;
  u64 clock = 1000;
  TableDoc() {
    s = real_schema();
    real_plugins(plugins);
    NodeRef table = bench_table(s, 50, 50);
    const NodeType* para = s->node_type("paragraph");
    NodeRef t = text_node(s, "before");
    NodeRef p1 = para->create_with(nullptr, t.get()), p2 = para->create();
    const Node* blocks[] = {p1.get(), table.get(), p2.get()};
    Fragment content = Fragment::from_array({blocks, 3});
    NodeRef doc = s->top_node_type->create(nullptr, &content);
    table_start = p1->node_size() + 1;
    TableMapRef map = table_map(table.get());
    i32 cell = table_start + map->map[(u32)(25 * map->width + 25)];
    Selection caret = text_selection(doc.get(), cell + 3);
    st = state_create({.schema = s, .doc = doc.get(), .selection = &caret, .plugins = plugins.slice()});
    IW_CHECK(st);
  }
  // A command, then its undo: the document is back as it was for the next iteration.
  void command_and_undo(const Command& cmd) {
    StateRef* out = &st;
    u64* c = &clock;
    DispatchFn dispatch = [out, c](Transaction& tr) {
      tr.set_time(*c += 1000);
      *out = (*out)->apply(tr);
    };
    IW_CHECK(run_command(cmd, *st, &dispatch));
    undo()(*st, &dispatch);
  }
};

}  // namespace

BENCH(model_table_add_row_50x50) {
  TableDoc* d = heap_new<TableDoc>();
  b.run([&] { d->command_and_undo(add_row_after()); });
  heap_delete(d);
}

BENCH(model_table_add_column_50x50) {
  TableDoc* d = heap_new<TableDoc>();
  b.run([&] { d->command_and_undo(add_column_after()); });
  heap_delete(d);
}

BENCH(model_table_type_in_cell_50x50) {
  TableDoc* d = heap_new<TableDoc>();
  b.run([&] {
    Transaction tr = d->st->tr();
    tr.insert_text("x");
    tr.set_time(d->clock += 50);
    d->st = d->st->apply(tr);
  });
  heap_delete(d);
}

BENCH(model_table_map_cell_selection_50x50) {
  TableDoc* d = heap_new<TableDoc>();
  const Node* doc = d->st->doc.get();
  TableMapRef m = table_map(doc->child(1));
  Selection all = cell_selection(doc, d->table_start + m->map[0], d->table_start + m->map.last());
  NodeRef x = text_node(d->s, "x");
  // Each iteration maps through an edit of its own inside the table (a new table node, mapped afresh).
  Array<Transform> edits;
  for (u32 i = 0; i < 64; i++) {
    Transform& tf = edits.emplace(doc);
    tf.insert(d->table_start + m->map[(u32)(30 * m->width + 30)] + 2, x.get());
  }
  u32 k = 0;
  b.run([&] {
    Transform& tf = edits[k++ & 63];
    Selection mapped = all.map(tf.doc.get(), tf.mapping);
    keep(mapped.range_count());
  });
  heap_delete(d);
}

// Implementation files last (unity build).
#include "unity_model.inc"
#include "unity_base.inc"
