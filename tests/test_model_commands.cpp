// model: commands, keymaps and input rules.
#include "model_corpus.h"
#include "model_plugins.h"
#include "model/perf.h"

namespace iw::test_model {

using namespace iw::test;

// ------------------------------------------------------------------------------------------
// Deletion

TEST(model_commands_backspace_and_delete) {
  MODEL_LEAK_CHECK();
  StateRef s = backspace(make_state(doc(p("ab<a>c"))));
  EXPECT_DOC(s->doc, doc(p("ac")));
  EXPECT_EQ(s->selection.head(), 2);
  EXPECT_DOC(backspace(make_state(doc(p("x\U0001F44D\U0001F3FD<a>y"))))->doc, doc(p("xy")));  // a whole grapheme cluster
  EXPECT_DOC(backspace(make_state(doc(p("hi ", mention("bob"), "<a>!"))))->doc, doc(p("hi !")));  // mention deleted whole
  EXPECT_DOC(backspace(make_state(doc(p("a", img(), "<a>b"))))->doc, doc(p("ab")));
  s = backspace(make_state(doc(p("ab"), p("<a>cd"))));
  EXPECT_DOC(s->doc, doc(p("abcd")));
  EXPECT_EQ(s->selection.head(), 3);
  EXPECT_DOC(backspace(make_state(doc(ul(li(p("<a>x"))))))->doc, doc(p("x")));  // lifts out of a single list item
  // A paragraph after a list joins the list.
  s = backspace(make_state(doc(ul(li(p("a"))), p("<a>b"))));
  EXPECT_DOC(s->doc, doc(ul(li(p("a")), li(p("b")))));
  s = backspace(s);
  EXPECT_DOC(s->doc, doc(ul(li(p("a"), p("b")))));
  s = backspace(s);
  EXPECT_DOC(s->doc, doc(ul(li(p("ab")))));
  // After a horizontal rule: select it, then delete it.
  s = backspace(make_state(doc(p("a"), hr(), p("<a>b"))));
  EXPECT_DOC(s->doc, doc(p("a"), hr(), p("b")));
  EXPECT_SEL(s->selection, "Node", 3);
  s = backspace(s);
  EXPECT_DOC(s->doc, doc(p("a"), p("b")));
  s = backspace(make_state(doc(p("a"), hr(), p("<a>"))));
  EXPECT_DOC(s->doc, doc(p("a"), hr()));
  EXPECT_SEL(s->selection, "Node", 3);
  // A gap cursor selects the block before.
  Tagged d = doc(hr(), hr());
  Selection gap = gap_selection(resolve(d.get(), 1));
  s = backspace(make_state(d, {}, &gap));
  EXPECT_SEL(s->selection, "Node", 0);
  s = backspace(s);
  EXPECT_DOC(s->doc, doc(hr()));
  // Delete.
  EXPECT_SEL(del(make_state(doc(p("a<a>"), hr(), p("b"))))->selection, "Node", 3);
  EXPECT_DOC(del(make_state(doc(p("ab<a>"), p("cd"))))->doc, doc(p("abcd")));
  EXPECT_DOC(exec(delete_to_line_boundary(-1), make_state(doc(p("abc<a>def")))).state->doc, doc(p("def")));
  StateRef w = exec(delete_char(-1, StepUnit::Word), make_state(doc(p("foo ", mention("m"), "<a>")))).state;
  EXPECT_DOC(w->doc, doc(p("foo ")));
}

TEST(model_commands_backspace_joins_into_required_content) {
  MODEL_LEAK_CHECK();
  static const NodeSpec nodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "paragraph", .content = "inline*", .group = "block"},
      {.name = "title", .content = "inline*"},
      {.name = "box", .content = "title block*", .group = "block"},
      {.name = "text", .group = "inline"},
  };
  SchemaRef s2 = schema_create({.nodes = {nodes, IW_COUNT(nodes)}});
  REQUIRE(s2);
  const NodeType* box = s2->node_type("box");
  const NodeType* title = s2->node_type("title");
  const NodeType* para = s2->node_type("paragraph");
  NodeRef t = text_node(s2.get(), "t");
  NodeRef ttl = title->create_with(nullptr, t.get());
  NodeRef bx = box->create_with(nullptr, ttl.get());
  NodeRef empty = para->create();
  const Node* kids[] = {bx.get(), empty.get()};
  Fragment content = Fragment::from_array({kids, 2});
  NodeRef d = s2->top_node_type->create(nullptr, &content);
  Selection sel = text_selection(d.get(), d->child(0)->node_size() + 1);
  StateRef s = backspace(make_state(d.get(), {}, &sel));
  const Node* inner[] = {ttl.get(), empty.get()};
  Fragment box_content = Fragment::from_array({inner, 2});
  NodeRef box2 = box->create(nullptr, &box_content);
  NodeRef want = s2->top_node_type->create_with(nullptr, box2.get());
  EXPECT_DOC(s->doc.get(), want.get());
}

TEST(model_commands_guard_and_atomic_blocks) {
  MODEL_LEAK_CHECK();
  static const NodeSpec nodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "paragraph", .content = "inline*", .group = "block"},
      {.name = "embed", .content = "paragraph+", .group = "block", .atomic = true},
      {.name = "text", .group = "inline"},
      {.name = "chip", .group = "inline", .inline_ = true, .atomic = true, .deletable = false},
  };
  SchemaRef ls = schema_create({.nodes = {nodes, IW_COUNT(nodes)}});
  REQUIRE(ls);
  const NodeType* para = ls->node_type("paragraph");
  NodeRef x = text_node(ls.get(), "x"), y = text_node(ls.get(), "y");
  NodeRef chip = ls->node_type("chip")->create();
  {
    // An undeletable chip is selected instead of deleted.
    const Node* inl[] = {x.get(), chip.get(), y.get()};
    Fragment pc = Fragment::from_array({inl, 3});
    NodeRef pn = para->create(nullptr, &pc);
    NodeRef d = ls->top_node_type->create_with(nullptr, pn.get());
    Selection sel = text_selection(d.get(), 3);
    StateRef s = backspace(make_state(d.get(), {}, &sel));
    EXPECT(s->doc->eq(d.get()));
    EXPECT_SEL(s->selection, "Node", 2);
    StateRef again = backspace(s);
    EXPECT(again.get() == s.get());  // a second backspace does nothing
    s = press(s, Key::Left);
    EXPECT_EQ(s->selection.head(), 2);
  }
  {
    // An atomic block with content is never joined into.
    NodeRef px = para->create_with(nullptr, x.get());
    NodeRef embed = ls->node_type("embed")->create_with(nullptr, px.get());
    NodeRef py = para->create_with(nullptr, y.get());
    const Node* blocks[] = {embed.get(), py.get()};
    Fragment c = Fragment::from_array({blocks, 2});
    NodeRef d = ls->top_node_type->create(nullptr, &c);
    Selection sel = text_selection(d.get(), 6);
    StateRef s = backspace(make_state(d.get(), {}, &sel));
    EXPECT(s->doc->eq(d.get()));
    EXPECT_SEL(s->selection, "Node", 0);
  }
}

TEST(model_commands_join_backward_moves_paragraph_into_blockquote) {
  MODEL_LEAK_CHECK();
  ExecResult r = exec(join_backward(), make_state(doc(blockquote(p("a")), p("<a>b"))));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(blockquote(p("a"), p("b"))));
  EXPECT_SEL(r.state->selection, "Text", 5);
}

TEST(model_commands_join_backward_appends_item_to_outer_list) {
  MODEL_LEAK_CHECK();
  // The paragraph becomes an item of the outer list, not of the list nested in its last item.
  ExecResult r = exec(join_backward(), make_state(doc(ul(li(p("a"), ul(li(p("b"))))), p("<a>c"))));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(ul(li(p("a"), ul(li(p("b")))), li(p("c")))));
  EXPECT_SEL(r.state->selection, "Text", 15);
}

TEST(model_commands_join_backward_lifts_out_of_blockquote_after_hr) {
  MODEL_LEAK_CHECK();
  ExecResult r = exec(join_backward(), make_state(doc(hr(), blockquote(p("<a>x")))));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(hr(), p("x")));
  EXPECT_SEL(r.state->selection, "Text", 2);
}

// ------------------------------------------------------------------------------------------
// Enter

TEST(model_commands_enter) {
  MODEL_LEAK_CHECK();
  StateRef s = enter(make_state(doc(p("ab<a>cd"))));
  EXPECT_DOC(s->doc, doc(p("ab"), p("cd")));
  EXPECT_EQ(s->selection.head(), 5);
  EXPECT_DOC(enter(make_state(doc(h1("ab<a>"))))->doc, doc(h1("ab"), p()));
  EXPECT_DOC(enter(make_state(doc(h1("<a>ab"))))->doc, doc(p(), h1("ab")));
  EXPECT_DOC(enter(make_state(doc(ul(li(p("a")), li(p("<a>"))))))->doc, doc(ul(li(p("a"))), p()));
  EXPECT_DOC(enter(make_state(doc(pre("a<a>b"))))->doc, doc(pre("a\nb")));
  ExecResult r = exec(exit_code(), make_state(doc(pre("ab<a>"))));
  EXPECT_DOC(r.state->doc, doc(pre("ab"), p()));
  EXPECT_EQ(r.state->selection.head(), 5);
  EXPECT_DOC(enter(make_state(doc(p("a<a>bc<b>d"))))->doc, doc(p("a"), p("d")));
}

TEST(model_commands_create_paragraph_near_both_sides) {
  MODEL_LEAK_CHECK();
  // Before the selected block when it starts its parent and siblings follow, else after it.
  Tagged first = doc(hr(), p("a"));
  Selection sel = node_selection(first.get(), 0);
  ExecResult r = exec(create_paragraph_near(), make_state(first, {}, &sel));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(p(), hr(), p("a")));
  EXPECT_SEL(r.state->selection, "Text", 1);
  Tagged last = doc(p("a"), hr());
  sel = node_selection(last.get(), 3);
  r = exec(create_paragraph_near(), make_state(last, {}, &sel));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(p("a"), hr(), p()));
  EXPECT_SEL(r.state->selection, "Text", 5);
}

// ------------------------------------------------------------------------------------------
// Marks

