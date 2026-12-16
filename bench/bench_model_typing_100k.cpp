// bench_model_typing_100k: the editor model on the 100k-block fixture document (tests/model_fixture.h:
// the port of inkwell-ts's tools/fixture.ts) with every plugin and the history: a keystroke at the
// cursor (a transaction: step, mapping, selection, plugin hooks, history), a keystroke at a random
// position (a new undo event each), and Enter (split block) at random positions.
#include "harness.h"
#include "../tests/model_fixture.h"

namespace iw::test_model {

using namespace iw::bench;

struct TypingDoc {
  const Schema* s = nullptr;
  Array<PluginRef> plugins;
  StateRef st;
  u64 now = 1000;
  Rng rng{4242};
  TypingDoc() {
    s = real_schema();
    real_plugins(plugins);
    String text = fixture_json(100000);
    NodeRef doc = node_from_json_text(s, text.str());
    IW_CHECK(doc);
    Selection at_mid = text_selection(doc.get(), middle(doc.get()));
    st = state_create({.schema = s, .doc = doc.get(), .selection = &at_mid, .plugins = plugins.slice()});
    IW_CHECK(st);
  }
};

}  // namespace iw::test_model

using namespace iw;
using namespace iw::bench;
using namespace iw::test_model;

BENCH(model_type_at_cursor_100k) {
  TypingDoc* d = heap_new<TypingDoc>();
  b.metric("positions", d->st->doc->content_size());
  b.run([&] {
    Transaction tr = d->st->tr();
    tr.insert_text("x");
    tr.set_time(d->now += 50);
    d->st = d->st->apply(tr);
  });
  heap_delete(d);
}

BENCH(model_type_random_100k) {
  TypingDoc* d = heap_new<TypingDoc>();
  b.run([&] {
    i32 pos = text_pos_near(d->st->doc.get(), (i32)d->rng.below((u32)d->st->doc->content_size() - 1000));
    Transaction tr = d->st->tr();
    tr.insert_text("x", pos);
    tr.set_time(d->now += 1000);
    d->st = d->st->apply(tr);
  });
  heap_delete(d);
}

BENCH(model_split_block_100k) {
  TypingDoc* d = heap_new<TypingDoc>();
  StateRef* outp = &d->st;
  DispatchFn dispatch = [outp](Transaction& tr) { *outp = (*outp)->apply(tr); };
  b.run([&] {
    i32 pos = text_pos_near(d->st->doc.get(), (i32)d->rng.below((u32)d->st->doc->content_size()));
    Transaction move_tr = d->st->tr();
    move_tr.set_selection(text_selection(d->st->doc.get(), pos));
    d->st = d->st->apply(move_tr);
    run_command(split_block(), *d->st, &dispatch);
  });
  heap_delete(d);
}

// Implementation files last (unity build).
#include "unity_model.inc"
#include "unity_base.inc"
