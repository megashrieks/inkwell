// model: steps, mapping and transforms (port of steps.test.ts plus focused cases).
#include "model_builder.h"
#include "model_corpus.h"
#include "model/transform.h"

namespace iw::test_model {

using namespace iw::test;

struct TestRng {
  u32 seed;
  i32 operator()(i32 n) {
    seed = (seed * 1103515245u + 12345u) & 0x7fffffffu;
    return (i32)(seed % (u32)n);
  }
};

static NodeRef text_with(Str s, const Mark* mark = nullptr) {
  MarkSetRef set = mark ? add_to_set(mark, nullptr) : MarkSetRef();
  return text_node(test_schema(), s, set.get());
}

static NodeRef node_of(const NodeType* type, Array<NodeRef>& kids, const Attrs* a = nullptr) {
  Array<const Node*> raw;
  for (const NodeRef& k : kids) raw.push(k.get());
  NodeRef n = type->create_checked(a, Fragment::from_array(raw.slice()));
  IW_CHECK(n);
  return n;
}

// Random inline content like steps.test.ts: text, strong, mention, hard break, em.
static void random_inline(TestRng& rand, Array<NodeRef>& out) {
  static const char* words[] = {"ab", "cde ", "xy"};
  out.push(text_with(cstr(words[rand(3)])));
  if (rand(2)) out.push(text_with("bo", mt("strong")->instance));
  if (!rand(3)) out.push(mention("u").node);
  if (!rand(4)) out.push(br().node);
  out.push(text_with("it", mt("em")->instance));
}

static NodeRef random_steps_doc(TestRng& rand) {
  Array<NodeRef> blocks;
  for (i32 i = 1 + rand(4); i > 0; i--) {
    i32 k = rand(4);
    Array<NodeRef> inl;
    random_inline(rand, inl);
    if (k == 0) {
      blocks.push(node_of(nt("heading"), inl, attrs(nt("heading"), "level", 1).get()));
    } else if (k == 1) {
      Array<NodeRef> ps;
      ps.push(node_of(nt("paragraph"), inl));
      blocks.push(node_of(nt("blockquote"), ps));
    } else if (k == 2) {
      Array<NodeRef> items;
      for (i32 j = 0; j < 2; j++) {
        Array<NodeRef> in2;
        if (j == 0) {
          for (NodeRef& n : inl) in2.push(n);
        } else {
          random_inline(rand, in2);
        }
        Array<NodeRef> ps;
        ps.push(node_of(nt("paragraph"), in2));
        items.push(node_of(nt("list_item"), ps));
      }
      blocks.push(node_of(nt("bullet_list"), items));
    } else {
      blocks.push(node_of(nt("paragraph"), inl));
    }
  }
  return node_of(nt("doc"), blocks);
}

static void random_edit(Transform& tr, TestRng& rand) {
  i32 size = tr.doc->content_size();
  i32 a = rand(size + 1);
  i32 b = min(size, a + rand(8));
  switch (rand(5)) {
    case 0: tr.delete_(a, b); break;
    case 1: tr.add_mark(a, b, mt("strong")->instance); break;
    case 2: tr.remove_mark(a, b, mt("em")); break;
    case 3: {
      NodeRef z = text_with("Z");
      tr.insert(a, z.get());
      break;
    }
    default: {
      i32 c = rand(size + 1);
      i32 d = min(size, c + rand(10));
      DocSlice s = node_slice(tr.doc.get(), min(c, d), d);
      tr.replace(a, b, s);
      break;
    }
  }
}

// The golden corpus of the random transforms: every step's JSON, inverse, document and map, and each
// round's whole mapping, recorded before the steps and transforms were rewritten (#176).
// corpus Transforms: 300 seeds, 1707 steps
static const char kTransformsCorpus[] =
    "c352d9 bffc695 344a7e beb5 192a5cc 3322d5 162c2b 34908 8142f a5f94 3cda82 690e37 4e806 9393a4f 94ec2"
    " afe81 bd86 78974c a2c584a 776648 9c4f 837697 ea5ffa 7bf75 a8083d f08df f35753 b07f4e b48a2 432f 1b5"
    "260f 57878 c1a8459 221e9c 909cf 3e9c6b2 55e4520 946e a4c91 c0b147 e12a5d 34d4be 23277b b6696 33fad7 "
    "f1658 c76a 5e774 49f3121 bbff00 512ce07 811 8e0cb 0b6 2a5e8a 7ef6d 06a8c 2088 a0ff4 a1c246 9dc09e d3"
    "66 e90e66d 33145fe 5ce26 f8a60 af1c64 d4cdbde 3d4266 0844aaf cb4826 2f0 9f37 854e3b 49db4ed 9de6e4 b"
    "a88f8 23ca58df 9deda5 ce8905 9396c 4b3f87 bd63e 9deae66 13e75 a04428 dfcd85 89e65 ef 3413d f83eaf 01"
    "80f a16c0 1d5d8 b43fa2 1d49acd 7baab 08de19a 8bdfa87 4c61c f0695 1cbaab c03d c850b 9f03a10 39fb 36d7"
    " ae5df9 ab47 77b957d 5f240 ceae6 5b4ece a44f5b 0692d2 5680664 28238 6be2c5 2e6ecdb f4279fb 4a8a0 4a0"
    "f08 1027133 f8b5de8 83d31b f48b808 43ad8 4ed6f1 09a91b 77c67 3848c 16768 651a91 d7793c 7757db 868018"
    " f748a 9cfc cd1132 c06caf f826 c47f 312225 a8eced 91dc13 58e0ff8 e65411 379a3a de84e d6769 78bf 9bf1"
    "d2b 9bb526 61978 e8af97b eb6512 9403 75ed07 b1a 1941958 5518b08 9e76a 5e9c1e 9f72c6 2b626f 54c98 20e"
    "af 807f03 483 c2eae 18a83 de29 a9abe 429a37 1d7a4d5 820919 de9b 5539e8 9a98e d209a79 c1982f92 877379"
    " 967b6 8b9c6 c9618a5 4592e1 2a3 f4169 720e0 3e065d8 790eb8c addf06 f404e2 31ba686a 2c0221 82a9da 621"
    "d8 8468f58 5498 f04bb6 ca32 7bec170 b0b67 a77d8 988a62 fb692 10a5e67 f42300 991897 58e32ce bc2 0e04a"
    "15 a13a8 72ab4d 51032f 1a83f 20ef07 129dfc 6630d 25f0e 676e59b 73cf6 9ea745 fb3be1e ca5929c a8076c 7"
    "a38506 9d08103 4eff4f dc2bc1 0a9e6ce 9d5ffb0 05c50b 6cf0c5 95e7066 378 537fbae 6df28 eae4b 8e7444 d8"
    "de85 59857 43bc e1521a 003d 26a3ddd 2a033e 199e0e 7aa4d 3251d fd2 a762 104f07 8491362 da1a2c 37a27f0"
    " 523983 eb0af 1cf47a 9b7090 aa96f4d 18a6672 e1684 04b81e8e3 3e53f86 5dddba 0d9c0d 22b 494ef575 a9538"
    "3d 5a2a43 d665f e6abd3a 66f50 6cdcb e7236 65d72f7 bf0e2 9a7c84 81a746a adf7 1e18d1 76c6ef fcd741 426"
    "e6c e737ab4 75950 f19d efc953 f6af4a fdfb2d7 6bc4 20f93aa 50fe1d3 e0424 b20c0 7ae090a 411130 40b057 "
    "3969a3";
static const u64 kTransformsCorpusTotal = 0xfaaee4f25326d1a9ull;

TEST(model_random_transforms_invert_and_map) {
  MODEL_LEAK_CHECK();
  TestRng rand{99};
  u32 steps = 0, bad = 0;
  Corpus corpus("Transforms", kTransformsCorpus, kTransformsCorpusTotal, __FILE__, __LINE__);
  String data;
  for (i32 round = 0; round < 300; round++) {
    corpus.begin_seed();
    NodeRef start = random_steps_doc(rand);
    Transform tr(start.get());
    for (i32 i = 0; i < 6; i++) random_edit(tr, rand);
    if (const char* err = tr.doc->check()) {
      if (bad++ < 5) printf("    round %d: invalid doc: %s\n", round, err);
    }
    for (u32 i = 0; i < tr.steps.len; i++) {
      const Node* before = tr.docs[i].get();
      const Node* after = i + 1 < tr.docs.len ? tr.docs[i + 1].get() : tr.doc.get();
      const Step& step = tr.steps[i];
      data.clear();
      corpus_step(data, step, before, after);
      corpus.add(data.str(), [&](String& out) {
        String ds = before->to_string();
        out.appendf("doc  %s\n    step ", ds.c_str());
        step.append_string(out);
      });
      if (const char* err = after->check()) {
        if (bad++ < 5) printf("    round %d step %u: invalid doc: %s\n", round, i, err);
      }
      StepResult inv = step.invert(before).apply(after);
      if (!inv.ok() || !inv.doc->eq(before)) {
        if (bad++ < 5) {
          String s;
          step.append_string(s);
          printf("    round %d step %u: invert failed (%s): %s\n", round, i, inv.failed ? inv.failed : "differs", s.c_str());
        }
      }
      // A step maps positions monotonically and into the new document.
      StepMap map = step.get_map();
      i32 prev = -1;
      for (i32 pos = 0; pos <= before->content_size(); pos++) {
        i32 m = map.map(pos);
        if (m < prev || m < 0 || m > after->content_size()) {
          bad++;
          break;
        }
        prev = m;
      }
      steps++;
    }
    NodeRef back = tr.doc;
    for (u32 i = tr.steps.len; i > 0; i--) {
      StepResult r = tr.steps[i - 1].invert(tr.docs[i - 1].get()).apply(back.get());
      if (!r.ok()) break;
      back = r.doc;
    }
    if (!back->eq(start.get())) bad++;
    for (i32 pos = 0; pos <= start->content_size(); pos++) {
      i32 m = tr.mapping.map(pos);
      if (m < 0 || m > tr.doc->content_size()) bad++;
    }
    data.clear();
    corpus_map(data, tr.mapping, start->content_size());
    corpus.add(data.str(), [&](String& out) {
      String ds = start->to_string();
      out.appendf("the mapping of all %u steps from %s", tr.steps.len, ds.c_str());
    });
    corpus.end_seed();
  }
  corpus.finish();
  EXPECT_EQ(bad, 0);
  EXPECTF(steps > 500, "only %u steps exercised", steps);
}

TEST(model_slice_that_does_not_fit_fails_cleanly) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("ab"));
  Tagged inner = doc(p("x"));
  Transform tr(d.get());
  tr.replace(2, 2, DocSlice{inner->content(), 0, 0});
  EXPECT(tr.doc->check() == nullptr);
  EXPECT_DOC(tr.doc, doc(p("a"), p("x"), p("b")));
}