TEST(model_commands_toggle_mark) {
  MODEL_LEAK_CHECK();
  const MarkType* strong_type = mt("strong");
  StateRef s = exec(toggle_mark(strong_type), make_state(doc(p("ab<a>")))).state;
  Transaction tr = s->tr();
  tr.insert_text("X");
  s = s->apply(tr);
  EXPECT_DOC(s->doc, doc(p("ab", strong("X"))));
  s = exec(toggle_mark(strong_type), s).state;
  tr = s->tr();
  tr.insert_text("Y");
  s = s->apply(tr);
  EXPECT_DOC(s->doc, doc(p("ab", strong("X"), "Y")));
  // Range on and off.
  s = exec(toggle_mark(strong_type), make_state(doc(p("<a>ab<b>c")))).state;
  EXPECT_DOC(s->doc, doc(p(strong("ab"), "c")));
  s = exec(toggle_mark(strong_type), s).state;
  EXPECT_DOC(s->doc, doc(p("abc")));
  // Surrounding whitespace is skipped.
  EXPECT_DOC(exec(toggle_mark(mt("em")), make_state(doc(p("a<a> bc <b>d")))).state->doc, doc(p("a ", em("bc"), " d")));
  // A mention gets the mark as a whole; its content stays unmarked.
  s = exec(toggle_mark(strong_type), make_state(doc(p("<a>x", mention("m"), "y<b>")))).state;
  const Node* para = s->doc->first_child();
  para->for_each([&](const Node* child, i32, i32) { EXPECT(strong_type->is_in_set(child->marks)); });
  const Node* m = para->child(1);
  EXPECT_EQ(m->type->name, "mention");
  m->for_each([&](const Node* inner, i32, i32) { EXPECT_EQ(set_count(inner->marks), 0u); });
  // Multi-range.
  Tagged d = doc(p("<a>ab<b>"), p("<c>cd<e>"));
  Selection parts[] = {text_selection(d.get(), d.tag("a"), d.tag("b")), text_selection(d.get(), d.tag("c"), d.tag("e"))};
  Selection sel = multi_selection({parts, 2}, 0);
  EXPECT_DOC(exec(toggle_mark(strong_type), make_state(d, {}, &sel)).state->doc, doc(p(strong("ab")), p(strong("cd"))));
  // Multi-cursor: the stored marks toggle once.
  Tagged d2 = doc(p("a<a>"), p("b<b>"));
  Selection cs = cursors(d2, "a", "b");
  s = exec(toggle_mark(strong_type), make_state(d2, {}, &cs)).state;
  EXPECT(s->has_stored_marks && strong_type->is_in_set(s->stored_marks.get()));
  tr = s->tr();
  tr.insert_text("X");
  s = s->apply(tr);
  EXPECT_DOC(s->doc, doc(p("a", strong("X")), p("b", strong("X"))));
}

TEST(model_commands_toggle_mark_remove_when_present_partial_range) {
  MODEL_LEAK_CHECK();
  // The mark covers part of the selection: removed by default, added where it is missing otherwise.
  Tagged d = doc(p(strong("<a>a"), "bcd<b>"));
  ExecResult r = exec(toggle_mark(mt("strong")), make_state(d));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(p("abcd")));
  EXPECT_EQ(r.state->selection.from(), 1);
  EXPECT_EQ(r.state->selection.to(), 5);
  r = exec(toggle_mark(mt("strong"), nullptr, {.remove_when_present = false}), make_state(d));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(p(strong("abcd"))));
  EXPECT_EQ(r.state->selection.from(), 1);
  EXPECT_EQ(r.state->selection.to(), 5);
}

TEST(model_commands_toggle_mark_space_only_selection) {
  MODEL_LEAK_CHECK();
  // The leading and trailing space trims meet: nothing is marked.
  ExecResult r = exec(toggle_mark(mt("strong")), make_state(doc(p(em("<a> "), " <b>"))));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(p(em(" "), " ")));
  EXPECT_EQ(r.state->selection.from(), 1);
  EXPECT_EQ(r.state->selection.to(), 3);
  // One run of spaces is not trimmed.
  r = exec(toggle_mark(mt("strong")), make_state(doc(p("<a>  <b>"))));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(p(strong("  "))));
  EXPECT_EQ(r.state->selection.from(), 1);
  EXPECT_EQ(r.state->selection.to(), 3);
  // The trims look at text at the ends of the range: a range that starts outside the textblock keeps its spaces.
  Tagged d = doc(p(em(" "), " "));
  Selection all = all_selection(d.get());
  r = exec(toggle_mark(mt("strong")), make_state(d, {}, &all));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(p(em(strong(" ")), strong(" "))));
  EXPECT(r.state->selection.is_all());
  EXPECT_EQ(r.state->selection.from(), 0);
  EXPECT_EQ(r.state->selection.to(), 4);
}

// ------------------------------------------------------------------------------------------
// Multi-cursor run_command

TEST(model_commands_multi_cursor) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("ab<a>c"), p("de<b>f"));
  Selection cs = cursors(d, "a", "b");
  StateRef s = backspace(make_state(d, {}, &cs));
  EXPECT_DOC(s->doc, doc(p("ac"), p("df")));
  EXPECT_HEADS(s, 2, 6);
  Tagged d2 = doc(p("ab"), p("<a>cd"), p("e<b>f"));
  cs = cursors(d2, "a", "b");
  s = backspace(make_state(d2, {}, &cs));
  EXPECT_DOC(s->doc, doc(p("abcd"), p("f")));
  EXPECT_HEADS(s, 3, 7);
  // A consumed cursor merges.
  Tagged d3 = doc(p("one <a>two<b>three four"));
  cs = cursors(d3, "a", "b");
  s = exec(delete_char(1, StepUnit::Word, WordStyle::End), make_state(d3, {}, &cs)).state;
  EXPECT_DOC(s->doc, doc(p("one  four")));
  EXPECT(!s->selection.is_multi());
  EXPECT_EQ(s->selection.head(), 5);
  // Enter at both cursors.
  Tagged d4 = doc(p("a<a>b"), p("c<b>d"));
  cs = cursors(d4, "a", "b");
  s = enter(make_state(d4, {}, &cs));
  EXPECT_DOC(s->doc, doc(p("a"), p("b"), p("c"), p("d")));
  EXPECT_HEADS(s, 4, 10);
  // Lift two list items.
  Tagged d5 = doc(ul(li(p("<a>a")), li(p("b")), li(p("<b>c"))));
  cs = cursors(d5, "a", "b");
  EXPECT_DOC(exec(lift(), make_state(d5, {}, &cs)).state->doc, doc(p("a"), ul(li(p("b"))), p("c")));
  // wrap_in merges adjacent ranges.
  Tagged d6 = doc(p("<a>a"), p("<b>b"), p("c<c>"));
  Selection three[] = {text_selection(d6.get(), d6.tag("a")), text_selection(d6.get(), d6.tag("b")), text_selection(d6.get(), d6.tag("c"))};
  Selection ms = multi_selection({three, 3}, 0);
  EXPECT_DOC(exec(wrap_in(nt("blockquote")), make_state(d6, {}, &ms)).state->doc, doc(blockquote(p("a"), p("b"), p("c"))));
  Tagged d7 = doc(p("<a>a"), p("b"), p("<b>c"));
  cs = cursors(d7, "a", "b");
  EXPECT_DOC(exec(wrap_in(nt("blockquote")), make_state(d7, {}, &cs)).state->doc, doc(blockquote(p("a")), p("b"), blockquote(p("c"))));
  // set_block_type at both cursors.
  Tagged d8 = doc(p("<a>a"), p("b"), p("<b>c"));
  cs = cursors(d8, "a", "b");
  AttrsRef level2 = attrs(nt("heading"), "level", 2);
  EXPECT_DOC(exec(set_block_type(nt("heading"), level2.get()), make_state(d8, {}, &cs)).state->doc, doc(h2("a"), p("b"), h2("c")));
  EXPECT_DOC(exec(join_up(), make_state(doc(blockquote(p("a")), blockquote(p("<a>b"))))).state->doc, doc(blockquote(p("a"), p("b"))));
}

static bool join_blockquote_pairs(const Node* before, const Node*) { return before->type->name == "blockquote"; }
static bool join_no_pairs(const Node*, const Node*) { return false; }

TEST(model_commands_auto_join_uses_predicate_and_joins_both_sides) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(blockquote(p("a")), p("<a>b"), blockquote(p("c")));
  Command wrap = wrap_in(nt("blockquote"));
  AutoJoin joining{&wrap, join_blockquote_pairs}, refusing{&wrap, join_no_pairs};
  // The new quote joins the quotes before and after it.
  ExecResult r = exec(auto_join(&joining), make_state(d));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(blockquote(p("a"), p("b"), p("c"))));
  EXPECT_SEL(r.state->selection, "Text", 5);
  r = exec(auto_join(&refusing), make_state(d));
  EXPECT(r.ok);
  EXPECT_DOC(r.state->doc, doc(blockquote(p("a")), blockquote(p("b")), blockquote(p("c"))));
  EXPECT_SEL(r.state->selection, "Text", 7);
}

// ------------------------------------------------------------------------------------------
// Pins: one example per rule that only a corpus total would catch otherwise. Each checks the
// document, the selection and the steps of the single transaction the command dispatches.

struct PinRun {
  bool ok = false;
  u32 dispatched = 0;
  StateRef state;
  String steps;  // Step::append_string of every dispatched step, separated by spaces
};

// Runs cmd on start, applying what it dispatches.
static PinRun pin_run(const Command& cmd, const StateRef& start) {
  PinRun r;
  r.state = start;
  PinRun* out = &r;
  DispatchFn dispatch = [out](Transaction& tr) {
    for (u32 i = 0; i < tr.steps.len; i++) {
      if (out->steps.len()) out->steps.append(' ');
      tr.steps[i].append_string(out->steps);
    }
    out->dispatched++;
    out->state = out->state->apply(tr);
  };
  r.ok = run_command(cmd, *start, &dispatch, nullptr);
  return r;
}

