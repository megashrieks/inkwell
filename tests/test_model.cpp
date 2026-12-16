// model: schema, nodes, fragments (persistent B-tree), marks, resolved positions, replace.
#include "model_builder.h"
#include "model/perf.h"

namespace iw::test_model {

using namespace iw::test;

// The schema of inkwell-ts packages/core/test/builder.ts.
const Schema* test_schema() {
  static SchemaRef schema;  // released at exit, so leak checkers see no leak
  if (schema) return schema.get();
  static const AttrSpec level[] = {{.name = "level", .default_value = 1}};
  static const AttrSpec order[] = {{.name = "order", .default_value = 1}};
  static const AttrSpec src[] = {{.name = "src", .required = true}};
  static const AttrSpec id[] = {{.name = "id", .required = true}};
  static const AttrSpec href[] = {{.name = "href", .required = true}};
  const NodeSpec nodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "paragraph", .content = "inline*", .group = "block"},
      {.name = "heading", .content = "inline*", .group = "block", .attrs = {level, 1}, .defining = true},
      {.name = "blockquote", .content = "block+", .group = "block", .defining = true},
      {.name = "code_block", .content = "text*", .marks = "", .group = "block", .code = true},
      {.name = "horizontal_rule", .group = "block"},
      {.name = "bullet_list", .content = "list_item+", .group = "block"},
      {.name = "ordered_list", .content = "list_item+", .group = "block", .attrs = {order, 1}},
      {.name = "list_item", .content = "paragraph block*", .defining = true},
      {.name = "text", .group = "inline"},
      {.name = "image", .group = "inline", .inline_ = true, .attrs = {src, 1}, .draggable = true},
      {.name = "hard_break", .group = "inline", .inline_ = true, .selectable = false, .linebreak_replacement = true},
      {.name = "mention", .content = "text*", .marks = "", .group = "inline", .inline_ = true, .attrs = {id, 1}, .atomic = true},
  };
  const MarkSpec marks[] = {
      {.name = "link", .attrs = {href, 1}, .inclusive = false},
      {.name = "em"},
      {.name = "strong"},
      {.name = "code", .excludes = "_", .code = true},
  };
  String err;
  SchemaRef s = schema_create({.nodes = {nodes, IW_COUNT(nodes)}, .marks = {marks, IW_COUNT(marks)}}, &err);
  if (!s) IW_PANIC("test schema: %s", err.c_str());
  schema = move(s);
  static_schemas().push(schema.get());
  return schema.get();
}

TEST(model_schema_flags_and_content) {
  MODEL_LEAK_CHECK();
  const Schema* s = test_schema();
  const NodeType* para = nt("paragraph");
  EXPECT(para->is_textblock && para->inline_content && !para->is_leaf && !para->atomic && para->splittable);
  EXPECT(nt("text")->is_text && nt("text")->is_inline() && nt("text")->atomic && !nt("text")->selectable);
  EXPECT(nt("horizontal_rule")->is_leaf && nt("horizontal_rule")->atomic && nt("horizontal_rule")->selectable);
  EXPECT(nt("mention")->atomic && !nt("mention")->is_leaf && nt("mention")->inline_content);
  EXPECT(nt("code_block")->code && !nt("code_block")->splittable && nt("code_block")->pre_whitespace);
  EXPECT(!nt("code_block")->allows_mark_type(mt("strong")) && para->allows_mark_type(mt("strong")));
  EXPECT(nt("heading")->defining_as_context && nt("heading")->defining_for_content);
  EXPECT(nt("image")->has_required_attrs() && !nt("heading")->has_required_attrs());
  EXPECT(s->linebreak_replacement == nt("hard_break"));
  EXPECT(mt("code")->excludes(mt("strong")) && mt("strong")->excludes(mt("strong")) && !mt("strong")->excludes(mt("em")));
  EXPECT(!mt("link")->inclusive && mt("em")->inclusive);
  // Expressions shared between types compile once; groups expand in schema order.
  EXPECT(nt("paragraph")->content_match == nt("heading")->content_match);
  EXPECT(nt("doc")->content_match->default_type() == para);
  EXPECT(nt("list_item")->content_match->repeat_state == nullptr);
  EXPECT(nt("doc")->content_match->repeat_state != nullptr && nt("doc")->content_match->repeat_min == 1);
  TypeList wrap;
  EXPECT(nt("doc")->content_match->find_wrapping(nt("list_item"), &wrap));
  EXPECT(wrap.count == 1 && wrap[0] == nt("bullet_list"));
  EXPECT(nt("doc")->content_match->find_wrapping(para, &wrap) && wrap.count == 0);
  EXPECT(!nt("code_block")->content_match->find_wrapping(para, &wrap));

  String err;
  const NodeSpec bad[] = {{.name = "doc", .content = "paragraph+"}, {.name = "text"}};
  EXPECT(!schema_create({.nodes = {bad, 2}}, &err));
  EXPECT(err.len() > 0);
  err.clear();
  const NodeSpec mixed[] = {{.name = "doc", .content = "(text | block)+"}, {.name = "block", .content = "text*", .group = "block"}, {.name = "text"}};
  EXPECT(!schema_create({.nodes = {mixed, 3}}, &err));
  EXPECT(find(err.str(), "inline and block node types cannot be combined") >= 0);
  err.clear();
  static const AttrSpec req[] = {{.name = "x", .required = true}};
  const NodeSpec dead[] = {{.name = "doc", .content = "thing"}, {.name = "thing", .attrs = {req, 1}}, {.name = "text"}};
  EXPECT(!schema_create({.nodes = {dead, 3}}, &err));
  EXPECT(find(err.str(), "a mandatory node can only be text or a type with required attributes") >= 0);
}

TEST(model_build_and_print) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("hel<a>lo ", strong("wor<b>ld")), ul(li(p("x<c>"))), p(mention("bob"), em("it")));
  EXPECT_EQ(d->to_string().str(), "doc(paragraph(\"hello \", strong(\"world\")), bullet_list(list_item(paragraph(\"x\"))), "
                                  "paragraph(mention(\"@bob\"), em(\"it\")))");
  EXPECT_EQ(d.tag("a"), 4);
  EXPECT_EQ(d.tag("b"), 10);
  EXPECT_EQ(d.tag("c"), 17);
  EXPECT_EQ(d->content_size(), 30);
  EXPECT(d->check() == nullptr);
  EXPECT_EQ(d->text_content().str(), "hello worldx@bobit");
  EXPECT_EQ(d->text_between(0, d->content_size(), "|").str(), "hello world|x|@bobit");
  ResolvedPos r = resolve(d.get(), d.tag("c"));
  EXPECT_EQ(r.depth, 3);
  EXPECT(r.parent()->type == nt("paragraph"));
  EXPECT_EQ(r.parent_offset, 1);
  EXPECT_EQ(r.start(), 16);
  EXPECT_EQ(r.end(), 17);
  EXPECT_EQ(r.before(1), 13);
  EXPECT_EQ(r.after(1), 20);
  EXPECT_EQ(r.index(0), 1);
  String rs;
  r.append_string(rs);
  EXPECT_EQ(rs.str(), "bullet_list_1/list_item_0/paragraph_0:1");
  ResolvedPos inside = resolve(d.get(), 3);
  EXPECT_EQ(inside.text_offset(), 2);
  EXPECT_EQ(inside.node_after()->text(), "llo ");
  EXPECT_EQ(inside.node_before()->text(), "he");
  MarkSetRef m = resolve(d.get(), d.tag("b")).marks();
  EXPECT(m && m->count == 1 && m->items()[0]->type == mt("strong"));
  EXPECT(d->node_at(1)->is_text());
  EXPECT(d->node_at(13)->type == nt("bullet_list"));
  EXPECT(d->node_at(14)->type == nt("list_item"));
  // Equal structure, separate objects.
  Tagged d2 = doc(p("hello ", strong("world")), ul(li(p("x"))), p(mention("bob"), em("it")));
  EXPECT(d->eq(d2.get()) && d.get() != d2.get());
}

