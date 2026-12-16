// model: selections, caret stops and editor state (port of inkwell-ts packages/core/test/selection.test.ts).
#include "model_state_util.h"

namespace iw::test_model {

using namespace iw::test;

template<typename F> static StateRef apply_tr(const StateRef& s, F&& build) {
  Transaction tr = s->tr();
  build(tr);
  return s->apply(tr);
}

static Tagged mention_doc() { return doc(p("hi ", mention("bob"), " x")); }

TEST(model_caret_stops_skip_atomic_mention) {
  MODEL_LEAK_CHECK();
  Tagged d1 = mention_doc();
  Selection sel = selection_at_start(d1.get());
  Array<i32> seq;
  seq.push(sel.head());
  for (Selection next; (next = move_horizontally(sel, 1));) seq.push((sel = next).head());
  i32 want[] = {1, 2, 3, 4, 10, 11, 12};
  EXPECT_EQ(seq.len, IW_COUNT(want));
  for (u32 i = 0; i < seq.len && i < IW_COUNT(want); i++) EXPECT_EQ(seq[i], want[i]);
  Array<i32> back;
  back.push(sel.head());
  for (Selection next; (next = move_horizontally(sel, -1));) back.push((sel = next).head());
  i32 want_back[] = {12, 11, 10, 4, 3, 2, 1};
  EXPECT_EQ(back.len, IW_COUNT(want_back));
  for (u32 i = 0; i < back.len && i < IW_COUNT(want_back); i++) EXPECT_EQ(back[i], want_back[i]);
  // Word moves treat the mention as one object.
  sel = selection_at_start(d1.get());
  Array<i32> words;
  words.push(sel.head());
  for (Selection next; (next = move_horizontally(sel, 1, StepUnit::Word));) words.push((sel = next).head());
  i32 want_words[] = {1, 3, 10, 12};
  EXPECT_EQ(words.len, IW_COUNT(want_words));
  for (u32 i = 0; i < words.len && i < IW_COUNT(want_words); i++) EXPECT_EQ(words[i], want_words[i]);
}

TEST(model_selection_never_inside_atoms) {
  MODEL_LEAK_CHECK();
  Tagged d1 = mention_doc();
  Selection sel = text_between(resolve(d1.get(), 6), resolve(d1.get(), 6));
  EXPECTF(sel.head() == 10 || sel.head() == 4, "got %d", sel.head());
  Selection range = text_between(resolve(d1.get(), 2), resolve(d1.get(), 7));
  EXPECT_EQ(range.anchor(), 2);
  EXPECT_EQ(range.head(), 10);
  EXPECT_EQ(find_selection_from(resolve(d1.get(), 6), 1).head(), 10);
  EXPECT_EQ(find_selection_from(resolve(d1.get(), 6), -1).head(), 4);
  // Extending across the mention.
  sel = text_selection(d1.get(), 3);
  sel = move_horizontally(sel, 1, StepUnit::Char, true);
  EXPECT_EQ(sel.anchor(), 3);
  EXPECT_EQ(sel.head(), 4);
  sel = move_horizontally(sel, 1, StepUnit::Char, true);
  EXPECT_EQ(sel.anchor(), 3);
  EXPECT_EQ(sel.head(), 10);
  sel = move_horizontally(sel, -1, StepUnit::Char, true);
  EXPECT_EQ(sel.anchor(), 3);
  EXPECT_EQ(sel.head(), 4);
  // A range collapses to its edge.
  sel = text_selection(d1.get(), 2, 11);
  EXPECT_EQ(move_horizontally(sel, -1).head(), 2);
  EXPECT_EQ(move_horizontally(sel, 1).head(), 11);
  // Snapping a raw position.
  EXPECT_EQ(snap_caret(resolve(d1.get(), 6), 1).pos, 10);
  EXPECT_EQ(snap_caret(resolve(d1.get(), 6), -1).pos, 4);
}

TEST(model_deletion_and_word_ranges) {
  MODEL_LEAK_CHECK();
  Tagged d1 = mention_doc();
  i32 from = 0, to = 0;
  EXPECT(deletion_range(resolve(d1.get(), 10), -1, StepUnit::Char, WordStyle::End, &from, &to));
  EXPECT(from == 4 && to == 10);
  EXPECT(deletion_range(resolve(d1.get(), 4), 1, StepUnit::Char, WordStyle::End, &from, &to));
  EXPECT(from == 4 && to == 10);
  EXPECT(!deletion_range(resolve(d1.get(), 1), -1, StepUnit::Char, WordStyle::End, &from, &to));
  Tagged d = doc(p("ab\U0001F44D\U0001F3FD"));
  EXPECT(deletion_range(resolve(d.get(), 11), -1, StepUnit::Char, WordStyle::End, &from, &to));
  EXPECTF(from == 3 && to == 11, "%d-%d", from, to);
  Tagged words = doc(p("one two three"));
  word_range_at(resolve(words.get(), 6), &from, &to);
  EXPECT(from == 5 && to == 8);
}

TEST(model_block_stops) {
  MODEL_LEAK_CHECK();
  Tagged d2 = doc(p("a"), hr(), hr(), p("b"));
  Selection sel = text_selection(d2.get(), 2);
  String seq;
  for (Selection next; (next = move_horizontally(sel, 1));) {
    sel = next;
    seq.appendf("%s ", describe(sel).c_str());
  }
  EXPECT_EQ(seq.str(), "Node@3 Gap@4 Node@4 Text@6 Text@7 ");
  String back;
  for (Selection next; (next = move_horizontally(sel, -1));) {
    sel = next;
    back.appendf("%s ", describe(sel).c_str());
  }
  EXPECT_EQ(back.str(), "Text@6 Node@4 Gap@4 Node@3 Text@2 Text@1 ");
  Tagged d = doc(hr(), p("x"));
  EXPECT(selection_at_start(d.get()).is_node());
  EXPECT(gap_valid(resolve(d.get(), 0)));
  Tagged d3 = doc(ul(li(p("a"))), p("b"));
  EXPECT(!gap_valid(resolve(d3.get(), 5)));
  // An inline node selection collapses to its sides.
  Tagged di = doc(p("a", img(), "b"));
  Selection ns = node_selection(di.get(), 2);
  EXPECT_EQ(move_horizontally(ns, 1).head(), 3);
  EXPECT_EQ(move_horizontally(ns, -1).head(), 2);
  // AllSelection moves to the ends.
  Tagged d1 = mention_doc();
  Selection all = all_selection(d1.get());
  EXPECT_EQ(move_horizontally(all, 1).head(), 12);
  EXPECT_EQ(move_horizontally(all, -1).head(), 1);
  // Nested blocks: from a blockquote into a list and back.
  Tagged dn = doc(blockquote(p("q")), ul(li(p("i"))));
  Selection s = move_horizontally(text_selection(dn.get(), 3), 1);
  EXPECT_EQ(s.head(), 8);
  EXPECT_EQ(move_horizontally(s, -1).head(), 3);
}

TEST(model_multi_selection_merges_and_keeps_primary) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("0123456789"));
  auto s = [&](i32 a, i32 h) { return text_selection(d.get(), a, h); };
  Selection list1[] = {s(5, 5), s(2, 2), s(8, 8)};
  Selection m = multi_selection({list1, 3}, 0);
  REQUIRE(m.is_multi());
  EXPECT_EQ(m.part_count(), 3u);
  EXPECT(m.part(0).head() == 2 && m.part(1).head() == 5 && m.part(2).head() == 8);
  EXPECT_EQ(m.head(), 5);
  Selection list2[] = {s(2, 6), s(4, 4), s(9, 9)};
  m = multi_selection({list2, 3}, 1);
  REQUIRE(m.is_multi());
  EXPECT_EQ(m.part_count(), 2u);
  EXPECT(m.part(0).anchor() == 2 && m.part(0).head() == 6 && m.part(1).anchor() == 9);
  EXPECT_EQ(m.primary(), 0u);
  Selection list3[] = {s(3, 3), s(3, 3)};
  EXPECT(multi_selection({list3, 2}).is_text());
  Selection list4[] = {s(6, 2), s(5, 8)};
  m = multi_selection({list4, 2}, 1);
  EXPECT(m.is_text() && m.anchor() == 2 && m.head() == 8);
  m = multi_selection({list4, 2}, 0);
  EXPECT(m.is_text() && m.anchor() == 8 && m.head() == 2);
  Selection list5[] = {s(2, 4), s(4, 6)};
  EXPECT_EQ(multi_selection({list5, 2}).part_count(), 2u);  // touching non-empty ranges stay separate
  // JSON and bookmark round trips.
  Selection list6[] = {s(2, 2), s(4, 6)};
  m = multi_selection({list6, 2}, 0);
  String text;
  json::Writer w{&text};
  selection_to_json(w, m);
  Arena arena{};
  json::Value v;
  REQUIRE(json::parse(text.str(), arena, &v));
  Selection back = selection_from_json(d.get(), v);
  EXPECT(back && back.eq(m));
  EXPECT(m.bookmark().resolve(d.get()).eq(m));
  // Out-of-range JSON positions are rejected.
  json::Value bad;
  REQUIRE(json::parse("{\"type\":\"text\",\"anchor\":1,\"head\":99}", arena, &bad));
  const char* err = nullptr;
  EXPECT(!selection_from_json(d.get(), bad, &err) && err);
  arena_destroy(arena);
}