// "c7" for a cursor, "sel 8..2" for a text selection (anchor, head), "heads 3,8,12" for a multi
// selection, describe() for the other kinds ("Node@0").
static String pin_sel(const Selection& sel) {
  String s;
  if (sel.is_multi()) {
    s.append(cstr("heads "));
    for (u32 i = 0; i < sel.part_count(); i++) s.appendf("%s%d", i ? "," : "", sel.part(i).head());
  } else if (sel.is_text() && sel.empty()) {
    s.appendf("c%d", sel.head());
  } else if (sel.is_text()) {
    s.appendf("sel %d..%d", sel.anchor(), sel.head());
  } else {
    s = describe(sel);
  }
  return s;
}

#define EXPECT_PIN(run, want_doc, want_sel, want_steps)                \
  do {                                                                \
    EXPECT((run).ok);                                                 \
    EXPECT_EQ((run).dispatched, 1);                                   \
    EXPECT_DOC((run).state->doc, want_doc);                           \
    EXPECT_EQ(pin_sel((run).state->selection).str(), want_sel);       \
    EXPECT_EQ((run).steps.str(), want_steps);                         \
  } while (0)

static bool pin_split_as_list(const Node* node, bool, const ResolvedPos&, Wrapper* out) {
  out->type = node->type->schema->node_type(cstr("bullet_list"));
  return true;
}
static bool pin_join_any(const Node*, const Node*) { return true; }

TEST(model_commands_pins_join) {
  MODEL_LEAK_CHECK();
  // J1: kind 3 (move A into the end of B) comes before kind 4 (lift A's first block).
  PinRun r = pin_run(join_backward(), make_state(doc(blockquote(p("a")), ul(li(p("<a>b"))))));
  EXPECT_PIN(r, doc(blockquote(p("a"), ul(li(p("b"))))), "c7", "replace_around(4,12,5,12,<blockquote>(1,0),0,structure)");
  // J2: kind 4 comes before kind 5 (append A's textblock to B's last textblock).
  r = pin_run(join_backward(), make_state(doc(p("a"), blockquote(p("<a>b")))));
  EXPECT_PIN(r, doc(p("a"), p("b")), "c4", "replace_around(3,8,4,7,<>(0,0),0,structure)");
  // J3: kind 5 comes before kind 6 (delete the empty cursor block).
  r = pin_run(join_forward(), make_state(doc(ul(li(p("a"), h1("<a>"))), h1("b"))));
  EXPECT_PIN(r, doc(ul(li(p("a"), h1("b")))), "c6", "replace_around(6,12,10,11,<bullet_list(list_item(heading))>(3,0),0,structure)");
  // T1: the textblock join reaches into both sides; its step has no structure flag.
  r = pin_run(join_textblock_backward(), make_state(doc(blockquote(p("a")), ul(li(p("<a>b"))))));
  EXPECT_PIN(r, doc(blockquote(p("ab"))), "c3", "replace_around(3,12,8,9,<blockquote(paragraph)>(2,0),0)");
  // S1: the node before the seam, with no steps.
  r = pin_run(select_node_backward(), make_state(doc(blockquote(p("a")), ul(li(p("<a>b"))))));
  EXPECT_PIN(r, doc(blockquote(p("a")), ul(li(p("b")))), "Node@0", "");
}

TEST(model_commands_pins_join_up_down) {
  MODEL_LEAK_CHECK();
  // U2: join_up on a selected block selects the joined node.
  Tagged d = doc(blockquote(p("a")), blockquote(p("b")));
  Selection node = node_selection(d.get(), 5);
  PinRun r = pin_run(join_up(), make_state(d, {}, &node));
  EXPECT_PIN(r, doc(blockquote(p("a"), p("b"))), "Node@0", "replace(4,6,<>(0,0),structure)");
  // Q2: join_down from a cursor maps the cursor.
  r = pin_run(join_down(), make_state(doc(blockquote(p("<a>a")), blockquote(p("b")))));
  EXPECT_PIN(r, doc(blockquote(p("a"), p("b"))), "c2", "replace(4,6,<>(0,0),structure)");
}

TEST(model_commands_pins_split) {
  MODEL_LEAK_CHECK();
  // A type the split cannot use (a list for the new half) falls back to the default type.
  static const SplitSpec as_list{pin_split_as_list};
  PinRun r = pin_run(split_block_as(&as_list), make_state(doc(h2("a<a>b"))));
  EXPECT_PIN(r, doc(h2("a"), p("b")), "c4", "replace(2,2,<heading, paragraph>(1,1),structure)");
  // At the start, the first half becomes the default type too.
  r = pin_run(split_block_as(&as_list), make_state(doc(h2("<a>ab"))));
  EXPECT_PIN(r, doc(p(), p("ab")), "c3", "replace(1,1,<heading, paragraph>(1,1),structure) replace_around(0,2,1,1,<paragraph>(0,0),1,structure)");
  r = pin_run(split_block_as(&as_list), make_state(doc(h2("ab<a>"))));
  EXPECT_PIN(r, doc(h2("ab"), p()), "c5", "replace(3,3,<heading, paragraph>(1,1),structure)");
  // Without a spec, a split at the start keeps the heading after and converts the first half.
  r = pin_run(split_block(), make_state(doc(h2("<a>ab"))));
  EXPECT_PIN(r, doc(p(), h2("ab")), "c3", "replace(1,1,<heading, heading>(1,1),structure) replace_around(0,2,1,1,<paragraph>(0,0),1,structure)");
}

TEST(model_commands_pins_toggle_mark) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("a", mention("m"), "b ", em("cd"), " ", link("x", "ef"), code("gh")));
  Selection sel = text_selection(d.get(), 8, 2);
  // The mention splits the range; the space before the em text is left out.
  PinRun r = pin_run(toggle_mark(mt("strong")), make_state(d, {}, &sel));
  EXPECT_PIN(r, doc(p("a", strong(mention("m")), strong("b"), " ", em("cd"), " ", link("x", "ef"), code("gh"))), "sel 8..2",
             "add_mark(2,3,strong) add_mark(6,7,strong)");
  r = pin_run(toggle_mark(mt("strong"), nullptr, {.enter_inline_atoms = true}), make_state(d, {}, &sel));
  EXPECT_PIN(r, doc(p("a", strong(mention("m")), strong("b"), " ", em("cd"), " ", link("x", "ef"), code("gh"))), "sel 8..2",
             "add_mark(2,7,strong)");
  r = pin_run(toggle_mark(mt("strong"), nullptr, {.include_whitespace = true}), make_state(d, {}, &sel));
  EXPECT_PIN(r, doc(p("a", strong(mention("m")), strong("b "), em("cd"), " ", link("x", "ef"), code("gh"))), "sel 8..2",
             "add_mark(2,3,strong) add_mark(6,8,strong)");
}

TEST(model_commands_pins_auto_join) {
  MODEL_LEAK_CHECK();
  // Q1: the joins come after the wraps, largest position first.
  Tagged d = doc(blockquote(p("<a>a")), p("b<b>"), blockquote(p("c<c>")));
  Selection cs = cursors(d, "a", "b", "c");
  Command wrap = wrap_in(nt("blockquote"));
  AutoJoin spec{&wrap, pin_join_any};
  PinRun r = pin_run(auto_join(&spec), make_state(d, {}, &cs));
  EXPECT_PIN(r, doc(blockquote(blockquote(p("a")), p("b"), blockquote(p("c")))), "heads 3,8,12",
             "replace_around(9,12,9,12,<blockquote>(0,0),1,structure) replace_around(5,8,5,8,<blockquote>(0,0),1,structure) "
             "replace_around(1,4,1,4,<blockquote>(0,0),1,structure) replace(11,13,<>(0,0),structure) replace(6,8,<>(0,0),structure)");
}

// ------------------------------------------------------------------------------------------
// Split, exit_code and auto_join edges

TEST(model_commands_split_spec_without_function) {
  MODEL_LEAK_CHECK();
  // A SplitSpec whose function is null acts as no spec.
  static const SplitSpec no_fn{nullptr};
  StateRef start = make_state(doc(p("a<a>b")));
  EXPECT(run_command(split_block_as(&no_fn), *start));
  PinRun r = pin_run(split_block_as(&no_fn), start);
  EXPECT_PIN(r, doc(p("a"), p("b")), "c4", "replace(2,2,<paragraph, paragraph>(1,1),structure)");
}

template<typename... A> static Tagged typed_node(const char* name, A&&... a) { return build(nt(name), nullptr, forward<A>(a)...); }

static i32 g_split_at_end = -1;
static bool note_split_at_end(const Node*, bool at_end, const ResolvedPos&, Wrapper*) {
  g_split_at_end = at_end;
  return false;
}

TEST(model_commands_split_edges_through_inline_nodes) {
  MODEL_LEAK_CHECK();
  static const AttrSpec level[] = {{.name = "level", .default_value = 1}};
  static const NodeSpec nodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "paragraph", .content = "inline*", .group = "block"},
      {.name = "heading", .content = "inline*", .group = "block", .attrs = {level, 1}},
      {.name = "span", .content = "text*", .group = "inline", .inline_ = true},
      {.name = "span2", .content = "span*", .group = "inline", .inline_ = true},
      {.name = "text", .group = "inline"},
  };
  SchemaRef is = schema_create({.nodes = {nodes, IW_COUNT(nodes)}});
  REQUIRE(is);
  BuilderSchema scope(is.get());
  // The cursor is at the end or the start of the heading's content when it is at the end or the
  // start of every inline node around it.
  PinRun r = pin_run(split_block(), make_state(doc(h1(typed_node("span", "ab<a>")))));
  EXPECT_PIN(r, doc(h1(typed_node("span", "ab")), p(typed_node("span"))), "c8", "replace(4,4,<heading(span), paragraph(span)>(2,2),structure)");
  r = pin_run(split_block(), make_state(doc(h1(typed_node("span", "<a>ab")))));
  EXPECT_PIN(r, doc(p(typed_node("span")), h1(typed_node("span", "ab"))), "c6",
             "replace(2,2,<heading(span), heading(span)>(2,2),structure) replace_around(0,4,1,3,<paragraph>(0,0),1,structure)");
  r = pin_run(split_block(), make_state(doc(h1(typed_node("span2", typed_node("span", "ab<a>"))))));
  EXPECT_PIN(r, doc(h1(typed_node("span2", typed_node("span", "ab"))), p(typed_node("span2", typed_node("span")))), "c11",
             "replace(5,5,<heading(span2(span)), paragraph(span2(span))>(3,3),structure)");
  r = pin_run(split_block(), make_state(doc(h1(typed_node("span2", typed_node("span", "<a>ab"))))));
  EXPECT_PIN(r, doc(p(typed_node("span2", typed_node("span"))), h1(typed_node("span2", typed_node("span", "ab")))), "c9",
             "replace(3,3,<heading(span2(span)), heading(span2(span))>(3,3),structure) replace_around(0,6,1,5,<paragraph>(0,0),1,structure)");
  // The SplitSpec function gets the same at_end.
  static const SplitSpec note{note_split_at_end};
  g_split_at_end = -1;
  EXPECT(run_command(split_block_as(&note), *make_state(doc(h1(typed_node("span", "ab<a>"))))));
  EXPECT_EQ(g_split_at_end, 1);
  EXPECT(run_command(split_block_as(&note), *make_state(doc(h1(typed_node("span", "a<a>b"))))));
  EXPECT_EQ(g_split_at_end, 0);
  EXPECT(run_command(split_block_as(&note), *make_state(doc(h1(typed_node("span2", typed_node("span", "ab<a>")))))));
  EXPECT_EQ(g_split_at_end, 1);
}