TEST(model_marks_interned) {
  MODEL_LEAK_CHECK();
  MarkRef a = mt("link")->create(attrs(mt("link"), "href", "x").get());
  MarkRef b = mt("link")->create(attrs(mt("link"), "href", "x").get());
  MarkRef c = mt("link")->create(attrs(mt("link"), "href", "y").get());
  EXPECT(a.get() == b.get() && a.get() != c.get());
  const Mark* strong_m = mt("strong")->instance;
  MarkSetRef s1 = add_to_set(strong_m, nullptr);
  MarkSetRef s2 = add_to_set(mt("em")->instance, s1.get());
  EXPECT_EQ(s2->count, 2);
  EXPECT(s2->items()[0]->type == mt("em"));  // sorted by rank
  MarkSetRef s3 = add_to_set(a.get(), s2.get());
  EXPECT_EQ(s3->count, 3);
  MarkSetRef s4 = add_to_set(c.get(), s3.get());  // link excludes link
  EXPECT(s4->items()[0] == c.get() && s4->count == 3);
  MarkSetRef s5 = add_to_set(mt("code")->instance, s3.get());  // code excludes everything
  EXPECT(s5->count == 1 && s5->items()[0]->type == mt("code"));
  MarkSetRef s6 = add_to_set(strong_m, s5.get());  // excluded by code
  EXPECT(s6.get() == s5.get());
  MarkSetRef again = add_to_set(mt("em")->instance, add_to_set(strong_m, nullptr).get());
  EXPECT(again.get() == s2.get());
  EXPECT(remove_from_set(strong_m, s2.get()).get() == add_to_set(mt("em")->instance, nullptr).get());
  EXPECT(mt("link")->remove_from_set(s3.get()).get() == s2.get());
}

// Fragment sharedPrefix/sharedSuffix against a naive scan under random edits (fragment.test.ts).
static NodeRef para(const char* s, i32 n) {
  String t;
  t.appendf("%s%d", s, n);
  NodeRef text = text_node(test_schema(), t.str());
  return nt("paragraph")->create_with(nullptr, text.get());
}

static i32 naive_shared(const Fragment& a, const Fragment& b, i32 dir, i32 maxn = 0x7FFFFFFF) {
  Array<const Node*> x, y;
  a.collect(0, a.child_count(), x);
  b.collect(0, b.child_count(), y);
  i32 lim = min(min((i32)x.len, (i32)y.len), maxn);
  i32 n = 0;
  if (dir > 0)
    while (n < lim && x[(u32)n] == y[(u32)n]) n++;
  else
    while (n < lim && x[x.len - 1 - (u32)n] == y[y.len - 1 - (u32)n]) n++;
  return n;
}

static bool fragment_valid(const Chunk* c, i32 height, bool root) {
  if (!c) return true;
  if (c->height != height) return false;
  if (c->height == 0) {
    u32 size = 0;
    for (u32 i = 0; i < c->width; i++) size += c->items()[i]->size_;
    return c->count == c->width && c->size == size && c->width <= (u32)kLeafMax && (root || c->width > 0);
  }
  u32 size = 0, count = 0;
  for (u32 i = 0; i < c->width; i++) {
    if (!fragment_valid(c->kids()[i], height - 1, false)) return false;
    size += c->kids()[i]->size;
    count += c->kids()[i]->count;
  }
  return c->size == size && c->count == count && c->width <= (u32)kBranchMax && (root ? c->width >= 2 : c->width >= 1);
}

TEST(model_fragment_shared_edges_match_naive_scan) {
  MODEL_LEAK_CHECK();
  u32 seed = 7;
  auto rand = [&](u32 n) {
    seed = (seed * 1103515245u + 12345u) & 0x7fffffffu;
    return (i32)(seed % n);
  };
  const i32 sizes[] = {0, 1, 5, 31, 32, 33, 100, 1000, 5000};
  u32 bad = 0, invalid = 0;
  for (i32 round = 0; round < (IW_DEBUG ? 60 : 300); round++) {
    i32 size = sizes[rand(9)];
    Array<NodeRef> nodes;
    for (i32 i = 0; i < size; i++) nodes.push(para("p", i));
    Array<const Node*> raw;
    for (const NodeRef& n : nodes) raw.push(n.get());
    Fragment frag = Fragment::from_array(raw.slice());
    for (i32 edit = 0; edit < 40; edit++) {
      Fragment prev = frag;
      i32 kind = rand(4);
      i32 n = frag.child_count();
      if (kind == 0 && n) {
        NodeRef r = para("r", edit);
        frag = frag.replace_child(rand((u32)n), r.get());
      } else if (kind == 1) {
        i32 at = rand((u32)n + 1);
        Array<NodeRef> ins;
        for (i32 k = rand(70); k >= 0; k--) ins.push(para("i", k));
        Array<const Node*> ir;
        for (const NodeRef& x : ins) ir.push(x.get());
        frag = frag.splice(at, at, ir.slice());
      } else if (kind == 2 && n) {
        i32 a = rand((u32)n), b = min(n, a + rand(80));
        frag = frag.splice(a, b, Slice<const Node* const>());
      } else if (n) {
        i32 a = rand((u32)n), b = min(n, a + rand(5));
        NodeRef x = para("x", 0);
        const Node* xp = x.get();
        frag = frag.splice(a, b, Slice<const Node* const>(&xp, 1));
      }
      if (!fragment_valid(frag.root, frag.height(), true)) invalid++;
      i32 p1 = prev.shared_prefix(frag), p2 = naive_shared(prev, frag, 1);
      i32 lim = min(prev.child_count(), frag.child_count()) - p1;
      i32 s1 = prev.shared_suffix(frag, lim), s2 = naive_shared(prev, frag, -1, lim);
      i32 s3 = prev.shared_suffix(frag), s4 = naive_shared(prev, frag, -1);
      if (p1 != p2 || s1 != s2 || s3 != s4) bad++;
    }
  }
  EXPECT_EQ(bad, 0);
  EXPECT_EQ(invalid, 0);
}

// Joining a run of adjacent same-markup text nodes copies each byte once (#374): 100,000 one-byte
// runs used to copy about 5e9 bytes, rebuilding the joined text for every node.
TEST(model_fragment_joins_text_runs_in_one_pass) {
  MODEL_LEAK_CHECK();
  const Schema* s = test_schema();
  MarkRef strong = s->mark_type("strong")->create();
  MarkSetRef bold = add_to_set(strong.get(), nullptr);
  NodeRef a = text_node(s, "a", bold.get());
  NodeRef b = text_node(s, "b", bold.get());
  NodeRef plain = text_node(s, "cd");
  const u32 n = 100000;
  Array<const Node*> raw;
  for (u32 i = 0; i < n; i++) raw.push(i % 2 ? b.get() : a.get());
  raw.push(plain.get());
  raw.push(plain.get());
  raw.push(a.get());
  perf_reset();
  perf_enable();
  Fragment f = Fragment::from_array(raw.slice());
  perf_enable(false);
  u64 nodes = perf_counter((u32)Counter::Node), bytes = perf_counter((u32)Counter::TextBytes);
  perf_reset();
  REQUIRE_EQ(f.child_count(), 3);
  EXPECT_EQ(f.child(0)->text().len(), (usize)n);
  EXPECT(starts_with(f.child(0)->text(), "abab") && f.child(0)->marks == bold.get());
  EXPECT(f.child(1)->text() == "cdcd" && !f.child(1)->marks);
  EXPECT(f.child(2) == a.get());  // a lone node is kept, not copied
  EXPECT_EQ(nodes, 2u);
  EXPECT_EQ(bytes, (u64)n + 4);
}
TEST(model_fragment_btree_operations) {
  MODEL_LEAK_CHECK();
  Array<NodeRef> nodes;
  for (i32 i = 0; i < 5000; i++) nodes.push(para("b", i));
  Array<const Node*> raw;
  for (const NodeRef& n : nodes) raw.push(n.get());
  Fragment f = Fragment::from_array(raw.slice());
  EXPECT_EQ(f.child_count(), 5000);
  EXPECT(f.height() >= 2);
  i32 pos = 0;
  bool ok = true;
  for (i32 i = 0; i < 5000; i++) {
    ok = ok && f.child(i) == nodes[(u32)i].get() && f.offset_at(i) == pos;
    IndexOffset at = f.find_index(pos + 1);
    ok = ok && at.index == i && at.offset == pos;
    pos += nodes[(u32)i]->node_size();
  }
  EXPECT(ok);
  EXPECT_EQ(f.size(), pos);
  // cut in the middle of a large fragment shares the untouched part.
  i32 from = f.offset_at(100) + 3, to = f.offset_at(4000) + 2;
  Fragment c = f.cut(from, to);
  EXPECT_EQ(c.child_count(), 3901);
  EXPECT_EQ(c.size(), to - from + 2);  // the two cut paragraphs keep both boundaries
  EXPECT(c.child(1) == f.child(101));
  Fragment s = f.slice_children(10, 20);
  EXPECT_EQ(s.child_count(), 10);
  EXPECT(s.child(0) == f.child(10));
  Fragment a = s.append(s);
  EXPECT_EQ(a.child_count(), 20);
  i32 visited = 0;
  f.nodes_between(f.offset_at(10), f.offset_at(12), [&](const Node*, i32, const Node*, i32) {
    visited++;
    return true;
  });
  EXPECT_EQ(visited, 4);  // two paragraphs and their text
}

