// model: undo history, markdown shortcuts (port of plugins/md-shortcuts/test/md-shortcuts.test.ts) and
// JSON serialization.
#include "model_plugins.h"

namespace iw::test_model {

using namespace iw::test;

// ------------------------------------------------------------------------------------------
// History

struct HistoryHarness {
  StateRef state;
  explicit HistoryHarness(const HistoryOptions& options = {}, PluginRef extra = PluginRef()) {
    static const NodeSpec nodes[] = {
        {.name = "doc", .content = "paragraph+"},
        {.name = "paragraph", .content = "text*"},
        {.name = "text"},
    };
    PluginSpec spec{.name = "schema"};
    spec.schema.nodes = {nodes, IW_COUNT(nodes)};
    PluginRef plugins[] = {plugin_create(spec), history_plugin(options), move(extra)};
    state = state_create({.plugins = {plugins, plugins[2] ? 3u : 2u}});
    IW_CHECK(state);
  }
  bool run(const Command& cmd) {
    StateRef* out = &state;
    DispatchFn dispatch = [out](Transaction& tr) { *out = (*out)->apply(tr); };
    return cmd(*state, &dispatch);
  }
  void type(Str text, u64 time) {
    Transaction tr = state->tr();
    tr.insert_text(text);
    tr.set_time(time);
    state = state->apply(tr);
  }
  // A change kept out of the history, as a collaborator's edit is.
  void remote_insert(Str text, i32 pos) {
    Transaction tr = state->tr();
    tr.insert_text(text, pos);
    tr.set_meta(&kMetaAddToHistory, 0);
    state = state->apply(tr);
  }
  String text() const { return state->doc->text_content(); }
};

TEST(model_history_groups_and_splits_by_time) {
  MODEL_LEAK_CHECK();
  HistoryHarness h;
  h.type("a", 1000);
  h.type("b", 1100);
  h.type("c", 1200);
  EXPECT_EQ(undo_depth(*h.state), 1u);
  h.type("d", 3000);
  EXPECT_EQ(undo_depth(*h.state), 2u);
  h.run(undo());
  EXPECT_EQ(h.text().str(), "abc");
  EXPECT_EQ(h.state->selection.from(), 4);
  h.run(undo());
  EXPECT_EQ(h.text().str(), "");
  EXPECT(!h.run(undo()));
  EXPECT_EQ(redo_depth(*h.state), 2u);
  h.run(redo());
  EXPECT_EQ(h.text().str(), "abc");
  h.run(redo());
  EXPECT_EQ(h.text().str(), "abcd");
  EXPECT(!h.run(redo()));
}

TEST(model_history_maps_over_remote_edits) {
  MODEL_LEAK_CHECK();
  HistoryHarness h;
  h.type("abc", 1000);
  h.type("d", 3000);
  h.run(undo());
  Transaction tr = h.state->tr();
  tr.insert_text("X", 1);
  tr.set_meta(&kMetaAddToHistory, 0);
  h.state = h.state->apply(tr);
  EXPECT_EQ(h.text().str(), "Xabc");
  h.run(redo());
  EXPECT_EQ(h.text().str(), "Xabcd");
  EXPECT(h.state->selection.from() <= h.state->doc->content_size());
  h.run(undo());
  h.run(undo());
  EXPECT_EQ(h.text().str(), "X");  // the remote edit survives undo
}

TEST(model_history_depth_limit_and_close) {
  MODEL_LEAK_CHECK();
  HistoryHarness h({.depth = 50});
  for (u32 i = 0; i < 500; i++) h.type("x", (u64)(i + 1) * 1000);
  EXPECT(undo_depth(*h.state) <= 50 + 20);
  EXPECT(undo_depth(*h.state) >= 50);
  // close_history starts a new event even for adjacent, quick changes.
  HistoryHarness c;
  c.type("a", 1000);
  Transaction tr = c.state->tr();
  tr.insert_text("b");
  tr.set_time(1010);
  close_history(tr);
  c.state = c.state->apply(tr);
  EXPECT_EQ(undo_depth(*c.state), 2u);
  // An IME composition is one event however long it takes.
  HistoryHarness ime;
  for (u32 i = 0; i < 5; i++) {
    Transaction t = ime.state->tr();
    t.insert_text("k");
    t.set_time(1000 + (u64)i * 5000);
    t.set_meta(&kMetaComposition, 7);
    ime.state = ime.state->apply(t);
  }
  EXPECT_EQ(undo_depth(*ime.state), 1u);
}

TEST(model_history_selection_restored_and_multi_cursor) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("one"), p("two"));
  Selection cs[] = {text_selection(d.get(), 4), text_selection(d.get(), 9)};
  Selection sel = multi_selection({cs, 2}, 1);
  PluginRef hist = history_plugin();
  StateRef st = make_state(d, {&hist, 1}, &sel);
  Transaction tr = st->tr();
  tr.insert_text("!");
  tr.set_time(1000);
  st = st->apply(tr);
  EXPECT_EQ(st->doc->text_between(0, st->doc->content_size(), "|").str(), "one!|two!");
  StateRef undone = exec(undo(), st).state;
  EXPECT_DOC(undone->doc, d);
  REQUIRE(undone->selection.is_multi());
  EXPECT_HEADS(undone, 4, 9);
  EXPECT_EQ(undone->selection.primary(), 1u);
  StateRef redone = exec(redo(), undone).state;
  EXPECT(redone->doc->eq(st->doc.get()));
  EXPECT_HEADS(redone, 5, 11);
}

static bool history_shares_item_buffer(const EditorState& a, const EditorState& b);
static u32 history_capacity(const EditorState& state);

TEST(model_history_bench_typing_stays_linear) {
  u32 n = IW_DEBUG ? 2000 : 20000;
  HistoryHarness h({.depth = n});  // a growing history, not a window capped at 100 events
  u64 t0 = time_ns();
  u32 capacity = 0;
  u64 relocated = 0;
  for (u32 i = 0; i < n; i++) {
    StateRef previous = h.state;
    h.type("x", (u64)(i + 1) * 1000);
    // The append grows the shared buffer, rather than copying all prior events for each key.
    if (i >= 2) EXPECT(history_shares_item_buffer(*previous, *h.state));
    u32 next = history_capacity(*h.state);
    if (next != capacity) relocated += i ? i - 1 : 0;
    capacity = next;
  }
  f64 ms = (f64)(time_ns() - t0) / 1e6;
  EXPECT_EQ(undo_depth(*h.state), n);
  EXPECT_EQ(history_memory(*h.state).items, n);
  EXPECTF(relocated <= 4ull * n, "%llu prior items at backing array growth for %u appends", (unsigned long long)relocated, n);
  bench("history: %u undoable transactions (separate events) %.1f ms, %.2f us each", n, ms, ms * 1000 / n);
  HistoryHarness g;
  t0 = time_ns();
  for (u32 i = 0; i < n; i++) g.type("x", 1000 + i);  // one growing event (merged steps)
  ms = (f64)(time_ns() - t0) / 1e6;
  bench("history: %u merged keystrokes %.1f ms, %.2f us each, undo depth %u", n, ms, ms * 1000 / n, undo_depth(*g.state));
  EXPECT_EQ(undo_depth(*g.state), 1u);
}

TEST(model_history_undo_keeps_remote_edit_between_steps_of_one_event) {
  MODEL_LEAK_CHECK();
  HistoryHarness h;
  h.type("a", 1000);
  h.remote_insert("X", 1);
  h.type("b", 1100);
  EXPECT_EQ(h.text().str(), "Xab");
  EXPECT_EQ(undo_depth(*h.state), 1u);
  h.run(undo());
  EXPECT_EQ(h.text().str(), "X");
  EXPECT_EQ(undo_depth(*h.state), 0u);
}