TEST(model_step_map_and_mapping) {
  StepMap m = StepMap::make(2, 4, 1);  // [2, 6) became 1 position
  EXPECT_EQ(m.map(1), 1);
  EXPECT_EQ(m.map(2, -1), 2);
  EXPECT_EQ(m.map(2, 1), 2);
  EXPECT_EQ(m.map(4, -1), 2);
  EXPECT_EQ(m.map(4, 1), 3);
  EXPECT_EQ(m.map(6), 3);
  EXPECT_EQ(m.map(10), 7);
  MapResult r = m.map_result(4, 1);
  EXPECT(r.deleted() && r.deleted_across());
  r = m.map_result(2, 1);
  EXPECT(r.deleted() && r.deleted_after() && !r.deleted_before());
  r = m.map_result(2, -1);
  EXPECT(!r.deleted());
  StepMap inv = m.invert();
  EXPECT_EQ(inv.map(3), 6);
  EXPECT_EQ(inv.map(1), 1);
  EXPECT_EQ(inv.map(7), 10);
  // Mirrored maps: a position inside a deletion survives the deletion and its inverse.
  Mapping mapping;
  mapping.append_map(m);
  mapping.append_map(m.invert(), 0);
  EXPECT_EQ(mapping.map(4), 4);
  EXPECT_EQ(mapping.map(10), 10);
  Mapping inverted = mapping.invert();
  EXPECT_EQ(inverted.map(4), 4);
  // Inserting at 0 shifts positions; assoc decides the side at the insertion point.
  StepMap ins = StepMap::offset(3);
  EXPECT_EQ(ins.map(0, -1), 0);
  EXPECT_EQ(ins.map(0, 1), 3);
}

