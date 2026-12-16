// model: benchmarks (printed with -v). The document generator is a port of inkwell-ts
// tools/fixture.ts (same block mix, words and PRNG), so the numbers compare with tools/bench.ts.
#include "model_fixture.h"

namespace iw::test_model {

using namespace iw::test;

static f64 median(Array<f64>& xs) {
  for (u32 i = 1; i < xs.len; i++)
    for (u32 j = i; j > 0 && xs[j - 1] > xs[j]; j--) {
      f64 t = xs[j];
      xs[j] = xs[j - 1];
      xs[j - 1] = t;
    }
  return xs.len ? xs[xs.len / 2] : 0;
}

TEST(model_bench_documents_and_editing) {
  real_schema();
  const Schema* s = real_schema();
  u32 blocks = IW_DEBUG ? 2000 : 100000;
  // ---- JSON document format
  u64 t0 = time_ns();
  String text = fixture_json(blocks);
  f64 gen_ms = (f64)(time_ns() - t0) / 1e6;
  f64 mb = (f64)text.len() / (1024.0 * 1024.0);
  MemStats m0 = mem_stats();
  NodeRef doc;
  f64 parse_ms = 1e300, build_ms = 1e300, cold_parse_ms = 0;
  Arena arena{};
  for (u32 run = 0; run < 3; run++) {
    doc = NodeRef();
    arena_reset(arena);
    t0 = time_ns();
    json::Value v;
    bool parsed = json::parse(text.str(), arena, &v);
    u64 t1 = time_ns();
    const char* err = nullptr;
    NodeRef d = node_from_json(s, v, &err);
    u64 t2 = time_ns();
    REQUIRE(parsed && d);
    if (run == 0) cold_parse_ms = (f64)(t1 - t0) / 1e6;
    parse_ms = min(parse_ms, (f64)(t1 - t0) / 1e6);
    build_ms = min(build_ms, (f64)(t2 - t1) / 1e6);
    doc = move(d);
  }
  f64 dom_mb = (f64)arena.peak / (1024.0 * 1024.0);
  arena_destroy(arena);
  MemStats m1 = mem_stats();
  i64 doc_bytes = m1.live_bytes - m0.live_bytes, doc_objects = m1.live_objects - m0.live_objects;
  String out;
  f64 write_ms = best_ns(3, [&] {
                   out.clear();
                   json::Writer w{&out};
                   node_to_json(w, doc.get());
                 }) / 1e6;
  {
    NodeRef again = node_from_json_text(s, out.str());
    EXPECT(again && again->eq(doc.get()));
  }
  bench("doc: %u blocks, %d positions, JSON %.1f MB (fixture generated in %.0f ms)", blocks, doc->content_size(), mb, gen_ms);
  bench("doc: decode %.1f ms (json parse %.1f ms = %.0f MB/s, first run %.1f ms, DOM %.0f MB; build nodes %.1f ms), encode %.1f ms (%.0f MB/s)",
        parse_ms + build_ms, parse_ms, mb / (parse_ms / 1000), cold_parse_ms, dom_mb, build_ms, write_ms, mb / (write_ms / 1000));
  bench("doc: memory %.1f MB in %lld objects: %.0f bytes and %.1f objects per top-level block", (f64)doc_bytes / (1024 * 1024),
        (long long)doc_objects, (f64)doc_bytes / blocks, (f64)doc_objects / blocks);

  // ---- Editing a state with every plugin (history included). Times are the best batch average
  // (the machine runs other builds; the minimum is the stable number).
  Array<PluginRef> plugins;
  real_plugins(plugins);
  i32 mid = middle(doc.get());
  Selection at_mid = text_selection(doc.get(), mid);
  u64 now = 1000;
  Rng r{4242};
  const u32 batches = IW_DEBUG ? 3 : 20, batch = 200;
  {
    StateRef st = state_create({.schema = s, .doc = doc.get(), .selection = &at_mid, .plugins = plugins.slice()});
    REQUIRE(st);
    // Typing at the cursor: one keystroke = transaction, step, mapping, selection, plugins, history.
    f64 type_us = 1e300, random_us = 1e300, step_us = 1e300;
    for (u32 b = 0; b < batches; b++) {
      t0 = time_ns();
      for (u32 i = 0; i < batch; i++) {
        Transaction tr = st->tr();
        tr.insert_text("x");
        tr.set_time(now += 50);
        st = st->apply(tr);
      }
      type_us = min(type_us, (f64)(time_ns() - t0) / 1e3 / batch);
    }
    // Inserting at random positions (each a new undo event).
    Array<i32> positions;
    for (u32 b = 0; b < batches; b++) {
      positions.clear();
      for (u32 i = 0; i < batch; i++) positions.push((i32)r.below((u32)st->doc->content_size() - 1000));
      for (i32& p : positions) p = text_pos_near(st->doc.get(), p);  // later inserts shift these by a few positions at most
      t0 = time_ns();
      for (u32 i = 0; i < batch; i++) {
        Transaction tr = st->tr();
        tr.insert_text("x", text_pos_near(st->doc.get(), positions[i]));
        tr.set_time(now += 1000);
        st = st->apply(tr);
      }
      random_us = min(random_us, (f64)(time_ns() - t0) / 1e3 / batch);
    }
    // The step alone, without the state (document update and mapping a position).
    NodeRef x = text_node(s, "x");
    {
      NodeRef cur = st->doc;
      for (u32 b = 0; b < batches; b++) {
        positions.clear();
        for (u32 i = 0; i < batch; i++) positions.push(text_pos_near(cur.get(), (i32)r.below((u32)cur->content_size() - 1000)));
        t0 = time_ns();
        for (u32 i = 0; i < batch; i++) {
          Transform tr(cur.get());
          tr.insert(positions[i] + (i32)i, x.get());
          i32 mapped = tr.mapping.map(mid, 1);
          (void)mapped;
          cur = tr.doc;
        }
        step_us = min(step_us, (f64)(time_ns() - t0) / 1e3 / batch);
      }
    }
    bench("edit: keystroke at the cursor %.2f us, at a random position %.2f us (state apply + history), step + mapping alone %.2f us",
          type_us, random_us, step_us);
    // Splitting a block (Enter) at random places.
    f64 split_us = 1e300;
    for (u32 b = 0; b < batches; b++) {
      u64 total = 0;
      for (u32 i = 0; i < 50; i++) {
        i32 pos = text_pos_near(st->doc.get(), (i32)r.below((u32)st->doc->content_size()));
        Transaction move_tr = st->tr();
        move_tr.set_selection(text_selection(st->doc.get(), pos));
        st = st->apply(move_tr);
        StateRef* outp = &st;
        DispatchFn dispatch = [outp](Transaction& tr) { *outp = (*outp)->apply(tr); };
        t0 = time_ns();
        run_command(split_block(), *st, &dispatch);
        total += time_ns() - t0;
      }
      split_us = min(split_us, (f64)total / 1e3 / 50);
    }
    // Toggling a mark over 1000 blocks, then undoing it.
    i32 from = text_pos_near(st->doc.get(), mid / 2), to = from;
    {
      ResolvedPos rp = resolve(st->doc.get(), from);
      i32 end_index = min(rp.index(0) + 1000, st->doc->child_count() - 1);
      to = text_pos_near(st->doc.get(), rp.pos_at_index(end_index, 0));
    }
    Transaction sel_tr = st->tr();
    sel_tr.set_selection(text_selection(st->doc.get(), from, to));
    st = st->apply(sel_tr);
    StateRef* outp = &st;
    u64* clock = &now;
    DispatchFn dispatch = [outp, clock](Transaction& tr) {
      tr.set_time(*clock += 1000);  // a separate undo event
      *outp = (*outp)->apply(tr);
    };
    f64 mark_ms = 1e300, undo_mark_ms = 1e300;
    u32 text_nodes = 0;
    for (u32 run = 0; run < (IW_DEBUG ? 2u : 5u); run++) {
      NodeRef before = st->doc;
      t0 = time_ns();
      EXPECT(run_command(toggle_mark(s->mark_type("strong")), *st, &dispatch));
      mark_ms = min(mark_ms, (f64)(time_ns() - t0) / 1e6);
      if (!run) {
        st->doc->nodes_between(from, to, [&](const Node* n, i32, const Node*, i32) {
          text_nodes += n->is_text();
          return true;
        });
      }
      t0 = time_ns();
      EXPECT(undo()(*st, &dispatch));
      undo_mark_ms = min(undo_mark_ms, (f64)(time_ns() - t0) / 1e6);
      EXPECT(st->doc->eq(before.get()));
    }
    bench("edit: split block %.2f us, toggle a mark over 1000 blocks %.3f ms (%u text nodes), undo it %.3f ms", split_us, mark_ms,
          text_nodes, undo_mark_ms);
    // Undoing single keystroke events.
    u32 undone = 0;
    t0 = time_ns();
    for (; undone < 200 && undo_depth(*st); undone++) undo()(*st, &dispatch);
    bench("edit: undo one event %.2f us (average of %u)", (f64)(time_ns() - t0) / 1e3 / max(undone, 1u), undone);
  }

  // ---- Memory of the undo history: separate one-character events.
  {
    StateRef h = state_create({.schema = s, .doc = doc.get(), .selection = &at_mid, .plugins = plugins.slice()});
    doc = NodeRef();  // the state holds the only reference, so replaced paths are freed
    at_mid = Selection();
    MemStats a = mem_stats();
    HistoryMemory ha = history_memory(*h);
    u32 events = 90;  // below the depth, so nothing is trimmed
    for (u32 i = 0; i < events; i++) {
      i32 pos = text_pos_near(h->doc.get(), (i32)r.below((u32)h->doc->content_size()));
      Transaction tr = h->tr();
      tr.insert_text("x", pos);
      tr.set_time(now += 1000);
      h = h->apply(tr);
    }
    MemStats b = mem_stats();
    HistoryMemory hb = history_memory(*h);
    bench("history: %u one-character events: items %.0f bytes + inverted steps %.0f bytes per event; "
          "all memory retained (history, bookmarks, text growth) %.0f bytes per event",
          events, (f64)(hb.item_bytes - ha.item_bytes) / events, (f64)(hb.step_bytes - ha.step_bytes) / events,
          (f64)(b.live_bytes - a.live_bytes) / events);
  }
  clear_schema_caches();
  MemStats m2 = mem_stats();
  EXPECTF(m2.live_objects <= m0.live_objects + 64, "objects left after releasing everything: %lld",
          (long long)(m2.live_objects - m0.live_objects));
}
TEST(model_bench_flat_document_scaling) {
  real_schema();
  const Schema* s = real_schema();
  // A flat document of plain paragraphs: building, typing and memory at 1k, 10k and 100k blocks.
  const u32 sizes[] = {1000, IW_DEBUG ? 3000u : 10000u, IW_DEBUG ? 5000u : 100000u};
  for (u32 n : sizes) {
    MemStats m0 = mem_stats();
    u64 t0 = time_ns();
    Array<NodeRef> paras;
    paras.reserve(n);
    u64 text_bytes = 0;
    const NodeType* para = s->node_type("paragraph");
    for (u32 i = 0; i < n; i++) {
      char buf[64];
      i32 len = snprintf(buf, sizeof buf, "Paragraph number %u with some text.", i);
      NodeRef t = text_node(s, Str(buf, (usize)len));
      text_bytes += (u64)len;
      paras.push(para->create_with(nullptr, t.get()));
    }
    Array<const Node*> raw;
    for (const NodeRef& p : paras) raw.push(p.get());
    Fragment content = Fragment::from_array(raw.slice());
    NodeRef doc = s->top_node_type->create(nullptr, &content);
    paras.clear();
    raw.clear();
    content = Fragment();
    f64 build_ms = (f64)(time_ns() - t0) / 1e6;
    MemStats m1 = mem_stats();
    Selection sel = text_selection(doc.get(), middle(doc.get()));
    PluginRef hist = history_plugin();
    StateRef st = state_create({.schema = s, .doc = doc.get(), .selection = &sel, .plugins = {&hist, 1}});
    Array<f64> times;
    for (u32 i = 0; i < (IW_DEBUG ? 300u : 2000u); i++) {
      u64 k0 = time_ns();
      Transaction tr = st->tr();
      tr.insert_text("x");
      tr.set_time(1000 + i);
      st = st->apply(tr);
      times.push((f64)(time_ns() - k0) / 1e3);
    }
    f64 key_us = median(times);
    i64 bytes = m1.live_bytes - m0.live_bytes;
    bench("flat %6u blocks: build %.1f ms, %.0f bytes per block (%.0f of them text), keystroke %.2f us", n, build_ms,
          (f64)bytes / n, (f64)text_bytes / n, key_us);
  }
}

// Runs cmd on the state (dispatching into it) runs times, undoing it after each run; the best time
// of the command alone in microseconds.
static f64 bench_command(StateRef& st, const Command& cmd, u32 runs, u64* clock) {
  StateRef* out = &st;
  DispatchFn dispatch = [out, clock](Transaction& tr) {
    tr.set_time(*clock += 1000);  // a separate undo event
    *out = (*out)->apply(tr);
  };
  f64 best = 1e300;
  for (u32 i = 0; i < runs; i++) {
    NodeRef before = st->doc;
    u64 t0 = time_ns();
    bool ok = run_command(cmd, *st, &dispatch);
    f64 us = (f64)(time_ns() - t0) / 1e3;
    EXPECT(ok && st->doc.get() != before.get());
    if (!ok || st->doc.get() == before.get()) return -1;
    best = min(best, us);
    undo()(*st, &dispatch);
    bool restored = st->doc->eq(before.get());
    EXPECT(restored);
    if (!restored) return -1;
  }
  return best;
}

TEST(model_bench_tables_and_lists) {
  real_schema();
  const Schema* s = real_schema();
  Array<PluginRef> plugins;
  real_plugins(plugins);
  u64 clock = 1000;
  const u32 runs = IW_DEBUG ? 3 : 30;

  // ---- A 50x50 table between paragraphs.
  {
    NodeRef table = bench_table(s, 50, 50);
    const NodeType* para = s->node_type("paragraph");
    NodeRef t = text_node(s, "before");
    NodeRef p1 = para->create_with(nullptr, t.get()), p2 = para->create();
    const Node* blocks[] = {p1.get(), table.get(), p2.get()};
    Fragment content = Fragment::from_array({blocks, 3});
    NodeRef doc = s->top_node_type->create(nullptr, &content);
    i32 table_pos = p1->node_size(), table_start = table_pos + 1;
    f64 map_us = best_ns(runs, [&] { tables_detail::table_map_uncached(table.get()); }) / 1e3;
    // The caret in cell (25, 25).
    TableMapRef map = table_map(table.get());
    i32 cell = table_start + map->map[(u32)(25 * map->width + 25)];
    Selection caret = text_selection(doc.get(), cell + 3);
    StateRef st = state_create({.schema = s, .doc = doc.get(), .selection = &caret, .plugins = plugins.slice()});
    REQUIRE(st);
    f64 row_us = bench_command(st, add_row_after(), runs, &clock);
    f64 col_us = bench_command(st, add_column_after(), runs, &clock);
    f64 del_row_us = bench_command(st, delete_row(), runs, &clock);
    // Typing in a cell: the changed table keeps its shape, so the repair check maps nothing.
    f64 type_us = 1e300;
    for (u32 b = 0; b < (IW_DEBUG ? 2u : 10u); b++) {
      u64 t0 = time_ns();
      for (u32 i = 0; i < 100; i++) {
        Transaction tr = st->tr();
        tr.insert_text("x");
        tr.set_time(clock += 50);
        st = st->apply(tr);
      }
      type_us = min(type_us, (f64)(time_ns() - t0) / 1e3 / 100);
    }
    // A cell selection over the whole table (2500 cells), mapped through an edit before the
    // table (the map is cached) and through one inside it (the changed table is mapped again).
    const Node* d = st->doc.get();
    TableMapRef m = table_map(d->child(1));
    Selection all = cell_selection(d, table_start + m->map[0], table_start + m->map.last());
    Selection rect = cell_selection(d, table_start + m->map[(u32)(10 * m->width + 10)], table_start + m->map[(u32)(19 * m->width + 19)]);
    NodeRef x = text_node(s, "x");
    Transform before(d);
    before.insert(1, x.get());
    // Each run inside the table maps through its own edit: a new table node, mapped afresh, as
    // after a real edit.
    Array<Transform> inside;
    for (u32 i = 0; i < runs; i++) {
      Transform& tf = inside.emplace(d);
      tf.insert(table_start + m->map[(u32)(30 * m->width + 30)] + 2, x.get());
    }
    f64 map_before_us = best_ns(runs, [&] { all.map(before.doc.get(), before.mapping); }) / 1e3;
    f64 rect_before_us = best_ns(runs, [&] { rect.map(before.doc.get(), before.mapping); }) / 1e3;
    u32 next = 0;
    f64 map_inside_us = best_ns(runs, [&] {
                          Transform& tf = inside[next++];
                          all.map(tf.doc.get(), tf.mapping);
                        }) / 1e3;
    Selection mapped = all.map(inside[0].doc.get(), inside[0].mapping);
    EXPECT(is_cell_selection(mapped) && mapped.range_count() == 2500);
    bench("table 50x50: map %.1f us; add row %.1f us, add column %.1f us, delete row %.1f us (commands with state apply, "
          "repair check and history); keystroke in a cell %.2f us",
          map_us, row_us, col_us, del_row_us, type_us);
    bench("table 50x50: cell selection of 2500 cells mapped through an edit before the table %.1f us (10x10 cells %.2f us), "
          "through an edit inside it %.1f us",
          map_before_us, rect_before_us, map_inside_us);
  }

  // ---- List indent (Tab) in the 100k-block fixture document and in one list of 100k items.
  {
    u32 blocks = IW_DEBUG ? 2000 : 100000;
    String text = fixture_json(blocks);
    NodeRef doc = node_from_json_text(s, text.str());
    REQUIRE(doc);
    // The second item of a list near the middle.
    i32 pos = 0, caret = -1;
    for (i32 i = 0; i < doc->child_count(); i++) {
      const Node* b = doc->child(i);
      if (caret < 0 && i >= doc->child_count() / 2 && is_list(b) && b->child_count() >= 2) caret = pos + 1 + b->child(0)->node_size() + 2;
      pos += b->node_size();
    }
    REQUIRE(caret > 0);
    Selection sel = text_selection(doc.get(), caret);
    StateRef st = state_create({.schema = s, .doc = doc.get(), .selection = &sel, .plugins = plugins.slice()});
    REQUIRE(st);
    f64 fixture_us = bench_command(st, sink_list_item(), runs, &clock);
    // One bullet list of n items.
    u32 n = IW_DEBUG ? 5000 : 100000;
    const NodeType* para = s->node_type("paragraph");
    const NodeType* item = s->node_type("list_item");
    Array<NodeRef> items;
    Array<const Node*> raw;
    items.reserve(n);
    for (u32 i = 0; i < n; i++) {
      char buf[32];
      i32 len = snprintf(buf, sizeof buf, "item %u", i);
      NodeRef t = text_node(s, Str(buf, (usize)len));
      NodeRef p = para->create_with(nullptr, t.get());
      items.push(item->create_with(nullptr, p.get()));
      raw.push(items.last().get());
    }
    Fragment content = Fragment::from_array(raw.slice());
    NodeRef list = s->node_type("bullet_list")->create(nullptr, &content);
    NodeRef big = s->top_node_type->create_with(nullptr, list.get());
    i32 mid_item = 1 + content.offset_at((i32)n / 2) + 2;
    Selection in_mid = text_selection(big.get(), mid_item);
    StateRef bst = state_create({.schema = s, .doc = big.get(), .selection = &in_mid, .plugins = plugins.slice()});
    REQUIRE(bst);
    f64 list_us = bench_command(bst, sink_list_item(), runs, &clock);
    f64 lift_us = bench_command(bst, lift_list_item(), runs, &clock);
    bench("list indent: %u-block document %.1f us; middle of a %u-item list: indent %.1f us, outdent %.1f us (commands with "
          "state apply and history)",
          blocks, fixture_us, n, list_us, lift_us);
  }
}

// Allocations per keystroke on the typing path (input rules, transaction, steps, plugins, history):
// the rewrite of the model may add none (#176). Heap: heap_alloc_count (this thread's C heap
// calls); model: mem_stats().allocs (the model allocator). Printed with -v.
TEST(model_bench_keystroke_allocations) {
  real_schema();
  const Schema* s = real_schema();
  String text = fixture_json(200);
  NodeRef d = node_from_json_text(s, text.str());
  REQUIRE(d);
  Array<PluginRef> plugins;
  real_plugins(plugins);
  Selection at = text_selection(d.get(), middle(d.get()));
  StateRef st = state_create({.schema = s, .doc = d.get(), .selection = &at, .plugins = plugins.slice()});
  REQUIRE(st);
  TestView view(st);
  view.now = 1000;
  const Str word = "word ";
  u32 typed = 0;
  auto keystroke = [&] {
    Str ch = sub(word, typed++ % word.len(), 1);
    view.now += 20;
    i32 from = view.state->selection.from(), to = view.state->selection.to();
    if (!dispatch_text_input(view, from, to, ch)) {
      Transaction tr = view.state->tr();
      tr.insert_text(ch);
      tr.set_meta_ptr(&kMetaUiEvent, "input");
      view.dispatch(&view, tr);
    }
  };
  for (u32 i = 0; i < 50; i++) keystroke();
  const u32 n = 200;
  u64 heap0 = heap_alloc_count(), model0 = mem_stats().allocs;
  for (u32 i = 0; i < n; i++) keystroke();
  u64 heap1 = heap_alloc_count(), model1 = mem_stats().allocs;
  EXPECT(view.state->doc->content_size() == d->content_size() + 250);
  bench(
      "typing: %.2f heap and %.2f model allocations per keystroke (%u keystrokes of \"word \" after 50 more, every plugin, history)",
      (f64)(heap1 - heap0) / n, (f64)(model1 - model0) / n, n);
}

}  // namespace iw::test_model