// Bug 1 (#176): undoing a merged typing event across remote edits splits the pure deletion around
// remote insertions/replacements so remote text is preserved and redo restores exact local text.
TEST(model_history_undo_keeps_remote_text_inside_merged_event) {
  MODEL_LEAK_CHECK();
  // 1. Single remote insertion inside merged "abcd" + redo/undo round-trip.
  {
    HistoryHarness h;
    const Str keys[] = {"a", "b", "c", "d"};
    for (u32 i = 0; i < 4; i++) h.type(keys[i], 1000 + (u64)i * 100);
    EXPECT_EQ(undo_depth(*h.state), 1u);
    h.remote_insert("X", 3);
    EXPECT_EQ(h.text().str(), "abXcd");
    h.run(undo());
    EXPECT_EQ(h.text().str(), "X");
    EXPECT_EQ(undo_depth(*h.state), 0u);
    EXPECT_EQ(redo_depth(*h.state), 1u);
    h.run(redo());
    EXPECT_EQ(h.text().str(), "abXcd");
    EXPECT_EQ(undo_depth(*h.state), 1u);
    h.run(undo());
    EXPECT_EQ(h.text().str(), "X");
  }
  // 2. Multiple remote insertions inside one merged typing run.
  {
    HistoryHarness h;
    const Str keys[] = {"a", "b", "c", "d"};
    for (u32 i = 0; i < 4; i++) h.type(keys[i], 1000 + (u64)i * 100);
    h.remote_insert("X", 2);  // "aXbcd"
    h.remote_insert("Y", 5);  // "aXbcYd"
    EXPECT_EQ(h.text().str(), "aXbcYd");
    h.run(undo());
    EXPECT_EQ(h.text().str(), "XY");
    h.run(redo());
    EXPECT_EQ(h.text().str(), "aXbcYd");
  }
  // 3. Remote replacement / deletion overlapping parts of the merged run.
  auto remote_replace = [](HistoryHarness& h, i32 from, i32 to, Str text) {
    Transaction tr = h.state->tr();
    if (text.len()) tr.insert_text(text, from, to);
    else tr.delete_(from, to);
    tr.set_meta(&kMetaAddToHistory, 0);
    h.state = h.state->apply(tr);
  };
  {
    HistoryHarness h;
    for (u32 i = 0; i < 4; i++) h.type(sub("abcd", i, 1), 1000 + (u64)i * 100);
    remote_replace(h, 2, 3, "Y");  // middle: "aYcd"
    EXPECT_EQ(h.text().str(), "aYcd");
    h.run(undo());
    EXPECT_EQ(h.text().str(), "Y");
    h.run(redo());
    EXPECT_EQ(h.text().str(), "aYcd");
  }
  {
    HistoryHarness h;
    for (u32 i = 0; i < 4; i++) h.type(sub("abcd", i, 1), 1000 + (u64)i * 100);
    remote_replace(h, 1, 3, "Y");  // left boundary: "Ycd"
    h.run(undo());
    EXPECT_EQ(h.text().str(), "Y");
  }
  {
    HistoryHarness h;
    for (u32 i = 0; i < 4; i++) h.type(sub("abcd", i, 1), 1000 + (u64)i * 100);
    remote_replace(h, 3, 5, "Y");  // right boundary: "abY"
    h.run(undo());
    EXPECT_EQ(h.text().str(), "Y");
  }
  {
    HistoryHarness h;
    for (u32 i = 0; i < 4; i++) h.type(sub("abcd", i, 1), 1000 + (u64)i * 100);
    remote_replace(h, 1, 5, "Y");  // full replacement: "Y"
    h.run(undo());
    EXPECT_EQ(h.text().str(), "Y");
  }
  {
    HistoryHarness h;
    for (u32 i = 0; i < 4; i++) h.type(sub("abcd", i, 1), 1000 + (u64)i * 100);
    remote_replace(h, 2, 3, "");  // pure remote deletion: "acd"
    h.run(undo());
    EXPECT_EQ(h.text().str(), "");
    h.run(redo());
    EXPECT_EQ(h.text().str(), "acd");
  }
  // 4. Mirror recovery: an undone local deletion inside Event 1 still reverts with Event 1.
  {
    HistoryHarness h;
    for (u32 i = 0; i < 4; i++) h.type(sub("abcd", i, 1), 1000 + (u64)i * 100);
    Transaction del = h.state->tr();
    del.delete_(2, 4);  // "ad" (new event via time gap)
    del.set_time(5000);
    h.state = h.state->apply(del);
    EXPECT_EQ(undo_depth(*h.state), 2u);
    h.remote_insert("Z", 1);  // "Zad"
    h.run(undo());            // reverts Event 2 -> "Zabcd"
    EXPECT_EQ(h.text().str(), "Zabcd");
    h.run(undo());            // reverts Event 1 -> "Z"
    EXPECT_EQ(h.text().str(), "Z");
    h.run(redo());
    EXPECT_EQ(h.text().str(), "Zabcd");
  }
  // 5. Non-empty replacement inverse stays on standard Step::map.
  {
    HistoryHarness h;
    h.remote_insert("old", 1);
    Transaction rep = h.state->tr();
    rep.insert_text("new", 1, 4);
    rep.set_time(1000);
    h.state = h.state->apply(rep);
    EXPECT_EQ(h.text().str(), "new");
    h.remote_insert("X", 2);  // "nXew"
    h.run(undo());
    EXPECT_EQ(h.text().str(), "old");
  }
  // 6. Remote paragraph split inside a merged typing run leaves the split intact.
  {
    HistoryHarness h;
    for (u32 i = 0; i < 4; i++) h.type(sub("abcd", i, 1), 1000 + (u64)i * 100);
    Transaction split = h.state->tr();
    split.split(3);
    split.set_meta(&kMetaAddToHistory, 0);
    h.state = h.state->apply(split);
    REQUIRE(h.state->doc->child_count() == 2);
    EXPECT_EQ(h.state->doc->child(0)->text_content().str(), "ab");
    EXPECT_EQ(h.state->doc->child(1)->text_content().str(), "cd");
    h.run(undo());
    REQUIRE(h.state->doc->child_count() == 2);
    EXPECT_EQ(h.state->doc->child(0)->text_content().str(), "");
    EXPECT_EQ(h.state->doc->child(1)->text_content().str(), "");
    h.run(redo());
    REQUIRE(h.state->doc->child_count() == 2);
    EXPECT_EQ(h.state->doc->child(0)->text_content().str(), "ab");
    EXPECT_EQ(h.state->doc->child(1)->text_content().str(), "cd");
  }
  // 7. Full-range mirror hibernation (entire Event 1 deleted by Event 2, remote edit, undo both).
  {
    HistoryHarness h;
    h.type("a", 1000);
    h.type("b", 1100);
    Transaction del = h.state->tr();
    del.delete_(1, 3);  // "" (entire Event 1 hibernates)
    del.set_time(5000);
    h.state = h.state->apply(del);
    h.remote_insert("Z", 1);  // "Z"
    h.run(undo());            // restores "ab" -> "Zab"
    EXPECT_EQ(h.text().str(), "Zab");
    h.run(undo());            // removes "ab" -> "Z"
    EXPECT_EQ(h.text().str(), "Z");
    h.run(redo());
    EXPECT_EQ(h.text().str(), "Zab");
  }
  // 8. Nested older Event 0 undone after Event 1 split-undoes around remote text, plus remote
  //    edit between split-undo and redo.
  {
    HistoryHarness h;
    for (u32 i = 0; i < 5; i++) h.type(sub("hello", i, 1), 1000 + (u64)i * 100);
    Transaction ins = h.state->tr();
    ins.insert_text("abcd", 3);  // "heabcdllo"
    ins.set_time(5000);
    h.state = h.state->apply(ins);
    h.remote_insert("X", 5);     // "heabXcdllo"
    h.run(undo());               // Event 1 split-undoes -> "heXllo"
    EXPECT_EQ(h.text().str(), "heXllo");
    h.run(undo());               // Event 0 split-undoes -> "X"
    EXPECT_EQ(h.text().str(), "X");
    h.remote_insert("Q", 2);     // "XQ"
    h.run(redo());               // redo Event 0 -> "heXQllo"
    EXPECT_EQ(h.text().str(), "heXQllo");
    h.run(redo());               // redo Event 1 -> "heabXQcdllo"
    EXPECT_EQ(h.text().str(), "heabXQcdllo");
  }
  // 9. Unbalanced split of a block-level pure deletion falls back cleanly to standard Step::map.
  {
    HistoryHarness h;
    h.remote_insert("keep", 1);
    const Schema* s = h.state->schema();
    NodeRef text = text_node(s, "ab");
    NodeRef para = s->node_type("paragraph")->create_with(nullptr, text.get());
    Transaction ins = h.state->tr();
    ins.step(replace_step(0, 0, DocSlice{Fragment::from_node(para.get()), 0, 0}));
    ins.set_time(1000);
    h.state = h.state->apply(ins);
    REQUIRE(h.state->doc->child_count() == 2);
    h.remote_insert("X", 2);  // p("aXb"), p("keep")
    EXPECT_EQ(h.state->doc->child(0)->text_content().str(), "aXb");
    h.run(undo());            // unbalanced [0, 2) + [3, 5) -> falls back to deleting whole inserted p
    REQUIRE(h.state->doc->child_count() == 1);
    EXPECT_EQ(h.state->doc->child(0)->text_content().str(), "keep");
  }
}