// ---------------------------------------------------------------------------------------------
// Gap tests before the model rewrite (#176): each pins today's result.

static void gap_append(String& s, const Node* n) {
  if (n) n->append_string(s);
  else s.append("null");
}

static String gap_str(const Node* n) {
  String s;
  gap_append(s, n);
  return s;
}

static String gap_frag(const Fragment& f) {
  String s;
  f.append_string(s);
  return s;
}

static String gap_slice(const DocSlice& slice) {
  String s;
  slice.append_string(s);
  return s;
}

// "link=\"x\", em": types in set order, with their attribute values.
static String gap_set(const MarkSet* set) {
  String s;
  for (u32 i = 0; i < set_count(set); i++) {
    const Mark* m = set->items()[i];
    if (i) s.append(", ");
    s.append(m->type->name);
    for (u32 a = 0; m->attrs && a < m->attrs->count; a++) {
      s.append('=');
      append_value(s, (*m->attrs)[a]);
    }
  }
  return s;
}

static String gap_pos(const Node* d, i32 pos) {
  ResolvedPos r = resolve(d, pos);
  String s;
  s.appendf("d%d i%d a%d t%d s%d e%d", r.depth, r.index(), r.index_after(), r.text_offset(), r.start(), r.end());
  return s;
}

// "child_before child_after / node_before node_after"
static String gap_around(const Node* d, i32 pos) {
  ResolvedPos r = resolve(d, pos);
  NodeRef before = r.node_before(), after = r.node_after();
  String s;
  gap_append(s, r.child_before());
  s.append(' ');
  gap_append(s, r.child_after());
  s.append(" / ");
  gap_append(s, before.get());
  s.append(' ');
  gap_append(s, after.get());
  return s;
}

static String gap_child(Node::ChildAt c) {
  String s = gap_str(c.node);
  s.appendf(" %d %d", c.index, c.offset);
  return s;
}

static String gap_marks(const Node* d, i32 pos) {
  MarkSetRef m = resolve(d, pos).marks();
  return gap_set(m.get());
}

static String gap_across(const Node* d, i32 from, i32 to) {
  MarkSetRef out;
  if (!resolve(d, from).marks_across(resolve(d, to), &out)) return String(Str("false"));
  return gap_set(out.get());
}

static String gap_edges(const ContentMatch* m) {
  String s;
  for (const ContentEdge& e : m->edges) {
    if (s.len()) s.append(", ");
    s.append(e.type->name);
  }
  return s;
}

static String gap_fill(const ContentMatch* m, const Fragment& after, bool to_end, i32 start = 0, const ContentMatch* truth = nullptr) {
  Fragment out;
  if (!m->fill_before(after, to_end, start, truth, &out)) return String(Str("false"));
  return gap_frag(out);
}

// "edges / fill to a valid end / default type"
static String gap_box(const ContentMatch* m) {
  String s = gap_edges(m);
  s.append(" / ");
  s.append(gap_fill(m, Fragment(), true).str());
  s.append(" / ");
  const NodeType* t = m->default_type();
  s.append(t ? t->name : Str("null"));
  return s;
}

static String gap_wrap(const ContentMatch* m, const NodeType* target) {
  TypeList w;
  if (!m->find_wrapping(target, &w)) return String(Str("false"));
  String s;
  for (i32 i = 0; i < w.count; i++) {
    if (i) s.append(", ");
    s.append(w[i]->name);
  }
  return s;
}

static bool gap_is_doc(const Node* n, const void*) { return n->type->name == "doc"; }

static String gap_range(const Node* d, i32 from, i32 to, NodePred pred = nullptr) {
  NodeRange r;
  if (!block_range(resolve(d, from), resolve(d, to), &r, pred)) return String(Str("false"));
  String s;
  s.appendf("d%d %d..%d i%d..%d", r.depth, r.start(), r.end(), r.start_index(), r.end_index());
  return s;
}

static const char* const gap_box_names[] = {"box0", "box1", "box2", "box3", "box4", "box5", "box6", "box7",
                                            "box8", "box9", "box10", "box11", "box12", "box13", "box14", "box15"};

// Blocks paragraph, heading and the leaves aa, bb, cc, dd; inline text, image (src required) and
// hard_break; box<i> has contents[i] and no group.
static SchemaRef gap_box_schema(Slice<const Str> contents, String* err = nullptr) {
  static const AttrSpec src[] = {{.name = "src", .required = true}};
  IW_CHECK(contents.len <= IW_COUNT(gap_box_names));
  Array<NodeSpec> nodes;
  nodes.push({.name = "doc", .content = "block+"});
  nodes.push({.name = "paragraph", .content = "inline*", .group = "block"});
  nodes.push({.name = "heading", .content = "inline*", .group = "block"});
  nodes.push({.name = "aa", .group = "block"});
  nodes.push({.name = "bb", .group = "block"});
  nodes.push({.name = "cc", .group = "block"});
  nodes.push({.name = "dd", .group = "block"});
  nodes.push({.name = "text", .group = "inline"});
  nodes.push({.name = "image", .group = "inline", .inline_ = true, .attrs = {src, 1}});
  nodes.push({.name = "hard_break", .group = "inline", .inline_ = true});
  for (usize i = 0; i < contents.len; i++) nodes.push({.name = cstr(gap_box_names[i]), .content = contents[i]});
  return schema_create({.nodes = nodes.slice()}, err);
}

static bool gap_schema_fails(Slice<const NodeSpec> nodes, Slice<const MarkSpec> marks = {}) {
  String err;
  SchemaRef s = schema_create({.nodes = nodes, .marks = marks}, &err);
  return !s && err.len() > 0;
}

static bool gap_content_fails(Str content) {
  static const AttrSpec src[] = {{.name = "src", .required = true}};
  const NodeSpec nodes[] = {
      {.name = "doc", .content = content},
      {.name = "paragraph", .content = "inline*", .group = "block"},
      {.name = "text", .group = "inline"},
      {.name = "image", .group = "inline", .inline_ = true, .attrs = {src, 1}},
  };
  return gap_schema_fails({nodes, IW_COUNT(nodes)});
}

static NodeRef gap_para(i32 i) {
  String t;
  t.appendf("x%02d", i);
  NodeRef text = text_node(test_schema(), t.str());
  return nt("paragraph")->create_with(nullptr, text.get());
}