TEST(model_commands_exit_code_selects_atomic_block) {
  MODEL_LEAK_CHECK();
  // A textblock that the caret can enter gets the caret.
  PinRun r = pin_run(exit_code(), make_state(doc(pre("a<a>b"))));
  EXPECT_PIN(r, doc(pre("ab"), p()), "c5", "replace(4,4,<paragraph>(0,0))");
  // An atomic textblock as the default block is selected whole.
  static const NodeSpec nodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "atx", .content = "inline*", .group = "block", .atomic = true},
      {.name = "code_block", .content = "text*", .marks = "", .group = "block", .code = true},
      {.name = "text", .group = "inline"},
  };
  SchemaRef xs = schema_create({.nodes = {nodes, IW_COUNT(nodes)}});
  REQUIRE(xs);
  BuilderSchema scope(xs.get());
  r = pin_run(exit_code(), make_state(doc(pre("a<a>b"))));
  EXPECT_PIN(r, doc(pre("ab"), typed_node("atx")), "Node@4", "replace(4,4,<atx>(0,0))");
}

TEST(model_commands_split_selected_block_check_builds_nothing) {
  MODEL_LEAK_CHECK();
  const Command split = split_block();
  {
    Tagged d = doc(blockquote(p("a"), hr(), p("b")));
    Selection node = node_selection(d.get(), 4);
    StateRef start = make_state(d, {}, &node);
    EXPECT(run_command(split, *start));  // warm-up
    // can() allocates only what its can_split check does: it builds no transaction. Sanitizer
    // builds take every model allocation from the heap; the others reuse freed blocks.
    u64 heap0 = heap_alloc_count(), model0 = mem_stats().allocs;
    EXPECT(can_split(start->doc.get(), 4));
    u64 heap1 = heap_alloc_count(), model1 = mem_stats().allocs;
    bool can = run_command(split, *start);
    u64 heap2 = heap_alloc_count(), model2 = mem_stats().allocs;
    EXPECT(can);
    EXPECT_EQ(heap2 - heap1, heap1 - heap0);
    EXPECT_EQ(model2 - model1, model1 - model0);
#if !IW_ASAN
    EXPECT_EQ(heap2, heap1);
#endif
    PinRun r = pin_run(split, start);
    EXPECT_PIN(r, doc(blockquote(p("a")), blockquote(hr(), p("b"))), "Node@6", "replace(4,4,<blockquote, blockquote>(1,1),structure)");
  }
  // With a guard (a type that is not editable), can() still builds the split for the guard.
  static const NodeSpec nodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "paragraph", .content = "inline*", .group = "block"},
      {.name = "blockquote", .content = "block+", .group = "block"},
      {.name = "frozen", .content = "block+", .group = "block", .editable = false},
      {.name = "horizontal_rule", .group = "block"},
      {.name = "text", .group = "inline"},
  };
  SchemaRef gs = schema_create({.nodes = {nodes, IW_COUNT(nodes)}});
  REQUIRE(gs);
  BuilderSchema scope(gs.get());
  Tagged d = doc(blockquote(p("a"), hr(), p("b")), typed_node("frozen", p("c"), hr(), p("d")));
  Selection node = node_selection(d.get(), 4);
  StateRef start = make_state(d, {}, &node);
  EXPECT(run_command(split, *start));
  PinRun r = pin_run(split, start);
  EXPECT_PIN(r, doc(blockquote(p("a")), blockquote(hr(), p("b")), typed_node("frozen", p("c"), hr(), p("d"))), "Node@6",
             "replace(4,4,<blockquote, blockquote>(1,1),structure)");
  Selection inside = node_selection(d.get(), 13);
  start = make_state(d, {}, &inside);
  EXPECT(!run_command(split, *start));
  r = pin_run(split, start);
  EXPECT(!r.ok);
  EXPECT_EQ(r.dispatched, 0);
}

// Three replaces in one transaction: the second lies before the first, the third overlaps both.
static bool replace_three_ranges(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  if (!dispatch) return true;
  Tagged b = blockquote(p("b")), c = blockquote(p("c")), d = blockquote(p("d"));
  const Node* both[] = {c.get(), d.get()};
  Transaction tr = state.tr();
  if (!tr.replace_with(13, 16, d.get()) || !tr.replace_with(5, 8, b.get()) || !tr.replace_with(10, 20, Fragment::from_array({both, 2})))
    return false;
  (*dispatch)(tr);
  return true;
}

// Replaces the content of the doc with the Fragment in p.
static bool fill_doc_content(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  if (!dispatch) return true;
  Transaction tr = state.tr();
  if (!tr.replace_with(0, state.doc->content_size(), *(const Fragment*)self.p)) return false;
  (*dispatch)(tr);
  return true;
}

TEST(model_commands_auto_join_ranges_out_of_order) {
  MODEL_LEAK_CHECK();
  // Each position is joined once, the largest first.
  Command replaces{.run = replace_three_ranges};
  AutoJoin spec{&replaces, pin_join_any};
  PinRun r = pin_run(auto_join(&spec), make_state(doc(blockquote(p("<a>a")), p("x"), blockquote(p("c")), p("y"), blockquote(p("e")))));
  EXPECT_PIN(r, doc(blockquote(p("a"), p("b"), p("c"), p("d"), p("e"))), "c2",
             "replace(13,16,<blockquote(paragraph(\"d\"))>(0,0)) replace(5,8,<blockquote(paragraph(\"b\"))>(0,0)) "
             "replace(10,20,<blockquote(paragraph(\"c\")), blockquote(paragraph(\"d\"))>(0,0)) replace(19,21,<>(0,0),structure) "
             "replace(14,16,<>(0,0),structure) replace(9,11,<>(0,0),structure) replace(4,6,<>(0,0),structure)");
}

struct ManyJoins {
  StateRef state;
  u32 dispatched = 0;
  u32 joins = 0;
  bool descending = true;
};

TEST(model_commands_auto_join_many_joins) {
  MODEL_LEAK_CHECK();
  // 2,001 blockquotes in one changed range: 2,000 joins, found in ascending order.
  const i32 count = 2001;
  Tagged quote = blockquote(p("a"));
  Array<const Node*> quotes;
  for (i32 i = 0; i < count; i++) quotes.push(quote.get());
  Fragment content = Fragment::from_array(quotes.slice());
  Command fill{.run = fill_doc_content, .p = &content};
  AutoJoin spec{&fill, pin_join_any};
  StateRef start = make_state(doc(p("<a>x")));
  ManyJoins m;
  m.state = start;
  ManyJoins* out = &m;
  DispatchFn dispatch = [out](Transaction& tr) {
    for (u32 i = 1; i < tr.steps.len; i++) {
      if (i > 1 && tr.steps[i].d->from >= tr.steps[i - 1].d->from) out->descending = false;
      out->joins++;
    }
    out->dispatched++;
    out->state = out->state->apply(tr);
  };
  EXPECT(run_command(auto_join(&spec), *start, &dispatch, nullptr));
  EXPECT_EQ(m.dispatched, 1);
  EXPECT_EQ(m.joins, (u32)(count - 1));
  EXPECT(m.descending);
  const Node* result = m.state->doc.get();
  EXPECT_EQ(result->child_count(), 1);
  EXPECT(result->child(0)->type == nt("blockquote"));
  EXPECT_EQ(result->child(0)->child_count(), count);
}

// ------------------------------------------------------------------------------------------
// Movement

static bool always_rtl(ViewLike*, i32) { return true; }

static String g_seen_units;

TEST(model_commands_movement) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("a<a>", mention("x"), "b"));
  EXPECT_EQ(press(make_state(d), Key::Right)->selection.head(), d.tag("a") + mention("x")->node_size());
  // Arrows flip in right-to-left text.
  TestView view(make_state(doc(p("ab<a>c"))));
  view.rtl_at = always_rtl;
  EXPECT_EQ(exec(arrow(-1), view.state, &view).state->selection.head(), 4);
  StateRef s = press(make_state(doc(p("ab<a>c"))), Key::Left, platform::ModShift);
  EXPECT_EQ(s->selection.anchor(), 3);
  EXPECT_EQ(s->selection.head(), 2);
  // Vertical movement keeps the column and clamps.
  s = make_state(doc(p("abc<a>def"), p("xy"), p("123456789")));
  s = press(s, Key::Down);
  EXPECT_EQ(s->selection.head(), 11);
  s = press(s, Key::Down);
  EXPECT_EQ(s->selection.head(), 15);
  s = press(s, Key::Up);
  EXPECT_EQ(s->selection.head(), 11);
  // Document edges.
  s = press(make_state(doc(p("abc<a>def"))), Key::Up);
  EXPECT_EQ(s->selection.head(), 1);
  StateRef before = s;
  s = press(s, Key::Up);
  EXPECT(s.get() == before.get());  // no movement at the very start
  s = press(s, Key::Down);
  EXPECT_EQ(s->selection.head(), 7);
  // A block atom on the way is selected.
  s = press(make_state(doc(p("ab<a>"), hr(), p("cd"))), Key::Down);
  EXPECT_SEL(s->selection, "Node", 4);
  s = press(s, Key::Down);
  EXPECT(s->selection.is_text() && s->selection.head() == 6);
  s = exec(move_vertically(1, true), make_state(doc(p("abc<a>def"), p("xy")))).state;
  EXPECT_EQ(s->selection.anchor(), 4);
  EXPECT_EQ(s->selection.head(), 11);
}