// MS4.4: Attr / AddNodeMark / RemoveNodeMark survive a remote insert right before the node.
TEST(model_history_remote_insert_before_checked_item_keeps_its_undo) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("a"), tl(ti(false, p("<a>x")))));
    EXPECT(ed.key(Key::Enter, kModKey));
    EXPECT_DOC(ed.doc(), doc(p("a"), tl(ti(true, p("x")))));
    Transaction remote = ed.state->tr();
    remote.insert_text("Z", 4);
    remote.set_meta(&kMetaAddToHistory, 0);
    Step mapped = attr_step(4, "checked", true).map(remote.mapping);
    REQUIRE(mapped);
    EXPECT_EQ(mapped.d->from, 9);
    ed.state = ed.state->apply(remote);
    EXPECT_DOC(ed.doc(), doc(p("a"), tl(ti(false, p("Z")), ti(true, p("x")))));
    EXPECT(ed.run(undo()));
    EXPECT_DOC(ed.doc(), doc(p("a"), tl(ti(false, p("Z")), ti(false, p("x")))));
    EXPECT_EQ(undo_depth(*ed.state), 0u);
    EXPECT_EQ(redo_depth(*ed.state), 1u);
    EXPECT(ed.run(redo()));
    EXPECT_DOC(ed.doc(), doc(p("a"), tl(ti(false, p("Z")), ti(true, p("x")))));
  }
  {
    Editor ed(doc(p("a"), tl(ti(false, p("<a>x")))));
    EXPECT(ed.key(Key::Enter, kModKey));
    Transaction remote = ed.state->tr();
    remote.insert_text("Z", 9);
    remote.set_meta(&kMetaAddToHistory, 0);
    EXPECT(attr_step(4, "checked", true).map(remote.mapping));
    ed.state = ed.state->apply(remote);
    EXPECT_DOC(ed.doc(), doc(p("a"), tl(ti(true, p("x")), ti(false, p("Z")))));
    EXPECT(ed.run(undo()));
    EXPECT_DOC(ed.doc(), doc(p("a"), tl(ti(false, p("x")), ti(false, p("Z")))));
    EXPECT_EQ(undo_depth(*ed.state), 0u);
    EXPECT_EQ(redo_depth(*ed.state), 1u);
  }
  // Boundary matrix for Attr, AddNodeMark, and RemoveNodeMark.
  const Step steps[] = {
      attr_step(4, "checked", true),
      add_node_mark_step(4, mt("strong")->instance),
      remove_node_mark_step(4, mt("strong")->instance),
  };
  for (const Step& st : steps) {
    Mapping ins_at;
    ins_at.append_map(StepMap::make(4, 0, 5));
    Step m1 = st.map(ins_at);
    REQUIRE(m1);
    EXPECT_EQ(m1.d->from, 9);

    Mapping del_before;
    del_before.append_map(StepMap::make(2, 2, 0));
    Step m2 = st.map(del_before);
    REQUIRE(m2);
    EXPECT_EQ(m2.d->from, 2);

    Mapping del_from;
    del_from.append_map(StepMap::make(4, 5, 0));
    EXPECT(!st.map(del_from));

    Mapping del_across;
    del_across.append_map(StepMap::make(3, 3, 0));
    EXPECT(!st.map(del_across));
  }
}

TEST(model_history_redo_cleared_by_new_edit) {
  MODEL_LEAK_CHECK();
  HistoryHarness h;
  h.type("a", 1000);
  h.run(undo());
  EXPECT_EQ(redo_depth(*h.state), 1u);
  h.type("b", 3000);
  EXPECT_EQ(redo_depth(*h.state), 0u);
  EXPECT(!h.run(redo()));
  EXPECT_EQ(h.text().str(), "b");
}

TEST(model_history_appended_transaction_joins_undo_event) {
  MODEL_LEAK_CHECK();
  // Appends "!" to a paragraph that reads "a".
  PluginSpec bang{.name = "bang"};
  bang.append_transaction = [](const Plugin*, Slice<const Transaction* const>, const EditorState&, const EditorState& state,
                               Transaction* out) {
    if (state.doc->text_content().str() != Str("a")) return false;
    *out = state.tr();
    out->insert_text("!", state.doc->content_size() - 1);
    return true;
  };
  HistoryHarness h({}, plugin_create(bang));
  h.type("a", 1000);
  EXPECT_EQ(h.text().str(), "a!");
  EXPECT_EQ(undo_depth(*h.state), 1u);
  h.run(undo());
  EXPECT_EQ(h.text().str(), "");
  EXPECT_EQ(undo_depth(*h.state), 0u);
}

TEST(model_history_appended_transaction_keeps_root_time) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  // Test synthetic timestamps far below and far above typical host monotonic uptime: a paste
  // that triggers fix_tables (an appended transaction) must keep the root transaction's time so
  // later grouping depends only on tr.time and never on host uptime.
  Tagged bad = table(trow(td(p("a")), td(p("b"))), trow(td(p("c"))));
  Tagged repaired = doc(table(trow(td(p("a")), td(p("b"))), trow(td(p("c")), td(p()))));
  Tagged repaired_y = doc(table(trow(td(p("ay")), td(p("b"))), trow(td(p("c")), td(p()))));
  DocSlice paste_slice{Fragment::from_node(bad.get()), 0, 0};
  const u64 bases[] = {5000ull, 500000000000ull};
  for (u64 base : bases) {
    // Touching edit +2000 ms later must start a new undo event.
    {
      Tagged d = doc(p("<a>"));
      Editor ed(d);
      Transaction tr = ed.state->tr();
      tr.replace_selection(paste_slice);
      tr.set_meta_ptr(&kMetaUiEvent, "paste");
      tr.set_time(base);
      ApplyResult r = ed.state->apply_transaction(move(tr));
      REQUIRE(r.transactions.len >= 2);
      EXPECT_EQ(r.transactions[1]->time, base);
      ed.state = r.state;
      EXPECT_DOC(ed.doc(), repaired);
      EXPECT_EQ(undo_depth(*ed.state), 1u);

      Transaction tr2 = ed.state->tr();
      tr2.insert_text("y", 5);
      tr2.set_time(base + 2000);
      ed.state = ed.state->apply(tr2);
      EXPECT_DOC(ed.doc(), repaired_y);
      EXPECT_EQ(undo_depth(*ed.state), 2u);
      EXPECT(ed.run(undo()));
      EXPECT_DOC(ed.doc(), repaired);
      EXPECT_EQ(undo_depth(*ed.state), 1u);
      EXPECT(ed.run(undo()));
      EXPECT_DOC(ed.doc(), d);
      EXPECT_EQ(undo_depth(*ed.state), 0u);
    }
    // Touching edit +100 ms later must join the same undo event.
    {
      Tagged d = doc(p("<a>"));
      Editor ed(d);
      Transaction tr = ed.state->tr();
      tr.replace_selection(paste_slice);
      tr.set_meta_ptr(&kMetaUiEvent, "paste");
      tr.set_time(base);
      ed.state = ed.state->apply(tr);
      EXPECT_DOC(ed.doc(), repaired);
      EXPECT_EQ(undo_depth(*ed.state), 1u);

      Transaction tr2 = ed.state->tr();
      tr2.insert_text("y", 5);
      tr2.set_time(base + 100);
      ed.state = ed.state->apply(tr2);
      EXPECT_DOC(ed.doc(), repaired_y);
      EXPECT_EQ(undo_depth(*ed.state), 1u);
      EXPECT(ed.run(undo()));
      EXPECT_DOC(ed.doc(), d);
      EXPECT_EQ(undo_depth(*ed.state), 0u);
    }
  }
  // An appended change on a step-less root transaction must not advance last.time either.
  {
    static const PluginKey kPoke{"poke"};
    PluginSpec poke{.name = "poke"};
    poke.append_transaction = [](const Plugin*, Slice<const Transaction* const> trs, const EditorState&, const EditorState& state,
                                 Transaction* out) {
      if (!trs.len || !trs[0]->meta_num(&kPoke)) return false;
      *out = state.tr();
      out->insert_text("!", state.doc->content_size() - 1);
      return true;
    };
    HistoryHarness h({}, plugin_create(poke));
    h.type("a", 1000);
    EXPECT_EQ(undo_depth(*h.state), 1u);
    Transaction sel = h.state->tr();
    sel.set_meta(&kPoke, 1);
    sel.set_time(5000);
    h.state = h.state->apply(sel);
    EXPECT_EQ(h.text().str(), "a!");
    EXPECT_EQ(undo_depth(*h.state), 1u);
    Transaction tr2 = h.state->tr();
    tr2.insert_text("b", 2);
    tr2.set_time(5100);
    h.state = h.state->apply(tr2);
    EXPECT_EQ(undo_depth(*h.state), 2u);
    EXPECT(h.run(undo()));
    EXPECT_EQ(h.text().str(), "a!");
  }
}