TEST(model_resolve_index_after_at_textblock_end) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("ab"));
  EXPECT_EQ(gap_pos(d.get(), 0).str(), "d0 i0 a0 t0 s0 e4");
  EXPECT_EQ(gap_pos(d.get(), 1).str(), "d1 i0 a0 t0 s1 e3");
  EXPECT_EQ(gap_pos(d.get(), 2).str(), "d1 i0 a1 t1 s1 e3");
  EXPECT_EQ(gap_pos(d.get(), 3).str(), "d1 i1 a1 t0 s1 e3");
  EXPECT_EQ(gap_pos(d.get(), 4).str(), "d0 i1 a1 t0 s0 e4");
  ResolvedPos r = resolve(d.get(), 2);
  EXPECT_EQ(r.index_after(0), 1);
  EXPECT_EQ(r.before(1), 0);
  EXPECT_EQ(r.after(1), 4);
  EXPECT_EQ(r.before(2), 2);
  EXPECT_EQ(r.after(2), 2);

  Tagged m = doc(p("ab", img(), "cd"));
  EXPECT_EQ(gap_around(m.get(), 1).str(), "null \"ab\" / null \"ab\"");
  EXPECT_EQ(gap_around(m.get(), 2).str(), "\"ab\" \"ab\" / \"a\" \"b\"");
  EXPECT_EQ(gap_around(m.get(), 3).str(), "\"ab\" image / \"ab\" image");
  EXPECT_EQ(gap_around(m.get(), 4).str(), "image \"cd\" / image \"cd\"");
  EXPECT_EQ(gap_around(m.get(), 5).str(), "\"cd\" \"cd\" / \"c\" \"d\"");
  EXPECT_EQ(gap_around(m.get(), 6).str(), "\"cd\" null / \"cd\" null");
  ResolvedPos q = resolve(m.get(), 2);
  EXPECT_EQ(q.pos_at_index(0, 1), 1);
  EXPECT_EQ(q.pos_at_index(1, 1), 3);
  EXPECT_EQ(q.pos_at_index(2, 1), 4);
  EXPECT_EQ(q.pos_at_index(3, 1), 6);
  EXPECT_EQ(q.pos_at_index(0, 0), 0);
  EXPECT_EQ(q.pos_at_index(1, 0), 7);
  EXPECT_EQ(q.shared_depth(5), 1);
  EXPECT_EQ(q.shared_depth(7), 0);
  EXPECT_EQ(gap_str(m->node_at(0)).str(), "paragraph(\"ab\", image, \"cd\")");
  EXPECT_EQ(gap_str(m->node_at(1)).str(), "\"ab\"");
  EXPECT_EQ(gap_str(m->node_at(2)).str(), "\"ab\"");
  EXPECT_EQ(gap_str(m->node_at(3)).str(), "image");
  EXPECT_EQ(gap_str(m->node_at(6)).str(), "null");
  EXPECT_EQ(gap_str(m->node_at(7)).str(), "null");
  const Node* para_node = m->child(0);
  EXPECT_EQ(gap_child(para_node->child_after(0)).str(), "\"ab\" 0 0");
  EXPECT_EQ(gap_child(para_node->child_after(1)).str(), "\"ab\" 0 0");
  EXPECT_EQ(gap_child(para_node->child_after(2)).str(), "image 1 2");
  EXPECT_EQ(gap_child(para_node->child_after(5)).str(), "null 3 5");
  EXPECT_EQ(gap_child(para_node->child_before(0)).str(), "null 0 0");
  EXPECT_EQ(gap_child(para_node->child_before(1)).str(), "\"ab\" 0 0");
  EXPECT_EQ(gap_child(para_node->child_before(2)).str(), "\"ab\" 0 0");
  EXPECT_EQ(gap_child(para_node->child_before(3)).str(), "image 1 2");
  EXPECT_EQ(gap_child(para_node->child_before(5)).str(), "\"cd\" 2 3");
}

// Paths deeper than the inline levels (12) and than 64 levels.
TEST(model_resolve_deep_paths) {
  MODEL_LEAK_CHECK();
  Tagged t = p("x");
  for (i32 i = 0; i < 14; i++) t = blockquote(t);
  Tagged d = doc(t);
  ResolvedPos copy;
  {
    ResolvedPos r = resolve(d.get(), 16);
    EXPECT_EQ(r.depth, 15);
    bool ok = r.start(0) == 0 && r.end(0) == 31;
    for (i32 k = 1; k <= 15; k++) ok = ok && r.start(k) == k && r.before(k) == k - 1 && r.after(k) == 32 - k && r.end(k) == 31 - k;
    EXPECT(ok);
    String want, got;
    for (i32 k = 0; k < 14; k++) want.append("blockquote_0/");
    want.append("paragraph_0:1");
    r.append_string(got);
    EXPECT_EQ(got.str(), want.str());
    copy = r;
  }
  EXPECT(copy.depth == 15 && copy.parent()->type == nt("paragraph") && copy.node(14)->type == nt("blockquote"));
  EXPECT_EQ(copy.end(), 16);

  Tagged u = p("x");
  for (i32 i = 0; i < 70; i++) u = blockquote(u);
  Tagged deep = doc(u);
  ResolvedPos r = resolve(deep.get(), 71);
  EXPECT_EQ(r.depth, 71);
  EXPECT_EQ(r.after(1), 143);
  EXPECT_EQ(r.end(70), 73);
  EXPECT(r.parent()->type == nt("paragraph") && r.node(70)->type == nt("blockquote") && r.index(70) == 0);
}

TEST(model_marks_at_non_inclusive_link_edges) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("a", link("x", "bc"), "d"));
  EXPECT_EQ(gap_marks(d.get(), 1).str(), "");
  EXPECT_EQ(gap_marks(d.get(), 2).str(), "");
  EXPECT_EQ(gap_marks(d.get(), 3).str(), "link=\"x\"");
  EXPECT_EQ(gap_marks(d.get(), 4).str(), "");
  EXPECT_EQ(gap_marks(d.get(), 5).str(), "");
  Tagged lead = doc(p(link("x", "ab"), "c"));
  EXPECT_EQ(gap_marks(lead.get(), 1).str(), "");
  EXPECT_EQ(gap_marks(lead.get(), 2).str(), "link=\"x\"");
  EXPECT_EQ(gap_marks(lead.get(), 3).str(), "");
  Tagged emd = doc(p(em("ab"), "c"));
  EXPECT_EQ(gap_marks(emd.get(), 1).str(), "em");
  EXPECT_EQ(gap_marks(emd.get(), 3).str(), "em");
  Tagged nested = doc(p(em("a", link("x", "b")), "c"));
  EXPECT_EQ(gap_marks(nested.get(), 3).str(), "em");
  Tagged empty = doc(p());
  EXPECT_EQ(gap_marks(empty.get(), 1).str(), "");
  Tagged tail = doc(p("a", link("x", "b")));
  EXPECT_EQ(gap_marks(tail.get(), 3).str(), "");
  Tagged both = doc(p(link("x", "a"), link("x", em("b"))));
  EXPECT_EQ(gap_marks(both.get(), 2).str(), "link=\"x\"");

  EXPECT_EQ(gap_across(d.get(), 2, 3).str(), "link=\"x\"");
  EXPECT_EQ(gap_across(d.get(), 2, 4).str(), "");
  EXPECT_EQ(gap_across(d.get(), 2, 5).str(), "");
  EXPECT_EQ(gap_across(d.get(), 1, 2).str(), "");
  EXPECT_EQ(gap_across(d.get(), 5, 5).str(), "false");
  EXPECT_EQ(gap_across(d.get(), 0, 1).str(), "false");
  Tagged bold = doc(p(strong("ab"), "c"));
  EXPECT_EQ(gap_across(bold.get(), 1, 3).str(), "strong");
}