TEST(model_commands_caret_move_hooks) {
  MODEL_LEAK_CHECK();
  PluginSpec hs{.name = "hook"};
  hs.props.caret_move = [](const Plugin*, const EditorState& state, const Selection& sel, i32 dir, CaretUnit, bool,
                           const CaretNext&) {
    CaretDecision r;
    if (dir > 0 && sel.head() == 2) r.kind = CaretDecision::Block;
    if (dir > 0 && sel.head() == 1) {
      r.kind = CaretDecision::Move;
      r.sel = text_selection(state.doc.get(), 4);
    }
    return r;
  };
  PluginRef hook = plugin_create(hs);
  Tagged d = doc(p("<a>abcd"));
  EXPECT_EQ(exec(move_caret(1), with_plugin(d, hook)).state->selection.head(), 4);
  Selection at2 = text_selection(d.get(), 2), at3 = text_selection(d.get(), 3);
  EXPECT(!exec(move_caret(1), with_plugin(d, hook, &at2)).ok);
  EXPECT_EQ(exec(move_caret(1), with_plugin(d, hook, &at3)).state->selection.head(), 4);
  // Line and line-boundary moves reach the hook, which can adjust the default target.
  PluginSpec ls{.name = "lines"};
  ls.props.caret_move = [](const Plugin*, const EditorState& state, const Selection&, i32, CaretUnit unit, bool,
                           const CaretNext& next) {
    g_seen_units.append(cstr(unit == CaretUnit::Line ? "line " : unit == CaretUnit::LineBoundary ? "lineBoundary " : "other "));
    CaretDecision r;
    if (unit != CaretUnit::Line) return r;
    const Selection& target = next.get();
    if (target && target.head() > 5 && target.head() < 10) {
      r.kind = CaretDecision::Move;
      r.sel = text_selection(state.doc.get(), target.head() + 5);
    }
    return r;
  };
  PluginRef lines = plugin_create(ls);
  g_seen_units.clear();
  Tagged d2 = doc(p("ab<a>c"), p("def"), p("ghi"));
  EXPECT_EQ(exec(move_vertically(1), with_plugin(d2, lines)).state->selection.head(), 13);
  EXPECT_EQ(exec(move_line_boundary(1), with_plugin(d2, lines)).state->selection.head(), 4);
  EXPECT_EQ(g_seen_units.str(), "line lineBoundary ");
}

TEST(model_commands_read_only_hooks_skip_edit_only_plugins) {
  MODEL_LEAK_CHECK();
  // Extensions are plain data for other layers (the view's hooks), collected per key.
  static const int kViewKey = 0, kEditView = 1, kNavView = 2;
  const PluginExtension edit_ext[] = {{&kViewKey, &kEditView}};
  const PluginExtension nav_ext[] = {{&kViewKey, &kNavView}};
  PluginSpec es{.name = "edit"};
  es.props.handle_key_down = [](const Plugin*, ViewLike&, const KeyEvent&) { return true; };
  es.extensions = {edit_ext, 1};
  PluginRef edit = plugin_create(es);
  PluginSpec ns{.name = "nav"};
  ns.props.handle_key_down = [](const Plugin*, ViewLike&, const KeyEvent&) { return false; };
  ns.extensions = {nav_ext, 1};
  PluginRef nav = plugin_create(ns);
  PluginSpec bs{.name = "bundle", .plugins = {&edit, 1}, .edit_only = true};
  PluginRef bundle = plugin_create(bs);
  PluginRef list[] = {bundle, nav};
  StateRef st = make_state(doc(p("a")), {list, 2});
  const Configuration& c = *st->config;
  EXPECT_EQ(c.key_down[0].len, 2u);
  REQUIRE_EQ(c.key_down[1].len, 1u);
  EXPECT(c.key_down[1][0] == nav.get());
  bool edit_listed = false, nav_listed = false;
  for (const Plugin* p : c.edit_only) {
    edit_listed = edit_listed || p == edit.get();
    nav_listed = nav_listed || p == nav.get();
  }
  EXPECT(edit_listed && !nav_listed);
  Array<const void*> views;
  c.extensions(&kViewKey, views);
  EXPECT(views.len == 2 && views[0] == &kNavView && views[1] == &kEditView);  // top-level plugins before bundled ones
  views.clear();
  c.extensions(&kViewKey, views, true);
  EXPECT(views.len == 1 && views[0] == &kNavView);
  TestView view(st);
  view.editable = false;
  EXPECT(!dispatch_key_down(view, KeyEvent{Key::A, 0}));
  view.editable = true;
  EXPECT(dispatch_key_down(view, KeyEvent{Key::A, 0}));
}

TEST(model_commands_multi_cursor_movement) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("a<a>b<b>c"));
  Selection cs = cursors(d, "a", "b");
  StateRef s = make_state(d, {}, &cs);
  s = press(s, Key::Right);
  EXPECT_HEADS(s, 3, 4);
  s = press(s, Key::Left);
  s = press(s, Key::Left);
  s = press(s, Key::Left);
  EXPECT_HEADS(s, 1);
  // Add a cursor below, then collapse.
  s = exec(add_cursor_vertical(1), make_state(doc(p("ab<a>c"), p("def")))).state;
  REQUIRE(s->selection.is_multi());
  EXPECT_HEADS(s, 3, 8);
  EXPECT_EQ(s->selection.primary(), 1u);
  s = exec(collapse_selection(), s).state;
  EXPECT(!s->selection.is_multi());
  EXPECT_EQ(s->selection.head(), 8);
  // The document boundary collapses a multi selection.
  Tagged d2 = doc(p("a<a>b"), p("c<b>d"));
  cs = cursors(d2, "a", "b");
  s = exec(move_doc_boundary(1), make_state(d2, {}, &cs)).state;
  EXPECT(!s->selection.is_multi());
  EXPECT_EQ(s->selection.head(), 7);
}

// ------------------------------------------------------------------------------------------
// Keymaps

static String normalized(Str name, bool mac = false) {
  Key key;
  u8 mods;
  String out;
  if (!parse_key_binding(name, &key, &mods, mac)) return String(Str("invalid"));
  key_binding_name(key, mods, out);
  return out;
}

static bool set_flag(const Command& self, const EditorState&, const DispatchFn*, ViewLike*) {
  *(bool*)self.p = true;
  return true;
}

static bool fires(Str binding, Key key, u8 mods, bool composing = false) {
  bool hit = false;
  KeyBinding b{binding, Command{.run = set_flag, .p = &hit}};
  Keymap km;
  if (!km.build({&b, 1}, nullptr, false)) return false;
  TestView view(make_state(doc(p("x"))));
  keymap_handle(km, view, KeyEvent{key, mods, composing});
  return hit;
}

TEST(model_keymap_names_and_dispatch) {
  MODEL_LEAK_CHECK();
  EXPECT_EQ(normalized("Mod-Shift-z").str(), "Shift-Ctrl-z");
  EXPECT_EQ(normalized("Mod-Shift-z", true).str(), "Shift-Meta-z");
  EXPECT_EQ(normalized("a-c-m-s-x").str(), "Shift-Meta-Ctrl-Alt-x");
  EXPECT_EQ(normalized("Ctrl--").str(), "Ctrl--");
  EXPECT_EQ(normalized("Space").str(), "Space");
  EXPECT_EQ(normalized("Hyper-x").str(), "invalid");
  EXPECT_EQ(normalized("Mod-!").str(), "Shift-Ctrl-1");  // shifted characters are their key plus Shift
  EXPECT_EQ(normalized("F12").str(), "F12");
  using platform::ModCtrl;
  using platform::ModShift;
  EXPECT(fires("Mod-Shift-z", Key::Z, ModCtrl | ModShift));
  EXPECT(fires("Shift-Mod-1", Key::Num1, ModCtrl | ModShift));
  EXPECT(fires("Mod-!", Key::Num1, ModCtrl | ModShift));
  EXPECT(fires("Enter", Key::Enter, 0));
  EXPECT(fires("Space", Key::Space, 0));
  EXPECT(!fires("a", Key::B, 0));
  EXPECT(!fires("a", Key::A, ModCtrl));
  EXPECT(!fires("Enter", Key::Enter, 0, true));  // keys during IME composition belong to the IME
  KeyBinding dup[] = {{"Mod-a", select_all()}, {"Ctrl-a", select_all()}};
  Keymap km;
  String err;
  EXPECT(!km.build({dup, 2}, &err, false) && err.len());
}

// ------------------------------------------------------------------------------------------
// Input rules

static AttrsRef heading_level(const InputRule*, const NodeType* type, Str, const RegexMatch& m) {
  return attrs(type, "level", m.end[1] - m.start[1]);
}

static PluginRef test_rules() {
  InputRuleRef rules[] = {
      wrapping_input_rule(R"re(^\s*>\s$)re", "blockquote"),
      textblock_type_input_rule(R"re(^(#{1,6})\s$)re", "heading", heading_level),
      mark_input_rule(R"re((?:\*\*)([^*]+)(?:\*\*)$)re", "strong"),
  };
  return input_rules_plugin({.rules = {rules, 3}});
}

static bool type_text(TestView& view, Str text) {
  return dispatch_text_input(view, view.state->selection.from(), view.state->selection.to(), text);
}