// ------------------------------------------------------------------------------------------
// State

struct CounterField : RcObject {
  i64 n = 0;
};
static RcRef counter_value(i64 n) {
  CounterField* c = heap_new<CounterField>();
  c->destroy = [](const RcObject* o) { heap_delete((CounterField*)o); };
  c->n = n;
  return RcRef::adopt(c);
}
static i64 counter_of(const EditorState& s);
static const PluginKey kCounterKey{"counter"};
static PluginRef counter_plugin() {
  PluginSpec spec{.name = "counter", .key = &kCounterKey};
  spec.state.init = [](const Plugin*, const StateInit&, const EditorState&) { return counter_value(0); };
  spec.state.apply = [](const Plugin*, const Transaction& tr, const RcObject* v, const EditorState&, const EditorState&) {
    return tr.doc_changed() ? counter_value(((const CounterField*)v)->n + 1) : RcRef(v);
  };
  spec.state.to_json = [](const Plugin*, const RcObject* v, json::Writer& w) { w.number((f64)((const CounterField*)v)->n); };
  spec.state.from_json = [](const Plugin*, const StateInit&, const json::Value& v, const EditorState&) {
    return counter_value((i64)v.number_or(0));
  };
  return plugin_create(spec);
}
static i64 counter_of(const EditorState& s) {
  const CounterField* c = (const CounterField*)s.field(&kCounterKey);
  return c ? c->n : -1;
}

