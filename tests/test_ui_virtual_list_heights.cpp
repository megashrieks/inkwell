// vl::Heights (ui/virtual_list.cpp internals): included after the implementation by tests.cpp.

namespace iw::ui {

// Offsets and lookups of h against a tree rebuilt from scratch.
static void expect_heights_like_built(vl::Heights& h, const char* what) {
  vl::Heights ref;
  ref.estimate = h.estimate;
  ref.h.resize(h.h.len);
  for (u32 i = 0; i < h.h.len; i++) ref.h[i] = h.h[i];
  ref.build();
  if (h.nb != ref.nb || h.top != ref.top || h.total != ref.total) {
    test::fail(__FILE__, __LINE__, "%s: blocks %u/%u top %u/%u total %f/%f", what, h.nb, ref.nb, h.top, ref.top, h.total, ref.total);
    return;
  }
  for (u32 k = 1; k <= h.nb; k++)
    if (h.fen[k] != ref.fen[k]) {
      test::fail(__FILE__, __LINE__, "%s: fenwick entry %u is %f, %f rebuilt", what, k, h.fen[k], ref.fen[k]);
      return;
    }
  u32 n = h.count();
  for (u32 i = 0; i <= n; i += n > 2000 ? 997 : 1) EXPECT_EQ(h.offset(i), ref.offset(i));
  if (n) {
    EXPECT_EQ(h.offset(n), h.total);
    EXPECT_EQ(h.find(h.total - 0.5), n - 1);
    EXPECT_EQ(h.find(h.offset(n / 2) + 0.25), n / 2);
  }
}

TEST(ui_vlist_heights_grow_and_shrink_at_the_end_incrementally) {
  vl::Heights h;
  h.estimate = 30;
  h.resize(1);
  // Appends one at a time across block boundaries, each row measured as it comes in.
  for (u32 n = 2; n <= 300; n++) {
    h.resize(n);
    h.set(n - 1, 20.0f + (f32)(n % 9) * 3.5f);
    if (n % 37 == 0) h.set(n / 2, 50.25f);
  }
  expect_heights_like_built(h, "appended one by one");
  // Several rows at once, some unmeasured (the estimate).
  h.resize(1000);
  expect_heights_like_built(h, "appended 700");
  // Removed at the end: inside a block, at a block boundary, down to one block, to none.
  h.resize(999);
  expect_heights_like_built(h, "removed 1");
  h.resize(640);
  expect_heights_like_built(h, "removed to a block boundary");
  h.resize(70);
  expect_heights_like_built(h, "removed to two blocks");
  h.resize(10);
  expect_heights_like_built(h, "removed to one block");
  h.resize(0);
  EXPECT_EQ(h.total, 0.0);
  EXPECT_EQ(h.nb, 0);
  h.resize(65);
  expect_heights_like_built(h, "grown from empty");

  // A million rows: appending one sums the rows of the new last block only, not every block.
  vl::Heights big;
  big.estimate = 32;
  big.resize(1000000);
  for (u32 i = 0; i < 1000000; i += 13) big.set(i, 18.5f);
  u64 summed = big.rows_summed;
  big.resize(1000001);
  big.set(1000000, 44);
  big.resize(1000064);
  EXPECT(big.rows_summed - summed <= 2 * vl::kBlockRows);
  summed = big.rows_summed;
  big.resize(999000);
  EXPECT_EQ(big.rows_summed, summed);
  expect_heights_like_built(big, "a million rows");
}

}  // namespace iw::ui