TEST(model_step_map_deletion_sends_inside_to_its_start) {
  StepMap m = StepMap::make(3, 4, 0);  // [3, 7) deleted
  MapResult left = m.map_result(5, -1), right = m.map_result(5, 1);
  EXPECT_EQ(left.pos, 3);
  EXPECT_EQ(right.pos, 3);
  EXPECT(left.deleted() && right.deleted());
  EXPECT_EQ(m.map(7), 3);
  EXPECT_EQ(m.map(8), 4);
}

TEST(model_mapping_mirror_restores_a_deleted_position) {
  // The third map puts back what the first deleted, after the second inserted 2 at the start.
  Mapping plain;
  plain.append_map(StepMap::make(3, 4, 0));
  plain.append_map(StepMap::make(0, 0, 2));
  plain.append_map(StepMap::make(5, 0, 4));
  Mapping mirrored = plain.clone();
  mirrored.set_mirror(0, 2);
  EXPECT_EQ(mirrored.map(5), 7);
  EXPECT(!mirrored.map_result(5).deleted());
  EXPECT_EQ(plain.map(5), 9);
  EXPECT_EQ(mirrored.map(8), 10);
  EXPECT_EQ(plain.map(8), 10);
}

TEST(model_replace_around_step_wraps_and_inverts) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("a"));
  NodeRef quote = nt("blockquote")->create();
  Step wrap = replace_around_step(0, 3, 0, 3, DocSlice{Fragment::from_node(quote.get()), 0, 0}, 1, true);
  StepResult r = wrap.apply(d.get());
  REQUIRE(r.ok());
  EXPECT_DOC(r.doc, doc(blockquote(p("a"))));
  EXPECT_EQ(wrap.get_map().map(1), 2);
  Step inv = wrap.invert(d.get());
  const StepData& s = *inv.d;
  EXPECT(s.kind == StepKind::ReplaceAround);
  EXPECT_EQ(s.from, 0);
  EXPECT_EQ(s.to, 5);
  EXPECT_EQ(s.gap_from, 1);
  EXPECT_EQ(s.gap_to, 4);
  EXPECT_EQ(s.slice.content.child_count(), 0);
  EXPECT_EQ(s.slice.open_start + s.slice.open_end, 0);
  EXPECT_EQ(s.insert, 0);
  EXPECT(s.structure);
  EXPECT_EQ(inv.get_map().map(2), 1);
  StepResult back = inv.apply(r.doc.get());
  REQUIRE(back.ok());
  EXPECT_DOC(back.doc, d);
}