TEST(model_history_change_appended_to_undo_is_redone_with_it) {
  MODEL_LEAK_CHECK();
  // Fills an emptied paragraph with "~".
  PluginSpec fill{.name = "fill"};
  fill.append_transaction = [](const Plugin*, Slice<const Transaction* const>, const EditorState&, const EditorState& state,
                               Transaction* out) {
    if (state.doc->text_content().len()) return false;
    *out = state.tr();
    out->insert_text("~", 1);
    return true;
  };
  HistoryHarness h({}, plugin_create(fill));
  h.type("a", 1000);
  h.run(undo());
  EXPECT_EQ(h.text().str(), "~");
  EXPECT_EQ(undo_depth(*h.state), 0u);
  EXPECT_EQ(redo_depth(*h.state), 1u);
  h.run(redo());
  EXPECT_EQ(h.text().str(), "a");
  EXPECT_EQ(undo_depth(*h.state), 1u);
  EXPECT_EQ(redo_depth(*h.state), 0u);
}

TEST(model_history_change_appended_to_redo_is_undone_with_it) {
  MODEL_LEAK_CHECK();
  // Appends "!" to a paragraph that reads "ba".
  PluginSpec bang{.name = "bang"};
  bang.append_transaction = [](const Plugin*, Slice<const Transaction* const>, const EditorState&, const EditorState& state,
                               Transaction* out) {
    if (state.doc->text_content().str() != Str("ba")) return false;
    *out = state.tr();
    out->insert_text("!", state.doc->content_size() - 1);
    return true;
  };
  HistoryHarness h({}, plugin_create(bang));
  h.type("a", 1000);
  h.run(undo());
  h.remote_insert("b", 1);
  h.run(redo());  // "a" lands after the remote "b"
  EXPECT_EQ(h.text().str(), "ba!");
  EXPECT_EQ(undo_depth(*h.state), 1u);
  h.run(undo());
  EXPECT_EQ(h.text().str(), "b");
  h.run(redo());
  EXPECT_EQ(h.text().str(), "ba!");
}

TEST(model_history_selection_bookmark_mapped_over_remote_edit) {
  MODEL_LEAK_CHECK();
  HistoryHarness h;
  h.type("a", 1000);
  h.remote_insert("X", 1);
  h.run(undo());
  EXPECT_EQ(h.text().str(), "X");
  EXPECT(h.state->selection.empty());
  EXPECT_EQ(h.state->selection.from(), 2);
}

// Undoing a deletion that a remote edit followed re-inserts the text through the remote change,
// and the older event still finds its own text inside the restored range.
TEST(model_history_undo_finds_text_restored_by_rebased_undo) {
  MODEL_LEAK_CHECK();
  HistoryHarness h;
  h.remote_insert("abcdef", 1);
  Transaction tr = h.state->tr();
  tr.insert_text("X", 4);
  tr.set_time(1000);
  h.state = h.state->apply(tr);
  Transaction del = h.state->tr();
  REQUIRE(del.delete_(2, 7));
  del.set_time(9000);
  h.state = h.state->apply(del);
  h.remote_insert("R", 1);
  EXPECT_EQ(h.text().str(), "Raf");
  EXPECT_EQ(undo_depth(*h.state), 2u);
  h.run(undo());
  EXPECT_EQ(h.text().str(), "RabcXdef");
  h.run(undo());
  EXPECT_EQ(h.text().str(), "Rabcdef");
  h.run(redo());
  EXPECT_EQ(h.text().str(), "RabcXdef");
  h.run(redo());
  EXPECT_EQ(h.text().str(), "Raf");
}

// Past depth + 20 events, the oldest events are dropped down to depth: of the letters a to z,
// one event each, the undo history keeps v to z.
TEST(model_history_trims_to_depth_past_the_overflow) {
  MODEL_LEAK_CHECK();
  HistoryHarness h({.depth = 5});
  Str letters = "abcdefghijklmnopqrstuvwxyz";
  for (u32 i = 0; i < 25; i++) h.type(sub(letters, i, 1), (u64)(i + 1) * 1000);
  EXPECT_EQ(undo_depth(*h.state), 25u);
  h.type("z", 26000);
  EXPECT_EQ(undo_depth(*h.state), 5u);
  EXPECT_EQ(h.text().str(), letters);
  for (u32 i = 0; i < 5; i++) EXPECT(h.run(undo()));
  EXPECT_EQ(h.text().str(), "abcdefghijklmnopqrstu");
  EXPECT(!h.run(undo()));
  EXPECT_EQ(h.text().str(), "abcdefghijklmnopqrstu");
  EXPECT_EQ(redo_depth(*h.state), 5u);
}

// A trim keeps the revert pairs among the events it keeps. Undoing the deletion maps its inverse
// over the remote "R" and pairs the inverse applied with the deletion; the trim at the 24th event
// keeps "X" and the two "q"s with that pair, through which undoing "X" still finds the "X".
TEST(model_history_trim_keeps_revert_pairs) {
  MODEL_LEAK_CHECK();
  HistoryHarness h({.depth = 3});
  u64 time = 0;
  auto edit = [&](Str text, i32 at) {
    Transaction tr = h.state->tr();
    tr.insert_text(text, at);
    tr.set_time(time += 1000);
    h.state = h.state->apply(tr);
  };
  auto end = [&] { return h.state->doc->content_size() - 1; };
  auto ps = [](Str head) {
    String s(head);
    for (u32 i = 0; i < 21; i++) s.append('p');
    return s;
  };
  h.remote_insert("abcdef", 1);
  for (u32 i = 0; i < 21; i++) edit("p", end());
  edit("X", 4);
  Transaction del = h.state->tr();
  REQUIRE(del.delete_(2, 7));
  del.set_time(time += 1000);
  h.state = h.state->apply(del);
  h.remote_insert("R", 1);
  EXPECT_EQ(h.text().str(), ps("Raf").str());
  EXPECT_EQ(undo_depth(*h.state), 23u);
  EXPECT(h.run(undo()));
  EXPECT_EQ(h.text().str(), ps("RabcXdef").str());
  edit("q", end());
  EXPECT_EQ(undo_depth(*h.state), 23u);
  edit("q", end());
  EXPECT_EQ(undo_depth(*h.state), 3u);
  for (u32 i = 0; i < 3; i++) EXPECT(h.run(undo()));
  EXPECT_EQ(h.text().str(), ps("Rabcdef").str());
  EXPECT(!h.run(undo()));
}