TEST(model_input_rules) {
  MODEL_LEAK_CHECK();
  PluginRef rules = test_rules();
  {
    TestView view(with_plugin(doc(p("><a>")), rules));
    EXPECT(type_text(view, " "));
    EXPECT_DOC(view.state->doc, doc(blockquote(p())));
  }
  {
    TestView view(with_plugin(doc(p("##<a>")), rules));
    type_text(view, " ");
    EXPECT_DOC(view.state->doc, doc(h2()));
  }
  {
    TestView view(with_plugin(doc(p("x **bold*<a>")), rules));
    EXPECT(type_text(view, "*"));
    EXPECT_DOC(view.state->doc, doc(p("x ", strong("bold"))));
    EXPECT_EQ(view.state->selection.head(), 7);
    MarkSetRef marks = view.state->has_stored_marks ? view.state->stored_marks : view.state->selection.head_pos().marks();
    EXPECT(!mt("strong")->is_in_set(marks.get()));  // typing continues unmarked
    StateRef undone;
    StateRef* out = &undone;
    const EditorState* from = view.state.get();
    DispatchFn dispatch = [out, from](Transaction& tr) { *out = from->apply(tr); };
    EXPECT(undo_input_rule()(*view.state, &dispatch));
    REQUIRE(undone);
    EXPECT_DOC(undone->doc, doc(p("x **bold**")));
  }
  {
    TestView view(with_plugin(doc(pre("##<a>")), rules));
    EXPECT(!type_text(view, " "));  // not in code blocks
  }
  {
    TestView view(with_plugin(doc(p("##<a>")), rules));
    type_text(view, " ");
    Transaction tr = view.state->tr();
    tr.set_selection(text_selection(view.state->doc.get(), 1));
    view.state = view.state->apply(tr);
    EXPECT(!undo_input_rule()(*view.state));  // not after an unrelated selection change
  }
}

static PluginRef one_rule(const InputRuleRef& rule) { return input_rules_plugin({.rules = {&rule, 1}}); }

// A string rule with a capture group replaces only the group; typed text before the group stays.
TEST(model_input_rule_string_group_keeps_text_outside_group) {
  MODEL_LEAK_CHECK();
  {
    TestView view(with_plugin(doc(p("ab<a>")), one_rule(input_rule(R"re(a(bc)$)re", "Z"))));
    EXPECT(type_text(view, "c"));
    EXPECT_DOC(view.state->doc, doc(p("aZ")));
  }
  {
    TestView view(with_plugin(doc(p("a<a>")), one_rule(input_rule(R"re(ab(c)$)re", "Z"))));
    EXPECT(type_text(view, "bc"));
    EXPECT_DOC(view.state->doc, doc(p("abZ")));
  }
}

// The mark rule declines when the text between the delimiters has a mark excluding its mark.
TEST(model_input_rule_mark_declines_over_excluding_mark) {
  MODEL_LEAK_CHECK();
  TestView view(with_plugin(doc(p("**", code("bold"), "*<a>")), test_rules()));
  EXPECT(!type_text(view, "*"));
  EXPECT_DOC(view.state->doc, doc(p("**", code("bold"), "*")));
  // An excluded mark inside the replaced selection (outside the marked capture group) does not
  // block the mark rule from firing.
  TestView over_sel(with_plugin(doc(p("**bold*<a>", code("X"), "<b>")), test_rules()));
  EXPECT(type_text(over_sel, "*"));
  EXPECT_DOC(over_sel.state->doc, doc(p(strong("bold"))));
}

// The textblock rule does not fire where the parent cannot hold the new type (a list item starts
// with a paragraph).
TEST(model_input_rule_textblock_refuses_when_parent_disallows) {
  MODEL_LEAK_CHECK();
  TestView view(with_plugin(doc(ul(li(p("#<a>")))), test_rules()));
  EXPECT(!type_text(view, " "));
  EXPECT_DOC(view.state->doc, doc(ul(li(p("#")))));
}

// Undoing a rule types the text again with the marks at the cursor.
TEST(model_input_rule_undo_restores_marks_of_typed_text) {
  MODEL_LEAK_CHECK();
  TestView view(with_plugin(doc(p(em("**b*<a>"))), test_rules()));
  EXPECT(type_text(view, "*"));
  EXPECT_DOC(view.state->doc, doc(p(em(strong("b")))));
  StateRef undone;
  StateRef* out = &undone;
  const EditorState* from = view.state.get();
  DispatchFn dispatch = [out, from](Transaction& tr) { *out = from->apply(tr); };
  EXPECT(undo_input_rule()(*view.state, &dispatch));
  REQUIRE(undone);
  EXPECT_DOC(undone->doc, doc(p(em("**b**"))));
}

// Rules see the 500 bytes before the cursor plus the typed text.
TEST(model_input_rule_window_is_500_bytes) {
  MODEL_LEAK_CHECK();
  PluginRef rules = one_rule(input_rule(R"re(@x+$)re", "Z"));
  const u32 counts[] = {499, 500};
  for (u32 xs : counts) {
    String text("@");
    for (u32 i = 0; i < xs; i++) text.append('x');
    text.append("<a>");
    TestView view(with_plugin(doc(p(text.str())), rules));
    NodeRef before = view.state->doc;
    bool fired = type_text(view, "x");
    if (xs == 499) {
      EXPECT(fired);
      EXPECT_DOC(view.state->doc, doc(p("Z")));
    } else {
      EXPECT(!fired);
      EXPECT(view.state->doc->eq(before.get()));
    }
  }
}

// A window that starts inside a UTF-8 sequence starts at the next character.
TEST(model_input_rule_window_cut_inside_utf8) {
  MODEL_LEAK_CHECK();
  String text("\u20AC");
  for (u32 i = 0; i < 498; i++) text.append('x');
  text.append("<a>");
  TestView view(with_plugin(doc(p(text.str())), one_rule(input_rule(R"re(^x+y$)re", "Z"))));
  EXPECT(type_text(view, "y"));
  EXPECT_DOC(view.state->doc, doc(p("\u20ACZ")));
}

// A wrapping rule joins the new wrapper with a wrapper of its type right before it.
TEST(model_input_rule_wrapping_joins_preceding_wrapper) {
  MODEL_LEAK_CHECK();
  TestView view(with_plugin(doc(blockquote(p("a")), p("><a>")), test_rules()));
  EXPECT(type_text(view, " "));
  EXPECT_DOC(view.state->doc, doc(blockquote(p("a"), p())));
  EXPECT_EQ(view.state->selection.head(), 5);
}

// Q1: typed over a selection, a string rule with a capture group replaces the selection and keeps
// typed text before and after the group.
TEST(model_input_rule_group_over_selection_replaces_selection) {
  MODEL_LEAK_CHECK();
  {
    TestView view(with_plugin(doc(p("a<a>X<b>")), one_rule(input_rule(R"re(ab(c)$)re", "Z"))));
    EXPECT(type_text(view, "bc"));
    EXPECT_DOC(view.state->doc, doc(p("abZ")));
    DispatchFn dispatch = [&](Transaction& tr) { view.state = view.state->apply(tr); };
    EXPECT(undo_input_rule()(*view.state, &dispatch));
    EXPECT_DOC(view.state->doc, doc(p("abc")));
  }
  {
    TestView view(with_plugin(doc(p("a<a>X<b>")), one_rule(input_rule(R"re(ab(c)d$)re", "Z"))));
    EXPECT(type_text(view, "bcd"));
    EXPECT_DOC(view.state->doc, doc(p("abZd")));
  }
  {
    TestView view(with_plugin(doc(p("ab<a>X<b>")), one_rule(input_rule(R"re(a(bc)d$)re", "Z"))));
    EXPECT(type_text(view, "cd"));
    EXPECT_DOC(view.state->doc, doc(p("aZd")));
  }
}

// Q2: a string rule whose capture group ends before the cursor leaves intervening inline nodes and
// marks untouched instead of rewriting them from the placeholder window.
TEST(model_input_rule_group_preserves_inline_node) {
  MODEL_LEAK_CHECK();
  {
    TestView view(with_plugin(doc(p("a", mention("m"), "<a>")), one_rule(input_rule(R"re((a)[^x]+x$)re", "Z"))));
    EXPECT(type_text(view, "x"));
    EXPECT_DOC(view.state->doc, doc(p("Z", mention("m"), "x")));
    EXPECT_EQ(view.state->selection.head(), 7);
    DispatchFn dispatch = [&](Transaction& tr) { view.state = view.state->apply(tr); };
    EXPECT(undo_input_rule()(*view.state, &dispatch));
    EXPECT_DOC(view.state->doc, doc(p("a", mention("m"), "x")));
  }
  {
    TestView view(with_plugin(doc(p("a", mention("m"), "<a>Y<b>")), one_rule(input_rule(R"re((a)[^x]+x$)re", "ZZZ"))));
    EXPECT(type_text(view, "x"));
    EXPECT_DOC(view.state->doc, doc(p("ZZZ", mention("m"), "x")));
    EXPECT_EQ(view.state->selection.head(), 9);
  }
  {
    TestView view(with_plugin(doc(p("a", strong("bc"), "<a>")), one_rule(input_rule(R"re((a)bcd$)re", "Z"))));
    EXPECT(type_text(view, "d"));
    EXPECT_DOC(view.state->doc, doc(p("Z", strong("bcd"))));
  }
  {
    TestView view(with_plugin(doc(p("a", strong("bc"), "d<a>")), one_rule(input_rule(R"re((a)bcde$)re", "Z"))));
    EXPECT(type_text(view, "e"));
    EXPECT_DOC(view.state->doc, doc(p("Z", strong("bc"), "de")));
  }
}

// Q3: a mark rule whose capture group begins with leading whitespace marks the exact group range.
TEST(model_input_rule_mark_group_with_leading_space) {
  MODEL_LEAK_CHECK();
  {
    TestView view(with_plugin(doc(p(" a<a>cd")), one_rule(mark_input_rule(R"re(( a)b$)re", "strong"))));
    EXPECT(type_text(view, "b"));
    EXPECT_DOC(view.state->doc, doc(p(strong(" a"), "cd")));
    EXPECT_EQ(view.state->selection.head(), 3);
    DispatchFn dispatch = [&](Transaction& tr) { view.state = view.state->apply(tr); };
    EXPECT(undo_input_rule()(*view.state, &dispatch));
    EXPECT_DOC(view.state->doc, doc(p(" abcd")));
  }
  {
    TestView view(with_plugin(doc(p("  a<a>cd")), one_rule(mark_input_rule(R"re( ( a)b$)re", "strong"))));
    EXPECT(type_text(view, "b"));
    EXPECT_DOC(view.state->doc, doc(p(" ", strong(" a"), "cd")));
    EXPECT_EQ(view.state->selection.head(), 4);
  }
  {
    TestView view(with_plugin(doc(p(" **a*<a>cd")), test_rules()));
    EXPECT(type_text(view, "*"));
    EXPECT_DOC(view.state->doc, doc(p(" ", strong("a"), "cd")));
  }
}

