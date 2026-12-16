#include "editor/block_viewport.h"
#include "../test.h"
#include "ui/testing.h"

namespace iw::editor::test_block_viewport {

using namespace ui;
static VirtualListHandle layout;
static StateHandle<u32> revision;
static u32 count, views;
static bool expanded;

static Node* page() {
  layout = use_virtual_list();
  revision = use_state<u32>(0);
  return detail::block_viewport(layout, count, [](u32 i) -> u64 { return i + 1; },
                                [](u32 i) {
                                  ++views;
                                  if (i == 1 && expanded) return div("h-[73px]");
                                  return i % 2 ? div("h-[40px]") : div("h-[24px]");
                                }, revision.get(), "h-[64px] w-[200px]");
}

TEST(editor_block_viewport_measures_reflow_and_half_open_clip) {
  count = 12;
  expanded = false;
  testing::Screen screen;
  screen.mount(page);
  EXPECT_EQ(layout.visible().end, 2u);
  EXPECT_EQ(layout.row_offset(2), 64.0);
  auto clip = detail::blocks_intersecting(layout, 23.5, 64.0);
  EXPECT_EQ(clip.start, 0u);
  EXPECT_EQ(clip.end, 2u);
  expanded = true;
  revision.set(1);
  screen.act();
  EXPECT_EQ(layout.row_offset(2), 97.0);
  clip = detail::blocks_intersecting(layout, 64.0, 97.25);
  EXPECT_EQ(clip.start, 1u);
  EXPECT_EQ(clip.end, 3u);
  EXPECT(detail::blocks_intersecting(layout, 24, 24).empty());
  EXPECT(detail::blocks_intersecting(layout, -10, 0).empty());
  EXPECT(detail::blocks_intersecting(layout, layout.content_height(), 1e9).empty());
  count = 0;
  revision.set(2);
  screen.act();
  EXPECT(layout.visible().empty());
  EXPECT(detail::blocks_intersecting(layout, 0, 64).empty());
}

TEST(editor_block_viewport_distant_fraction_does_not_mount_offscreen_blocks) {
  count = 1000000;
  expanded = false;
  views = 0;
  testing::Screen screen;
  screen.mount(page);
  EXPECT(views < 100);
  const u32 mounted = views;
  const f64 boundary = layout.row_offset(count - 1);
  EXPECT(boundary > 16777216.0);
  auto clip = detail::blocks_intersecting(layout, boundary - 0.25, boundary);
  EXPECT_EQ(clip.start, count - 2);
  EXPECT_EQ(clip.end, count - 1);
  // A settled mount renders nothing on a bare act(), so any view rendered here was scheduled by the lookup.
  screen.act();
  EXPECT_EQ(views, mounted);
  layout.scroll_to_index(count - 1, ScrollAlign::End);
  screen.act();
  EXPECT_EQ(layout.visible().end, count);
  EXPECT_EQ(layout.row_height(count - 1), 40.0f);
  EXPECT(views < 200);
}

static Node* collapsed_page() {
  layout = use_virtual_list();
  return detail::block_viewport(layout, 4, [](u32 i) -> u64 { return i + 1; },
                                [](u32 i) {
                                  if (i == 0) return div("h-[24px]");
                                  return i == 2 ? div("h-[40px]") : div("h-0");
                                }, 0, "h-[64px] w-[200px]");
}

TEST(editor_block_viewport_collapsed_at_clip_end) {
  testing::Screen screen;
  screen.mount(collapsed_page);
  EXPECT_EQ(layout.row_offset(1), 24.0);
  EXPECT_EQ(layout.row_offset(2), 24.0);
  EXPECT_EQ(layout.row_offset(4), 64.0);
  auto clip = detail::blocks_intersecting(layout, 0, 24);
  EXPECT_EQ(clip.start, 0u);
  EXPECT_EQ(clip.end, 1u);
  clip = detail::blocks_intersecting(layout, 24, 80);
  EXPECT_EQ(clip.start, 2u);
  EXPECT_EQ(clip.end, 3u);
}

static Node* leading_collapsed_page() {
  layout = use_virtual_list();
  return detail::block_viewport(layout, 4, [](u32 i) -> u64 { return i + 1; },
                                [](u32 i) {
                                  return i == 3 ? div("h-[24px]") : div("h-0");
                                }, 0, "h-[64px] w-[200px]");
}

TEST(editor_block_viewport_collapsed_at_document_start) {
  testing::Screen screen;
  screen.mount(leading_collapsed_page);
  EXPECT_EQ(layout.row_offset(3), 0.0);
  EXPECT_EQ(layout.row_offset(4), 24.0);
  const auto clip = detail::blocks_intersecting(layout, -10, 0.25);
  EXPECT_EQ(clip.start, 3u);
  EXPECT_EQ(clip.end, 4u);
}

}  // namespace iw::editor::test_block_viewport