// IV4.4: the inverse of AddNodeMark restores the exact original mark set via SetNodeMarks when the
// added mark asymmetrically or multi-displaces earlier marks, preserving an empty StepMap.
TEST(model_node_mark_step_inverse_after_an_excluding_mark) {
  MODEL_LEAK_CHECK();
  // Asymmetric single-mark displacement on a leaf: code pushes strong out; adding strong back fails.
  {
    Tagged d = doc(p("a", strong(img()), "b"));
    Step add = add_node_mark_step(2, mt("code")->instance);
    StepResult r = add.apply(d.get());
    REQUIRE(r.ok());
    EXPECT_DOC(r.doc, doc(p("a", code(img()), "b")));
    Step inv = add.invert(d.get());
    REQUIRE(inv);
    EXPECT(inv.kind() == StepKind::SetNodeMarks);
    EXPECT_EQ(inv.get_map().count, 0u);
    StepResult back = inv.apply(r.doc.get());
    REQUIRE(back.ok());
    EXPECT_DOC(back.doc, d);
    Step redo = inv.invert(r.doc.get());
    EXPECT(redo.kind() == StepKind::SetNodeMarks);
    StepResult forward = redo.apply(back.doc.get());
    REQUIRE(forward.ok());
    EXPECT_DOC(forward.doc, r.doc);
  }
  // Multi-mark displacement on a leaf: code displaces both strong and em.
  {
    Tagged d = doc(p("a", strong(em(img())), "b"));
    Step add = add_node_mark_step(2, mt("code")->instance);
    StepResult r = add.apply(d.get());
    REQUIRE(r.ok());
    EXPECT_DOC(r.doc, doc(p("a", code(img()), "b")));
    Step inv = add.invert(d.get());
    REQUIRE(inv);
    EXPECT(inv.kind() == StepKind::SetNodeMarks);
    EXPECT_EQ(inv.get_map().count, 0u);
    StepResult back = inv.apply(r.doc.get());
    REQUIRE(back.ok());
    EXPECT_DOC(back.doc, d);
  }
  // Non-leaf marked node: SetNodeMarks restores the mark set while keeping attrs and children intact.
  {
    Tagged d = doc(p("a", strong(em(mention("hi"))), "b"));
    Step add = add_node_mark_step(2, mt("code")->instance);
    StepResult r = add.apply(d.get());
    REQUIRE(r.ok());
    EXPECT_DOC(r.doc, doc(p("a", code(mention("hi")), "b")));
    Step inv = add.invert(d.get());
    REQUIRE(inv);
    EXPECT(inv.kind() == StepKind::SetNodeMarks);
    EXPECT_EQ(inv.get_map().count, 0u);
    StepResult back = inv.apply(r.doc.get());
    REQUIRE(back.ok());
    EXPECT_DOC(back.doc, d);
  }
  // Same-type mark swap still uses a lightweight AddNodeMark inverse.
  {
    Tagged d = doc(p("a", link("https://a.test", img()), "b"));
    MarkRef b_link = mt("link")->create(attrs(mt("link"), "href", "https://b.test").get());
    Step add = add_node_mark_step(2, b_link.get());
    StepResult r = add.apply(d.get());
    REQUIRE(r.ok());
    Step inv = add.invert(d.get());
    REQUIRE(inv);
    EXPECT(inv.kind() == StepKind::AddNodeMark);
    StepResult back = inv.apply(r.doc.get());
    REQUIRE(back.ok());
    EXPECT_DOC(back.doc, d);
  }
}

