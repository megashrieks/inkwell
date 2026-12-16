// Element tree helpers of the UI contract (ui/dom.h).
#include "ui/dom.h"

namespace iw::ui {

TEST(ui_dom_insert_remove) {
  Element root, a, b, c;
  append_child(&root, &a);
  append_child(&root, &c);
  insert_child(&root, &b, &c);
  EXPECT_EQ(root.child_count, 3);
  EXPECT(root.first == &a && a.next == &b && b.next == &c && !c.next);
  EXPECT(root.last == &c && c.prev == &b && b.prev == &a && !a.prev);
  remove_child(&b);
  EXPECT(a.next == &c && c.prev == &a && !b.parent && !b.next && !b.prev);
  remove_child(&a);
  remove_child(&c);
  EXPECT(!root.first && !root.last && root.child_count == 0);
}

TEST(ui_dom_mark_dirty) {
  Element root, mid, leaf;
  append_child(&root, &mid);
  append_child(&mid, &leaf);
  mark_dirty(&leaf, DirtyStyle | DirtyPaint);
  EXPECT_EQ(leaf.dirty, DirtyStyle | DirtyPaint);
  EXPECT_EQ(mid.dirty, DirtyStyleBelow | DirtyPaintBelow);
  EXPECT_EQ(root.dirty, DirtyStyleBelow | DirtyPaintBelow);
  mark_dirty(&mid, DirtyLayout);
  EXPECT_EQ(mid.dirty, DirtyStyleBelow | DirtyPaintBelow | DirtyLayout);
  EXPECT_EQ(root.dirty, DirtyStyleBelow | DirtyPaintBelow | DirtyLayoutBelow);
}

// Children with dirty bits are listed in their parent, once each; walks visit them and drop the
// entries left clean; removal unlinks; inserting a child that carries bits marks its new ancestors.
TEST(ui_dom_dirty_children) {
  Element root, list, kids[100], leaf;
  append_child(&root, &list);
  for (Element& k : kids) append_child(&list, &k);
  append_child(&kids[60], &leaf);
  EXPECT(!list.dirty_first && !root.dirty_first);  // nothing marked yet
  mark_dirty(&kids[10], DirtyStyle);
  mark_dirty(&leaf, DirtyPaint);
  mark_dirty(&kids[10], DirtyLayout);  // listed already: no second entry
  auto listed = [](Element* p) {
    u32 n = 0;
    for (Element* c = p->dirty_first; c; c = c->dirty_next) n++;
    return n;
  };
  EXPECT_EQ(listed(&list), 2);
  EXPECT(root.dirty_first == &list && listed(&root) == 1);
  EXPECT(kids[60].dirty_first == &leaf && (kids[60].dirty & DirtyPaintBelow));
  // A walk for style bits visits kids[10] only and keeps the entries that still have bits.
  u32 visited = 0;
  each_dirty_child(&list, DirtyStyle | DirtyStyleBelow, [&](Element* c) {
    visited++;
    EXPECT(c == &kids[10]);
    c->dirty &= (u16)~DirtyStyle;
  });
  EXPECT_EQ(visited, 1);
  EXPECT_EQ(listed(&list), 2);  // kids[10] keeps DirtyLayout
  kids[10].dirty = 0;
  each_dirty_child(&list, DirtyPaint | DirtyPaintBelow, [&](Element* c) {
    EXPECT(c == &kids[60]);
    c->dirty = 0;
  });
  EXPECT_EQ(listed(&list), 0);  // both clean now: dropped
  // Removing a listed child unlinks it; inserting it again with its bits lists and marks it.
  mark_dirty(&kids[30], DirtyPaint);
  mark_dirty(&kids[31], DirtyPaint);
  remove_child(&kids[30]);
  EXPECT(list.dirty_first == &kids[31] && !kids[31].dirty_next && !kids[31].dirty_prev);
  list.dirty = root.dirty = 0;
  insert_child(&list, &kids[30], &kids[31]);
  EXPECT_EQ(listed(&list), 2);
  EXPECT((list.dirty & DirtyPaintBelow) && (root.dirty & DirtyPaintBelow));
  // A clean child is not listed by insertion.
  remove_child(&kids[5]);
  insert_child(&list, &kids[5], &kids[6]);
  EXPECT_EQ(listed(&list), 2);
}

TEST(ui_dom_attrs_and_style_defaults) {
  const Attr attrs[] = {{"data-state", "open"}, {"disabled", ""}};
  Element el;
  el.set_attrs(Slice<const Attr>(attrs, 2));
  EXPECT_EQ(find_attr(&el, "data-state")->value, "open");
  EXPECT(find_attr(&el, "disabled") && find_attr(&el, "disabled")->value.empty());
  EXPECT(!find_attr(&el, "data-slot"));
  Style s = {};
  EXPECT(s.layout.box_sizing == BoxSizing::BorderBox);
  EXPECT(s.layout.max_width.kind == LenKind::None && s.layout.margin[SideLeft] == len_px(0));
  EXPECT_NEAR(resolve(Length{.px = -32, .pct = 100, .kind = LenKind::Fixed}, 400), 368, 0);
}

}  // namespace iw::ui