// #376 item 6: non-matching keystrokes through all shipped input-rule plugins perform zero model
// allocations and zero heap allocations (both in plain text and adjacent to a code mark).
TEST(model_input_rules_zero_alloc_per_non_matching_keystroke) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  Array<PluginRef> plugins;
  real_plugins(plugins, true);
  const Str keys[] = {"a", " ", "e", "x", ".", "-", "*", "`", "~", "1"};
  auto run_100 = [&](Tagged initial) {
    StateRef st = make_state(initial, plugins.slice());
    TestView view(st);
    i32 pos = view.state->selection.from();
    // Warm up nothing: input rules must allocate 0 times from the very first keystroke.
    const u64 model_before = mem_stats().allocs;
    const u64 heap_before = heap_alloc_count();
    for (u32 i = 0; i < 100; i++) {
      EXPECT(!dispatch_text_input(view, pos, pos, keys[i % IW_COUNT(keys)]));
    }
    EXPECT_EQ(mem_stats().allocs - model_before, 0u);
    EXPECT_EQ(heap_alloc_count() - heap_before, 0u);
  };
  run_100(doc(p("hello world<a>")));
  run_100(doc(p("before ", code("fn"), "<a>")));
  run_100(doc(p(code("fn"), "<a>", code("x"))));
  // Adjacent to a non-inclusive mark paired with an inclusive mark (where pos.marks() used to
  // allocate a filtered MarkSet on every keystroke).
  run_100(doc(p("before ", strong(link("https://example.com", "fn")), "<a>")));
  // Zero-alloc in_code_mark() preserves exact suppression inside code marks and at boundaries.
  {
    const InputRuleOptions no_code{.in_code_mark = false};
    TestView inside_rule(with_plugin(doc(p(code("a<a>"))), one_rule(input_rule(R"re(ab$)re", "Z", Str(), no_code))));
    EXPECT(!type_text(inside_rule, "b"));
    TestView between_rule(
        with_plugin(doc(p(code("a"), "<a>", code("x"))), one_rule(input_rule(R"re(ab$)re", "Z", Str(), no_code))));
    EXPECT(!type_text(between_rule, "b"));
    TestView after_code(with_plugin(doc(p(code("fn"), " a<a>")), one_rule(input_rule(R"re(ab$)re", "Z", Str(), no_code))));
    EXPECT(type_text(after_code, "b"));
    EXPECT_DOC(after_code.state->doc, doc(p(code("fn"), " Z")));
    // Non-inclusive code mark: dropped at trailing boundary, kept between two code spans.
    static const NodeSpec kNodes[] = {
        {.name = "doc", .content = "paragraph+"},
        {.name = "paragraph", .content = "text*"},
        {.name = "text"},
    };
    static const MarkSpec kMarks[] = {
        {.name = "code", .inclusive = false, .code = true},
    };
    SchemaRef non_inc = schema_create({.nodes = {kNodes, 3}, .marks = {kMarks, 1}});
    BuilderSchema scope(non_inc.get());
    PluginRef p_rule = one_rule(input_rule(R"re(ab$)re", "Z", Str(), no_code));
    TestView trailing(with_plugin(doc(p(code("x"), "<a>")), p_rule));
    EXPECT(!type_text(trailing, "b"));
    TestView trailing_fire(with_plugin(doc(p(code("a"), "<a>")), p_rule));
    EXPECT(type_text(trailing_fire, "b"));
    TestView mid_non_inc(with_plugin(doc(p(code("a"), "<a>", code("y"))), p_rule));
    EXPECT(!type_text(mid_non_inc, "b"));
  }
  // Overflow fallback when before + typed exceeds stack_buf (kRuleWindow + 64).
  {
    String body;
    for (u32 i = 0; i < 500; i++) body.append('a');
    body.append("<a>");
    String typed;
    for (u32 i = 0; i < 80; i++) typed.append('b');
    TestView view(with_plugin(doc(p(body.str())), one_rule(input_rule(R"re(ab{80}$)re", "Z"))));
    EXPECT(type_text(view, typed.str()));
    String want;
    for (u32 i = 0; i < 499; i++) want.append('a');
    want.append('Z');
    EXPECT_DOC(view.state->doc, doc(p(want.str())));
  }
}

// ------------------------------------------------------------------------------------------
// Key fuzz: for many documents and every caret position, every key must
// leave a valid document and selection, never put a caret inside an atom or a grapheme cluster,
// and never cut an atom apart.

struct FuzzRng {
  u32 seed;
  u32 next(u32 n) {
    seed = (seed * 1103515245u + 12345u) & 0x7fffffffu;
    return seed % n;
  }
  template<usize N> Str pick(const Str (&list)[N]) { return list[next((u32)N)]; }
};

static void fuzz_inline(FuzzRng& r, Array<NodeRef>& out) {
  const Schema* s = test_schema();
  u32 n = r.next(4);
  for (u32 i = 0; i < n; i++) {
    u32 k = r.next(9);
    if (k < 3) {
      const Str texts[] = {"ab", "c d", "x\U0001F44D\U0001F3FD", "e\u0301f", "word two"};
      out.push(text_node(s, r.pick(texts)));
    } else if (k == 3) {
      out.push(r.next(2) ? mention("a").node : mention("bob").node);
    } else if (k == 4) {
      out.push(img().node);
    } else if (k == 5) {
      out.push(br().node);
    } else if (k == 6) {
      const Str texts[] = {"bo", "ld"};
      MarkSetRef set = add_to_set(mt("strong")->instance, nullptr);
      out.push(text_node(s, r.pick(texts), set.get()));
    } else if (k == 7) {
      MarkSetRef set = add_to_set(mt("em")->instance, nullptr);
      out.push(text_node(s, "it", set.get()));
    } else {
      out.push(text_node(s, " "));
    }
  }
}

static NodeRef fuzz_node(const NodeType* type, const Attrs* attrs, const Array<NodeRef>& kids) {
  Array<const Node*> raw;
  for (const NodeRef& k : kids) raw.push(k.get());
  Fragment content = Fragment::from_array(raw.slice());
  return type->create_checked(attrs, content);
}

static NodeRef fuzz_block(FuzzRng& r, i32 depth) {
  u32 k = r.next(depth > 2 ? 4 : 9);
  Array<NodeRef> kids;
  if (k < 2 || k == 2) {
    fuzz_inline(r, kids);
    if (k == 2) {
      AttrsRef level = attrs(nt("heading"), "level", 1);
      return fuzz_node(nt("heading"), level.get(), kids);
    }
    return fuzz_node(nt("paragraph"), nullptr, kids);
  }
  if (k == 3) return nt("horizontal_rule")->create();
  if (k == 4) {
    const Str texts[] = {"", "code", "a\nb"};
    Str t = r.pick(texts);
    if (t.len()) kids.push(text_node(test_schema(), t));
    return fuzz_node(nt("code_block"), nullptr, kids);
  }
  if (k == 5) {
    kids.push(fuzz_block(r, depth + 1));
    if (r.next(2)) kids.push(fuzz_block(r, depth + 1));
    return fuzz_node(nt("blockquote"), nullptr, kids);
  }
  u32 items = 1 + r.next(3);
  for (u32 i = 0; i < items; i++) {
    Array<NodeRef> inl, item;
    fuzz_inline(r, inl);
    item.push(fuzz_node(nt("paragraph"), nullptr, inl));
    if (r.next(3) == 0) item.push(fuzz_block(r, depth + 1));
    kids.push(fuzz_node(nt("list_item"), nullptr, item));
  }
  return fuzz_node(k == 6 ? nt("ordered_list") : nt("bullet_list"), nullptr, kids);
}

static NodeRef fuzz_doc(FuzzRng& r) {
  u32 n = 1 + r.next(4);
  Array<NodeRef> blocks;
  for (u32 i = 0; i < n; i++) blocks.push(fuzz_block(r, 0));
  return fuzz_node(nt("doc"), nullptr, blocks);
}

static void collect_mentions(const Node* d, Array<String>& out) {
  d->descendants([&](const Node* node, i32, const Node*, i32) {
    if (node->type->name == "mention") out.push(node->text_content());
    return true;
  });
}