TEST(model_set_node_marks_step_apply_invert_map_and_validation) {
  MODEL_LEAK_CHECK();
  static_assert(sizeof(StepData) <= 96, "StepData must stay within the 96-byte allocator class");
  MarkSetRef em_strong = add_to_set(mt("strong")->instance, add_to_set(mt("em")->instance, nullptr).get());
  MarkSetRef only_code = add_to_set(mt("code")->instance, nullptr);
  // Empty mark set normalizes to null.
  {
    MarkSetRef empty = mark_set_from({});
    Step s = set_node_marks_step(2, empty.get());
    EXPECT(s.kind() == StepKind::SetNodeMarks);
    EXPECT(s.d->marks.get() == nullptr);
    String dbg;
    s.append_string(dbg);
    EXPECT_EQ(dbg.str(), "set_node_marks(2)");
  }
  // Validation errors: out of range, missing node, text node, disallowed mark.
  {
    Tagged d = doc(p("a", img("https://a.test"), "b"));
    EXPECT(!set_node_marks_step(-1, em_strong.get()).apply(d.get()).ok());
    EXPECT(!set_node_marks_step(d->content_size() + 1, em_strong.get()).apply(d.get()).ok());
    EXPECT(!set_node_marks_step(d->content_size(), em_strong.get()).apply(d.get()).ok());
    EXPECT(!set_node_marks_step(4, em_strong.get()).apply(d.get()).ok());  // end of paragraph
    EXPECT(!set_node_marks_step(1, em_strong.get()).apply(d.get()).ok());  // text node "a"
    EXPECT(!set_node_marks_step(0, em_strong.get()).apply(d.get()).ok());  // paragraph under doc (disallows marks)
  }
  // No-op fast path returns the exact same document pointer.
  {
    Tagged d = doc(p("a", strong(em(img("https://a.test"))), "b"));
    StepResult same = set_node_marks_step(2, em_strong.get()).apply(d.get());
    REQUIRE(same.ok());
    EXPECT(same.doc.get() == d.get());
    Tagged unmarked = doc(p("a", img("https://a.test"), "b"));
    StepResult same_empty = set_node_marks_step(2, nullptr).apply(unmarked.get());
    REQUIRE(same_empty.ok());
    EXPECT(same_empty.doc.get() == unmarked.get());
  }
  // Transform::set_node_marks, apply preserving attrs/children, invert, clear to empty, append_string.
  {
    Tagged d = doc(p("a", mention("alice"), "b"));
    Transform tr(d.get());
    REQUIRE(tr.set_node_marks(2, em_strong.get()));
    REQUIRE(tr.steps.len == 1u);
    EXPECT(tr.steps[0].kind() == StepKind::SetNodeMarks);
    EXPECT_EQ(tr.steps[0].get_map().count, 0u);
    EXPECT_DOC(tr.doc, doc(p("a", strong(em(mention("alice"))), "b")));
    String dbg;
    tr.steps[0].append_string(dbg);
    EXPECT_EQ(dbg.str(), "set_node_marks(2,em,strong)");
    Step inv = tr.steps[0].invert(d.get());
    EXPECT(inv.kind() == StepKind::SetNodeMarks);
    EXPECT(inv.d->marks.get() == nullptr);
    StepResult cleared = inv.apply(tr.doc.get());
    REQUIRE(cleared.ok());
    EXPECT_DOC(cleared.doc, d);
    // Replace existing mark set directly with a different one.
    StepResult swapped = set_node_marks_step(2, only_code.get()).apply(tr.doc.get());
    REQUIRE(swapped.ok());
    EXPECT_DOC(swapped.doc, doc(p("a", code(mention("alice")), "b")));
    Step inv_swap = set_node_marks_step(2, only_code.get()).invert(tr.doc.get());
    EXPECT(inv_swap.d->marks.get() == em_strong.get());
  }
  // Mapping: shift on earlier edit, unchanged on later edit, dropped when deleted; never merges.
  {
    Step s = set_node_marks_step(2, em_strong.get());
    Step shifted = s.map(map_view(StepMap::make(1, 0, 3)));
    REQUIRE(shifted);
    EXPECT(shifted.kind() == StepKind::SetNodeMarks);
    EXPECT_EQ(shifted.d->from, 5);
    EXPECT(shifted.d->marks.get() == em_strong.get());
    Step at_pos = s.map(map_view(StepMap::make(2, 0, 2)));
    REQUIRE(at_pos);
    EXPECT_EQ(at_pos.d->from, 4);
    Step after = s.map(map_view(StepMap::make(3, 1, 0)));
    REQUIRE(after);
    EXPECT_EQ(after.d->from, 2);
    EXPECT(!s.map(map_view(StepMap::make(2, 1, 0))));  // exact node delete
    EXPECT(!s.map(map_view(StepMap::make(1, 3, 0))));  // surrounding delete
    EXPECT(!s.merge(set_node_marks_step(2, only_code.get())));
    EXPECT(!s.merge(add_node_mark_step(2, mt("code")->instance)));
    EXPECT(!s.merge(replace_step(1, 2, DocSlice())));
  }
}

TEST(model_mark_steps_merge_only_with_the_same_mark) {
  const Mark* bold = mt("strong")->instance;
  Step merged = add_mark_step(1, 2, bold).merge(add_mark_step(2, 3, bold));
  REQUIRE(merged);
  EXPECT(merged.kind() == StepKind::AddMark);
  EXPECT_EQ(merged.d->from, 1);
  EXPECT_EQ(merged.d->to, 3);
  EXPECT(merged.d->mark.get() == bold);
  EXPECT(!add_mark_step(1, 2, bold).merge(add_mark_step(2, 3, mt("em")->instance)));
}

TEST(model_structure_replace_keeps_content) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("ab"), p("c"));
  EXPECT(!replace_step(2, 5, DocSlice(), true).apply(d.get()).ok());  // would delete "b"
  StepResult r = replace_step(3, 5, DocSlice(), true).apply(d.get());
  REQUIRE(r.ok());
  EXPECT_DOC(r.doc, doc(p("abc")));
}