// Whether a change joins the newest undo event: "a" typed at the end of "xyz" at 1000 ms (in
// composition `before` when set), then "b" typed per row. Joined: one undo event after it, a new
// event: two. A change kept out of the history adds no event, and undo leaves it in place.
TEST(model_history_grouping_truth_table) {
  MODEL_LEAK_CHECK();
  auto edit = [](HistoryHarness& h, Str text, i32 at, u64 time, i64 composition, bool close = false, bool keep_out = false) {
    Transaction tr = h.state->tr();
    tr.insert_text(text, at);
    tr.set_time(time);
    if (composition >= 0) tr.set_meta(&kMetaComposition, composition);
    if (close) close_history(tr);
    if (keep_out) tr.set_meta(&kMetaAddToHistory, 0);
    h.state = h.state->apply(tr);
  };
  struct Row {
    const char* what;
    u64 time;
    i32 at;              // 5: right after "a"; 1: the start of the paragraph
    i64 before, during;  // composition ids (-1: none)
    bool close, keep_out;
    u32 events;
    Str undone;          // the text after one undo
  };
  const Row rows[] = {
      {"adjacent, 100 ms later", 1100, 5, -1, -1, false, false, 1, "xyz"},
      {"adjacent, 500 ms later", 1500, 5, -1, -1, false, false, 1, "xyz"},
      {"adjacent, 501 ms later", 1501, 5, -1, -1, false, false, 2, "xyza"},
      {"not adjacent, 100 ms later", 1100, 1, -1, -1, false, false, 2, "xyza"},
      {"after close_history", 1100, 5, -1, -1, true, false, 2, "xyza"},
      {"same composition, far and late", 9000, 1, 7, 7, false, false, 1, "xyz"},
      {"other composition, adjacent and quick", 1100, 5, 7, 8, false, false, 1, "xyz"},
      {"other composition, late", 9000, 5, 7, 8, false, false, 2, "xyza"},
      {"composition after none, late", 9000, 5, -1, 7, false, false, 2, "xyza"},
      {"kept out of the history", 1100, 5, -1, -1, false, true, 1, "xyzb"},
  };
  for (const Row& row : rows) {
    HistoryHarness h;
    h.remote_insert("xyz", 1);
    EXPECT_EQ(undo_depth(*h.state), 0u);
    edit(h, "a", 4, 1000, row.before);
    EXPECT_EQ(undo_depth(*h.state), 1u);
    edit(h, "b", row.at, row.time, row.during, row.close, row.keep_out);
    EXPECTF(undo_depth(*h.state) == row.events, "%s: %u events", row.what, undo_depth(*h.state));
    h.run(undo());
    EXPECTF(h.text().str() == row.undone, "%s: undo gives %s", row.what, h.text().c_str());
  }
  // The composition id outlives plain changes: "c", late and not adjacent, joins the event "a"
  // began in composition 7 because it is in composition 7 too.
  HistoryHarness h;
  h.remote_insert("xyz", 1);
  edit(h, "a", 4, 1000, 7);
  edit(h, "b", 5, 1100, -1);
  edit(h, "c", 1, 9000, 7);
  EXPECT_EQ(undo_depth(*h.state), 1u);
  h.run(undo());
  EXPECT_EQ(h.text().str(), "xyz");
}

// H1(a): undoing an excluding AddNodeMark keeps an empty StepMap so earlier Attr steps survive
// remote rebasing, NodeSelection stays a NodeSelection, and earlier pure deletions are not split.
TEST(model_history_add_node_mark_undo_rebase_attr_nodesel_and_deletion) {
  MODEL_LEAK_CHECK();
  auto run_cmd = [](StateRef& st, const Command& cmd) {
    StateRef* out = &st;
    DispatchFn dispatch = [out](Transaction& tr) { *out = (*out)->apply(tr); };
    return cmd(*st, &dispatch);
  };
  // 1. Earlier Attr + excluding AddNodeMark in one undo event, followed by remote insert.
  {
    Tagged d = doc(p("a", strong(em(img("https://a.test"))), "b"));
    StateRef st = with_plugin(d, history_plugin());
    Transaction tr = st->tr();
    REQUIRE(tr.set_node_attribute(2, "src", Value::string("https://b.test")));
    REQUIRE(tr.add_node_mark(2, mt("code")->instance));
    tr.set_time(1000);
    st = st->apply(tr);
    Transaction rem = st->tr();
    rem.insert_text("R", 1);
    rem.set_meta(&kMetaAddToHistory, 0);
    st = st->apply(rem);
    EXPECT(run_cmd(st, undo()));
    EXPECT_DOC(st->doc, doc(p("Ra", strong(em(img("https://a.test"))), "b")));
    EXPECT(run_cmd(st, redo()));
    EXPECT_DOC(st->doc, doc(p("Ra", code(img("https://b.test")), "b")));
  }
  // 2. NodeSelection on the marked node stays a NodeSelection across AddNodeMark's inverse.
  {
    Tagged d = doc(p("a", strong(em(img())), "b"));
    Step add = add_node_mark_step(2, mt("code")->instance);
    StepResult r = add.apply(d.get());
    REQUIRE(r.ok());
    Step inv = add.invert(d.get());
    REQUIRE(inv);
    Selection sel = node_selection(r.doc.get(), 2);
    StateRef st = make_state(r.doc.get(), {}, &sel);
    Transaction tr = st->tr();
    REQUIRE(tr.step(inv));
    EXPECT(tr.selection().is_node());
    EXPECT_EQ(tr.selection().from(), 2);
  }
  // 3. Earlier insertion (undo = pure deletion covering the node) is not split by AddNodeMark undo.
  {
    Tagged d0 = doc(p("x"));
    StateRef st = with_plugin(d0, history_plugin());
    Tagged chunk = p("a", strong(em(img())), "b");
    Transaction ins = st->tr();
    REQUIRE(ins.insert(1, chunk->content()));
    ins.set_time(1000);
    st = st->apply(ins);
    EXPECT_DOC(st->doc, doc(p("a", strong(em(img())), "bx")));
    Transaction mk = st->tr();
    REQUIRE(mk.add_node_mark(2, mt("code")->instance));
    mk.set_time(5000);
    st = st->apply(mk);
    Transaction rem = st->tr();
    rem.insert_text("R", 1);
    rem.set_meta(&kMetaAddToHistory, 0);
    st = st->apply(rem);
    EXPECT(run_cmd(st, undo()));
    EXPECT_DOC(st->doc, doc(p("Ra", strong(em(img())), "bx")));
    EXPECT(run_cmd(st, undo()));
    EXPECT_DOC(st->doc, doc(p("Rx")));
    EXPECT(run_cmd(st, redo()));
    EXPECT_DOC(st->doc, doc(p("Ra", strong(em(img())), "bx")));
    EXPECT(run_cmd(st, redo()));
    EXPECT_DOC(st->doc, doc(p("Ra", code(img()), "bx")));
  }
}

// H1(b): undoing an excluding AddNodeMark after a remote deletion of the leaf or non-leaf node
// drops the step instead of resurrecting the deleted node.
TEST(model_history_add_node_mark_undo_after_remote_delete_does_not_resurrect) {
  MODEL_LEAK_CHECK();
  auto run_cmd = [](StateRef& st, const Command& cmd) {
    StateRef* out = &st;
    DispatchFn dispatch = [out](Transaction& tr) { *out = (*out)->apply(tr); };
    return cmd(*st, &dispatch);
  };
  // Leaf node.
  {
    Tagged d = doc(p("a", strong(em(img())), "b"));
    StateRef st = with_plugin(d, history_plugin());
    Transaction mk = st->tr();
    REQUIRE(mk.add_node_mark(2, mt("code")->instance));
    mk.set_time(1000);
    st = st->apply(mk);
    Transaction rem = st->tr();
    REQUIRE(rem.delete_(2, 3));
    rem.set_meta(&kMetaAddToHistory, 0);
    st = st->apply(rem);
    EXPECT_DOC(st->doc, doc(p("ab")));
    run_cmd(st, undo());
    EXPECT_DOC(st->doc, doc(p("ab")));
  }
  // Non-leaf node.
  {
    Tagged d = doc(p("a", strong(em(mention("hi"))), "b"));
    i32 end = 2 + d->node_at(2)->node_size();
    StateRef st = with_plugin(d, history_plugin());
    Transaction mk = st->tr();
    REQUIRE(mk.add_node_mark(2, mt("code")->instance));
    mk.set_time(1000);
    st = st->apply(mk);
    Transaction rem = st->tr();
    REQUIRE(rem.delete_(2, end));
    rem.set_meta(&kMetaAddToHistory, 0);
    st = st->apply(rem);
    EXPECT_DOC(st->doc, doc(p("ab")));
    run_cmd(st, undo());
    EXPECT_DOC(st->doc, doc(p("ab")));
  }
}