TEST(model_state_default_schema_and_contributions) {
  MODEL_LEAK_CHECK();
  {
    StateRef st = state_create({});
    REQUIRE(st);
    String names;
    for (const NodeType* t : st->schema()->nodes) names.appendf("%.*s ", (int)t->name.len(), t->name.ptr);
    EXPECT_EQ(names.str(), "doc paragraph text unknown_block unknown_inline ");
    EXPECT_EQ(st->doc->to_string().str(), "doc(paragraph)");
    EXPECT_EQ(st->selection.head(), 1);
  }
  // Contributions, priorities and extend_node (an id attribute on every block).
  static const AttrSpec level[] = {{.name = "level", .default_value = 1}};
  static const NodeSpec heading_nodes[] = {{.name = "heading", .content = "inline*", .group = "block", .attrs = {level, 1}}};
  static const MarkSpec heading_marks[] = {{.name = "strong"}};
  PluginSpec hs{.name = "heading"};
  hs.schema.nodes = {heading_nodes, 1};
  hs.schema.marks = {heading_marks, 1};
  struct Ids {
    Array<Array<AttrSpec>> storage;
  };
  PluginSpec is{.name = "ids"};
  is.data = heap_new<Ids>();
  is.destroy_data = [](void* d) { heap_delete((Ids*)d); };
  is.schema.extend_node = [](const Plugin* plugin, NodeSpec* spec) {
    if (!(spec->group == "block")) return;
    Ids* ids = (Ids*)plugin->spec.data;
    Array<AttrSpec>& attrs = ids->storage.emplace();
    for (const AttrSpec& a : spec->attrs) attrs.push(a);
    attrs.push(AttrSpec{.name = "id"});
    spec->attrs = {attrs.data, attrs.len};
  };
  PluginRef plugins[] = {plugin_create(is), plugin_create(hs), counter_plugin()};
  String err;
  StateRef st = state_create({.plugins = {plugins, 3}}, &err);
  REQUIRE(st);
  String names;
  for (const NodeType* t : st->schema()->nodes) names.appendf("%.*s ", (int)t->name.len(), t->name.ptr);
  EXPECT_EQ(names.str(), "doc paragraph text heading unknown_block unknown_inline ");
  EXPECT(st->schema()->node_type("heading")->attr_index("id") >= 0);
  EXPECT(st->schema()->node_type("paragraph")->attr_index("id") >= 0);
  EXPECT(st->schema()->mark_type("strong"));
}