TEST(model_transform_structure_helpers) {
  MODEL_LEAK_CHECK();
  {
    Tagged d = doc(blockquote(p("<a>one"), p("two")));
    ResolvedPos f = resolve(d.get(), d.tag("a"));
    NodeRange range;
    REQUIRE(block_range(f, f, &range));
    i32 target = -1;
    REQUIRE(lift_target(range, &target));
    EXPECT_EQ(target, 0);
    Transform tr(d.get());
    EXPECT(tr.lift(range, target));
    EXPECT_DOC(tr.doc, doc(p("one"), blockquote(p("two"))));
  }
  {
    Tagged d = doc(p("<a>one"), p("two<b>"));
    NodeRange range;
    REQUIRE(block_range(resolve(d.get(), d.tag("a")), resolve(d.get(), d.tag("b")), &range));
    Array<Wrapper> wrappers;
    REQUIRE(find_wrapping(range, nt("bullet_list"), nullptr, wrappers));
    EXPECT_EQ(wrappers.len, 2);
    Transform tr(d.get());
    EXPECT(tr.wrap(range, wrappers.slice()));
    EXPECT_DOC(tr.doc, doc(ul(li(p("one"), p("two")))));
  }
  {
    Tagged d = doc(p("one<a>two"));
    EXPECT(can_split(d.get(), d.tag("a")));
    Transform tr(d.get());
    EXPECT(tr.split(d.tag("a")));
    EXPECT_DOC(tr.doc, doc(p("one"), p("two")));
    EXPECT(can_join(tr.doc.get(), 5));
    EXPECT(tr.join(5));
    EXPECT_DOC(tr.doc, doc(p("onetwo")));
    Wrapper h{nt("heading"), attrs(nt("heading"), "level", 2)};
    Transform t2(d.get());
    EXPECT(t2.split(d.tag("a"), 1, Slice<const Wrapper>(&h, 1)));
    EXPECT_DOC(t2.doc, doc(p("one"), h2("two")));
  }
  {
    Tagged d = doc(p("<a>one"), h1("two<b>"), pre("x"));
    Transform tr(d.get());
    AttrsRef level2 = attrs(nt("heading"), "level", 2);
    EXPECT(tr.set_block_type(d.tag("a"), d.tag("b"), nt("heading"), level2.get()));
    EXPECT_DOC(tr.doc, doc(h2("one"), h2("two"), pre("x")));
  }
  {
    // A hard break becomes a newline in code and back.
    Tagged d = doc(p("a", br(), "b"));
    Transform tr(d.get());
    EXPECT(tr.set_block_type(1, 1, nt("code_block")));
    EXPECT_DOC(tr.doc, doc(pre("a\nb")));
    EXPECT(tr.set_block_type(1, 1, nt("paragraph")));
    EXPECT_DOC(tr.doc, doc(p("a", br(), "b")));
  }
  {
    Tagged d = doc(p("a<a>b<b>c"));
    Transform tr(d.get());
    EXPECT(tr.add_mark(d.tag("a"), d.tag("b"), mt("strong")->instance));
    EXPECT_DOC(tr.doc, doc(p("a", strong("b"), "c")));
    EXPECT(tr.add_mark(1, 4, mt("em")->instance));
    EXPECT_DOC(tr.doc, doc(p(em("a", strong("b"), "c"))));
    EXPECT(tr.remove_mark(1, 4, (const Mark*)nullptr));
    EXPECT_DOC(tr.doc, doc(p("abc")));
    EXPECT_EQ(tr.steps.len, 3 + 1);
  }
  {
    // Code excludes other marks: adding code removes strong first.
    Tagged d = doc(p(strong("ab")));
    Transform tr(d.get());
    EXPECT(tr.add_mark(1, 3, mt("code")->instance));
    EXPECT_DOC(tr.doc, doc(p(code("ab"))));
  }
  {
    Tagged d = doc(h1("x"));
    Transform tr(d.get());
    EXPECT(tr.set_node_attribute(0, "level", 3));
    EXPECT_EQ(tr.doc->first_child()->attr("level").int_or(0), 3);
    EXPECT(!tr.set_node_attribute(0, "nope", 3));
    EXPECT(tr.error != nullptr);
    EXPECT(tr.set_node_markup(0, nt("paragraph"), nullptr));
    EXPECT_DOC(tr.doc, doc(p("x")));
  }
  {
    // Fitting: a paragraph slice into a list item; two list items into a paragraph, where the first
    // item's text joins the paragraph and the second stays an item.
    Tagged d = doc(ul(li(p("a<a>b"))));
    Tagged src = doc(p("x"), p("y"));
    Transform tr(d.get());
    EXPECT(tr.replace(d.tag("a"), d.tag("a"), node_slice(src.get(), 1, 5)));
    EXPECT_DOC(tr.doc, doc(ul(li(p("ax"), p("yb")))));
    Tagged d2 = doc(p("a<a>b"));
    Tagged src2 = doc(ul(li(p("x")), li(p("y"))));
    Transform t2(d2.get());
    EXPECT(t2.replace(d2.tag("a"), d2.tag("a"), node_slice(src2.get(), 3, 10)));
    EXPECT(t2.doc->check() == nullptr);
    EXPECT_DOC(t2.doc, doc(p("ax"), ul(li(p("y"))), p("b")));
  }
  {
    // delete_range keeps the deepest covered node that may be empty.
    Tagged d = doc(p("a"), blockquote(p("<a>b<b>")), p("c"));
    Transform tr(d.get());
    EXPECT(tr.delete_range(d.tag("a"), d.tag("b")));
    EXPECT_DOC(tr.doc, doc(p("a"), blockquote(p()), p("c")));
  }
  {
    // replace_range_with a block node from inside a paragraph splits it.
    Tagged d = doc(p("ab<a>cd"));
    Transform tr(d.get());
    EXPECT(tr.replace_range_with(d.tag("a"), d.tag("a"), hr().get()));
    EXPECT_DOC(tr.doc, doc(p("ab"), hr(), p("cd")));
  }
}

