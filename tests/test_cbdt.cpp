#include "test.h"
static thread_local unsigned iw_test_cbdt_reads;
#define IW_TEST_CBDT_READ() (++iw_test_cbdt_reads)
#include "text/internal/cbdt.h"
#undef IW_TEST_CBDT_READ

namespace iw::test_cbdt {

struct Fixture {
  u8 loc[208] = {}, data[58] = {};
  static void put32(u8* p, u32 v) {
    p[0] = u8(v >> 24); p[1] = u8(v >> 16); p[2] = u8(v >> 8); p[3] = u8(v);
  }
  Fixture() {
    loc[1] = data[1] = 3;
    loc[7] = 2;
    for (u32 i = 0; i < 2; ++i) {
      u8* s = loc + 8 + 48 * i;
      put32(s, 104 + 52 * i);
      s[7] = 52; s[11] = 2;
      s[41] = 4; s[43] = 9; s[44] = 14; s[45] = i ? 20 : 12; s[46] = 32; s[47] = 1;
      u8* b = loc + 104 + 52 * i;
      b[1] = 4; b[3] = 5; b[7] = 32;
      b[9] = 9; b[11] = 9; b[15] = 16;
      // Subtable for glyph 9 precedes the one for glyphs 4..5 in storage.
      b[17] = 1; b[19] = 17; b[23] = 4; b[27] = 18; b[31] = i ? 18 : 36;
      b[33] = 1; b[35] = 17; b[39] = i ? 40 : 4; b[51] = 18;
    }
    for (u32 i = 0; i < 3; ++i) {
      const u8 record[] = {7, 11, 253, 5, 13, 0, 0, 0, 9, 137, 80, 78, 71, 13, 10, 26, 10, u8(i)};
      memcpy(data + 4 + 18 * i, record, sizeof record);
    }
  }
  text::cbdt::Glyph get(u16 glyph = 5, u16 ppem = 16) const {
    return text::cbdt::Lookup(loc, sizeof loc, data, sizeof data, 10).lookup(glyph, ppem);
  }
};

TEST(cbdt_selects_available_png_and_small_metrics) {
  Fixture f;
  auto g = f.get();
  REQUIRE(g.png == f.data + 49);
  EXPECT_EQ(g.length, 9u);
  EXPECT_EQ(g.png[8], 2);
  EXPECT_EQ(g.ppem_x, 14); EXPECT_EQ(g.ppem_y, 20);
  EXPECT_EQ(g.width, 11); EXPECT_EQ(g.height, 7);
  EXPECT_EQ(g.bearing_x, -3); EXPECT_EQ(g.bearing_y, 5); EXPECT_EQ(g.advance, 13);
  EXPECT(f.get(5, 15).png == f.data + 13);
  EXPECT(f.get(9, 20).png == f.data + 31);
  EXPECT(!f.get(4).png); EXPECT(!f.get(7).png);
  EXPECT(!text::cbdt::Lookup(f.loc, sizeof f.loc, f.data, sizeof f.data, 5).lookup(5, 20).png);
}

TEST(cbdt_selected_record_cannot_cross_its_extent) {
  Fixture f;
  // Remove the other strike as a source of valid fallback images.
  f.loc[7] = 1;
  for (u32 n = 0; n < 156; ++n)
    EXPECT(!text::cbdt::Lookup(f.loc, n, f.data, sizeof f.data, 10).lookup(5, 12).png);
  for (u32 n = 0; n < 22; ++n)
    EXPECT(!text::cbdt::Lookup(f.loc, sizeof f.loc, f.data, n, 10).lookup(5, 12).png);
  REQUIRE(f.get().png == f.data + 13);
  f.data[12] = 10;  // still inside CBDT, but borrows the next record
  EXPECT(!f.get().png);
  f.data[12] = 9;
  f.data[13] = 0;
  EXPECT(!f.get().png);
  f.data[13] = 137;
  f.loc[104 + 15] = 51;  // another subtable starts inside the terminal offset
  EXPECT(!f.get().png);
}

TEST(cbdt_unsupported_or_corrupt_nearest_strike_is_skipped) {
  for (u32 field = 0; field < 8; ++field) {
    Fixture f;
    u8* s = f.loc + 56;
    u8* b = f.loc + 156;
    switch (field) {
      case 0: b[33] = 2; break;
      case 1: b[35] = 18; break;
      case 2: s[46] = 8; break;
      case 3: Fixture::put32(s, 0xfffffff0); break;
      case 4: Fixture::put32(b + 36, 0xfffffff0); break;
      case 5: b[47] = 19; break;  // descending glyph offsets
      case 6: s[7] = 51; break;
      case 7: s[3] = 100; break;  // points into strike directory
    }
    EXPECT(f.get(5, 20).png == f.data + 13);
  }
  Fixture f;
  f.data[1] = 2;
  EXPECT(!f.get().png);
  f.data[1] = 3; f.loc[1] = 2;
  EXPECT(!f.get().png);
}

TEST(cbdt_unordered_ranges_bound_lookup_work) {
  constexpr u32 count = 64;
  u8 loc[56 + count * 24] = {0, 3}, data[4 + count * 18] = {0, 3};
  loc[7] = 1; loc[11] = 56;
  Fixture::put32(loc + 12, count * 24);
  loc[19] = count; loc[51] = count - 1;
  loc[52] = loc[53] = 12; loc[54] = 32; loc[55] = 1;
  for (u32 i = 0; i < count; ++i) {
    u8* entry = loc + 56 + i * 8;
    entry[1] = entry[3] = u8(i);
    u32 start = count * 8 + ((i * 13) % count) * 16;
    Fixture::put32(entry + 4, start);
    u8* sub = loc + 56 + start;
    sub[1] = 1; sub[3] = 17; sub[15] = 18;
    Fixture::put32(sub + 4, 4 + i * 18);
    const u8 record[] = {7, 11, 253, 5, 13, 0, 0, 0, 9, 137, 80, 78, 71, 13, 10, 26, 10, u8(i)};
    memcpy(data + 4 + i * 18, record, sizeof record);
  }
  const text::cbdt::Lookup prepared(loc, sizeof loc, data, sizeof data, count);
  iw_test_cbdt_reads = 0;
  for (u16 i = 0; i < count; ++i) {
    auto g = prepared.lookup(i, 12);
    REQUIRE(g.png == data + 13 + i * 18);
  }
  // Count every big-endian word read, including both halves of each 32-bit offset.
  if (test::verbose()) log_info("CBDT: %u word reads over %u prepared lookups", iw_test_cbdt_reads, count);
  EXPECT(iw_test_cbdt_reads <= count * 48);

  // Glyph 5 is physical subtable 1. Its unsupported header alone is legal,
  // but moving it four bytes earlier cuts off physical subtable 0's sentinel.
  u8 corrupt[sizeof loc];
  memcpy(corrupt, loc, sizeof loc);
  u32 overlap = count * 8 + 12;
  Fixture::put32(corrupt + 56 + 5 * 8 + 4, overlap);
  corrupt[56 + overlap + 1] = 2;
  const text::cbdt::Lookup rejected(corrupt, sizeof corrupt, data, sizeof data, count);
  EXPECT(!rejected.lookup(9, 12).png);
}

TEST(cbdt_overlapping_and_aliased_strikes_are_rejected) {
  // 64 strikes all aliasing one 64-entry unordered block must not validate the block 64 times.
  constexpr u32 count = 64, nstrikes = 64;
  constexpr u32 block_off = 8 + nstrikes * 48;
  constexpr u32 block_size = count * 24;
  Array<u8> loc, data;
  loc.resize(block_off + block_size);
  data.resize(4 + count * 18);
  memset(loc.data, 0, loc.len);
  memset(data.data, 0, data.len);
  loc[1] = data[1] = 3;
  Fixture::put32(loc.data + 4, nstrikes);
  for (u32 i = 0; i < nstrikes; ++i) {
    u8* s = loc.data + 8 + i * 48;
    Fixture::put32(s, block_off);
    Fixture::put32(s + 4, block_size);
    Fixture::put32(s + 8, count);
    s[43] = u8(count - 1);
    s[44] = s[45] = 12;
    s[46] = 32;
    s[47] = 1;
  }
  for (u32 i = 0; i < count; ++i) {
    u8* entry = loc.data + block_off + i * 8;
    entry[1] = entry[3] = u8(i);
    u32 start = count * 8 + ((i * 13) % count) * 16;
    Fixture::put32(entry + 4, start);
    u8* sub = loc.data + block_off + start;
    sub[1] = 1;
    sub[3] = 17;
    sub[15] = 18;
    Fixture::put32(sub + 4, 4 + i * 18);
    const u8 record[] = {7, 11, 253, 5, 13, 0, 0, 0, 9, 137, 80, 78, 71, 13, 10, 26, 10, u8(i)};
    memcpy(data.data + 4 + i * 18, record, sizeof record);
  }
  iw_test_cbdt_reads = 0;
  const text::cbdt::Lookup aliased(loc.data, loc.len, data.data, data.len, count);
  if (test::verbose()) log_info("CBDT aliased strikes: %u word reads", iw_test_cbdt_reads);
  EXPECT(!aliased.lookup(0, 12).png);
  EXPECT(iw_test_cbdt_reads <= 4096u);

  // Reverse-ordered disjoint strikes remain valid.
  Fixture rev;
  u8 saved[48];
  memcpy(saved, rev.loc + 8, 48);
  memcpy(rev.loc + 8, rev.loc + 56, 48);
  memcpy(rev.loc + 56, saved, 48);
  EXPECT(rev.get(5, 20).png == rev.data + 49);
  EXPECT(rev.get(5, 12).png == rev.data + 13);

  // One valid strike plus two partially overlapping strikes: only the disjoint strike survives.
  Fixture base;
  Array<u8> mixed;
  mixed.resize(8 + 3 * 48 + 3 * 52);
  memset(mixed.data, 0, mixed.len);
  mixed[1] = 3;
  mixed[7] = 3;
  u32 off0 = 8 + 3 * 48;
  memcpy(mixed.data + off0, base.loc + 104, 52);
  memcpy(mixed.data + off0 + 52, base.loc + 156, 52);
  memcpy(mixed.data + 8, base.loc + 8, 48);
  Fixture::put32(mixed.data + 8, off0);  // strike 0 (12 ppem): disjoint [off0, off0+52)
  memcpy(mixed.data + 8 + 48, base.loc + 56, 48);
  Fixture::put32(mixed.data + 8 + 48, off0 + 52);  // strike 1 (20 ppem): [off0+52, off0+104)
  memcpy(mixed.data + 8 + 96, base.loc + 56, 48);
  Fixture::put32(mixed.data + 8 + 96, off0 + 76);  // strike 2 (24 ppem): overlaps strike 1
  mixed[8 + 96 + 45] = 24;
  const text::cbdt::Lookup partial(mixed.data, mixed.len, base.data, sizeof base.data, 10);
  auto g = partial.lookup(5, 20);
  REQUIRE(g.png == base.data + 13);
  EXPECT_EQ(g.ppem_y, 12);
}

}  // namespace iw::test_cbdt
