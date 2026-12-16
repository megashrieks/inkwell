#include "test.h"
#include "text/internal/sbix.h"

namespace iw::test_sbix {

using text::sbix::lookup;

// Three glyphs. At 12 ppem: absent, duplicate of 2, PNG. At 20 ppem: JPEG, absent, TIFF.
// Payload marker bytes are deliberately not decodable images; the lookup must not decode.
constexpr u8 table[] = {
    0,1, 0,3, 0,0,0,2, 0,0,0,16, 0,0,0,56,
    0,12, 0,72, 0,0,0,20, 0,0,0,20, 0,0,0,30, 0,0,0,40,
    0xff,0xfc, 0,5, 'd','u','p','e', 0,2,
    0,9, 0xff,0xf6, 'p','n','g',' ', 0xaa,0xbb,
    0,20, 0,96, 0,0,0,20, 0,0,0,29, 0,0,0,29, 0,0,0,38,
    0,0, 0,0, 'j','p','g',' ', 0xcc,
    0,1, 0,2, 't','i','f','f', 0xdd
};

TEST(sbix_select_available_size_and_payload) {
  auto smaller = lookup(table, sizeof(table), 3, 2, 15);
  EXPECT(smaller.data == table + 54);
  EXPECT_EQ(smaller.size, 2);
  EXPECT_EQ(smaller.tag, 0x706e6720u);
  EXPECT_EQ(smaller.ppem, 12);
  EXPECT_EQ(smaller.ppi, 72);
  EXPECT_EQ(smaller.x, 9);
  EXPECT_EQ(smaller.y, -10);
  EXPECT(smaller.draw_outlines);
  auto tie = lookup(table, sizeof(table), 3, 2, 16);
  EXPECT(tie.data == table + sizeof(table) - 1);
  EXPECT_EQ(tie.ppem, 20);
  EXPECT_EQ(tie.size, 1);
  EXPECT_EQ(tie.tag, 0x74696666u);
  EXPECT_EQ(lookup(table, sizeof(table), 3, 0, 12).tag, 0x6a706720u);
  auto dupe = lookup(table, sizeof(table), 3, 1, 20);
  EXPECT(dupe.data == smaller.data);
  EXPECT_EQ(dupe.x, -4);
  EXPECT_EQ(dupe.y, 5);
}

TEST(sbix_reordered_directory_keeps_physical_bounds_and_priority) {
  u8 reordered[sizeof(table)];
  memcpy(reordered, table, sizeof(table));
  reordered[11] = 56;
  reordered[15] = 16;
  EXPECT(lookup(reordered, sizeof(reordered), 3, 2, 15).data == reordered + 54);
  EXPECT(lookup(reordered, sizeof(reordered), 3, 2, 16).data == reordered + 93);

  reordered[57] = 12;  // Equal PPEM: the first directory entry, not the first physical strike.
  EXPECT(lookup(reordered, sizeof(reordered), 3, 2, 12).data == reordered + 93);
  reordered[57] = 20;
  reordered[35] = 41;  // Cannot extend the PNG into the strike at 56.
  EXPECT(lookup(reordered, sizeof(reordered), 3, 2, 12).data == reordered + 93);
}

TEST(sbix_reject_bad_bounds_and_references) {
  u8 bad[sizeof(table)];
  // Isolate the first strike; a prefix ending inside its last record cannot satisfy its sentinel.
  memcpy(bad, table, sizeof(table));
  bad[7] = 1;
  for (u32 n = 0; n < 56; ++n) EXPECT(!lookup(bad, n, 3, 2, 12).data);
  EXPECT(lookup(bad, 56, 3, 2, 12).data == bad + 54);
  EXPECT(!lookup(bad, 56, 65535, 2, 12).data);
  EXPECT(!lookup(bad, 56, 3, 3, 12).data);
  const u8 mutations[][2] = {
      {1,2}, {3,4}, {4,255}, {11,8}, {11,255},  // header and directory
      {27,16}, {31,19}, {35,41}, {35,38},       // header overlap, reverse, beyond, empty payload
      {45,1}, {45,3}, {50,'?'}                  // self-cycle, invalid reference, unknown type
  };
  for (const auto& mutation : mutations) {
    u8 copy[sizeof(bad)];
    memcpy(copy, bad, sizeof(copy));
    copy[mutation[0]] = mutation[1];
    EXPECT(!lookup(copy, 56, 3, 1, 12).data);
  }
  memcpy(bad, table, sizeof(table));
  bad[35] = 41;  // In the table but past the first strike. Use the other strike instead.
  EXPECT_EQ(lookup(bad, sizeof(bad), 3, 2, 12).ppem, 20);
  bad[15] = 15;  // Starts inside the 16-byte directory.
  EXPECT(!lookup(bad, sizeof(bad), 3, 2, 12).data);
}

TEST(sbix_unordered_odd_directory_validates_every_extent) {
  // Insert a third directory entry and append a copy of the shorter strike.
  u8 three[4 + sizeof(table) + 38] = {};
  memcpy(three, table, 16);
  memcpy(three + 20, table + 16, sizeof(table) - 16);
  memcpy(three + 98, table + 56, 38);
  three[7] = 3;
  three[11] = 98;
  three[15] = 20;
  three[19] = 60;
  EXPECT(lookup(three, sizeof(three), 3, 2, 20).data == three + 135);
  three[19] = 98;  // Non-adjacent duplicate in directory order.
  EXPECT(!lookup(three, sizeof(three), 3, 2, 20).data);
}

}  // namespace iw::test_sbix