// SP3.5: splitting an atomic node is refused by default and rejected by can_split.
TEST(model_can_split_inside_a_mention) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("a", mention("x"), "b"));
  EXPECT(!nt("mention")->splittable);
  EXPECT(!can_split(d.get(), 4, 1));

  // depth = 2 splitting through an atomic block container is rejected even if splittable = true.
  const NodeSpec nodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "card", .content = "paragraph+", .group = "block", .atomic = true, .splittable = true},
      {.name = "paragraph", .content = "text*", .group = "block"},
      {.name = "text"},
  };
  String err;
  SchemaRef s = schema_create({.nodes = {nodes, 4}}, &err);
  REQUIRE(s);
  const NodeType* p_type = s->node_type("paragraph");
  const NodeType* card_type = s->node_type("card");
  NodeRef txt = text_node(s.get(), "ab");
  Fragment f_txt = Fragment::from_node(txt.get());
  NodeRef para = p_type->create(nullptr, &f_txt);
  Fragment f_para = Fragment::from_node(para.get());
  NodeRef card = card_type->create(nullptr, &f_para);
  Fragment f_card = Fragment::from_node(card.get());
  NodeRef root = s->top_node_type->create(nullptr, &f_card);
  // doc(0) -> card(0..6) -> paragraph(1..5) -> "ab"(2..4); pos 3 is between 'a' and 'b'.
  EXPECT(can_split(root.get(), 3, 1));
  EXPECT(!can_split(root.get(), 3, 2));
}

// The test schema plus note, an inline node that holds blocks.
static SchemaRef schema_with_note() {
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
      {.name = "note", .content = "block+", .group = "inline", .inline_ = true},
  };
  const MarkSpec marks[] = {
      {.name = "link", .attrs = {href, 1}, .inclusive = false},
      {.name = "em"},
      {.name = "strong"},
      {.name = "code", .excludes = "_", .code = true},
  };
  String err;
  SchemaRef s = schema_create({.nodes = {nodes, IW_COUNT(nodes)}, .marks = {marks, IW_COUNT(marks)}}, &err);
  if (!s) IW_PANIC("schema with note: %s", err.c_str());
  return s;
}

TEST(model_set_block_type_enters_textblocks_it_does_not_convert) {
  MODEL_LEAK_CHECK();
  SchemaRef s = schema_with_note();
  BuilderSchema scope(s.get());
  auto note = [](const Tagged& inner) { return build(nt("note"), nullptr, inner); };
  {
    // The paragraph already is one; the heading in its note is converted.
    Tagged d = doc(p("a", note(h1("x"))));
    Transform tr(d.get());
    EXPECT(tr.set_block_type(0, 4, nt("paragraph")));
    REQUIRE_EQ(tr.steps.len, 1);
    Tagged shell = p();
    String got, want;
    tr.steps[0].append_string(got);
    replace_around_step(3, 6, 4, 5, DocSlice{Fragment::from_node(shell.get()), 0, 0}, 1, true).append_string(want);
    EXPECT_EQ(got.str(), want.str());
    EXPECT_DOC(tr.doc, doc(p("a", note(p("x")))));
  }
  {
    // A list item must start with a paragraph, so that one stays; the paragraph in its note is converted.
    Tagged d = doc(ul(li(p("<a>a", note(p("x<b>"))))));
    Transform tr(d.get());
    EXPECT(tr.set_block_type(d.tag("a"), d.tag("b"), nt("heading")));
    REQUIRE_EQ(tr.steps.len, 1);
    Tagged shell = h1();
    String got, want;
    tr.steps[0].append_string(got);
    replace_around_step(5, 8, 6, 7, DocSlice{Fragment::from_node(shell.get()), 0, 0}, 1, true).append_string(want);
    EXPECT_EQ(got.str(), want.str());
    EXPECT_DOC(tr.doc, doc(ul(li(p("a", note(h1("x")))))));
  }
}

// A schema whose one mark, tag, has an attribute and excludes nothing, so text can carry any number of tags.
static SchemaRef schema_with_tags() {
  static const AttrSpec n[] = {{.name = "n", .required = true}};
  const NodeSpec nodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "paragraph", .content = "inline*", .group = "block"},
      {.name = "text", .group = "inline"},
  };
  const MarkSpec marks[] = {{.name = "tag", .attrs = {n, 1}, .excludes = ""}};
  String err;
  SchemaRef s = schema_create({.nodes = {nodes, IW_COUNT(nodes)}, .marks = {marks, IW_COUNT(marks)}}, &err);
  if (!s) IW_PANIC("schema with tags: %s", err.c_str());
  return s;
}