TEST(model_content_match_fill_before_required_child) {
  MODEL_LEAK_CHECK();
  Fragment none;
  EXPECT_EQ(gap_fill(nt("blockquote")->content_match, none, true).str(), "paragraph");
  EXPECT_EQ(gap_fill(nt("doc")->content_match, none, false).str(), "");
  EXPECT_EQ(gap_fill(nt("doc")->content_match, none, true).str(), "paragraph");
  EXPECT_EQ(gap_fill(nt("bullet_list")->content_match, none, true).str(), "list_item(paragraph)");
  Tagged list = ul(li(p("b")));
  Tagged pa = p("a");
  Tagged item = li(p("c"));
  Fragment list_frag = Fragment::from_node(list.get());
  Fragment para_frag = Fragment::from_node(pa.get());
  Fragment item_frag = Fragment::from_node(item.get());
  EXPECT_EQ(gap_fill(nt("list_item")->content_match, list_frag, true).str(), "paragraph");
  EXPECT_EQ(gap_fill(nt("code_block")->content_match, para_frag, true).str(), "false");
  EXPECT_EQ(gap_fill(nt("list_item")->content_match, item_frag, true).str(), "false");
  // With truth: the state the valid content is in at start_index.
  Tagged l = li(p("a"), ul(li(p("b"))));
  const ContentMatch* at1 = l->content_match_at(1);
  EXPECT_EQ(gap_fill(nt("list_item")->content_match, l->content(), true, 1, at1).str(), "paragraph");
  EXPECT_EQ(gap_fill(at1, l->content(), true, 1, at1).str(), "");

  NodeRef filled = nt("blockquote")->create_and_fill();
  EXPECT_EQ(gap_str(filled.get()).str(), "blockquote(paragraph)");
  filled = nt("bullet_list")->create_and_fill();
  EXPECT_EQ(gap_str(filled.get()).str(), "bullet_list(list_item(paragraph))");
  EXPECT(!nt("image")->create_and_fill());
  filled = nt("list_item")->create_and_fill(nullptr, &list_frag);
  EXPECT_EQ(gap_str(filled.get()).str(), "list_item(paragraph, bullet_list(list_item(paragraph(\"b\"))))");
  EXPECT(!nt("doc")->create_and_fill(nullptr, &item_frag));
  EXPECT(!nt("paragraph")->create_and_fill(nullptr, &para_frag));
}

// Edge order is not the order of the expression text: for "aa? bb" the edge for bb comes first,
// and fill_before and default_type take the first edge that works.
TEST(model_fill_before_tie_order) {
  MODEL_LEAK_CHECK();
  const Str contents[] = {
      "(heading | paragraph)", "(paragraph | heading)", "heading? paragraph", "paragraph* heading", "aa? bb",
      "aa* bb", "(aa? bb) | cc", "(aa? bb)* cc", "(aa | bb? cc) dd", "(aa bb | aa cc)", "(image | hard_break)",
      "(text | hard_break)",
  };
  String err;
  SchemaRef s = gap_box_schema({contents, IW_COUNT(contents)}, &err);
  REQUIRE(s);
  BuilderSchema scope(s.get());
  EXPECT_EQ(gap_box(nt("doc")->content_match).str(), "paragraph, heading, aa, bb, cc, dd / paragraph / paragraph");
  EXPECT_EQ(gap_box(nt("box0")->content_match).str(), "heading, paragraph / heading / heading");
  EXPECT_EQ(gap_box(nt("box1")->content_match).str(), "paragraph, heading / paragraph / paragraph");
  EXPECT_EQ(gap_box(nt("box2")->content_match).str(), "paragraph, heading / paragraph / paragraph");
  EXPECT_EQ(gap_box(nt("box3")->content_match).str(), "heading, paragraph / heading / heading");
  EXPECT_EQ(gap_box(nt("box4")->content_match).str(), "bb, aa / bb / bb");
  EXPECT_EQ(gap_box(nt("box5")->content_match).str(), "bb, aa / bb / bb");
  EXPECT_EQ(gap_box(nt("box6")->content_match).str(), "bb, aa, cc / bb / bb");
  EXPECT_EQ(gap_box(nt("box7")->content_match).str(), "cc, bb, aa / cc / cc");
  EXPECT_EQ(gap_box(nt("box8")->content_match).str(), "cc, aa, bb / cc, dd / cc");
  EXPECT_EQ(gap_box(nt("box9")->content_match).str(), "aa / aa, cc / aa");
  EXPECT_EQ(gap_edges(nt("box9")->content_match->match_type(nt("aa"))).str(), "cc, bb");
  EXPECT_EQ(gap_box(nt("box10")->content_match).str(), "image, hard_break / hard_break / hard_break");
  EXPECT_EQ(gap_box(nt("box11")->content_match).str(), "text, hard_break / hard_break / hard_break");
}

TEST(model_find_wrapping_two_levels) {
  MODEL_LEAK_CHECK();
  const ContentMatch* list = nt("bullet_list")->content_match;
  EXPECT_EQ(gap_wrap(list, nt("text")).str(), "list_item, paragraph");
  EXPECT_EQ(gap_wrap(nt("blockquote")->content_match, nt("text")).str(), "paragraph");
  TypeList w1, w2;
  EXPECT(list->find_wrapping(nt("text"), &w1) && list->find_wrapping(nt("text"), &w2) && w1.types == w2.types);
  EXPECT_EQ(gap_wrap(nt("blockquote")->content_match, nt("list_item")).str(), "bullet_list");
  EXPECT_EQ(gap_wrap(nt("paragraph")->content_match, nt("paragraph")).str(), "false");

  const NodeSpec nodes[] = {
      {.name = "top", .content = "outer"},       {.name = "outer", .content = "middle"},
      {.name = "middle", .content = "inner"},    {.name = "inner", .content = "text*"},
      {.name = "holder", .content = "pair"},     {.name = "pair", .content = "inner inner"},
      {.name = "ring_a", .content = "ring_b"},   {.name = "ring_b", .content = "ring_a | inner"},
      {.name = "text"},
  };
  String err;
  SchemaRef s = schema_create({.nodes = {nodes, IW_COUNT(nodes)}, .top_node = "top"}, &err);
  REQUIRE(s);
  BuilderSchema scope(s.get());
  EXPECT_EQ(gap_wrap(nt("top")->content_match, nt("text")).str(), "outer, middle, inner");
  // Wrappers below the first level must end validly after the next one: pair needs two inners.
  EXPECT_EQ(gap_wrap(nt("holder")->content_match, nt("text")).str(), "false");
  EXPECT_EQ(gap_wrap(nt("holder")->content_match, nt("inner")).str(), "pair");
  // Wrapper types that contain each other: the search ends.
  EXPECT_EQ(gap_wrap(nt("ring_a")->content_match, nt("inner")).str(), "ring_b");
  EXPECT_EQ(gap_wrap(nt("ring_a")->content_match, nt("text")).str(), "ring_b, inner");
  EXPECT_EQ(gap_wrap(nt("ring_a")->content_match, nt("holder")).str(), "false");
}

TEST(model_schema_errors_for_bad_expression_strings) {
  MODEL_LEAK_CHECK();
  const Str bad[] = {
      "(paragraph", "nosuchnode", "paragraph{x}", "paragraph{", "paragraph{,2}", "paragraph{1,", "paragraph{1",
      "paragraph{1,2", "paragraph)", "|paragraph", "()", "paragraph |", "2", "{2}", "text+", "image",
      "(image | text)",
  };
  for (Str b : bad) EXPECTF(gap_content_fails(b), "content \"%.*s\"", (int)b.len(), b.ptr);
  EXPECT(!gap_content_fails("paragraph+"));

  const Str contents[] = {"paragraph{2,1}", "paragraph{0}", "", "  ", "inline*", "paragraph block*"};
  SchemaRef s = gap_box_schema({contents, IW_COUNT(contents)});
  REQUIRE(s);
  BuilderSchema scope(s.get());
  Tagged pa = p("a");
  const Node* three[] = {pa.get(), pa.get(), pa.get()};
  const NodeType* range = nt("box0");
  EXPECT(!range->valid_content(Fragment::from_array({three, 1})));
  EXPECT(range->valid_content(Fragment::from_array({three, 2})));
  EXPECT(!range->valid_content(Fragment::from_array({three, 3})));
  EXPECT(!nt("box1")->is_leaf && nt("box2")->is_leaf && nt("box3")->is_leaf);
  const ContentMatch* any = nt("box4")->content_match;
  EXPECT(any->repeat_state == any && any->repeat_min == 0);
  EXPECT(nt("doc")->content_match->repeat_state && nt("doc")->content_match->repeat_min == 1);
  EXPECT(!nt("box5")->content_match->repeat_state);
}

