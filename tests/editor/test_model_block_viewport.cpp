#include "editor/model_block_viewport.h"
#include "model/state.h"
#include "../test.h"
#include "ui/testing.h"

namespace iw::editor::test_model_block_viewport {

static u32 projections;
static void project_marker(const model::Node*, String& text) {
  ++projections;
  text.append("shared marker");
}

static model::StateRef make_document(u32 markers, Str title) {
  const model::NodeSpec specs[] = {
      {.name = "doc", .content = "block*"},
      {.name = "paragraph", .content = "text*", .group = "block"},
      {.name = "marker", .group = "block", .to_text = project_marker},
      {.name = "text", .inline_ = true},
  };
  auto schema = model::schema_create({.nodes = {specs, IW_COUNT(specs)}});
  auto paragraph = schema->node_type("paragraph");
  auto first = paragraph->create_with(nullptr, model::text_node(schema.get(), title).get());
  auto last = paragraph->create_with(nullptr, model::text_node(schema.get(), "last paragraph").get());
  auto marker = schema->node_type("marker")->create();
  Array<const model::Node*> nodes;
  nodes.push(first.get());
  for (u32 i = 0; i < markers; ++i) nodes.push(marker.get());
  nodes.push(last.get());
  auto content = model::Fragment::from_array(nodes.slice());
  auto doc = schema->top_node_type->create_checked(nullptr, content);
  return model::state_create({.schema = schema.get(), .doc = doc.get()});
}

static ui::StateHandle<model::StateRef> source;
static ui::Node* page() {
  source = ui::use_state_with([] { return make_document(10000, "first paragraph"); });
  return detail::model_block_viewport(source.get()->doc, "h-[72px] w-[220px]");
}

TEST(editor_model_block_viewport_mounts_only_nearby_occurrences) {
  ui::testing::Screen screen;
  projections = 0;
  screen.mount(page);
  auto first = screen.get_by_text("first paragraph");
  EXPECT(first);
  EXPECT(!screen.query_by_text("last paragraph"));
  EXPECT(screen.query_all_by_text("shared marker").len > 1);
  EXPECT(projections > 0 && projections < 100);
  const u32 at_mount = projections;
  if (!first) return;
  screen.wheel(first, {0, -100000});
  EXPECT(screen.query_by_text("last paragraph"));
  EXPECT(!screen.query_by_text("first paragraph"));
  EXPECT(projections < 200);
  if (test::verbose()) log_info("10,002 model blocks: %u marker projections on mount, %u on jump", at_mount, projections - at_mount);

  source.set(make_document(0, "new document"));
  screen.act();
  EXPECT(screen.query_by_text("new document"));
  EXPECT(screen.query_by_text("last paragraph"));
  EXPECT(!screen.query_by_text("shared marker"));
}

// ---- One foreground range over the projected block text.

static constexpr Color kInkLight = rgb(0xB42318), kInkDark = rgb(0xF97066);

// Bytes [from_byte of block from_block, to_byte of block to_block) in the test inks.
static detail::ForegroundRange ink(u32 from_block, u32 from_byte, u32 to_block, u32 to_byte) {
  return {.from = {from_block, from_byte}, .to = {to_block, to_byte}, .light = kInkLight, .dark = kInkDark};
}

// The runs a text element paints: "6..15" for bytes [6, 15) in the test inks, "none" without runs.
static String ink_of(const ui::Element* el) {
  String s;
  ui::TextRuns* runs = el ? el->text_runs() : nullptr;
  if (!runs || !runs->len) s.append("none");
  for (u32 i = 0; runs && i < runs->len; ++i) {
    const text::ColorRun& r = runs->data()[i];
    s.appendf("%s%u..%u%s", i ? ", " : "", r.from, r.to, r.light == kInkLight && r.dark == kInkDark ? "" : " in other inks");
  }
  return s;
}

static u32 ranged_markers;
static Str ranged_title;
static detail::ForegroundRange ranged_foreground;
static ui::StateHandle<detail::ForegroundRange> foreground;
static ui::Node* ranged_page() {
  source = ui::use_state_with([] { return make_document(ranged_markers, ranged_title); });
  foreground = ui::use_state(ranged_foreground);
  return detail::model_block_viewport(source.get()->doc, "h-[72px] w-[220px]", foreground.get());
}

// The first paragraph `title`, `markers` occurrences of the shared marker, "last paragraph"; inked by range.
// A query that finds no row fails the test: ink_of(null) reads "none".
static void mount_ranged(ui::testing::Screen& screen, u32 markers, Str title, const detail::ForegroundRange& range) {
  screen.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
  ranged_markers = markers;
  ranged_title = title;
  ranged_foreground = range;
  projections = 0;
  screen.mount(ranged_page);
}

// el's box is outside the list's scroll container (the page's only element): an overscan row.
static bool offscreen(const ui::testing::Screen& screen, const ui::Element* el) {
  const Rect pane = screen.box(screen.root()->first), box = screen.box(el);
  return box.y1 <= pane.y0 || box.y0 >= pane.y1;
}

TEST(editor_model_block_viewport_ink_marks_bytes_per_occurrence) {
  ui::testing::Screen screen;
  // "first [paragraph", "[shared marker]", "[shared] marker": blocks 1 and 2 are one immutable node.
  mount_ranged(screen, 10000, "first paragraph", ink(0, 6, 2, 6));
  auto markers = screen.query_all_by_text("shared marker");
  REQUIRE(markers.len > 3);
  EXPECT_EQ(ink_of(screen.get_by_text("first paragraph")).str(), "6..15");
  EXPECT_EQ(ink_of(markers[0]).str(), "0..13");
  EXPECT_EQ(ink_of(markers[1]).str(), "0..6");
  EXPECT_EQ(ink_of(markers[2]).str(), "none");
}

TEST(editor_model_block_viewport_ink_clips_partial_characters_inward) {
  ui::testing::Screen screen;
  // a, e acute (bytes 1 and 2), b, euro sign (bytes 4 to 6), c: 8 bytes.
  const Str title = "a\xC3\xA9" "b\xE2\x82\xAC" "c";
  mount_ranged(screen, 1, title, ink(0, 2, 0, 5));
  // Byte 2 is inside the e acute: the run starts at b. Byte 5 is inside the euro sign: it ends before it.
  EXPECT_EQ(ink_of(screen.get_by_text(title)).str(), "3..4");
  // [1, 2) holds half of the e acute: nothing is left to ink.
  foreground.set(ink(0, 1, 0, 2));
  screen.act();
  EXPECT_EQ(ink_of(screen.get_by_text(title)).str(), "none");
  // Across blocks: the partial euro sign stays out, the marker is inked up to its byte 3.
  foreground.set(ink(0, 5, 1, 3));
  screen.act();
  EXPECT_EQ(ink_of(screen.get_by_text(title)).str(), "7..8");
  EXPECT_EQ(ink_of(screen.get_by_text("shared marker")).str(), "0..3");
  // An offset past a block's text ends at its length.
  foreground.set(ink(0, 0, 0, 99));
  screen.act();
  EXPECT_EQ(ink_of(screen.get_by_text(title)).str(), "0..8");
  EXPECT_EQ(ink_of(screen.get_by_text("shared marker")).str(), "none");
}

TEST(editor_model_block_viewport_ink_reaches_offscreen_overscan_rows) {
  ui::testing::Screen screen;
  mount_ranged(screen, 10000, "first paragraph", ink(0, 0, 10001, 14));
  REQUIRE_EQ(screen.box(screen.root()->first).h(), 72.0f);
  auto markers = screen.query_all_by_text("shared marker");
  u32 inked = 0, hidden = 0;
  for (ui::Element* m : markers) {
    if (ink_of(m).str() != Str("0..13")) continue;
    ++inked;
    hidden += offscreen(screen, m);
  }
  // Every mounted occurrence, the ones in the overscan below the viewport too, and no other one.
  EXPECT_EQ(inked, markers.len);
  EXPECT(hidden > 0);
  EXPECT_EQ(projections, markers.len);
  if (test::verbose()) log_info("whole-document range: %u mounted markers inked, %u of them offscreen", inked, hidden);
  auto first = screen.get_by_text("first paragraph");
  REQUIRE(first);
  screen.wheel(first, {0, -100000});
  EXPECT_EQ(ink_of(screen.get_by_text("last paragraph")).str(), "0..14");
}

TEST(editor_model_block_viewport_ink_change_keeps_the_viewport) {
  ui::testing::Screen screen;
  mount_ranged(screen, 10000, "first paragraph", {});
  auto first = screen.get_by_text("first paragraph");
  REQUIRE(first);
  screen.wheel(first, {0, -100000});
  auto last = screen.get_by_text("last paragraph");
  REQUIRE(last);
  const Rect before = screen.box(last);
  foreground.set(ink(10001, 0, 10001, 4));
  screen.act();
  // The same row element, where it was: the list kept its scroll offset and did not remount.
  REQUIRE(screen.get_by_text("last paragraph") == last);
  EXPECT(!screen.query_by_text("first paragraph"));
  EXPECT_NEAR(screen.box(last).y0, before.y0, 0.5);
  EXPECT_EQ(ink_of(last).str(), "0..4");
}

TEST(editor_model_block_viewport_ink_change_projects_mounted_rows_once) {
  u32 plain_mount = 0, plain_jump = 0;
  {
    ui::testing::Screen screen;
    projections = 0;
    screen.mount(page);
    plain_mount = projections;
    screen.wheel(screen.get_by_text("first paragraph"), {0, -100000});
    plain_jump = projections - plain_mount;
  }
  ui::testing::Screen screen;
  mount_ranged(screen, 10000, "first paragraph", ink(0, 0, 0, 5));
  const u32 at_mount = projections;
  screen.wheel(screen.get_by_text("first paragraph"), {0, -100000});
  const u32 at_jump = projections - at_mount;
  // A range mounts the rows the plain views mount.
  EXPECT_EQ(at_mount, plain_mount);
  EXPECT_EQ(at_jump, plain_jump);
  const u32 before = projections;
  foreground.set(ink(9990, 7, 10001, 4));
  screen.act();
  const u32 on_update = projections - before;
  // Each row mounted after the change projected once; unmounted occurrences did not.
  EXPECT_EQ(on_update, screen.query_all_by_text("shared marker").len);
  if (test::verbose())
    log_info("10,002 model blocks with a range: %u marker projections on mount, %u on jump, %u on range update",
             at_mount, at_jump, on_update);
}

TEST(editor_model_block_viewport_ink_endpoints_follow_changes_on_retained_rows) {
  ui::testing::Screen screen;
  // From "first [paragraph" to "last] paragraph".
  mount_ranged(screen, 10000, "first paragraph", ink(0, 6, 10001, 4));
  auto first = screen.get_by_text("first paragraph");
  REQUIRE(first);
  EXPECT_EQ(ink_of(first).str(), "6..15");
  screen.wheel(first, {0, -100000});
  auto last = screen.get_by_text("last paragraph");
  auto markers = screen.query_all_by_text("shared marker");
  REQUIRE(last && markers.len > 1);
  // Block 10000: the final occurrence of the shared marker.
  ui::Element* final_marker = markers[markers.len - 1];
  ui::Element* previous_marker = markers[markers.len - 2];
  EXPECT_EQ(ink_of(last).str(), "0..4");
  EXPECT_EQ(ink_of(final_marker).str(), "0..13");
  EXPECT_EQ(ink_of(previous_marker).str(), "0..13");
  // Now "shared [marker]" of the final occurrence only, on the same elements.
  foreground.set(ink(10000, 7, 10000, 13));
  screen.act();
  auto now = screen.query_all_by_text("shared marker");
  REQUIRE(now.len > 1 && now[now.len - 1] == final_marker && now[now.len - 2] == previous_marker);
  REQUIRE(screen.get_by_text("last paragraph") == last);
  EXPECT_EQ(ink_of(final_marker).str(), "7..13");
  EXPECT_EQ(ink_of(previous_marker).str(), "none");
  EXPECT_EQ(ink_of(last).str(), "none");
  // An empty range clears the last run.
  foreground.set({});
  screen.act();
  auto cleared = screen.query_all_by_text("shared marker");
  REQUIRE(cleared.len > 0 && cleared[cleared.len - 1] == final_marker);
  EXPECT_EQ(ink_of(final_marker).str(), "none");
}

}  // namespace iw::editor::test_model_block_viewport