TEST(model_remove_mark_takes_off_every_stacked_mark) {
  MODEL_LEAK_CHECK();
  SchemaRef s = schema_with_tags();
  BuilderSchema scope(s.get());
  const MarkType* tag = mt("tag");
  MarkSetRef set;
  for (i32 i = 0; i < 70; i++) {
    MarkRef m = tag->create(attrs(tag, "n", i).get());
    set = add_to_set(m.get(), set.get());
  }
  REQUIRE_EQ(set_count(set.get()), 70u);
  Tagged d = doc(p(text_node(s.get(), "x", set.get())));
  // A null mark, a null type and the tag type all take off every tag, one step each, in set order.
  for (i32 form = 0; form < 3; form++) {
    Transform tr(d.get());
    bool ok = form == 0   ? tr.remove_mark(1, 2, (const Mark*)nullptr)
              : form == 1 ? tr.remove_mark(1, 2, (const MarkType*)nullptr)
                          : tr.remove_mark(1, 2, tag);
    EXPECT(ok);
    REQUIRE_EQ(tr.steps.len, 70u);
    for (u32 i = 0; i < 70; i++) {
      const StepData& st = *tr.steps[i].d;
      EXPECTF(st.kind == StepKind::RemoveMark && st.from == 1 && st.to == 2 && st.mark.get() == set.get()->items()[i],
              "form %d, step %u", form, i);
    }
    EXPECT_DOC(tr.doc, doc(p("x")));
  }
}

TEST(model_fitting_open_list_item_into_paragraph) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("a<a>b"));
  Tagged item = li(p("x"));
  Transform tr(d.get());
  EXPECT(tr.replace(d.tag("a"), d.tag("a"), DocSlice{Fragment::from_node(item.get()), 2, 2}));
  EXPECT_DOC(tr.doc, doc(p("axb")));
}

TEST(model_replace_range_heading_over_empty_paragraph) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("<a>"));
  Tagged heading = h1("x");
  Transform tr(d.get());
  EXPECT(tr.replace_range(d.tag("a"), d.tag("a"), DocSlice{Fragment::from_node(heading.get()), 1, 1}));
  EXPECT_DOC(tr.doc, doc(h1("x")));
}

TEST(model_delete_range_from_heading_start_into_paragraph) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(h1("<a>abc"), p("<b>d"));
  Transform tr(d.get());
  EXPECT(tr.delete_range(d.tag("a"), d.tag("b")));
  EXPECT_DOC(tr.doc, doc(p("d")));
}

TEST(model_join_insert_and_drop_points) {
  MODEL_LEAK_CHECK();
  i32 pos = -1;
  Tagged lists = doc(ul(li(p("a"))), ul(li(p("<a>b"))));
  EXPECT(join_point(lists.get(), lists.tag("a"), -1, &pos));
  EXPECT_EQ(pos, 7);  // between the two lists
  pos = -1;
  Tagged para = doc(p("ab<a>"));
  EXPECT(insert_point(para.get(), para.tag("a"), nt("horizontal_rule"), &pos));
  EXPECT_EQ(pos, 4);  // after the paragraph
  pos = -1;
  Tagged items = doc(ul(li(p("a<a>")), li(p("b"))));
  Tagged item = li(p("x"));
  EXPECT(drop_point(items.get(), items.tag("a"), DocSlice{Fragment::from_node(item.get()), 0, 0}, &pos));
  EXPECT_EQ(pos, 6);  // between the two items
}

TEST(model_remove_mark_from_middle_of_marked_text) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p(strong("abcd")));
  Transform tr(d.get());
  EXPECT(tr.remove_mark(2, 4, mt("strong")->instance));
  EXPECT_DOC(tr.doc, doc(p(strong("a"), "bc", strong("d"))));
}

TEST(model_lift_target_none_for_top_level_paragraph) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("<a>a<b>"));
  NodeRange range;
  REQUIRE(block_range(resolve(d.get(), d.tag("a")), resolve(d.get(), d.tag("b")), &range));
  i32 target = -1;
  EXPECT(!lift_target(range, &target));
}

TEST(model_replace_rejects_positions_inside_characters) {
  MODEL_LEAK_CHECK();
  Tagged d = doc(p("a\xC3\xA9z"));  // a, e-acute (2 bytes), z
  const char* err = nullptr;
  NodeRef r = node_replace(d.get(), 3, 3, DocSlice{}, &err);
  EXPECT(!r);
  NodeRef x = text_with("x");
  r = node_replace(d.get(), 3, 3, DocSlice{Fragment::from_node(x.get()), 0, 0}, &err);
  EXPECT(!r && err && find(cstr(err), "UTF-8") >= 0);
  r = node_replace(d.get(), 2, 4, DocSlice{}, &err);
  EXPECT(r);
  EXPECT_DOC(r, doc(p("az")));
}

}  // namespace iw::test_model