TEST(model_schema_errors_for_bad_specs) {
  MODEL_LEAK_CHECK();
  static const AttrSpec level[] = {{.name = "level", .default_value = 1}};
  static const AttrSpec bad_validate[] = {{.name = "x", .validate = "integer"}};
  const NodeSpec base[] = {{.name = "doc", .content = "paragraph+"}, {.name = "paragraph", .content = "text*"}, {.name = "text"}};
  const MarkSpec em_spec[] = {{.name = "em"}};
  EXPECT(!gap_schema_fails({base, 3}, {em_spec, 1}));
  const NodeSpec dup[] = {{.name = "doc", .content = "paragraph+"}, {.name = "paragraph", .content = "text*"}, {.name = "paragraph"}, {.name = "text"}};
  EXPECT(gap_schema_fails({dup, 4}));
  const MarkSpec dup_marks[] = {{.name = "em"}, {.name = "em"}};
  EXPECT(gap_schema_fails({base, 3}, {dup_marks, 2}));
  const MarkSpec clash[] = {{.name = "paragraph"}};
  EXPECT(gap_schema_fails({base, 3}, {clash, 1}));
  const NodeSpec no_top[] = {{.name = "page", .content = "paragraph+"}, {.name = "paragraph", .content = "text*"}, {.name = "text"}};
  EXPECT(gap_schema_fails({no_top, 3}));
  const NodeSpec no_text[] = {{.name = "doc", .content = "paragraph+"}, {.name = "paragraph"}};
  EXPECT(gap_schema_fails({no_text, 2}));
  const NodeSpec text_attrs[] = {{.name = "doc", .content = "paragraph+"}, {.name = "paragraph", .content = "text*"}, {.name = "text", .attrs = {level, 1}}};
  EXPECT(gap_schema_fails({text_attrs, 3}));
  const NodeSpec two_breaks[] = {
      {.name = "doc", .content = "paragraph+"},
      {.name = "paragraph", .content = "inline*"},
      {.name = "text", .group = "inline"},
      {.name = "br1", .group = "inline", .inline_ = true, .linebreak_replacement = true},
      {.name = "br2", .group = "inline", .inline_ = true, .linebreak_replacement = true},
  };
  EXPECT(gap_schema_fails({two_breaks, 5}));
  const NodeSpec block_break[] = {
      {.name = "doc", .content = "paragraph+"},
      {.name = "paragraph", .content = "text*"},
      {.name = "text"},
      {.name = "rule", .linebreak_replacement = true},
  };
  EXPECT(gap_schema_fails({block_break, 4}));
  const NodeSpec unknown_mark[] = {{.name = "doc", .content = "paragraph+"}, {.name = "paragraph", .content = "text*", .marks = "nosuch"}, {.name = "text"}};
  EXPECT(gap_schema_fails({unknown_mark, 3}, {em_spec, 1}));
  const MarkSpec unknown_excludes[] = {{.name = "em", .excludes = "nosuch"}};
  EXPECT(gap_schema_fails({base, 3}, {unknown_excludes, 1}));
  const NodeSpec validate[] = {{.name = "doc", .content = "paragraph+"}, {.name = "paragraph", .content = "text*", .attrs = {bad_validate, 1}}, {.name = "text"}};
  EXPECT(gap_schema_fails({validate, 3}));
}

TEST(model_replace_inconsistent_open_depths_fails) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("ab"));
  Tagged x = p("x");
  const char* err = nullptr;
  EXPECT(!node_replace(d.get(), 1, 2, DocSlice{Fragment::from_node(x.get()), 1, 0}, &err) && err);
  err = nullptr;
  EXPECT_DOC(node_replace(d.get(), 1, 2, DocSlice{Fragment::from_node(x.get()), 1, 1}, &err), doc(p("xb")));
  EXPECT(!err);
  Tagged q = blockquote(p("x"));
  EXPECT(!node_replace(d.get(), 1, 2, DocSlice{Fragment::from_node(q.get()), 2, 2}, &err) && err);
  err = nullptr;
  EXPECT(!node_replace(d.get(), -1, 0, DocSlice{}, &err) && err);
  err = nullptr;
  EXPECT(!node_replace(d.get(), 2, 1, DocSlice{}, &err) && err);
  err = nullptr;
  EXPECT(!node_replace(d.get(), 0, 5, DocSlice{}, &err) && err);
  err = nullptr;
  EXPECT(!node_replace(d.get(), 1, 2, DocSlice{Fragment(), -1, -1}, &err) && err);
  err = nullptr;
  EXPECT(!node_replace(d.get(), 1, 2, DocSlice{Fragment(), -1, 0}, &err) && err);
  err = nullptr;
  EXPECT(!node_replace(d.get(), 1, 2, DocSlice{Fragment(), 0, -1}, &err) && err);

  Tagged e = doc(p("\xC3\xA9"));
  NodeRef xt = text_node(test_schema(), "x");
  DocSlice ins{Fragment::from_node(xt.get()), 0, 0};
  err = nullptr;
  EXPECT(!node_replace(e.get(), 2, 2, ins, &err) && err);
  EXPECT_DOC(node_replace(e.get(), 1, 1, ins), doc(p("x\xC3\xA9")));
  EXPECT_DOC(node_replace(e.get(), 3, 3, ins), doc(p("\xC3\xA9x")));
  err = nullptr;
  EXPECT(!node_replace(e.get(), 1, 2, DocSlice{}, &err) && err);
  EXPECT_DOC(node_replace(e.get(), 1, 3, DocSlice{}), doc(p()));
  // Slices whose text starts or ends inside a character.
  NodeRef cut_start = text_node(test_schema(), "\xA9" "b");
  NodeRef cut_end = text_node(test_schema(), "a\xC3");
  err = nullptr;
  EXPECT(!node_replace(d.get(), 1, 1, DocSlice{Fragment::from_node(cut_start.get()), 0, 0}, &err) && err);
  err = nullptr;
  EXPECT(!node_replace(d.get(), 1, 1, DocSlice{Fragment::from_node(cut_end.get()), 0, 0}, &err) && err);
}

TEST(model_slice_insert_remove_and_max_open) {
  MODEL_LEAK_CHECK();
  Tagged e = doc(p("\xC3\xA9"));
  DocSlice es = node_slice(e.get(), 1, 3);
  NodeRef xt = text_node(test_schema(), "x");
  Fragment xf = Fragment::from_node(xt.get());
  DocSlice out;
  EXPECT(!es.insert_at(1, xf, &out));
  EXPECT(es.insert_at(0, xf, &out));
  EXPECT_EQ(gap_slice(out).str(), "<\"x\xC3\xA9\">(0,0)");
  // Open edge nodes take anything (the final replace validates them); closed ones are checked.
  Tagged two = doc(p("ab"), p("cd"));
  DocSlice open = node_slice(two.get(), 2, 7);
  EXPECT_EQ(gap_slice(open).str(), "<paragraph(\"b\"), paragraph(\"cd\")>(1,1)");
  NodeRef rule = nt("horizontal_rule")->create();
  Fragment rf = Fragment::from_node(rule.get());
  EXPECT(open.insert_at(0, rf, &out));
  EXPECT_EQ(gap_slice(out).str(), "<paragraph(horizontal_rule, \"b\"), paragraph(\"cd\")>(1,1)");
  Tagged three = doc(p("ab"), p("x"), p("cd"));
  DocSlice mid = node_slice(three.get(), 2, 9);
  EXPECT_EQ(gap_slice(mid).str(), "<paragraph(\"b\"), paragraph(\"x\"), paragraph(\"c\")>(1,1)");
  EXPECT(!mid.insert_at(3, rf, &out));
  EXPECT(mid.insert_at(2, rf, &out));
  EXPECT_EQ(gap_slice(out).str(), "<paragraph(\"b\"), horizontal_rule, paragraph(\"x\"), paragraph(\"c\")>(1,1)");
  EXPECT(!open.remove_between(0, 3, &out));
  EXPECT(open.remove_between(0, 1, &out));
  EXPECT_EQ(gap_slice(out).str(), "<paragraph, paragraph(\"cd\")>(1,1)");

  Tagged bq = blockquote(p("a"));
  EXPECT_EQ(gap_slice(DocSlice::max_open(Fragment::from_node(bq.get()))).str(), "<blockquote(paragraph(\"a\"))>(2,2)");
  EXPECT_EQ(gap_slice(DocSlice::max_open(rf)).str(), "<horizontal_rule>(0,0)");
  Tagged empty = p();
  EXPECT_EQ(gap_slice(DocSlice::max_open(Fragment::from_node(empty.get()))).str(), "<paragraph>(1,1)");
  {
    const NodeSpec nodes[] = {
        {.name = "doc", .content = "block+"},
        {.name = "paragraph", .content = "inline*", .group = "block"},
        {.name = "cell", .content = "paragraph+", .group = "block", .isolating = true},
        {.name = "text", .group = "inline"},
    };
    SchemaRef cs = schema_create({.nodes = {nodes, IW_COUNT(nodes)}});
    REQUIRE(cs);
    BuilderSchema scope(cs.get());
    Tagged pa = p("a");
    NodeRef cell = nt("cell")->create_with(nullptr, pa.get());
    Fragment cf = Fragment::from_node(cell.get());
    EXPECT_EQ(gap_slice(DocSlice::max_open(cf, false)).str(), "<cell(paragraph(\"a\"))>(0,0)");
    EXPECT_EQ(gap_slice(DocSlice::max_open(cf, true)).str(), "<cell(paragraph(\"a\"))>(2,2)");
  }
}

