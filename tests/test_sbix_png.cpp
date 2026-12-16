#include "test.h"
#include "text/internal/sbix_png.h"

namespace iw::test_sbix_png {

// One 16-PPEM strike with one glyph. Its original 3x1 RGBA row is
// (5,247,11,255), (201,101,41,128), (255,1,55,0), compressed with filter 0.
constexpr u8 strike_table[] = {
    0,1, 0,1, 0,0,0,1, 0,0,0,12,
    0,16, 0,72, 0,0,0,12, 0,0,0,98,
    0,0, 0,0, 'p','n','g',' ',
    0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a, 0,0,0,13,'I','H','D','R',
    0,0,0,3, 0,0,0,1, 8,6,0,0,0, 0x1b,0xe0,0x14,0xb4,
    0,0,0,21,'I','D','A','T', 0x78,0x9c,0x63,0x60,0xfd,0xce,0xfd,0xff,0x64,0xaa,0x66,
    0xc3,0x7f,0x46,0x73,0x06,0x00,0x25,0x39,0x05,0x15, 0x4a,0x43,0x0b,0xa5,
    0,0,0,0,'I','E','N','D',0xae,0x42,0x60,0x82
};

TEST(sbix_png_decode_owns_premultiplied_pixels) {
  codec::Image pixels;
  {
    u8 table[sizeof(strike_table)];
    memcpy(table, strike_table, sizeof(table));
    u64 before = heap_alloc_count();
    auto view = text::sbix::lookup(table, sizeof(table), 1, 0, 16);
    EXPECT_EQ(heap_alloc_count(), before);
    pixels = decode_png(view);
    memset(table, 0, sizeof(table));
  }
  EXPECT_EQ(pixels.w, 3);
  EXPECT_EQ(pixels.h, 1);
  constexpr u8 expected[] = {5,247,11,255, 101,51,21,128, 0,0,0,0};
  REQUIRE_EQ(pixels.rgba.len, sizeof(expected));
  EXPECT(memcmp(pixels.rgba.data, expected, sizeof(expected)) == 0);
}

TEST(sbix_png_decode_rejects_before_pixel_work) {
  u8 table[sizeof(strike_table)];
  memcpy(table, strike_table, sizeof(table));
  auto view = text::sbix::lookup(table, sizeof(table), 1, 0, 16);
  REQUIRE(view.data);
  const u64 before = heap_alloc_count();
  auto bad = view;
  bad.tag = 0x6a706720;
  EXPECT(!decode_png(bad).rgba.data);
  bad = view;
  bad.size = 4 * 1024 * 1024 + 1;
  EXPECT(!decode_png(bad).rgba.data);
  EXPECT(!decode_png(text::sbix::BitmapView{}).rgba.data);
  u8* png = table + (view.data - table);
  // Valid IHDR for 1025 x 1024: reject before inspecting the compressed row.
  constexpr u8 large[] = {0,0,4,1, 0,0,4,0, 8,6,0,0,0, 0x90,0xdf,0x40,0xbd};
  memcpy(png + 16, large, sizeof(large));
  EXPECT(!decode_png(view).rgba.data);
  png[0] = 0xff; png[1] = 0xd8; png[2] = 0xff;
  EXPECT(!decode_png(view).rgba.data);
  EXPECT_EQ(heap_alloc_count(), before);
}

TEST(sbix_png_decode_failure_discards_partial_output) {
  u8 table[sizeof(strike_table)];
  memcpy(table, strike_table, sizeof(table));
  auto view = text::sbix::lookup(table, sizeof(table), 1, 0, 16);
  REQUIRE(view.data);
  auto short_view = view;
  --short_view.size;  // Last CRC byte exists in the table but not in the selected span.
  EXPECT(!decode_png(short_view).rgba.data);
  // Same row with invalid filter 5, valid compressed stream and chunk CRC.
  constexpr u8 invalid_row[] = {
      0x78,0x9c,0x63,0x65,0xfd,0xce,0xfd,0xff,0x64,0xaa,0x66,0xc3,0x7f,0x46,
      0x73,0x06,0x00,0x25,0x7a,0x05,0x1a,0x4c,0xda,0x44,0x4a};
  memcpy(table + (view.data - table) + 41, invalid_row, sizeof(invalid_row));
  const u64 before = heap_alloc_count();
  auto pixels = decode_png(view);
  EXPECT(heap_alloc_count() > before);
  EXPECT_EQ(pixels.w, 0);
  EXPECT_EQ(pixels.h, 0);
  EXPECT(!pixels.rgba.data);
}

}  // namespace iw::test_sbix_png