TEST(model_state_fields_json_and_reconfigure) {
  MODEL_LEAK_CHECK();
  PluginRef counter = counter_plugin();
  StateRef st = with_plugin(doc(p("hello")), counter);
  st = apply_tr(st, [](Transaction& tr) { tr.insert_text("X", 1); });
  st = apply_tr(st, [](Transaction& tr) { tr.set_selection(text_selection(tr.doc.get(), 3)); });
  EXPECT_EQ(counter_of(*st), 1);
  EXPECT_EQ(st->doc->text_content().str(), "Xhello");
  FieldName fields[] = {{"count", counter.get()}};
  String text;
  json::Writer w{&text};
  state_to_json(w, *st, {fields, 1});
  Arena arena{};
  json::Value v;
  REQUIRE(json::parse(text.str(), arena, &v));
  EXPECT_EQ(v.find("count").number_or(-1), 1.0);
  const char* err = nullptr;
  StateRef back = state_from_json({.schema = test_schema(), .plugins = {&counter, 1}}, v, {fields, 1}, &err);
  REQUIRE(back);
  EXPECT_EQ(counter_of(*back), 1);
  EXPECT(back->doc->eq(st->doc.get()) && back->selection.eq(st->selection));
  // Reconfigure keeps the fields of plugins in both lists and initializes new ones.
  PluginSpec os{.name = "other"};
  os.state.init = [](const Plugin*, const StateInit&, const EditorState&) { return counter_value(42); };
  os.state.apply = [](const Plugin*, const Transaction&, const RcObject* v, const EditorState&, const EditorState&) { return RcRef(v); };
  PluginRef both[] = {counter, plugin_create(os)};
  StateRef re = st->reconfigure({both, 2});
  EXPECT_EQ(counter_of(*re), 1);
  EXPECT_EQ(((const CounterField*)re->field(both[1].get()))->n, 42);
  arena_destroy(arena);
}

static const PluginKey kBlockMeta{"block"};

TEST(model_state_filter_and_append_transactions) {
  MODEL_LEAK_CHECK();
  PluginSpec blocker{.name = "blocker"};
  blocker.filter_transaction = [](const Plugin*, const Transaction& tr, const EditorState&) { return !tr.get_meta(&kBlockMeta); };
  PluginSpec trailing{.name = "trailing"};
  trailing.append_transaction = [](const Plugin*, Slice<const Transaction* const>, const EditorState&, const EditorState& state,
                                   Transaction* out) {
    const Node* last = state.doc->last_child();
    if (last->type == nt("paragraph") && last->content_size() == 0) return false;
    *out = state.tr();
    NodeRef para = nt("paragraph")->create();
    out->insert(state.doc->content_size(), para.get());
    return true;
  };
  PluginRef plugins[] = {plugin_create(blocker), plugin_create(trailing), counter_plugin()};
  StateRef st = make_state(doc(p("a"), p()), {plugins, 3});
  StateRef blocked = apply_tr(st, [](Transaction& tr) { tr.insert_text("z", 1).set_meta(&kBlockMeta, 1); });
  EXPECT(blocked.get() == st.get());
  Transaction tr = st->tr();
  tr.insert_text("typed", 4);
  ApplyResult res = st->apply_transaction(move(tr));
  REQUIRE_EQ(res.transactions.len, 2u);
  EXPECT_EQ(res.state->doc->to_string().str(), "doc(paragraph(\"a\"), paragraph(\"typed\"), paragraph)");
  EXPECT_EQ(counter_of(*res.state), 2);
  const MetaValue* appended = res.transactions[1]->get_meta(&kMetaAppended);
  EXPECT(appended && appended->ptr == res.transactions[0]);
}