TEST(model_mark_set_add_respects_exclusion_and_rank) {
  MODEL_LEAK_CHECK();
  const Mark* em_m = mt("em")->instance;
  const Mark* strong_m = mt("strong")->instance;
  MarkSetRef a = add_to_set(strong_m, add_to_set(em_m, nullptr).get());
  MarkSetRef b = add_to_set(em_m, add_to_set(strong_m, nullptr).get());
  EXPECT(a.get() == b.get());
  EXPECT_EQ(gap_set(a.get()).str(), "em, strong");
  MarkSetRef strong_set = add_to_set(strong_m, nullptr);
  MarkSetRef c = add_to_set(mt("code")->instance, strong_set.get());
  EXPECT_EQ(gap_set(c.get()).str(), "code");
  EXPECT(add_to_set(strong_m, c.get()).get() == c.get());
  EXPECT(add_to_set(em_m, a.get()).get() == a.get());
  MarkRef lx = mt("link")->create(attrs(mt("link"), "href", "x").get());
  MarkRef ly = mt("link")->create(attrs(mt("link"), "href", "y").get());
  MarkSetRef with_y = add_to_set(ly.get(), a.get());
  MarkSetRef with_x = add_to_set(lx.get(), with_y.get());
  EXPECT_EQ(gap_set(with_x.get()).str(), "link=\"x\", em, strong");

  static const AttrSpec id[] = {{.name = "id", .required = true}};
  const NodeSpec nodes[] = {{.name = "doc", .content = "paragraph+"}, {.name = "paragraph", .content = "text*"}, {.name = "text"}};
  const MarkSpec marks[] = {
      {.name = "em"},
      {.name = "note", .attrs = {id, 1}, .excludes = ""},
      {.name = "strong"},
      {.name = "sub", .excludes = "sup"},
      {.name = "sup", .excludes = "sub"},
      {.name = "plain", .excludes = "sub"},
  };
  SchemaRef s = schema_create({.nodes = {nodes, IW_COUNT(nodes)}, .marks = {marks, IW_COUNT(marks)}});
  REQUIRE(s);
  BuilderSchema scope(s.get());
  // Equal ranks keep insertion order, so the order of adding decides the set.
  MarkRef n1 = mt("note")->create(attrs(mt("note"), "id", 1).get());
  MarkRef n2 = mt("note")->create(attrs(mt("note"), "id", 2).get());
  MarkSetRef s12 = add_to_set(n2.get(), add_to_set(n1.get(), nullptr).get());
  MarkSetRef s21 = add_to_set(n1.get(), add_to_set(n2.get(), nullptr).get());
  EXPECT_EQ(gap_set(s12.get()).str(), "note=1, note=2");
  EXPECT_EQ(gap_set(s21.get()).str(), "note=2, note=1");
  EXPECT(s12.get() != s21.get());
  const Mark* sub_m = mt("sub")->instance;
  MarkSetRef sup_set = add_to_set(mt("sup")->instance, nullptr);
  EXPECT_EQ(gap_set(add_to_set(sub_m, sup_set.get()).get()).str(), "sub");
  // sub drops sup, but plain excludes sub: the original set comes back.
  MarkSetRef sup_plain = add_to_set(mt("plain")->instance, sup_set.get());
  EXPECT_EQ(gap_set(sup_plain.get()).str(), "sup, plain");
  EXPECT(add_to_set(sub_m, sup_plain.get()).get() == sup_plain.get());
  Array<MarkRef> notes;
  MarkSetRef many;
  for (i32 i = 0; i < 70; i++) {
    notes.push(mt("note")->create(attrs(mt("note"), "id", i).get()));
    many = add_to_set(notes.last().get(), many.get());
  }
  REQUIRE_EQ(set_count(many.get()), 70u);
  MarkSetRef plus_strong = add_to_set(mt("strong")->instance, many.get());
  MarkSetRef plus_em = add_to_set(mt("em")->instance, many.get());
  EXPECT(plus_strong->count == 71 && plus_strong->items()[70]->type == mt("strong"));
  EXPECT(plus_em->count == 71 && plus_em->items()[0]->type == mt("em") && plus_em->items()[1] == notes[0].get());
  EXPECT(add_to_set(notes[5].get(), many.get()).get() == many.get());
}

TEST(model_fragment_find_index_cut_and_text_between) {
  MODEL_LEAK_CHECK();
  Array<NodeRef> nodes;
  for (i32 i = 0; i < 70; i++) nodes.push(gap_para(i));  // "x00".."x69", 5 positions each
  Array<const Node*> raw;
  for (const NodeRef& n : nodes) raw.push(n.get());
  Fragment f = Fragment::from_array(raw.slice());
  REQUIRE_EQ(f.size(), 350);
  bool ok = true;
  for (i32 i = 0; i < 70; i++) {
    IndexOffset at = f.find_index(5 * i), up = f.find_index(5 * i, 1);
    IndexOffset in = f.find_index(5 * i + 2), in_up = f.find_index(5 * i + 2, 1);
    ok = ok && at.index == i && at.offset == 5 * i && up.index == i && up.offset == 5 * i;
    ok = ok && in.index == i && in.offset == 5 * i && in_up.index == i + 1 && in_up.offset == 5 * i + 5;
  }
  EXPECT(ok);
  IndexOffset end = f.find_index(350);
  EXPECT(end.index == 70 && end.offset == 350);
  Fragment c = f.cut(52, 303);
  EXPECT_EQ(c.child_count(), 51);
  EXPECT_EQ(c.size(), 253);
  EXPECT_EQ(c.first_child()->first_child()->text(), "10");
  EXPECT_EQ(c.last_child()->first_child()->text(), "x6");
  EXPECT(c.child(1) == f.child(11) && c.child(49) == f.child(59));
  Fragment l = f.cut(102, 227);
  EXPECT_EQ(l.child_count(), 26);
  EXPECT_EQ(l.first_child()->first_child()->text(), "20");
  EXPECT_EQ(l.last_child()->first_child()->text(), "x");
  EXPECT(l.child(1) == f.child(21) && l.child(24) == f.child(44));
  EXPECT(f.cut(50, 50).empty() && f.cut(60, 50).empty());
  EXPECT(f.cut(0).root == f.root && f.cut(0, 350).root == f.root);
  EXPECT_EQ(f.text_between(152, 203, "|").str(), "30|x31|x32|x33|x34|x35|x36|x37|x38|x39|x4");
  Tagged d = doc(p("a", img(), "b"), p("c"));
  EXPECT_EQ(d->text_between(0, d->content_size(), "|", "*").str(), "a*b|c");
  Tagged h = doc(p("a"), hr(), p("b"));
  EXPECT_EQ(h->text_between(0, h->content_size(), "|", "-").str(), "a|-|b");
  EXPECT_EQ(h->text_between(0, h->content_size(), "|").str(), "a|b");
}