// The key fuzz's golden corpus: for the first 80 documents, every position's results (the document
// and selection after each key), recorded before the commands were rewritten (#176).
// corpus Keys: 80 seeds, 2014 steps
static const char kKeysCorpus[] =
    "8d2494d4fafc0a8 d0ab8ad2b3c35cabf3e52870b57d116a7c7f7b47e53e4e42eab413 623720ef01e5 904b225 6daaaac3"
    "d81e0a2 74a01f42772421273 ab8dcdc8fa 0c92bdacfb1e66a34bae83b9fb 46b9e5f53ae403404e1 0330a82d29b2 e80"
    "9e7c8d6450b21466fefa54658a2d14e03d2 2ac8aa759f90ad6b2a62f872610a98fc4665d61c69201cc74deb790d1922cad1"
    "513d6f 40f961b33a1b1677a3e4881f8998beab a2868c5a801af2015426 ade33c779fa657d62caab3578afd4d8f8e3fbd5"
    "f82087bc c6c5aa40421ccdc7380 9e67679da39a73abc00fe9d45a40b6b19a0e6d9f431 0930daf39ba841050121 c507df"
    "35b9cfa35250a83297c2 2f0fee 435518de 95fc86d851070 a79a2ddb97fdeb124686f37d05ca2015a72418f1524cfb2 -"
    " eb4337b340e8a78c2dc70046a6b10584a bbd2205355b58030131c5b864211d305a01b4803118c0dcceb02ed8976bc352d7"
    "fcef5e93dcd53348079 df654dc8d31eff98372121af07bed92b923e55f61c9601a37c8d211 71285d60daa1224f96c2e7f7"
    "c9ffb8b0b47d4e8 92398e9c4bedd15829d4541b5c8762e4a d780702fe4d7281 96e112f2a4db2 55c59e95bde7bf06e62f"
    "824f1 7e510b6c4e8d0299ceb4e3675bb9b 03c0 4bec279df3b51fe7eacfd0 08d848a41a4e85800668aabae0a0899666 3"
    "65a1d8ada446a7c16b7 63e68c826cdb5e057 6464 1fe29c204d6d1cfd2f13af181b52bb91b467 7 f446404f9d 4b4145f"
    "bb9928ba06e40515790916f822c13f3cbe0750fa304999 - 32898942980845785111a44f943808 f cba27c107fb3a2a2e5"
    "4d301004 7fd14f8ebf3f514f2e1 4c1614e75b8575d460d7e0f916 50cf2b82 13754fe04f4a1171408509e7e085301eea6"
    "4 620cd054e334acaf02426c1679959e8b3104799ee2e0 1c4e5640ae7edad 78a048149df 0213d26ac89ca56dc707 0c0b"
    "b1 564b8e56d 37a95daf1899b218082a15d9dceb243ddff00d0b8ad0874ca2e9980fa6d c74c8a066f894200b9b4c80 e90"
    "d88cd8e1c28 74027 fda3750054c8302dfe0a6aeae4016157fb23 b79960678 043028063f0e039f835a9b54383bd3ddda5"
    "7369283bc7384ee50fbe058634e9ac 96364f12ef4b1705f24daa8519e331732cee6e54fc04cc54f a8dedb1e9fee3177cfb"
    "d90838 946e2ba45bdfbfa3da4dbcd69c555dd33 835814e78351ff 5ce7be648ba8a639523b51f2a00 323465a3 f c39b0"
    " 698628074652dab80e 9f367a3044534e012ad4387fd69a0f4ac1962e2a02cb10d71ce2bfaba31febb694f0c3f13 68f857"
    "38db1ae492d 97767944437ded51f5046 2a078929b0f58ef71106fe4e9510274 427ac09ab56a2606d0faf7581a24adfbe2"
    " 9ee10c70da37da3b9581142c3dc287d5f2f39a ae0ee08f6d6a40e58923d6a8e7701fca37875b3de458358379289b1";
static const u64 kKeysCorpusTotal = 0xff9cbded6bd7fe2aull;
static const u32 kKeysCorpusDocs = 80;

static void build_pc_keys(Keymap& km, WordStyle style) {
  static const Command kBsStart[] = {delete_selection(), delete_char(-1, StepUnit::Word, WordStyle::Start), join_backward(),
                                     select_node_backward()};
  static const Command kDelStart[] = {delete_selection(), delete_char(1, StepUnit::Word, WordStyle::Start), join_forward(),
                                      select_node_forward()};
  static const Command kBsEnd[] = {delete_selection(), delete_char(-1, StepUnit::Word, WordStyle::End), join_backward(),
                                   select_node_backward()};
  static const Command kDelEnd[] = {delete_selection(), delete_char(1, StepUnit::Word, WordStyle::End), join_forward(),
                                    select_node_forward()};
  String err;
  if (!km.build(pc_base_keymap(), &err, false)) IW_PANIC("%s", err.c_str());
  const KeyBinding overrides[] = {
      {"Ctrl-Backspace", style == WordStyle::Start ? chain_commands(kBsStart) : chain_commands(kBsEnd)},
      {"Ctrl-Delete", style == WordStyle::Start ? chain_commands(kDelStart) : chain_commands(kDelEnd)},
      {"Ctrl-ArrowLeft", arrow(-1, StepUnit::Word, false, style)},
      {"Ctrl-ArrowRight", arrow(1, StepUnit::Word, false, style)},
      {"Shift-Ctrl-ArrowLeft", arrow(-1, StepUnit::Word, true, style)},
      {"Shift-Ctrl-ArrowRight", arrow(1, StepUnit::Word, true, style)},
  };
  for (const KeyBinding& b : overrides) {
    Key k;
    u8 mods;
    if (!parse_key_binding(b.name, &k, &mods, false)) IW_PANIC("bad key %.*s", (int)b.name.len(), b.name.ptr);
    Command* slot = km.map.find(key_code(k, mods));
    if (!slot) IW_PANIC("missing base key %.*s", (int)b.name.len(), b.name.ptr);
    *slot = b.command;
  }
}

static StateRef press_with(const Keymap& km, const StateRef& state, Key key, u8 mods) {
  TestView view(state);
  keymap_handle(km, view, KeyEvent{key, mods});
  return view.state;
}

TEST(model_keys_fuzz_valid_docs_and_selections) {
  MODEL_LEAK_CHECK();
  using platform::ModCtrl;
  using platform::ModShift;
  struct KeyPress {
    Key key;
    u8 mods;
  };
  const KeyPress keys[] = {
      {Key::Backspace, 0}, {Key::Delete, 0}, {Key::Enter, 0}, {Key::Backspace, ModCtrl}, {Key::Delete, ModCtrl},
      {Key::Left, 0},      {Key::Right, 0},  {Key::Up, 0},    {Key::Down, 0},            {Key::Left, ModCtrl | ModShift},
      {Key::Right, ModCtrl}, {Key::Home, 0}, {Key::End, ModShift},
  };
  // kKeysCorpus was recorded with WordStyle::Start; pin that style for the corpus so platforms whose
  // default is WordStyle::End (Linux/macOS) match it, and fuzz WordStyle::End invariants alongside it.
  Keymap start_keys, end_keys;
  build_pc_keys(start_keys, WordStyle::Start);
  build_pc_keys(end_keys, WordStyle::End);
  FuzzRng r{12345};
  u32 runs = 0, changed = 0, failures = 0;
  u32 iterations = IW_DEBUG ? 80 : 400;
  Corpus corpus("Keys", kKeysCorpus, kKeysCorpusTotal, __FILE__, __LINE__);
  String results;
  for (u32 iter = 0; iter < iterations; iter++) {
    bool record = iter < kKeysCorpusDocs;
    if (record) corpus.begin_seed();
    NodeRef d = fuzz_doc(r);
    if (!d || d->check()) {
      if (record) corpus.end_seed();
      continue;
    }
    Array<Selection> positions;
    caret_positions(d.get(), positions);
    d->descendants([&](const Node* node, i32 pos, const Node*, i32) {
      if (node_selectable(node) && !node->is_text() && atom_depth(resolve(d.get(), pos)) < 0 && r.next(3) == 0)
        positions.push(node_selection(d.get(), pos));
      return true;
    });
    if (positions.len > 2) {
      Selection two[] = {positions[0], positions.last()};
      positions.push(multi_selection({two, 2}, 0));
    }
    Array<String> before;
    collect_mentions(d.get(), before);
    for (const Selection& sel : positions) {
      results.clear();
      auto check_after = [&](const StateRef& state, const StateRef& after, const KeyPress& k) {
        runs++;
        if (after.get() != state.get()) changed++;
        const char* problem = after->doc->check();
        if (!problem) problem = selection_problem(after->selection, after->doc.get());
        if (!problem) {
          Array<String> now;
          collect_mentions(after->doc.get(), now);
          for (const String& m : now) {
            bool found = false;
            for (const String& b : before) found = found || b.str() == m.str();
            if (!found) problem = "mention cut apart";
          }
        }
        if (problem) {
          failures++;
          if (failures <= 5) {
            String ds = d->to_string(), ss;
            sel.append_string(ss);
            ::iw::test::fail(__FILE__, __LINE__, "%s\n    key %u mods %u\n    doc %s\n    sel %s", problem, (u32)k.key, k.mods,
                             ds.c_str(), ss.c_str());
          }
        }
      };
      for (const KeyPress& k : keys) {
        StateRef state = make_state(d.get(), {}, &sel);
        StateRef after = press_with(start_keys, state, k.key, k.mods);
        if (record) corpus_state(results, *after, d.get());
        check_after(state, after, k);
        if (k.mods & ModCtrl) check_after(state, press_with(end_keys, state, k.key, k.mods), k);
      }
      if (record) {
        corpus.add(results.str(), [&](String& out) {
          String ds = d->to_string();
          out.appendf("doc %s\n    sel ", ds.c_str());
          sel.append_string(out);
          out.appendf("\n    after each key (document or =, selection):\n%s", results.c_str());
        });
      }
    }
    if (record) corpus.end_seed();
  }
  corpus.finish();
  EXPECTF(failures == 0, "%u failures in %u key presses", failures, runs);
  EXPECTF(changed > runs / 4, "only %u of %u keys changed something", changed, runs);
  bench("keys fuzz: %u key presses, %u changed the state", runs, changed);
}

// ------------------------------------------------------------------------------------------
// Perf tracer

TEST(model_perf_tracer_frames_counters_and_spans) {
  MODEL_LEAK_CHECK();
  perf_reset();
  perf_enable();
  u32 custom = perf_counter_id("test.custom");
  EXPECT_EQ(perf_counter_id("test.custom"), custom);
  EXPECT_EQ(cstr(perf_counter_name(custom)), "test.custom");
  StateRef s = press(make_state(doc(p("ab<a>c"))), Key::Backspace);
  EXPECT_DOC(s->doc, doc(p("ac")));
  perf_add(custom, 3);
  perf_enable(false);
  perf_add(custom, 100);  // ignored while off
  REQUIRE(perf_frame_count() >= 1);
  const PerfFrame& f = perf_frame(perf_frame_count() - 1);
  EXPECT_EQ(cstr(f.name), "command");
  EXPECT_EQ(f.counters[(u32)Counter::StateApply], 1u);
  EXPECT(f.counters[(u32)Counter::Node] > 0 && f.counters[(u32)Counter::Resolve] > 0);
  bool nested = false;
  for (u32 i = 0; i < f.child_count; i++) nested = nested || (cstr(f.children[i].name) == "state.apply" && f.children[i].depth == 1);
  EXPECT(nested);
  bool counted = false;
  for (const PerfSpanStat& st : perf_spans()) counted = counted || (cstr(st.name) == "state.apply" && st.count == 1);
  EXPECT(counted);
  EXPECT_EQ(perf_counter(custom), 3u);
  perf_reset();
  EXPECT_EQ(perf_frame_count(), 0u);
  EXPECT_EQ(perf_counter(custom), 0u);
}

}  // namespace iw::test_model