TEST(model_state_guard_undeletable_and_uneditable) {
  MODEL_LEAK_CHECK();
  static const NodeSpec nodes[] = {
      {.name = "doc", .content = "title block+"},
      {.name = "title", .content = "text*", .deletable = false},
      {.name = "paragraph", .content = "inline*", .group = "block"},
      {.name = "locked", .content = "inline*", .group = "block", .editable = false},
  };
  static const MarkSpec marks[] = {{.name = "strong"}};
  PluginSpec spec{.name = "schema"};
  spec.schema.nodes = {nodes, IW_COUNT(nodes)};
  spec.schema.marks = {marks, 1};
  PluginRef plugin = plugin_create(spec);
  StateRef base = state_create({.plugins = {&plugin, 1}});
  REQUIRE(base);
  const Schema* s = base->schema();
  NodeRef t = text_node(s, "T"), abc = text_node(s, "abc"), x = text_node(s, "x");
  NodeRef title = s->node_type("title")->create_with(nullptr, t.get());
  NodeRef locked = s->node_type("locked")->create_with(nullptr, abc.get());
  NodeRef para = s->node_type("paragraph")->create_with(nullptr, x.get());
  const Node* kids[] = {title.get(), locked.get(), para.get()};
  Fragment content = Fragment::from_array({kids, 3});
  NodeRef d = s->top_node_type->create(nullptr, &content);
  StateRef st = make_state(d.get());
  i32 end = d->content_size();
  EXPECT(apply_tr(st, [](Transaction& tr) { tr.insert_text("!", 2); }).get() != st.get());  // typing in the title is fine
  EXPECT(apply_tr(st, [&](Transaction& tr) { tr.delete_(0, end); }).get() == st.get());   // deleting the title is rejected
  EXPECT(apply_tr(st, [&](Transaction& tr) { tr.delete_(0, end); tr.set_meta(&kMetaForce, 1); }).get() != st.get());
  EXPECT(apply_tr(st, [](Transaction& tr) { tr.insert_text("!", 5); }).get() == st.get());  // typing in locked
  MarkRef strong_mark = s->mark_type("strong")->create();
  EXPECT(apply_tr(st, [&](Transaction& tr) { tr.add_mark(4, 7, strong_mark.get()); }).get() == st.get());
  EXPECT(apply_tr(st, [](Transaction& tr) { tr.delete_(3, 8); }).get() != st.get());  // the whole locked block may go
}

TEST(model_state_stored_marks) {
  MODEL_LEAK_CHECK();
  StateRef st = make_state(doc(p("ab")));
  st = apply_tr(st, [](Transaction& tr) { tr.set_selection(text_selection(tr.doc.get(), 2)); });
  st = apply_tr(st, [](Transaction& tr) { tr.add_stored_mark(mt("strong")->instance); });
  EXPECT(st->has_stored_marks && set_count(st->stored_marks.get()) == 1);
  st = apply_tr(st, [](Transaction& tr) { tr.insert_text("X"); });
  EXPECT(!st->has_stored_marks);
  EXPECT_EQ(st->doc->to_string().str(), "doc(paragraph(\"a\", strong(\"X\"), \"b\"))");
  st = apply_tr(st, [](Transaction& tr) { tr.insert_text("Y"); });
  EXPECT_EQ(st->doc->to_string().str(), "doc(paragraph(\"a\", strong(\"XY\"), \"b\"))");  // inclusive mark continues
}

