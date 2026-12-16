// bench_tree_mount_10k: the component tree alone (ui/tree.h): mounting the 10k-row list (renders,
// reconciliation, 40k elements created with their classes, attributes and text) and unmounting it,
// without styles, layout or paint.
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

BENCH(tree_mount_list_10k) {
  classes_set_log_unknown(false);
  Document* doc = heap_new<Document>();
  Ui* ui = heap_new<Ui>();
  ui->mount(doc, ListScene);  // the element count, outside the timed loop (Ui::memory walks the tree)
  ui->render();
  u32 elements = ui->memory().elements;
  ui->unmount();
  b.run([&] {
    ui->mount(doc, ListScene);
    ui->render();
    b.count("rendered", ui->stats().rendered);
    b.count("created", ui->stats().created);
    ui->unmount();
  });
  b.metric("elements", elements);
  b.metric("ns_per_element", b.stats.median / max(1u, elements), "ns");
  heap_delete(ui);
  heap_delete(doc);
}

// Implementation files last (unity build).
#include "unity_ui.inc"