TEST(model_block_range_and_can_replace) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(ul(li(p("a")), li(p("b"))));
  EXPECT_EQ(gap_range(d.get(), 3, 3).str(), "d2 2..5 i0..1");
  EXPECT_EQ(gap_range(d.get(), 3, 8).str(), "d1 1..11 i0..2");
  EXPECT_EQ(gap_range(d.get(), 3, 8, gap_is_doc).str(), "d0 0..12 i0..1");
  EXPECT_EQ(gap_range(d.get(), 8, 3).str(), "d1 1..11 i0..2");
  EXPECT_EQ(gap_range(d.get(), 3, 6).str(), "d1 1..6 i0..1");
  EXPECT_EQ(gap_range(d.get(), 0, 0).str(), "false");

  Tagged two = doc(p("a"), p("b"));
  EXPECT(two->can_replace(0, 1) && !two->can_replace(0, 2));
  NodeRef rule = nt("horizontal_rule")->create();
  NodeRef t = text_node(test_schema(), "t");
  EXPECT(two->can_replace(1, 1, Fragment::from_node(rule.get())));
  EXPECT(!two->can_replace(1, 1, Fragment::from_node(t.get())));
  const Node* mixed[] = {t.get(), rule.get()};
  Fragment mf = Fragment::from_array({mixed, 2});
  EXPECT(!two->can_replace(1, 1, mf) && !two->can_replace(1, 1, mf, 0, 1) && two->can_replace(1, 1, mf, 1, 2));
  const Node* pa = two->child(0);
  EXPECT(pa->can_replace_with(1, 1, nt("image")) && !pa->can_replace_with(1, 1, nt("paragraph")));
  MarkSetRef bold = add_to_set(mt("strong")->instance, nullptr);
  EXPECT(pa->can_replace_with(0, 1, nt("text"), bold.get()));
  Tagged cb = pre("x");
  EXPECT(cb->can_replace_with(0, 1, nt("text")) && !cb->can_replace_with(0, 1, nt("text"), bold.get()));
}

TEST(model_content_expr_bounds_and_nesting) {
  MODEL_LEAK_CHECK();
  auto try_expr = [](Str expr, String* err) -> SchemaRef {
    const NodeSpec nodes[] = {
        {.name = "doc", .content = expr},
        {.name = "aa", .content = "text*"},
        {.name = "bb", .content = "text*"},
        {.name = "text"},
    };
    err->clear();
    return schema_create({.nodes = {nodes, IW_COUNT(nodes)}}, err);
  };

  String err;
  EXPECT(!try_expr("aa{2147483647,}", &err) && err.len() > 0);
  EXPECT(!try_expr("aa{65536}{65536}", &err) && err.len() > 0);
  EXPECT(!try_expr("aa{65536}{65536} bb", &err) && err.len() > 0);
  EXPECT(!try_expr("aa{100000}", &err) && err.len() > 0);
  EXPECT(!try_expr("aa{0}{2147483647,}", &err) && err.len() > 0);

  String deep;
  for (i32 i = 0; i < 130; i++) deep.append('(');
  deep.append("aa");
  for (i32 i = 0; i < 130; i++) deep.append(')');
  EXPECT(!try_expr(deep.str(), &err) && err.len() > 0);

  String valid_nested;
  for (i32 i = 0; i < 16; i++) valid_nested.append('(');
  valid_nested.append("aa");
  for (i32 i = 0; i < 16; i++) valid_nested.append(')');
  EXPECT(try_expr(valid_nested.str(), &err) && err.len() == 0);
  EXPECT(try_expr("aa{2}", &err) && err.len() == 0);
}

TEST(model_can_replace_absorbing_and_non_absorbing) {
  MODEL_LEAK_CHECK();
  // Absorbing container (doc: block+) with many children.
  Array<NodeRef> paras;
  for (i32 i = 0; i < 80; i++) paras.push(gap_para(i));
  Array<const Node*> raw;
  for (const NodeRef& n : paras) raw.push(n.get());
  Fragment big_frag = Fragment::from_array(raw.slice());
  NodeRef big_doc = nt("doc")->create(nullptr, &big_frag);
  NodeRef rule = nt("horizontal_rule")->create();
  NodeRef txt = text_node(test_schema(), "z");
  Fragment rule_frag = Fragment::from_node(rule.get());
  Fragment txt_frag = Fragment::from_node(txt.get());
  EXPECT(big_doc->can_replace(0, 1));
  EXPECT(!big_doc->can_replace(0, 80));
  EXPECT(big_doc->can_replace(40, 40, rule_frag));
  EXPECT(!big_doc->can_replace(40, 40, txt_frag));
  EXPECT(big_doc->can_replace_with(0, 1, nt("horizontal_rule")));
  EXPECT(big_doc->can_replace_with(40, 41, nt("paragraph")));
  EXPECT(!big_doc->can_replace_with(40, 41, nt("text")));

  // Non-absorbing container (list_item: paragraph block*).
  Tagged item_hr = li(p("a"), hr());
  EXPECT(!item_hr->can_replace_with(0, 1, nt("horizontal_rule")));
  EXPECT(item_hr->can_replace_with(0, 1, nt("paragraph")));
  EXPECT(!item_hr->can_replace(0, 1));
  EXPECT(item_hr->can_replace(1, 2));
  EXPECT(item_hr->can_replace_with(1, 1, nt("horizontal_rule")));
  EXPECT(!item_hr->can_replace_with(0, 0, nt("horizontal_rule")));
  Tagged item_pp = li(p("a"), p("b"));
  EXPECT(item_pp->can_replace(0, 1));

  // Non-absorbing bounded sequence (section: heading paragraph{1,2}).
  const NodeSpec specs[] = {
      {.name = "doc", .content = "heading paragraph{1,2}"},
      {.name = "heading", .content = "text*"},
      {.name = "paragraph", .content = "text*"},
      {.name = "text"},
  };
  String err;
  SchemaRef s = schema_create({.nodes = {specs, IW_COUNT(specs)}}, &err);
  REQUIRE(s);
  const NodeType* doc_t = s->node_type("doc");
  const NodeType* h_t = s->node_type("heading");
  const NodeType* p_t = s->node_type("paragraph");
  NodeRef h = h_t->create();
  NodeRef p1 = p_t->create();
  NodeRef p2 = p_t->create();
  Fragment p_frag = Fragment::from_node(p1.get());

  const Node* one_p_arr[] = {h.get(), p1.get()};
  Fragment one_p_frag = Fragment::from_array({one_p_arr, 2});
  NodeRef one_p = doc_t->create(nullptr, &one_p_frag);
  EXPECT(one_p->can_replace(1, 1, p_frag));
  EXPECT(!one_p->can_replace(1, 2));
  EXPECT(one_p->can_replace_with(0, 1, h_t));
  EXPECT(!one_p->can_replace_with(0, 1, p_t));
  EXPECT(one_p->can_replace_with(1, 1, p_t));
  EXPECT(!one_p->can_replace_with(1, 1, h_t));

  const Node* two_p_arr[] = {h.get(), p1.get(), p2.get()};
  Fragment two_p_frag = Fragment::from_array({two_p_arr, 3});
  NodeRef two_p = doc_t->create(nullptr, &two_p_frag);
  EXPECT(!two_p->can_replace(2, 2, p_frag));
  EXPECT(!two_p->can_replace_with(2, 2, p_t));
  EXPECT(two_p->can_replace(1, 2));
  EXPECT(!two_p->can_replace(1, 3));
  EXPECT(two_p->can_replace(1, 3, p_frag));
}

}  // namespace iw::test_model