TEST(model_state_multi_cursor_typing_and_deletion) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("one"), p("two"), p("three"));
  Selection parts[] = {text_selection(d.get(), 1), text_selection(d.get(), 6), text_selection(d.get(), 11)};
  Selection sel = multi_selection({parts, 3}, 2);
  StateRef st = make_state(d, {}, &sel);
  st = apply_tr(st, [](Transaction& tr) { tr.insert_text(">"); });
  EXPECT_EQ(st->doc->to_string().str(), "doc(paragraph(\">one\"), paragraph(\">two\"), paragraph(\">three\"))");
  EXPECT_HEADS(st, 2, 8, 14);
  EXPECT_EQ(st->selection.head(), 14);
  st = apply_tr(st, [](Transaction& tr) { tr.insert_text("!"); });
  EXPECT_EQ(st->doc->text_between(0, st->doc->content_size(), "|").str(), ">!one|>!two|>!three");
  Selection ranges[] = {text_selection(st->doc.get(), 1, 3), text_selection(st->doc.get(), 8, 10)};
  Selection rs = multi_selection({ranges, 2}, 0);
  st = apply_tr(st, [&](Transaction& tr) { tr.set_selection(rs).delete_selection(); });
  EXPECT_EQ(st->doc->text_between(0, st->doc->content_size(), "|").str(), "one|two|>!three");
  EXPECT_HEADS(st, 1, 6);
  // Each cursor inherits its own marks.
  Tagged dm = doc(p(strong("bold")), p(em("ital")));
  Selection cur[] = {text_selection(dm.get(), 5), text_selection(dm.get(), 11)};
  Selection ms = multi_selection({cur, 2});
  StateRef sm = make_state(dm, {}, &ms);
  sm = apply_tr(sm, [](Transaction& tr) { tr.insert_text("!"); });
  EXPECT_EQ(sm->doc->to_string().str(), "doc(paragraph(strong(\"bold!\")), paragraph(em(\"ital!\")))");
}

static Selection first_range_map(const Selection& sel, const Node* d, const MapView& mapping) {
  return text_selection(resolve(d, mapping.map(sel.to(), 1)));
}
static void first_range_replace_with(const Selection& sel, Transaction& tr, const Node* node) {
  tr.replace_range_with(sel.from(), sel.to(), node);
}
static const SelectionType kFirstRangeSel = {.name = "first-range", .map = first_range_map, .replace_with = first_range_replace_with};

// Typed text asks the whole selection whether it is empty. A custom selection is empty only when
// every range is, so the caret range [7,7) after "bold" with the range [8,9) after it takes the
// marks of the node after 7 (" c": none), not strong.
TEST(model_state_custom_selection_inherits_by_its_emptiness) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("a ", strong("bold"), " c"));
  const SelRange ranges[] = {{7, 7}, {8, 9}};
  Selection sel = custom_selection(&kFirstRangeSel, resolve(d.get(), 7), resolve(d.get(), 9), {ranges, 2});
  EXPECT(!sel.empty() && sel.from() == 7 && sel.to() == 7);
  StateRef st = apply_tr(make_state(d, {}, &sel), [](Transaction& tr) { tr.insert_text("X"); });
  EXPECT_EQ(st->doc->to_string().str(), "doc(paragraph(\"a \", strong(\"bold\"), \"X c\"))");
}

TEST(model_state_selection_mapping_and_replace) {
  MODEL_LEAK_CHECK();
  StateRef st = make_state(doc(p("hello")));
  Transaction tr = st->tr();
  tr.set_selection(text_selection(st->doc.get(), 3));
  NodeRef ab = text_node(test_schema(), "AB");
  tr.insert(1, ab.get());
  EXPECT_EQ(tr.selection().head(), 5);
  Tagged d = doc(p(strong("ab<a>cd")));
  StateRef s2 = make_state(d);
  NodeRef rule = nt("horizontal_rule")->create();
  s2 = apply_tr(s2, [&](Transaction& t) { t.replace_selection_with(rule.get()); });
  EXPECT_EQ(s2->doc->to_string().str(), "doc(paragraph(strong(\"ab\")), horizontal_rule, paragraph(strong(\"cd\")))");
  // Text typed or inserted before a lone combining mark joins it into one cluster: the caret
  // goes after the cluster, never between the letter and its mark.
  Tagged mark = doc(p("<a>\u0301b"));
  StateRef s3 = apply_tr(make_state(mark), [&](Transaction& t) { t.insert_text("a"); });
  EXPECT_EQ(s3->selection.head(), 4);
  StateRef s4 = make_state(mark);
  Transaction remote = s4->tr();
  remote.insert_text("x", 1);
  EXPECT_EQ(remote.selection().head(), 4);
}

}  // namespace iw::test_model