// H1(c): concurrent remote Attr changes on a marked node survive both undo and redo of an
// excluding AddNodeMark.
TEST(model_history_add_node_mark_undo_redo_preserves_remote_attr) {
  MODEL_LEAK_CHECK();
  auto run_cmd = [](StateRef& st, const Command& cmd) {
    StateRef* out = &st;
    DispatchFn dispatch = [out](Transaction& tr) { *out = (*out)->apply(tr); };
    return cmd(*st, &dispatch);
  };
  // Leaf node.
  {
    Tagged d = doc(p("a", strong(em(img("https://a.test"))), "b"));
    StateRef st = with_plugin(d, history_plugin());
    Transaction mk = st->tr();
    REQUIRE(mk.add_node_mark(2, mt("code")->instance));
    mk.set_time(1000);
    st = st->apply(mk);
    Transaction rem = st->tr();
    REQUIRE(rem.set_node_attribute(2, "src", Value::string("https://b.test")));
    rem.set_meta(&kMetaAddToHistory, 0);
    st = st->apply(rem);
    EXPECT(run_cmd(st, undo()));
    EXPECT_DOC(st->doc, doc(p("a", strong(em(img("https://b.test"))), "b")));
    EXPECT(run_cmd(st, redo()));
    EXPECT_DOC(st->doc, doc(p("a", code(img("https://b.test")), "b")));
  }
  // Non-leaf node.
  {
    Tagged d = doc(p("a", strong(em(mention("alice"))), "b"));
    const MarkSet* orig_marks = d->node_at(2)->marks;
    StateRef st = with_plugin(d, history_plugin());
    Transaction mk = st->tr();
    REQUIRE(mk.add_node_mark(2, mt("code")->instance));
    mk.set_time(1000);
    st = st->apply(mk);
    const MarkSet* code_marks = st->doc->node_at(2)->marks;
    Transaction rem = st->tr();
    REQUIRE(rem.set_node_attribute(2, "id", Value::string("bob")));
    rem.set_meta(&kMetaAddToHistory, 0);
    st = st->apply(rem);
    EXPECT(run_cmd(st, undo()));
    const Node* undone = st->doc->node_at(2);
    REQUIRE(undone);
    EXPECT_EQ(undone->attr("id").str(), "bob");
    EXPECT(undone->marks == orig_marks);
    EXPECT(run_cmd(st, redo()));
    const Node* redone = st->doc->node_at(2);
    REQUIRE(redone);
    EXPECT_EQ(redone->attr("id").str(), "bob");
    EXPECT(redone->marks == code_marks);
  }
}

// H1(d): undoing an excluding AddNodeMark on a deletable = false node passes Configuration::guard.
TEST(model_history_add_node_mark_undo_allowed_on_undeletable_node) {
  MODEL_LEAK_CHECK();
  static const NodeSpec nodes[] = {
      {.name = "doc", .content = "paragraph+"},
      {.name = "paragraph", .content = "inline*", .group = "block"},
      {.name = "text", .group = "inline"},
      {.name = "chip", .group = "inline", .inline_ = true, .atomic = true, .deletable = false},
  };
  static const MarkSpec marks[] = {
      {.name = "strong"},
      {.name = "em"},
      {.name = "code", .excludes = "_", .code = true},
  };
  PluginSpec spec{.name = "schema"};
  spec.schema.nodes = {nodes, IW_COUNT(nodes)};
  spec.schema.marks = {marks, IW_COUNT(marks)};
  PluginRef plugins[] = {plugin_create(spec), history_plugin()};
  StateRef base = state_create({.plugins = {plugins, 2}});
  REQUIRE(base);
  const Schema* s = base->schema();
  MarkSetRef initial_marks =
      add_to_set(s->mark_type("em")->instance, add_to_set(s->mark_type("strong")->instance, nullptr).get());
  NodeRef a = text_node(s, "a"), b = text_node(s, "b");
  NodeRef chip = s->node_type("chip")->create(nullptr, nullptr, initial_marks.get());
  const Node* kids[] = {a.get(), chip.get(), b.get()};
  Fragment pf = Fragment::from_array({kids, 3});
  NodeRef para = s->node_type("paragraph")->create(nullptr, &pf);
  NodeRef d = s->top_node_type->create_with(nullptr, para.get());
  StateRef st = make_state(d.get(), {plugins, 2});
  Transaction mk = st->tr();
  REQUIRE(mk.add_node_mark(2, s->mark_type("code")->instance));
  mk.set_time(1000);
  st = st->apply(mk);
  EXPECT(st->doc->node_at(2)->marks != initial_marks.get());
  EXPECT(is_in_set(s->mark_type("code")->instance, st->doc->node_at(2)->marks));
  StateRef* out = &st;
  DispatchFn dispatch = [out](Transaction& tr) { *out = (*out)->apply(tr); };
  EXPECT(undo()(*st, &dispatch));
  EXPECT(st->doc->node_at(2)->marks == initial_marks.get());
  EXPECT(st->doc->eq(d.get()));
  // Uneditable containers still reject SetNodeMarks via Configuration::guard.
  {
    static const NodeSpec lock_nodes[] = {
        {.name = "doc", .content = "locked+"},
        {.name = "locked", .content = "inline*", .group = "block", .editable = false},
        {.name = "text", .group = "inline"},
        {.name = "chip", .group = "inline", .inline_ = true, .atomic = true},
    };
    PluginSpec lspec{.name = "schema"};
    lspec.schema.nodes = {lock_nodes, IW_COUNT(lock_nodes)};
    lspec.schema.marks = {marks, IW_COUNT(marks)};
    PluginRef lplug = plugin_create(lspec);
    StateRef lbase = state_create({.plugins = {&lplug, 1}});
    REQUIRE(lbase);
    const Schema* ls = lbase->schema();
    NodeRef lchip = ls->node_type("chip")->create();
    NodeRef locked = ls->node_type("locked")->create_with(nullptr, lchip.get());
    NodeRef ld = ls->top_node_type->create_with(nullptr, locked.get());
    StateRef lst = make_state(ld.get(), {&lplug, 1});
    MarkSetRef em_only = add_to_set(ls->mark_type("em")->instance, nullptr);
    Transaction tr = lst->tr();
    REQUIRE(tr.set_node_marks(1, em_only.get()));
    StateRef next = lst->apply(tr);
    EXPECT(next.get() == lst.get());
  }
}

// H1(e): the inverse of an excluding AddNodeMark never merges with adjacent typing Replace steps.
TEST(model_history_add_node_mark_inverse_does_not_merge_with_adjacent_typing) {
  MODEL_LEAK_CHECK();
  {
    Tagged d = doc(p("a", strong(em(img())), "b"));
    Step add = add_node_mark_step(2, mt("code")->instance);
    Step inv = add.invert(d.get());
    REQUIRE(inv);
    Step del_before = replace_step(1, 2, DocSlice());
    Step del_after = replace_step(3, 4, DocSlice());
    EXPECT(!inv.merge(del_before));
    EXPECT(!del_before.merge(inv));
    EXPECT(!inv.merge(del_after));
    EXPECT(!del_after.merge(inv));
  }
  {
    Tagged d = doc(p("a", strong(em(img("https://a.test"))), "b"));
    StateRef st = with_plugin(d, history_plugin());
    Transaction tr = st->tr();
    tr.insert_text("x", 2);
    REQUIRE(tr.add_node_mark(3, mt("code")->instance));
    tr.set_time(1000);
    st = st->apply(tr);
    Transaction rem = st->tr();
    REQUIRE(rem.set_node_attribute(3, "src", Value::string("https://b.test")));
    rem.set_meta(&kMetaAddToHistory, 0);
    st = st->apply(rem);
    StateRef* out = &st;
    DispatchFn dispatch = [out](Transaction& t) { *out = (*out)->apply(t); };
    EXPECT(undo()(*st, &dispatch));
    EXPECT_DOC(st->doc, doc(p("a", strong(em(img("https://b.test"))), "b")));
  }
  {
    Tagged d = doc(p("a", strong(em(img("https://a.test"))), "b"));
    StateRef st = with_plugin(d, history_plugin());
    Transaction tr = st->tr();
    tr.insert_text("x", 2);
    REQUIRE(tr.add_node_mark(3, mt("code")->instance));
    tr.set_time(1000);
    st = st->apply(tr);
    Transaction rem = st->tr();
    REQUIRE(rem.delete_(3, 4));
    rem.set_meta(&kMetaAddToHistory, 0);
    st = st->apply(rem);
    StateRef* out = &st;
    DispatchFn dispatch = [out](Transaction& t) { *out = (*out)->apply(t); };
    EXPECT(undo()(*st, &dispatch));
    EXPECT_DOC(st->doc, doc(p("ab")));
  }
}

