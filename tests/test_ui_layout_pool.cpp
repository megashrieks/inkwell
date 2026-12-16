namespace iw::ui::layout_test {

// Each fixture child starts with empty pools, independent of other layout tests.
ISOLATED_TEST(ui_layout_non_scroller_ext_pool) {
  REQUIRE_EQ(lay::ext_pool.chunks, 0u);
  TestTree t;
  Element* root = t.node("");
  Element* flow = t.node("");
  append_child(root, flow);
  for (u32 i = 0; i < 330; i++) append_child(root, t.node("position:absolute"));
  t.run(root);
  REQUIRE(root->layout_cache->ext);
  EXPECT(!flow->layout_cache->ext);
  for (Element* e = flow->next; e; e = e->next) REQUIRE(e->layout_cache->ext);
  EXPECT_EQ(lay::ext_pool.chunks, 1u);
  // On 64-bit targets 341 slots of the original stride fit after the 16-byte chunk header.
  if constexpr (sizeof(void*) == 8) {
    EXPECT_EQ(align_up(sizeof(LayoutCacheExt), 16), 192u);
    for (u32 i = 0; i < 10; i++) append_child(root, t.node("position:absolute"));
    mark_dirty(root, DirtyLayout);
    t.run(root);
    EXPECT_EQ(lay::ext_pool.chunks, 1u);
    append_child(root, t.node("position:absolute"));
    mark_dirty(root, DirtyLayout);
    t.run(root);
    EXPECT_EQ(lay::ext_pool.chunks, 2u);
  }
}

ISOLATED_TEST(ui_layout_scroller_state_reuse) {
  REQUIRE_EQ(lay::ext_pool.chunks, 0u);
  usize warm_left = 0;
  for (u32 mount = 0; mount < 2; mount++) {
    TestTree t;
    Element* root = t.node("width:100px;height:100px", t.node("width:120px;height:120px"));
    const Style* plain = root->style;
    Element* styled = t.node("width:100px;height:100px;overflow:auto");
    with_gutter(styled, ScrollbarGutter::Auto);
    t.run(root);
    REQUIRE(root->layout_cache->ext);
    EXPECT(!root->layout_cache->ext->scroll);
    for (u32 toggle = 0; toggle < 2; toggle++) {
      root->style = styled->style;
      mark_dirty(root, DirtyLayout);
      t.run(root);
      EXPECT_EQ(root->gutters, GutterRight | GutterBottom);
      EXPECT_EQ(scroll_max(root), (V2{30, 30}));
      if (!mount && !toggle) warm_left = lay::ext_pool.left;
      EXPECT_EQ(lay::ext_pool.chunks, 1u);
      EXPECT_EQ(lay::ext_pool.left, warm_left);
      if (!toggle) {
        root->style = plain;
        mark_dirty(root, DirtyLayout);
        t.run(root);
        EXPECT_EQ(root->gutters, 0);
        EXPECT(!root->layout_cache->ext->scroll);
      }
    }
  }
}

ISOLATED_TEST(ui_layout_scroller_state_flattened_sibling) {
  REQUIRE_EQ(lay::ext_pool.chunks, 0u);
  TestTree t;
  Element* first = t.node("width:100px;height:100px;overflow:auto", t.node("width:120px;height:120px"));
  with_gutter(first, ScrollbarGutter::Auto);
  // Absolute positioning gives the sibling an extension before it needs scroll state.
  Element* second = t.node("position:absolute;width:100px;height:100px", t.node("width:120px;height:120px"));
  Element* boxless = t.node("display:contents;overflow:visible");
  Element* root = t.node("", first, second, boxless);
  t.run(root);
  REQUIRE(first->layout_cache && first->layout_cache->ext && first->layout_cache->ext->scroll);
  LayoutScrollState* slot = first->layout_cache->ext->scroll;
  REQUIRE(second->layout_cache && second->layout_cache->ext && !second->layout_cache->ext->scroll);
  const usize left = lay::ext_pool.left;
  REQUIRE_EQ(lay::ext_pool.chunks, 1u);

  first->style = boxless->style;
  mark_dirty(first, DirtyLayout);
  t.run(root);
  EXPECT_EQ(first->rect, Rect{});
  EXPECT_EQ(root->rect.h(), 120.f);
  EXPECT(!first->layout_cache->ext->scroll);
  EXPECT(!boxless->layout_cache);

  Element* styled = t.node("position:absolute;width:100px;height:100px;overflow:auto");
  with_gutter(styled, ScrollbarGutter::Auto);
  second->style = styled->style;
  mark_dirty(second, DirtyLayout);
  t.run(root);
  EXPECT_EQ(scroll_max(second), (V2{30, 30}));
  EXPECT_EQ(second->layout_cache->ext->scroll, slot);
  EXPECT_EQ(lay::ext_pool.left, left);
  EXPECT_EQ(lay::ext_pool.chunks, 1u);
}

ISOLATED_TEST(ui_layout_scroller_state_boxless_hide_show) {
  TestTree t;
  Element* sc = t.node("display:flex;flex-wrap:wrap;width:90px;height:20px;overflow-y:auto;overflow-x:hidden",
                       t.node("width:48px;height:20px"), t.node("width:48px;height:20px"));
  with_gutter(sc, ScrollbarGutter::Auto);
  Element* root = t.node("", sc);
  t.run(root);
  REQUIRE_EQ(sc->gutters, GutterRight);
  sc->style = t.el("display:flex;flex-wrap:wrap;width:100px;height:20px;overflow-y:auto;overflow-x:hidden")->style;
  with_gutter(sc, ScrollbarGutter::Auto);
  mark_dirty(sc, DirtyLayout);
  t.run(root);
  REQUIRE_EQ(scrollport_local(sc, sc->style->layout).w(), 90.f);
  REQUIRE_EQ(sc->last->rect.y0, 20.f);
  REQUIRE_EQ(scroll_max(sc).y, 20.f);
  sc->set_scroll({0, 20});
  const Style* shown = sc->style;
  LayoutScrollState* slot = sc->layout_cache->ext->scroll;
  const usize left = lay::ext_pool.left;

  sc->style = t.el("display:none;overflow:visible")->style;
  mark_dirty(sc, DirtyLayout);
  t.run(root);
  EXPECT_EQ(sc->rect, Rect{});
  EXPECT(!sc->layout_cache->ext->scroll);
  sc->style = shown;
  mark_dirty(sc, DirtyLayout);
  t.run(root);
  EXPECT_EQ(scrollport_local(sc, sc->style->layout).w(), 90.f);
  EXPECT_EQ(sc->last->rect.y0, 20.f);
  EXPECT_EQ(sc->scroll().y, 20.f);
  EXPECT_EQ(sc->layout_cache->ext->scroll, slot);
  EXPECT_EQ(lay::ext_pool.left, left);
}

ISOLATED_TEST(ui_layout_scroller_state_boxless_contents) {
  TestTree t;
  Element* child = t.node("width:100px;height:100px", t.node("width:120px;height:120px"));
  Element* root = t.node("", child);
  t.run(root);
  REQUIRE(child->layout_cache && !child->layout_cache->ext);
  const usize plain_left = lay::ext_pool.left;
  Element* flat = t.node("display:contents;overflow:auto");
  with_gutter(flat, ScrollbarGutter::Auto);
  auto restyle = [&](const Style* s) {
    child->style = s;
    mark_dirty(child, DirtyLayout);
    t.run(root);
  };
  restyle(flat->style);
  EXPECT_EQ(child->rect, Rect{});
  EXPECT_EQ(root->rect.h(), 120.f);
  EXPECT(!child->layout_cache->ext);
  EXPECT_EQ(lay::ext_pool.left, plain_left);

  Element* boxed = t.node("width:100px;height:100px;overflow:auto");
  with_gutter(boxed, ScrollbarGutter::Auto);
  restyle(boxed->style);
  REQUIRE_EQ(scroll_max(child), (V2{30, 30}));
  LayoutScrollState* slot = child->layout_cache->ext->scroll;
  REQUIRE(slot);
  const usize warm_left = lay::ext_pool.left;
  restyle(flat->style);
  EXPECT_EQ(child->rect, Rect{});
  EXPECT(!child->layout_cache->ext->scroll);
  restyle(boxed->style);
  EXPECT_EQ(scroll_max(child), (V2{30, 30}));
  EXPECT_EQ(child->layout_cache->ext->scroll, slot);
  EXPECT_EQ(lay::ext_pool.left, warm_left);
}

ISOLATED_TEST(ui_layout_scroller_state_contents_root_child) {
  TestTree t;
  Element* fill = t.node("", t.node("width:110px;height:40px"));
  Element* sc = t.node("display:contents;width:100px;height:20px;overflow-y:scroll;overflow-x:hidden", fill);
  with_gutter(sc, ScrollbarGutter::Auto);
  Element* host = t.node("", sc);
  // The same element has a parent in both layouts, but only the first performs it as the root.
  t.run(sc);
  REQUIRE(sc->layout_cache && sc->layout_cache->ext && sc->layout_cache->ext->scroll);
  EXPECT_EQ(fill->rect.w(), 90.f);
  EXPECT_EQ(scrollport_local(sc, sc->style->layout).w(), 90.f);
  EXPECT_EQ(scroll_max(sc), (V2{20, 20}));

  mark_dirty(sc, DirtyLayout);
  t.run(host);
  EXPECT_EQ(sc->rect, Rect{});
  EXPECT(!sc->layout_cache->ext->scroll);
  EXPECT_EQ(host->rect.h(), 40.f);
}

}  // namespace iw::ui::layout_test