// ------------------------------------------------------------------------------------------
// Markdown shortcuts

struct MdView : TestView {
  MdView() : TestView(make()) { now = 1000; }
  static StateRef make() {
    Array<PluginRef> plugins;
    real_plugins(plugins);
    String err;
    StateRef s = state_create({.plugins = plugins.slice()}, &err);
    if (!s) IW_PANIC("%s", err.c_str());
    return s;
  }
  void type(Str text) {
    for (usize i = 0; i < text.len();) {
      u32 cp;
      u32 n = utf8_decode(text.ptr + i, text.len() - i, &cp);
      Str ch = sub(text, i, n);
      i += n;
      now += 20;
      i32 from = state->selection.from(), to = state->selection.to();
      if (!dispatch_text_input(*this, from, to, ch)) {
        Transaction tr = state->tr();
        tr.insert_text(ch);
        dispatch(this, tr);
      }
    }
  }
  bool key(Key k, u8 mods = 0) {
    now += 20;
    return dispatch_key_down(*this, KeyEvent{k, mods});
  }
  const Node* first() const { return state->doc->first_child(); }
  String marked() const {
    String out;
    first()->for_each([&](const Node* child, i32, i32) {
      if (!child->is_text() || !set_count(child->marks)) return;
      for (u32 i = 0; i < child->marks->count; i++) {
        Str name = (*child->marks)[i]->type->name;
        out.appendf("%s%.*s", i ? "+" : "", (int)name.len(), name.ptr);
      }
      Str t = child->text();
      out.appendf(":%.*s ", (int)t.len(), t.ptr);
    });
    return out;
  }
};

TEST(model_md_shortcuts) {
  real_schema();
  MODEL_LEAK_CHECK();
  {
    MdView v;
    v.type("## Title");
    EXPECT_EQ(v.first()->type->name, "heading");
    EXPECT_EQ(v.first()->attr("level").number_or(0), 2.0);
    EXPECT_EQ(v.first()->text_content().str(), "Title");
  }
  {
    MdView v;
    v.type("####### x");
    EXPECT_EQ(v.first()->type->name, "paragraph");  // seven hashes is not a heading
  }
  {
    MdView v;
    v.type("a **bold** and *em* x*no* `code` ==hi== ~~s~~ ... ->");
    EXPECT_EQ(v.marked().str(), "strong:bold em:em code:code highlight:hi strike:s ");
    String text = v.first()->text_content();
    EXPECT(ends_with(text.str(), "\u2026 \u2192"));
    EXPECT(find(text.str(), "x*no*") >= 0);  // intraword asterisks are left alone
  }
  {
    MdView v;
    v.type("# ");
    EXPECT_EQ(v.first()->type->name, "heading");
    EXPECT(v.key(Key::Backspace));  // Backspace right after a rule undoes it
    EXPECT_EQ(v.first()->type->name, "paragraph");
    EXPECT_EQ(v.first()->text_content().str(), "# ");
  }
  {
    MdView v;
    v.type("abc");
    EXPECT(v.key(Key::Backspace));  // plain Backspace is not swallowed
    EXPECT_EQ(v.first()->text_content().str(), "ab");
  }
  {
    MdView v;
    v.type("hello");
    StateRef* out = &v.state;
    DispatchFn dispatch = [out](Transaction& tr) { *out = (*out)->apply(tr); };
    EXPECT(undo()(*v.state, &dispatch));
    EXPECT_EQ(v.state->doc->text_content().str(), "");  // typed text is undoable
  }
  {
    MdView v;
    v.type("> quote");
    EXPECT_EQ(v.first()->type->name, "blockquote");
    v.state = MdView::make();
    v.type("1. one");
    EXPECT_EQ(v.first()->type->name, "ordered_list");
    v.type("(c) 1/2 11/2");
    EXPECT(find(v.state->doc->text_content().str(), "\u00A9 \u00BD 11/2") >= 0);
  }
}

// ------------------------------------------------------------------------------------------
// JSON

static NodeRef parse_node(Str text, const char** err = nullptr) { return node_from_json_text(test_schema(), text, err); }

TEST(model_json_documents) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(h1("T"), p("a", strong("b"), mention("x")), ul(li(p(link("https://e.org", "l")))));
  String text = node_json(d.get());
  EXPECT_EQ(text.str(),
            "{\"type\":\"doc\",\"content\":[{\"type\":\"heading\",\"attrs\":{\"level\":1},\"content\":[{\"type\":\"text\",\"text\":\"T\"}]},"
            "{\"type\":\"paragraph\",\"content\":[{\"type\":\"text\",\"text\":\"a\"},{\"type\":\"text\",\"text\":\"b\",\"marks\":[{\"type\":"
            "\"strong\"}]},{\"type\":\"mention\",\"attrs\":{\"id\":\"x\"},\"content\":[{\"type\":\"text\",\"text\":\"@x\"}]}]},"
            "{\"type\":\"bullet_list\",\"content\":[{\"type\":\"list_item\",\"content\":[{\"type\":\"paragraph\",\"content\":[{\"type\":"
            "\"text\",\"text\":\"l\",\"marks\":[{\"type\":\"link\",\"attrs\":{\"href\":\"https://e.org\"}}]}]}]}]}]}");
  NodeRef back = parse_node(text.str());
  EXPECT_DOC(back, d);
  // Invalid input is rejected with a reason, never trusted.
  const Str bad[] = {
      "{\"type\":\"nope\"}",
      "{\"type\":\"doc\",\"content\":[{\"type\":\"text\",\"text\":\"loose\"}]}",
      "{\"type\":\"doc\",\"content\":[{\"type\":\"paragraph\",\"content\":[{\"type\":\"paragraph\"}]}]}",
      "{\"type\":\"doc\",\"content\":[{\"type\":\"paragraph\",\"content\":[{\"type\":\"text\",\"text\":\"\"}]}]}",
      "{\"type\":\"doc\",\"content\":[{\"type\":\"code_block\",\"content\":[{\"type\":\"text\",\"text\":\"x\",\"marks\":[{\"type\":\"strong\"}]}]}]}",
      "{\"type\":\"doc\",\"content\":[{\"type\":\"image\"}]}",
      "{\"type\":\"doc\",\"content\":[{\"type\":\"horizontal_rule\",\"content\":[{\"type\":\"text\",\"text\":\"x\"}]}]}",
      "{\"type\":\"doc\",\"content\":{}}",
      "{\"type\":\"doc\",\"content\":[{\"type\":\"paragraph\",\"marks\":[{\"type\":\"bold\"}]}]}",
      "{\"type\":\"doc\",\"content\":[]}",
      "[1,2]",
      "{\"type\":\"doc\",\"content\":[{\"type\":\"paragraph\"}]",
  };
  for (Str b : bad) {
    const char* err = nullptr;
    NodeRef n = parse_node(b, &err);
    EXPECTF(!n && err, "accepted %.*s", (int)b.len(), b.ptr);
  }
  // Unknown attributes are dropped; defaults fill the rest.
  NodeRef h = parse_node("{\"type\":\"doc\",\"content\":[{\"type\":\"heading\",\"attrs\":{\"x\":1}}]}");
  REQUIRE(h);
  EXPECT_EQ(h->first_child()->attr("level").number_or(0), 1.0);
}

TEST(model_json_steps_round_trip) {
  real_schema();
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("hello"), p("world"));
  Transform tr(d.get());
  NodeRef x = text_node(test_schema(), "x");
  tr.replace_with(1, 2, x.get());
  String text;
  json::Writer w{&text};
  step_to_json(w, tr.steps[0]);
  EXPECT_EQ(text.str(),
            "{\"step\":\"replace\",\"from\":1,\"to\":2,\"slice\":{\"content\":[{\"type\":\"text\",\"text\":\"x\"}]}}");
  // Every step kind made by random edits on the real schema survives JSON.
  Rng r{77};
  const Schema* s = real_schema();
  u32 checked = 0;
  for (u32 round = 0; round < (IW_DEBUG ? 60u : 200u); round++) {
    NodeRef doc0 = random_doc_for(s, r);
    Transform t(doc0.get());
    i32 size = doc0->content_size();
    i32 a = (i32)r.below((u32)size + 1), b = min(size, a + (i32)r.below(6));
    MarkRef em_mark = s->mark_type("em")->create();
    t.add_mark(a, b, em_mark.get());
    t.remove_mark(a, b, s->mark_type("strong"));
    t.delete_(min(a, t.doc->content_size()), min(b, t.doc->content_size()));
    NodeRef para = s->node_type("paragraph")->create();
    i32 at = min(a, t.doc->content_size());
    i32 ip;
    if (insert_point(t.doc.get(), at, para->type, &ip)) t.insert(ip, para.get());
    ResolvedPos rp = resolve(t.doc.get(), min(a, t.doc->content_size()));
    NodeRange range;
    Array<Wrapper> wrappers;
    if (block_range(rp, rp, &range) && find_wrapping(range, s->node_type("blockquote"), nullptr, wrappers)) t.wrap(range, wrappers.slice());
    t.set_doc_attribute("x", Value(1));
    for (u32 i = 0; i < t.steps.len; i++) {
      String js;
      json::Writer jw{&js};
      step_to_json(jw, t.steps[i]);
      Arena arena{};
      json::Value v;
      if (!json::parse(js.str(), arena, &v)) {
        ::iw::test::fail(__FILE__, __LINE__, "unparsable step JSON %s", js.c_str());
        arena_destroy(arena);
        continue;
      }
      const char* err = nullptr;
      Step back = step_from_json(s, v, &err);
      arena_destroy(arena);
      if (!back) {
        ::iw::test::fail(__FILE__, __LINE__, "step JSON rejected (%s): %s", err, js.c_str());
        continue;
      }
      StepResult a1 = t.steps[i].apply(t.docs[i].get()), a2 = back.apply(t.docs[i].get());
      EXPECTF(a1.ok() && a2.ok() && a1.doc->eq(a2.doc.get()), "step JSON changes the step: %s", js.c_str());
      checked++;
    }
    // Documents round trip too.
    String dj = node_json(t.doc.get());
    const char* err = nullptr;
    NodeRef back = node_from_json_text(s, dj.str(), &err);
    EXPECTF(back && back->eq(t.doc.get()), "document JSON round trip failed (%s)", err ? err : "differs");
  }
  EXPECTF(checked > (IW_DEBUG ? 100u : 300u), "only %u steps checked", checked);
}

TEST(model_json_set_node_marks_step_round_trip) {
  MODEL_LEAK_CHECK();
  const Schema* s = test_schema();
  auto parse_step = [s](Str raw, const char** err = nullptr) {
    Arena arena{};
    json::Value v;
    Step out;
    if (json::parse(raw, arena, &v)) out = step_from_json(s, v, err);
    arena_destroy(arena);
    return out;
  };
  // Non-empty mark set (including a mark with attributes).
  {
    Tagged d = doc(p("a", img("https://a.test"), "b"));
    MarkRef lnk = mt("link")->create(attrs(mt("link"), "href", "https://example.test").get());
    MarkSetRef ms = add_to_set(mt("strong")->instance, add_to_set(lnk.get(), nullptr).get());
    Step orig = set_node_marks_step(2, ms.get());
    String js;
    json::Writer w{&js};
    step_to_json(w, orig);
    EXPECT_EQ(
        js.str(),
        "{\"step\":\"set_node_marks\",\"pos\":2,\"marks\":[{\"type\":\"link\",\"attrs\":{\"href\":\"https://example.test\"}},"
        "{\"type\":\"strong\"}]}");
    const char* err = nullptr;
    Step back = parse_step(js.str(), &err);
    REQUIRE(back);
    EXPECT(back.kind() == StepKind::SetNodeMarks);
    EXPECT_EQ(back.d->from, 2);
    EXPECT(back.d->marks.get() == ms.get());
    StepResult r1 = orig.apply(d.get()), r2 = back.apply(d.get());
    REQUIRE(r1.ok() && r2.ok());
    EXPECT(r1.doc->eq(r2.doc.get()));
  }
  // Empty mark set always emits "marks":[] and parses back to null MarkSet.
  {
    Tagged d = doc(p("a", strong(em(img("https://a.test"))), "b"));
    Step orig = set_node_marks_step(2, nullptr);
    String js;
    json::Writer w{&js};
    step_to_json(w, orig);
    EXPECT_EQ(js.str(), "{\"step\":\"set_node_marks\",\"pos\":2,\"marks\":[]}");
    const char* err = nullptr;
    Step back = parse_step(js.str(), &err);
    REQUIRE(back);
    EXPECT(back.kind() == StepKind::SetNodeMarks);
    EXPECT_EQ(back.d->from, 2);
    EXPECT(back.d->marks.get() == nullptr);
    StepResult r = back.apply(d.get());
    REQUIRE(r.ok());
    EXPECT_DOC(r.doc, doc(p("a", img("https://a.test"), "b")));
  }
  // Invalid JSON payloads are rejected cleanly with error messages.
  const Str bad[] = {
      "{\"step\":\"set_node_marks\",\"pos\":-1,\"marks\":[]}",
      "{\"step\":\"set_node_marks\",\"marks\":[]}",
      "{\"step\":\"set_node_marks\",\"pos\":2}",
      "{\"step\":\"set_node_marks\",\"pos\":2,\"marks\":\"strong\"}",
      "{\"step\":\"set_node_marks\",\"pos\":2,\"marks\":[{\"type\":\"unknown\"}]}",
  };
  for (Str raw : bad) {
    const char* err = nullptr;
    Step s_bad = parse_step(raw, &err);
    EXPECTF(!s_bad && err != nullptr, "expected rejection for %.*s", (int)raw.len(), raw.ptr);
  }
}

TEST(model_json_untrusted_documents_never_crash) {
  real_schema();
  MODEL_LEAK_CHECK();
  const Schema* s = real_schema();
  Rng r{5};
  u32 accepted = 0;
  for (u32 round = 0; round < (IW_DEBUG ? 300u : 2000u); round++) {
    NodeRef d = random_doc_for(s, r);
    String text = node_json(d.get());
    // Mutate: flip, delete or duplicate a few bytes.
    for (u32 k = 1 + r.below(3); k > 0 && text.len(); k--) {
      u32 at = r.below((u32)text.len());
      u32 op = r.below(3);
      Str t = text.str();
      String m;
      if (op == 0) {
        m.append(sub(t, 0, at));
        static const char pool[] = "{}[]\",:0123abtext\\ ";
        m.append(pool[r.below(sizeof pool - 1)]);
        m.append(sub(t, at + 1));
      } else if (op == 1) {
        m.append(sub(t, 0, at));
        m.append(sub(t, at + 1 + r.below(8)));
      } else {
        m.append(sub(t, 0, at));
        m.append(sub(t, at, 1 + r.below(16)));
        m.append(sub(t, at));
      }
      text = move(m);
    }
    const char* err = nullptr;
    NodeRef n = node_from_json_text(s, text.str(), &err);
    if (n) {
      accepted++;
      EXPECTF(n->check() == nullptr, "accepted an invalid document: %s", text.c_str());
    } else {
      EXPECT(err != nullptr);
    }
  }
  bench("json fuzz: %u mutated documents accepted (all valid)", accepted);
}

}  // namespace iw::test_model
