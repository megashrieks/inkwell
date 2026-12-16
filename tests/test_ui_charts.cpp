#include "test.h"
#include "chart_bench_fixture.h"
#include "ui/charts/geometry_internal.h"
#include "ui/components/charts.h"
#include "ui/testing.h"

namespace iw::ui::test_charts {
using namespace charts::detail;

// The tooltip shows a row naming name with value beside it.
static bool tooltip_row(testing::Screen& screen, Str name, Str value) {
  Element* tip = screen.query_by_role(testing::Role::Tooltip);
  Element* label = tip ? screen.within(tip).query_by_text(name) : nullptr;
  return label && label->parent && screen.within(label->parent).query_by_text(value);
}

static Element* find_slot(Element* el, Str slot) {
  for (; el; el = el->next) {
    if (auto* a = find_attr(el, "data-slot"); a && a->value == slot) return el;
    if (auto* found = find_slot(el->first, slot)) return found;
  }
  return nullptr;
}
static bool close_to(Color c, u32 hex, int tolerance = 8) {
  Color e = rgb(hex);
  return abs((int)c.r - e.r) <= tolerance && abs((int)c.g - e.g) <= tolerance && abs((int)c.b - e.b) <= tolerance;
}

TEST(ui_charts_exact_ticks_and_scales) {
  TickRange ticks = nice_ticks(0, 97, 5);
  REQUIRE(ticks.count == 6);
  const f64 expected[] = {0, 20, 40, 60, 80, 100};
  LinearScale axis{ticks.at(0), ticks.at(5), 110, 10};
  for (u32 i = 0; i < ticks.count; ++i) {
    EXPECT_EQ(ticks.at(i), expected[i]);
    EXPECT_EQ(axis.at(ticks.at(i)), 110 - expected[i]);
  }
  TickRange reverse = nice_ticks(0.7f, -0.8f, 4);
  REQUIRE(reverse.count == 5);
  for (u32 i = 0; i < 5; ++i) EXPECT_EQ(reverse.at(i), 1.0 - 0.5 * i);
  TickRange flat = nice_ticks(-8, -8, 5);
  REQUIRE(flat.count == 1);
  EXPECT_EQ(flat.at(0), -8);
  EXPECT_EQ((LinearScale{-8, -8, 100, 200}).at(-8), 150);
  EXPECT_EQ(nice_ticks(2, 3, 0).count, 0u);
  EXPECT_EQ(nice_ticks(0, __builtin_inff(), 3).count, 0u);
  TickRange wide = nice_ticks(-3e38f, 3e38f, 6);
  REQUIRE(wide.count >= 2 && wide.count <= 9);
  EXPECT(wide.at(0) <= -3e38f && wide.at(wide.count - 1) >= 3e38f);
}

TEST(ui_charts_grouped_and_diverging_bars) {
  Band group = band_at(10, 90, 1, 2);
  Band second = band_at(group.start, group.end, 1, 2);
  LinearScale vertical{-10, 10, 100, 0};
  Stack stack;
  f64 from, to;
  stack.add(-3, &from, &to);
  EXPECT((bar_rect(second, vertical, from, to, false) == Rect{70, 50, 90, 65}));
  stack.add(4, &from, &to);
  EXPECT((bar_rect(second, vertical, from, to, false) == Rect{70, 30, 90, 50}));
  stack.add(-2, &from, &to);
  EXPECT((bar_rect(second, {-10, 10, 0, 100}, from, to, true) == Rect{25, 70, 35, 90}));
}

TEST(ui_charts_sector_raster_has_correct_hole_and_sweep) {
  gfx::Path path;
  u8 pixels[32 * 32];
  const f64 ends[] = {0.25, 1.0};
  for (f64 end : ends) {
    path.clear();
    sector_path(&path, {16, 16}, 4, 12, 0, end);
    gfx::fill_path(path, {}, pixels, 32, 32, 32);
    EXPECT_EQ(pixels[16 * 32 + 16], 0);
    EXPECT_EQ(pixels[10 * 32 + 22], 255);
    EXPECT_EQ(pixels[10 * 32 + 10], end == 1 ? 255 : 0);
    EXPECT_EQ(pixels[0], 0);
  }
}
TEST(ui_charts_area_respects_stack_steps_and_missing_samples) {
  const f64 values[] = {4, 8, __builtin_nan(""), 8, 8};
  const f64 lower[] = {2, 2, 0, 3, 3};
  gfx::Path area;
  series_path(&area, {values, 5}, {0, 4, 0, 32}, {0, 8, 16, 0}, LineShape::Step, true, {lower, 5});
  u8 pixels[32 * 16];
  gfx::fill_path(area, {}, pixels, 32, 16, 32);
  EXPECT_EQ(pixels[9 * 32 + 3], 255);
  EXPECT_EQ(pixels[5 * 32 + 3], 0);
  EXPECT_EQ(pixels[9 * 32 + 16], 0);
  EXPECT_EQ(pixels[5 * 32 + 28], 255);
  EXPECT_EQ(pixels[12 * 32 + 28], 0);
  area.clear();
  series_path(&area, {values, 5}, {0, 4, 0, 32}, {0, 8, 16, 0}, LineShape::Linear, false);
  REQUIRE(area.verbs.len == 4);
  EXPECT_EQ(area.verbs[2], gfx::Verb::Move);
  EXPECT((area.points[1] == V2{8, 0}));
}

TEST(ui_charts_pie_and_radar_normalization) {
  const f32 values[] = {1, -3, __builtin_inff(), 3};
  PieSweep pie({values, 4});
  const f64 endpoints[] = {0, 0.25, 0.25, 0.25, 1};
  for (u32 i = 0; i < 4; ++i) {
    f64 start, end;
    pie.next(values[i], &start, &end);
    EXPECT_EQ(start, endpoints[i]);
    EXPECT_EQ(end, endpoints[i+1]);
  }
  const f64 radii[] = {8, 4, 8, 4};
  gfx::Path radar;
  radar_path(&radar, {16, 16}, {0, 8, 0, 12}, {radii, 4}, 4);
  u8 pixels[32 * 32];
  gfx::fill_path(radar, {}, pixels, 32, 32, 32);
  EXPECT_EQ(pixels[16 * 32 + 16], 255);
  EXPECT_EQ(pixels[8 * 32 + 16], 255);
  EXPECT_EQ(pixels[16 * 32 + 24], 0);
}
TEST(ui_charts_retained_screen_updates_hover_idle_and_nonuser) {
  using namespace components;
  testing::Screen screen({.viewport = {240, 240}, .pixels = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  u32 builds = iw_test_chart_mask_builds;
  screen.mount(+[]() {
    auto mode = use_state(0);
    auto repeat = use_state(0);
    Node* plot = nullptr;
    if (mode.get()) {
      f32 values[] = {mode.get() == 1 ? 2.0f : 8.0f, 10};
      ChartSeries series{"Sales", {values, 2}, "#cc2233"};
      Str labels[] = {"North", "South"};
      plot = CartesianChart({.series = {&series, 1}, .labels = {labels, 2}, .kind = CartesianKind::Bar,
                                 .classes = "w-[200px] h-[100px]"}, chart_tooltip(), chart_legend());
    }
    return div("", el(Tag::Button, "", "Change")->on_click([mode] { mode.set(mode.get() + 1); }),
        el(Tag::Button, "", "Repeat")->on_click([repeat] { repeat.set(repeat.get() + 1); }), plot);
  });
  EXPECT_EQ(iw_test_chart_mask_builds, builds);
  screen.click(screen.get_by_text("Change"));
  REQUIRE(iw_test_chart_mask_builds == builds + 1);
  Element* plot = screen.get_by_text("Sales");
  REQUIRE(plot);
  // Plot precedes the legend inside the chart.
  Element* chart = plot;
  while (chart && (!find_attr(chart, "data-slot") || find_attr(chart, "data-slot")->value != "chart")) chart = chart->parent;
  REQUIRE(chart && find_slot(chart, "chart-frame"));
  Rect box = screen.box(find_slot(chart, "chart-frame"));  // the frame inside the axis gutters
  i32 x = (i32)(box.x0 + box.w() * 0.25f), y = (i32)(box.y0 + box.h() * 0.55f);
  EXPECT(screen.pixel(x, y) != rgb(0xcc2233));
  EXPECT_EQ(screen.pixel(x, (i32)(box.y1 - 4)), rgb(0xcc2233));
  screen.click(screen.get_by_text("Repeat"));
  EXPECT_EQ(screen.rt.stats.layout.runs, 0u);
  EXPECT_EQ(iw_test_chart_mask_builds, builds + 1);
  EXPECT(screen.ui.verify());
  REQUIRE(find_slot(chart, "chart-frame"));
  EXPECT_EQ(screen.box(find_slot(chart, "chart-frame")), box);
  screen.pointer_move({(f32)x, (f32)y});
  EXPECT(tooltip_row(screen, "Sales", "2"));
  EXPECT_EQ(iw_test_chart_mask_builds, builds + 1);
  screen.unhover();
  EXPECT(!screen.query_by_role(testing::Role::Tooltip));
  u64 frame = screen.rt.stats.frame;
  u32 requests = screen.frames_requested;
  screen.advance(1000);
  EXPECT_EQ(screen.rt.stats.frame, frame);
  EXPECT_EQ(screen.frames_requested, requests);
  screen.click(screen.get_by_text("Change"));
  EXPECT_EQ(iw_test_chart_mask_builds, builds + 2);
  EXPECT_EQ(screen.pixel(x, y), rgb(0xcc2233));
}
TEST(ui_charts_polar_screen_picks_geometry_and_reuses_uploaded_coverage) {
  using namespace components;
  testing::Screen screen({.viewport = {180, 180}, .pixels = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 v[] = {1, 3};
    Str labels[] = {"North", "South"};
    ChartSeries s{"Share", {v, 2}};
    return PolarChart({.series = {&s, 1}, .labels = {labels, 2}, .inner_radius = 0.4f,
                           .classes = "w-[100px] h-[100px]"}, chart_tooltip())->test_id("chart");
  });
  Element* chart = screen.get_by_test_id("chart");
  REQUIRE(chart && chart->first);
  Rect box = screen.box(chart->first);
  i32 x = (i32)box.x0, y = (i32)box.y0;
  Color hole = screen.pixel(x + 50, y + 50), first = screen.pixel(x + 75, y + 25);
  EXPECT(first != hole);
  Color second = screen.pixel(x + 25, y + 25);
  EXPECT(first != second && second != hole);
  u32 builds = iw_test_chart_mask_builds;
  text::atlas_clear(&screen.rt.atlas);
  memset(screen.rt.atlas.pixels, 0, (usize)screen.rt.atlas.size * screen.rt.atlas.size);
  screen.rt.atlas.dirty = screen.rt.atlas.used;
  text::atlas_upload(&screen.rt.atlas, screen.canvas);
  screen.rt.repaint(); screen.act();
  EXPECT_EQ(screen.pixel(x + 75, y + 25), first);
  EXPECT_EQ(screen.pixel(x + 25, y + 25), second);
  EXPECT_EQ(iw_test_chart_mask_builds, builds);
  screen.pointer_move({box.x0 + 75, box.y0 + 25});
  EXPECT(tooltip_row(screen, "North", "1"));
  screen.pointer_move({box.x0 + 25, box.y0 + 25});
  EXPECT(tooltip_row(screen, "South", "3"));
  screen.pointer_move({box.x0 + 50, box.y0 + 50});
  EXPECT(!screen.query_by_role(testing::Role::Tooltip));
  EXPECT_EQ(iw_test_chart_mask_builds, builds + 2);  // each hovered sector's emphasis, none for the hole
  screen.resize({180, 180}, 1.5f);
  EXPECT_EQ(iw_test_chart_mask_builds, builds + 4);
}
TEST(ui_charts_production_line_area_radar_and_radial_marks) {
  using namespace components;
  for (i32 kind = 0; kind < 4; ++kind) {
    testing::Screen screen({.viewport = {140, 180}, .pixels = true});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(+[](const i32& k) {
      f32 wave[] = {2, 8, 2}, radii[] = {8, 4, 8, 4}, rings[] = {1, 2};
      Slice<const f32> data = k < 2 ? Slice<const f32>{wave, 3} :
                              k == 2 ? Slice<const f32>{radii, 4} : Slice<const f32>{rings, 2};
      ChartSeries series{"Series", data, "#aa1122"};
      Node* chart = k < 2 ? CartesianChart({.series = {&series, 1},
                              .kind = k ? CartesianKind::Area : CartesianKind::Line, .axes = false, .classes = "w-[100px] h-[100px]"})
                          : PolarChart({.series = {&series, 1}, .kind = k == 2 ? PolarKind::Radar : PolarKind::Radial,
                                            .classes = "w-[100px] h-[100px]"}, chart_legend());
      return chart->test_id("chart");
    }, kind);
    auto* chart = screen.get_by_test_id("chart");
    REQUIRE(chart && chart->first);
    Rect box = screen.box(chart->first);
    auto pixel = [&](i32 x, i32 y) { return screen.pixel((i32)box.x0 + x, (i32)box.y0 + y); };
    if (kind == 0) {
      Color line = pixel(25, 37);  // near-full coverage on a diagonal at the pixel center
      EXPECT(line.r >= 0xa8 && line.r < 0xb5 && line.g < 0x20 && line.b < 0x30);
      EXPECT(pixel(25, 65) != rgb(0xaa1122));
    } else if (kind == 1) {
      EXPECT_EQ(pixel(25, 65), rgb(0xaa1122));
      EXPECT(pixel(25, 5) != rgb(0xaa1122));
    } else if (kind == 2) {
      EXPECT_EQ(pixel(60, 50), rgb(0xaa1122));
      EXPECT(pixel(90, 50) != rgb(0xaa1122));
    } else {
      EXPECT(pixel(60, 50) != pixel(40, 50));
      EXPECT(pixel(90, 50) != pixel(60, 50));
      EXPECT_EQ(pixel(90, 50), pixel(10, 50));
      auto* ring = screen.get_by_text("2");
      REQUIRE(ring && ring->first && ring->first->style);
      EXPECT_EQ(pixel(90, 50), ring->first->style->background);
      EXPECT(pixel(90, 50) != pixel(0, 0));
    }
  }
}
TEST(ui_charts_repeated_edits_preserve_atlas_space_and_update_pixels) {
  using namespace components;
  StateHandle<int> change;
  testing::Screen screen({.viewport = {320, 320}, .pixels = true});
  screen.mount(+[](StateHandle<int>* const& handle) {
    *handle = use_state(0);
    f32 values[] = {handle->get() & 1 ? 8.0f : 2.0f, 10};
    ChartSeries s{"Bars", {values, 2}, "#cc2233"};
    return CartesianChart({.series = {&s, 1}, .kind = CartesianKind::Bar, .classes = "w-[300px] h-[240px]"});
  }, &change);
  const auto grows = screen.rt.atlas.grows, evictions = screen.rt.atlas.evictions;
  for (int i = 1; i <= 24; ++i) {
    change.set(i);
    screen.act();
    EXPECT_EQ(screen.pixel(75, 120) == rgb(0xcc2233), (i & 1) != 0);
  }
  EXPECT_EQ(screen.rt.atlas.grows, grows);
  EXPECT_EQ(screen.rt.atlas.evictions, evictions);
}

TEST(ui_charts_unequal_radar_series_share_picked_category_angles) {
  using namespace components;
  testing::Screen screen({.viewport = {140, 180}, .pixels = true});
  screen.mount(+[]() {
    f32 a[] = {10, 10, 9}, b[] = {1, 1, 1, 1, 1};
    ChartSeries series[] = {{"Short", {a, 3}, "#cc2233"}, {"Long", {b, 5}, "#228844"}};
    return PolarChart({.series = {series, 2}, .kind = PolarKind::Radar, .classes = "w-[100px] h-[100px]"}, chart_tooltip());
  });
  // Just inside the second spoke of the five-category grid (72 degrees from up).
  screen.pointer_move({89, 37});
  EXPECT(tooltip_row(screen, "Short", "10"));
  screen.unhover();
  EXPECT_EQ(screen.pixel(89, 37), rgb(0xcc2233));
  EXPECT(screen.pixel(18, 68) != rgb(0xcc2233));  // not a spurious fourth/fifth category
}

TEST(ui_charts_stationary_pointer_tracks_changed_pie_weights) {
  using namespace components;
  StateHandle<int> change;
  testing::Screen screen({.viewport = {140, 180}, .pixels = true});
  screen.mount(+[](StateHandle<int>* const& handle) {
    *handle = use_state(0);
    f32 values[] = {handle->get() ? 3.0f : 1.0f, handle->get() ? 1.0f : 3.0f};
    Str labels[] = {"North", "South"};
    ChartSeries s{"Share", {values, 2}};
    return PolarChart({.series = {&s, 1}, .labels = {labels, 2}, .classes = "w-[100px] h-[100px]"}, chart_tooltip());
  }, &change);
  screen.pointer_move({50, 84});  // half a turn
  auto* tip = screen.get_by_role(testing::Role::Tooltip);
  REQUIRE(tip);
  EXPECT(screen.within(tip).query_by_text("South"));
  change.set(1);
  screen.act();  // no pointer event
  tip = screen.get_by_role(testing::Role::Tooltip);
  REQUIRE(tip);
  EXPECT(screen.within(tip).query_by_text("North"));
  EXPECT(tooltip_row(screen, "North", "3"));
  u64 frame = screen.rt.stats.frame;
  u32 requests = screen.frames_requested;
  screen.advance(1000);
  EXPECT_EQ(screen.rt.stats.frame, frame);
  EXPECT_EQ(screen.frames_requested, requests);
}
TEST(ui_charts_dense_bars_bound_edge_work) {
  using namespace components;
  testing::Screen screen({.viewport = {140, 180}, .pixels = true});
  auto points = iw_test_chart_path_points;
  screen.mount(+[]() {
    f32* samples = alloc<f32>(100000);
    for (u32 i = 0; i < 100000; ++i) samples[i] = 0.991f + i * 0.00000008f;
    ChartSeries s{"Dense", {samples, 100000}, "#cc2233"};
    return CartesianChart({.series = {&s, 1}, .kind = CartesianKind::Bar, .classes = "w-[500px] h-[100px]"});
  });
  EXPECT_EQ(iw_test_chart_path_points, points);
  auto c = screen.pixel(50, 50);
  EXPECT(c.r > c.g + 50 && c.g < 150);
}

TEST(ui_charts_append_sectors_releases_old_renders_and_bounds_masks) {
  using namespace components;
  StateHandle<int> change;
  testing::Screen screen({.viewport = {160, 180}, .pixels = true});
  screen.mount(+[](StateHandle<int>* const& handle) {
    *handle = use_state(1);
    f32 samples[24]; for (auto& v : samples) v = 1;
    ChartSeries s{"Rings", {samples, (usize)handle->get()}};
    return PolarChart({.series = {&s, 1}, .kind = PolarKind::Radial, .classes = "w-[100px] h-[100px]"});
  }, &change);
  for (int i = 2; i < 24; ++i) { change.set(i); screen.act(); }
  auto builds = iw_test_chart_mask_builds;
  change.set(24); screen.act();
  EXPECT(iw_test_chart_mask_builds - builds <= 5);
  auto mem = screen.ui.memory();
  EXPECT(mem.regions <= mem.components + 10);
}

TEST(ui_charts_equal_samples_skip_snapshot_and_warm_line_allocations) {
  using namespace components;
  StateHandle<int> change;
  testing::Screen screen({.viewport = {160, 180}, .pixels = true});
  screen.mount(+[](StateHandle<int>* const& handle) {
    *handle = use_state(0);
    f32 samples[1000];
    for (u32 i = 0; i < IW_COUNT(samples); ++i) samples[i] = (f32)i / 1000;
    samples[500] = handle->get() & 1 ? 0.3f : 0.6f;
    ChartSeries s{"Line", {samples, IW_COUNT(samples)}};
    return CartesianChart({.series = {&s, 1}, .classes = "w-[100px] h-[100px]"});
  }, &change);
  auto copied = iw_test_chart_sample_copies;
  change.set(2); screen.act();
  EXPECT_EQ(iw_test_chart_sample_copies, copied);
  for (int i = 3; i <= 8; ++i) { change.set(i); screen.act(); }
  EXPECT_EQ(screen.rt.stats.allocs, 0u);
}

TEST(ui_charts_many_full_size_rings_keep_inner_and_outer_ink) {
  using namespace components;
  testing::Screen screen({.viewport = {512, 520}, .pixels = true});
  u32 builds = iw_test_chart_mask_builds;
  screen.mount(+[]() {
    f32 rings[140]; for (auto& v : rings) v = 1;
    ChartSeries s{"Rings", {rings, 140}};
    return PolarChart({.series = {&s, 1}, .kind = PolarKind::Radial, .classes = "w-[510px] h-[510px]"}, chart_legend());
  });
  EXPECT_EQ(iw_test_chart_mask_builds - builds, 5u);
  EXPECT_EQ(screen.rt.atlas.evictions, 0u);
  auto* inner = screen.get_by_text("1");
  auto* outer = screen.get_by_text("140");
  REQUIRE(inner && inner->first && outer && outer->first);
  EXPECT_EQ(screen.pixel(255, 255), inner->first->style->background);
  // The ring is only 1.82 device pixels wide. Its edge pixel has near-full,
  // not necessarily exact, coverage; it must still be the outer legend ink.
  Color edge = screen.pixel(509, 255), ink = outer->first->style->background;
  EXPECT(abs((int)edge.r - ink.r) <= 3 && abs((int)edge.g - ink.g) <= 3 && abs((int)edge.b - ink.b) <= 3);
}

TEST(ui_charts_revision_skips_all_sample_reads_on_parent_render) {
  using namespace components;
  struct Model { StateHandle<int> render; u64 revision = 1; ChartSeries series; } model;
  Array<f32> samples;
  samples.resize(100000);
  for (auto& sample : samples) sample = 2;
  samples[0] = 10;
  model.series = {"Readings", samples.slice(), "#cc2233"};
  testing::Screen screen({.viewport = {140, 180}, .pixels = true});
  screen.mount(+[](Model* const& m) {
    m->render = use_state(0);
    return CartesianChart({.series = {&m->series, 1}, .kind = CartesianKind::Bar,
                               .classes = "w-[100px] h-[100px]", .data_revision = m->revision});
  }, &model);
  auto copies = iw_test_chart_sample_copies, compared = iw_test_chart_compared;
  auto builds = iw_test_chart_mask_builds;
  model.render.set(1); screen.act();
  EXPECT_EQ(iw_test_chart_sample_copies, copies);
  EXPECT_EQ(iw_test_chart_compared, compared);
  EXPECT_EQ(iw_test_chart_mask_builds, builds);
  auto before = screen.pixel(50, 50);
  for (auto& sample : samples) sample = 10;
  ++model.revision; model.render.set(2); screen.act();
  EXPECT(screen.pixel(50, 50) != before);
  EXPECT_EQ(iw_test_chart_mask_builds, builds + 1);
}

TEST(ui_charts_endpoint_tick_labels_fit_plot) {
  using namespace components;
  for (int horizontal = 0; horizontal < 2; ++horizontal) {
    testing::Screen screen({.viewport = {160, 180}});
    screen.mount(+[](const int& h) {
      f32 v[] = {2, 10};
      ChartSeries s{"Values", {v, 2}};
      return CartesianChart({.series = {&s, 1}, .kind = CartesianKind::Bar, .horizontal = h != 0,
                                 .classes = "w-[100px] h-[100px]"})->test_id("chart");
    }, horizontal);
    auto* label = screen.get_by_text(horizontal ? Str("10") : Str("0"));
    REQUIRE(label && label->first);
    Rect text = screen.box(label->first), plot = screen.box(screen.get_by_test_id("chart")->first);
    EXPECT(text.x0 >= plot.x0 && text.x1 <= plot.x1 && text.y0 >= plot.y0 && text.y1 <= plot.y1);
  }
}

TEST(ui_charts_sticky_hover_uses_viewport) {
  using namespace components;
  testing::Screen screen({.viewport = {160, 300}});
  screen.mount(+[]() {
    f32 v[] = {1, 2};
    ChartSeries s{"Sticky", {v, 2}};
    return div("h-[300px]", div("sticky top-[40px]", CartesianChart({.series = {&s, 1},
        .kind = CartesianKind::Bar, .horizontal = true, .classes = "w-[100px] h-[100px]"}, chart_tooltip())));
  });
  screen.pointer_move({50, 55});
  EXPECT(tooltip_row(screen, "Sticky", "1"));
}
TEST(ui_charts_series_outnumber_atlas_plots) {
  using namespace components;
  testing::Screen screen({.viewport = {140, 150}, .pixels = true});
  // Four plots, not a large or hardware-dependent stress test.
  text::atlas_destroy(&screen.rt.atlas);
  text::atlas_init(&screen.rt.atlas, 128, 256);
  screen.mount(+[]() {
    f32 up[] = {0, 10}, down[] = {10, 0};
    ChartSeries s[8];
    for (u32 i = 0; i < 8; ++i)
      s[i] = {"", {i ? down : up, 2}, i ? Str("#1144dd") : Str("#dd4411")};
    return CartesianChart({.series = {s, 8}, .axes = false, .classes = "w-[126px] h-[126px]"});
  });
  Color up = screen.pixel(30, 95), down = screen.pixel(30, 30);
  EXPECT(up.r > up.b + 100);
  EXPECT(down.b > down.r + 100);
  EXPECT_EQ(screen.rt.atlas.evictions, 0u);
}

TEST(ui_charts_verify_retained_snapshot_bounds) {
  using namespace components;
  int n = 2;
  testing::Screen screen;
  screen.mount(+[](int* const& count) {
    f32 v[] = {1, 2};
    ChartSeries s[] = {{"One", {v, 2}}, {"Two", {v, 2}}};
    return CartesianChart({.series = {s, (usize)*count}});
  }, &n);
  n = 1; // safe shrink: verification must not replace the two-row snapshot.
  String report;
  EXPECT(!screen.ui.verify(&report));
  n = 2;
  EXPECTF(screen.ui.verify(&report), "%s", report.c_str());
}

TEST(ui_charts_composite_reuses_masks_and_recreates_texture) {
  using namespace components;
  StateHandle<int> change;
  testing::Screen screen({.viewport = {140, 160}, .pixels = true});
  screen.mount(+[](StateHandle<int>* const& handle) {
    *handle = use_state(0);
    int step = handle->get();
    f32 first[] = {0, 10}, second[] = {10, step < 2 ? 0.0f : 5.0f};
    ChartSeries s[] = {{"One", {first, 2}, step ? Str("#11aa33") : Str("#dd4411")},
                       {"Two", {second, 2}, "#1144dd"}};
    return CartesianChart({.series = {s, 2}, .axes = false, .classes = "w-[100px] h-[100px]"});
  }, &change);
  u32 builds = iw_test_chart_mask_builds;
  change.set(1);
  screen.act();
  auto up = screen.pixel(24, 75);
  EXPECT(up.g > up.r + 90);
  EXPECT_EQ(iw_test_chart_mask_builds, builds);
  change.set(2);
  screen.act();
  Color down = screen.pixel(60, 30);
  EXPECT(down.b > down.r + 100);
  EXPECT_EQ(iw_test_chart_mask_builds, builds + 1);
  screen.rt.detach_backend(screen.canvas);
  screen.rt.repaint();
  screen.act();
  EXPECT_EQ(screen.pixel(24, 75), up);
  EXPECT_EQ(screen.pixel(60, 30), down);
  EXPECT_EQ(iw_test_chart_mask_builds, builds + 1);
}

TEST(ui_charts_grouped_disjoint_pixel_coverage) {
  using namespace components;
  testing::Screen screen({.viewport = {100, 110}, .pixels = true});
  screen.mount(+[]() {
    f32 v[128]; for (auto& sample : v) sample = 10;
    ChartSeries s[] = {{"Red", {v, 128}, "#ff0000"}, {"Blue", {v, 128}, "#0000ff"}};
    return CartesianChart({.series = {s, 2}, .kind = CartesianKind::Bar, .axes = false,
                               .classes = "w-[64px] h-[80px] bg-white"});
  });
  // Two disjoint 40% inks plus 20% white.
  auto c = screen.pixel(42, 33);
  EXPECT(abs((int)c.r - 153) <= 2 && abs((int)c.g - 51) <= 2 && abs((int)c.b - 153) <= 2);
}

TEST(ui_charts_layout_resize_repicks_stationary_pointer) {
  using namespace components;
  testing::Screen screen({.viewport = {100, 180}});
  screen.mount(+[]() {
    f32 v[] = {1, 2};
    ChartSeries s{"Value", {v, 2}};
    return CartesianChart({.series = {&s, 1}, .kind = CartesianKind::Bar, .classes = "h-[100px]"}, chart_tooltip());
  });
  screen.pointer_move({72, 60});
  REQUIRE(tooltip_row(screen, "Value", "2"));
  screen.resize({200, 180});
  EXPECT(tooltip_row(screen, "Value", "1"));
  auto frame = screen.rt.stats.frame;
  screen.advance(1000);
  EXPECT_EQ(screen.rt.stats.frame, frame);
}

TEST(ui_charts_hover_resize_picks_current_model_revision) {
  using namespace components;
  using namespace chart_detail;
  f32 old_values[] = {1, 2}, new_values[] = {10, 20, 30, 40};
  ChartSeries old_series{"Old", {old_values, 2}}, new_series{"New", {new_values, 4}};
  // Both revisions stay live throughout: count wrong-revision reads, not invalid memory accesses.
  struct Fixture { ChartModel model[2]; StateHandle<int> revision; };
  Fixture f{{{{&old_series, 1}, {}, 2, Mark::Bar}, {{&new_series, 1}, {}, 4, Mark::Bar}}};
  testing::Screen screen({.viewport = {240, 160}});
  screen.mount(+[](Fixture* const& f) {
    f->revision = use_state(0);
    int i = f->revision.get();
    return div(i ? Str("relative w-[200px] h-[100px]") : Str("relative w-[100px] h-[100px]"),
                  component(overlay_component, Interaction{&f->model[i], nullptr}));
  }, &f);
  screen.pointer_move({72, 60});
  REQUIRE(tooltip_row(screen, "Old", "2"));
  iw_test_chart_current_picks = iw_test_chart_superseded_picks = 0;
  iw_test_chart_expected_model = &f.model[1];
  f.revision.set(1);
  screen.act();
  iw_test_chart_expected_model = nullptr;
  EXPECT_EQ(iw_test_chart_superseded_picks, 0u);
  EXPECT(iw_test_chart_current_picks > 0);
  EXPECT(tooltip_row(screen, "New", "20"));
}

TEST(ui_charts_horizontal_category_labels_fit_plot) {
  using namespace components;
  testing::Screen screen({.viewport = {160, 180}});
  screen.mount(+[]() {
    f32 v[64] = {}; Str labels[64] = {}; labels[0] = "First"; labels[63] = "Last";
    ChartSeries s{"Value", {v, 64}};
    return CartesianChart({.series = {&s, 1}, .labels = {labels, 64}, .kind = CartesianKind::Bar,
                               .horizontal = true, .classes = "h-[100px]"})->test_id("chart");
  });
  auto plot = screen.box(screen.get_by_test_id("chart")->first);
  const Str names[] = {"First", "Last"};
  for (Str name : names) {
    auto label = screen.get_by_text(name);
    REQUIRE(label && label->first);
    auto box = screen.box(label->first);
    EXPECT(box.y0 >= plot.y0 && box.y1 <= plot.y1);
  }
}

TEST(ui_charts_natural_curve_is_smooth_through_every_sample) {
  const f64 values[] = {0, 8, 2, 6};
  gfx::Path line;
  series_path(&line, {values, 4}, {0, 3, 0, 30}, {0, 8, 16, 0}, LineShape::Natural, false);
  REQUIRE(line.verbs.len == 4 && line.points.len == 10);
  EXPECT_EQ(line.verbs[0], gfx::Verb::Move);
  for (u32 i = 1; i < 4; ++i) EXPECT_EQ(line.verbs[i], gfx::Verb::Cubic);
  auto near = [](V2 a, V2 b) { return abs(a.x - b.x) < 1e-3f && abs(a.y - b.y) < 1e-3f; };
  for (u32 i = 0; i < 4; ++i) EXPECT(near(line.points[i * 3], V2{10.0f * i, 16 - 2 * (f32)values[i]}));
  // Slopes and curvatures agree at each joint; curvature is zero at both ends.
  const V2* p = line.points.data;
  for (u32 j = 1; j < 3; ++j) {
    const V2 at = p[j * 3];
    EXPECT(near(at - p[j * 3 - 1], p[j * 3 + 1] - at));
    EXPECT(near(p[j * 3 - 2] - p[j * 3 - 1] * 2 + at, at - p[j * 3 + 1] * 2 + p[j * 3 + 2]));
  }
  EXPECT(near(p[0] - p[1] * 2 + p[2], {0, 0}));
  EXPECT(near(p[7] - p[8] * 2 + p[9], {0, 0}));
  // A stacked area closes along the same kind of curve through its lower edge.
  const f64 lower[] = {0, 4, 1, 3};
  gfx::Path area;
  series_path(&area, {values, 4}, {0, 3, 0, 30}, {0, 8, 16, 0}, LineShape::Natural, true, {lower, 4});
  u8 pixels[32 * 16];
  gfx::fill_path(area, {}, pixels, 32, 16, 32);
  EXPECT_EQ(pixels[4 * 32 + 10], 255);
  EXPECT_EQ(pixels[12 * 32 + 10], 0);
  EXPECT_EQ(pixels[9 * 32 + 20], 0);
}

TEST(ui_charts_stacks_split_bars_by_sign_and_sum_areas) {
  const f32 nan = __builtin_nanf(""), a[] = {2, -3, nan}, b[] = {1, 2, 4};
  for (int bars = 0; bars < 2; ++bars) {
    f64 positive[3] = {}, negative[3] = {};
    f64 bottom[2][3], top[2][3];
    stack_series({a, 3}, positive, negative, bars, bottom[0], top[0]);
    stack_series({b, 3}, positive, negative, bars, bottom[1], top[1]);
    EXPECT(bottom[0][0] == 0 && top[0][0] == 2 && bottom[0][1] == 0 && top[0][1] == -3);
    EXPECT(__builtin_isnan(bottom[0][2]) && __builtin_isnan(top[0][2]));
    EXPECT(bottom[1][0] == 2 && top[1][0] == 3 && bottom[1][2] == 0 && top[1][2] == 4);
    // Bars put a positive value on the positive total, areas on the running sum.
    EXPECT_EQ(bottom[1][1], bars ? 0.0 : -3.0);
    EXPECT_EQ(top[1][1], bars ? 2.0 : -1.0);
  }
}

TEST(ui_charts_stacked_and_gradient_areas) {
  using namespace components;
  for (int gradient = 0; gradient < 2; ++gradient) {
    testing::Screen screen({.viewport = {140, 180}, .pixels = true});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(+[](const int& g) {
      f32 low[] = {4, 4, 4}, high[] = {4, 4, 4};
      ChartSeries s[] = {{"Low", {low, 3}, "#ff0000"}, {"High", {high, 3}, "#0000ff"}};
      return CartesianChart({.series = {s, g ? (usize)1 : (usize)2}, .kind = CartesianKind::Area,
                                 .fill = g ? ChartFill::Gradient : ChartFill::Solid, .stacked = true, .grid = false,
                                 .axes = false, .classes = "w-[100px] h-[100px] bg-white"});
    }, gradient);
    Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
    auto pixel = [&](f32 x, f32 y) { return screen.pixel((i32)(box.x0 + box.w() * x), (i32)(box.y0 + box.h() * y)); };
    if (!gradient) {
      EXPECT(close_to(pixel(0.5f, 0.75f), 0xff0000));  // 0..4 of 0..8
      EXPECT(close_to(pixel(0.5f, 0.25f), 0x0000ff));  // 4..8, stacked on it
    } else {
      // The fill fades from 80% of its ink at the top to 10% at the bottom.
      Color top = pixel(0.5f, 0.2f), bottom = pixel(0.5f, 0.9f);
      EXPECT(top.r > 250 && bottom.r > 250);
      EXPECT(top.g + 80 < bottom.g);
      EXPECT(top.g > 60 && bottom.g < 235);
    }
  }
}

TEST(ui_charts_stacked_negative_bars_with_value_labels) {
  using namespace components;
  testing::Screen screen({.viewport = {160, 200}, .pixels = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 a[] = {4, -4}, b[] = {4, 2};
    ChartSeries s[] = {{"A", {a, 2}, "#ff0000"}, {"B", {b, 2}, "#0000ff"}};
    return CartesianChart({.series = {s, 2}, .kind = CartesianKind::Bar, .stacked = true, .value_labels = true,
                               .grid = false, .axes = false, .classes = "w-[100px] h-[120px] bg-white"});
  });
  TickRange ticks = nice_ticks(-4, 8, 5);
  const f64 lo = ticks.at(0), hi = ticks.at(ticks.count - 1);
  Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
  auto y = [&](f64 v) { return box.y0 + (f32)(box.h() * (hi - v) / (hi - lo)); };
  auto pixel = [&](f32 x, f64 v) { return screen.pixel((i32)(box.x0 + box.w() * x), (i32)y(v)); };
  // Probes beside the centered labels.
  EXPECT(close_to(pixel(0.15f, 2), 0xff0000));
  EXPECT(close_to(pixel(0.15f, 6), 0x0000ff));
  EXPECT(close_to(pixel(0.65f, -2), 0xff0000));  // below zero, apart from the positive stack
  EXPECT(close_to(pixel(0.65f, 1), 0x0000ff));
  EXPECT(close_to(pixel(0.65f, 3.5), 0xffffff));
  // Stacked labels sit inside their segments.
  auto fours = screen.get_all_by_text("4");
  EXPECT_EQ(fours.len, 2u);
  auto* negative = screen.get_by_text("-4");
  REQUIRE(negative);
  Rect label = screen.box(negative);
  EXPECT(abs((label.y0 + label.y1) * 0.5f - y(-2)) < 2);
  EXPECT(abs((label.x0 + label.x1) * 0.5f - (box.x0 + box.w() * 0.75f)) < 2);
}

TEST(ui_charts_line_dots_and_value_labels) {
  using namespace components;
  testing::Screen screen({.viewport = {180, 180}, .pixels = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 v[] = {2, 2, 2, 4};
    ChartSeries s{"Visits", {v, 4}, "#ff0000"};
    return CartesianChart({.series = {&s, 1}, .dots = true, .value_labels = true, .grid = false, .axes = false,
                               .classes = "w-[150px] h-[120px] bg-white"});
  });
  // The frame; the marks bleed past it for the end dots.
  Rect box = screen.box(find_slot(screen.root(), "chart-marks")->parent);
  Rect plot = screen.box(find_slot(screen.root(), "chart-plot"));
  EXPECT(box.x0 > plot.x0 && box.x1 < plot.x1 && box.y0 > plot.y0);  // room for the end dots and labels
  const f32 line = box.y0 + box.h() * 0.5f;  // 2 of 0..4
  auto at = [&](f32 t) { return screen.pixel((i32)(box.x0 + box.w() * t), (i32)(line - 2.5f)); };
  Color dot = at(1.0f / 3), between = at(0.5f);
  EXPECT(dot.r > 200 && dot.g < 90);
  EXPECT(between.g > 220);
  Color edge = screen.pixel((i32)box.x0 - 2, (i32)line);  // the first dot overhangs the frame
  EXPECT(edge.r > 200 && edge.g < 120);
  EXPECT_EQ(screen.get_all_by_text("2").len, 3u);
  auto* top = screen.get_by_text("4");
  REQUIRE(top);
  EXPECT(screen.box(top).y1 <= box.y0 + 1);
}

TEST(ui_charts_pie_config_colors_labels_and_tooltip) {
  using namespace components;
  testing::Screen screen({.viewport = {160, 200}, .pixels = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    static const ChartConfigEntry config[] = {{"north", "North", "#ff0000"}, {"south", "South", "#0000ff"}};
    f32 v[] = {1, 1};
    Str labels[] = {"north", "south"};
    ChartSeries s{"Visitors", {v, 2}};
    return PolarChart({.series = {&s, 1}, .labels = {labels, 2}, .value_labels = true, .config = {config, 2},
                           .classes = "w-[100px] h-[100px]"}, chart_tooltip(), chart_legend())->test_id("chart");
  });
  Element* chart = screen.get_by_test_id("chart");
  const Attr* var = find_attr(chart, "--color-north");
  EXPECT(var && var->value == "#ff0000");
  Rect box = screen.box(chart->first);
  EXPECT(close_to(screen.pixel((i32)box.x0 + 85, (i32)box.y0 + 60), 0xff0000));
  EXPECT(close_to(screen.pixel((i32)box.x0 + 15, (i32)box.y0 + 60), 0x0000ff));
  auto* north = screen.get_by_text("North");
  REQUIRE(north && north->first && north->first->style);
  EXPECT_EQ(north->first->style->background, rgb(0xff0000));
  auto labels = screen.get_all_by_text("1");
  REQUIRE(labels.len == 2);
  const f32 center = (box.x0 + box.x1) * 0.5f;
  Rect right = screen.box(labels[0]), left = screen.box(labels[1]);
  EXPECT(right.x0 > center && left.x1 < center);
  screen.pointer_move({box.x0 + 85, box.y0 + 60});
  EXPECT(tooltip_row(screen, "North", "1"));
  EXPECT(screen.within(screen.get_by_role(testing::Role::Tooltip)).query_by_text("Visitors"));
}

TEST(ui_charts_tooltip_indicators_heading_and_formats) {
  using namespace components;
  for (int kind = 0; kind < 3; ++kind) {
    testing::Screen screen({.viewport = {340, 180}});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(+[](const int& k) {
      f32 v[] = {2, 4};
      Str labels[] = {"Jan", "Feb"};
      ChartSeries s{"Sales", {v, 2}, "#ff0000"};
      const ChartIndicator indicators[] = {ChartIndicator::Dot, ChartIndicator::Dashed, ChartIndicator::None};
      return CartesianChart({.series = {&s, 1}, .labels = {labels, 2}, .kind = CartesianKind::Bar,
                                 .value_format = +[](f64 x) { return fmt("$%g", x); },
                                 .label_format = +[](Str s) { return fmt("Month %.*s", (int)s.len(), s.ptr); },
                                 .classes = "w-[320px] h-[100px]"},
                            chart_tooltip({.indicator = indicators[k], .hide_label = k == 2}))->test_id("chart");
    }, kind);
    Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
    EXPECT(screen.query_by_text("$4"));  // value axis
    // Axis labels sit in the gutters, clear of the marks.
    EXPECT(screen.box(screen.get_by_text("$4")).x1 <= box.x0);
    EXPECT(screen.box(screen.get_by_text("Month Feb")).y0 >= box.y1);
    screen.pointer_move({box.x0 + 30, box.y0 + 50});
    EXPECT(tooltip_row(screen, "Sales", "$2"));
    Element* tip = screen.get_by_role(testing::Role::Tooltip);
    REQUIRE(tip);
    EXPECT_EQ(screen.within(tip).query_by_text("Month Jan") != nullptr, kind != 2);
    Element* indicator = find_slot(tip->first, "chart-indicator");
    if (kind == 0) {
      REQUIRE(indicator);
      EXPECT_EQ(indicator->style->background, rgb(0xff0000));
    } else if (kind == 1) {
      REQUIRE(indicator);
      EXPECT(indicator->style->border_style == LineStyle::Dashed && !indicator->style->background.a);
    } else EXPECT(!indicator);
    // The tooltip sits beside the hovered category, inside the plot.
    Rect at = screen.box(tip);
    EXPECT(at.x0 >= box.x0 + box.w() * 0.25f && at.x0 < box.x0 + box.w() * 0.5f);
  }
}

TEST(ui_charts_config_names_series_and_places_legend) {
  using namespace components;
  for (int top = 0; top < 2; ++top) {
    testing::Screen screen({.viewport = {200, 200}});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(+[](const int& t) {
      static const ChartConfigEntry config[] = {{"desktop", "Desktop", "#ff0000"}, {"mobile", "Mobile", "#00ff00"}};
      f32 a[] = {1, 3}, b[] = {2, 5};
      ChartSeries s[] = {{.values = {a, 2}, .key = "desktop"}, {.values = {b, 2}, .key = "mobile"}};
      CartesianChartProps p{.series = {s, 2}, .axes = false, .config = {config, 2}, .classes = "w-[160px] h-[100px]"};
      Node* chart = t ? CartesianChart(p, chart_tooltip(), chart_legend({.vertical_align = ChartLegendAlign::Top}))
                      : CartesianChart(p, chart_tooltip());
      return chart->test_id("chart");
    }, top);
    Element* chart = screen.get_by_test_id("chart");
    EXPECT(!screen.query_by_text("0"));  // no tick labels
    Element* legend = find_slot(chart->first, "chart-legend");
    if (top) {
      EXPECT_EQ(chart->first, legend);
      auto* mobile = screen.get_by_text("Mobile");
      REQUIRE(mobile && mobile->first);
      EXPECT_EQ(mobile->first->style->background, rgb(0x00ff00));
    } else {
      EXPECT(!legend);
      EXPECT(!screen.query_by_text("Desktop"));
    }
    Rect plot = screen.box(find_slot(chart->first, "chart-plot"));
    screen.pointer_move({plot.x1 - 2, plot.y0 + 50});
    EXPECT(tooltip_row(screen, "Mobile", "5"));
    EXPECT(tooltip_row(screen, "Desktop", "3"));
  }
}

TEST(ui_charts_tooltip_stays_inside_the_plot) {
  using namespace components;
  testing::Screen screen({.viewport = {200, 200}});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 v[] = {2, 4};
    Str labels[] = {"Jan", "Feb"};
    ChartSeries s{"Sales", {v, 2}, "#ff0000"};
    return CartesianChart({.series = {&s, 1}, .labels = {labels, 2}, .kind = CartesianKind::Bar,
                               .classes = "w-[160px] h-[100px]"}, chart_tooltip());
  });
  Rect plot = screen.box(find_slot(screen.root(), "chart-plot"));
  Rect frame = screen.box(find_slot(screen.root(), "chart-marks"));
  for (u32 i = 0; i < 2; ++i) {
    screen.pointer_move({frame.x0 + frame.w() * (i ? 0.75f : 0.25f), frame.y0 + frame.h() * 0.5f});
    Element* tip = screen.get_by_role(testing::Role::Tooltip);
    REQUIRE(tip);
    Rect at = screen.box(tip);
    EXPECT(at.x0 >= plot.x0 - 0.5f && at.x1 <= plot.x1 + 0.5f && at.y0 >= plot.y0 - 0.5f && at.y1 <= plot.y1 + 0.5f);
    Element* value = screen.within(tip).get_by_text(i ? Str("4") : Str("2"));
    REQUIRE(value);
    EXPECT(screen.box(value).x1 <= plot.x1 + 0.5f);
  }
}

TEST(ui_charts_huge_stacks_keep_every_segment) {
  using namespace components;
  testing::Screen screen({.viewport = {160, 200}, .pixels = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 a[] = {3e38f}, b[] = {3e38f};
    ChartSeries s[] = {{"A", {a, 1}, "#ff0000"}, {"B", {b, 1}, "#0000ff"}};
    return CartesianChart({.series = {s, 2}, .kind = CartesianKind::Bar, .stacked = true, .grid = false,
                               .axes = false, .classes = "w-[100px] h-[100px] bg-white"});
  });
  Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
  auto pixel = [&](f32 y) { return screen.pixel((i32)(box.x0 + box.w() * 0.5f), (i32)(box.y0 + box.h() * y)); };
  // 0..3e38 red, 3e38..6e38 blue, on a domain that ends at 6e38.
  EXPECT(close_to(pixel(0.9f), 0xff0000));
  EXPECT(close_to(pixel(0.3f), 0x0000ff));
}

TEST(ui_charts_edge_dots_pick_their_samples) {
  using namespace components;
  testing::Screen screen({.viewport = {200, 180}});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 v[] = {1, 2, 3};
    ChartSeries s{"Visits", {v, 3}, "#ff0000"};
    return CartesianChart({.series = {&s, 1}, .dots = true, .axes = false, .classes = "w-[150px] h-[100px]"}, chart_tooltip());
  });
  Rect frame = screen.box(find_slot(screen.root(), "chart-marks")->parent);
  screen.pointer_move({frame.x1, frame.y0 + 1});  // the last dot's center
  EXPECT(tooltip_row(screen, "Visits", "3"));
  screen.pointer_move({frame.x0 - 2, frame.y1 - 1});  // the first dot, past the frame
  EXPECT(tooltip_row(screen, "Visits", "1"));
}

TEST(ui_charts_gutters_fit_measured_labels_on_their_side) {
  using namespace components;
  {
    testing::Screen screen({.viewport = {260, 200}});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(+[]() {
      f32 v[] = {1e6f, 5e5f};
      ChartSeries s{"Revenue", {v, 2}, "#ff0000"};
      return CartesianChart({.series = {&s, 1}, .kind = CartesianKind::Bar,
                                 .value_format = +[](f64 x) { return x >= 1e6 ? Str("$1,000,000.00") : fmt("$%g", x); },
                                 .classes = "w-[220px] h-[120px]"});
    });
    Rect plot = screen.box(find_slot(screen.root(), "chart-plot"));
    Element* top = screen.get_by_text("$1,000,000.00");
    REQUIRE(top);
    EXPECT(screen.box(top).x0 >= plot.x0);
    EXPECT(screen.box(top).x1 <= screen.box(find_slot(screen.root(), "chart-marks")).x0);
  }
  {
    testing::Screen screen({.viewport = {200, 200}});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(+[]() {
      f32 v[] = {-10};
      ChartSeries s{"Loss", {v, 1}, "#ff0000"};
      return CartesianChart({.series = {&s, 1}, .kind = CartesianKind::Bar, .value_labels = true, .grid = false,
                                 .axes = false, .classes = "w-[100px] h-[100px]"});
    });
    Rect plot = screen.box(find_slot(screen.root(), "chart-plot"));
    Element* label = screen.get_by_text("-10");
    REQUIRE(label);
    Rect at = screen.box(label);
    EXPECT(at.y0 >= plot.y0 && at.y1 <= plot.y1);
  }
}

TEST(ui_charts_configured_sector_colors_never_repeat) {
  using namespace components;
  testing::Screen screen({.viewport = {240, 260}, .pixels = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    static const ChartConfigEntry config[] = {{"s1", "S1", "#ff0000"}, {"s65", "S65", "#0000ff"}};
    Str* labels = alloc<Str>(65);
    f32* v = alloc<f32>(65);
    for (u32 i = 0; i < 65; ++i) labels[i] = fmt("s%u", i + 1), v[i] = 1;
    ChartSeries s{"Share", {v, 65}};
    return PolarChart({.series = {&s, 1}, .labels = {labels, 65}, .config = {config, 2},
                           .classes = "w-[200px] h-[200px] bg-white"});
  });
  Rect plot = screen.box(find_slot(screen.root(), "chart-plot"));
  V2 center{(plot.x0 + plot.x1) * 0.5f, (plot.y0 + plot.y1) * 0.5f};
  auto sector = [&](u32 i) {
    V2 p = polar_point(center, 60, (i + 0.5) / 65);
    return screen.pixel((i32)p.x, (i32)p.y);
  };
  EXPECT(close_to(sector(0), 0xff0000));
  EXPECT(close_to(sector(64), 0x0000ff));
}

TEST(ui_charts_pie_labels_follow_the_pie) {
  using namespace components;
  testing::Screen screen({.viewport = {160, 360}});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 v[] = {5};
    ChartSeries s{"Share", {v, 1}};
    return PolarChart({.series = {&s, 1}, .value_labels = true, .classes = "w-[100px] h-[300px]"});
  });
  Rect plot = screen.box(find_slot(screen.root(), "chart-plot"));
  Element* label = screen.get_by_text("5");
  REQUIRE(label);
  Rect at = screen.box(label);
  const f32 cy = (plot.y0 + plot.y1) * 0.5f, radius = min(plot.w(), plot.h()) * 0.5f, y = (at.y0 + at.y1) * 0.5f;
  EXPECT(y > cy && y < cy + radius);
  EXPECT(abs((at.x0 + at.x1) * 0.5f - (plot.x0 + plot.x1) * 0.5f) < 2);
}

TEST(ui_charts_bench_hover_updates_value_without_rebuilding_series) {
  using namespace test_chart_bench;
  const CartesianKind kinds[] = {CartesianKind::Line, CartesianKind::Bar};
  for (auto kind : kinds) {
    DrawCounts draw;
    testing::Screen screen({.viewport = viewport, .pixels = true});
    screen.rt.on_paint = [&draw](gpu::DrawList* dl) { draw.add(*dl); };
    const u32 before = iw_test_chart_mask_builds;
    screen.mount(chart, kind);
    REQUIRE(iw_test_chart_mask_builds > before && draw.series > 0);
    const u32 built = iw_test_chart_mask_builds;
    Rect box = hit_box(screen, screen.root());
    REQUIRE(!box.empty());
    screen.pointer_move(point(box, kind, false));
    REQUIRE(tooltip_matches(screen, kind, false));
    draw = {};
    screen.pointer_move(point(box, kind, true));
    EXPECT(tooltip_matches(screen, kind, true));
    EXPECT(!tooltip_matches(screen, kind, false));
    // The benchmark reports series quads separately. Replaying a cached mask is not a mask build.
    EXPECT_EQ(iw_test_chart_mask_builds, built);
    EXPECT(draw.quads > 0);
  }
}

TEST(ui_charts_warm_hover_neither_allocates_nor_rerasterizes) {
  using namespace components;
  testing::Screen screen({.viewport = {220, 200}, .pixels = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 a[] = {1, 3, 2, 4}, b[] = {2, 1, 3, 2};
    Str labels[] = {"Q1", "Q2", "Q3", "Q4"};
    ChartSeries s[] = {{"A", {a, 4}}, {"B", {b, 4}}};
    return CartesianChart({.series = {s, 2}, .labels = {labels, 4}, .kind = CartesianKind::Area,
                               .curve = ChartCurve::Natural, .fill = ChartFill::Gradient, .stacked = true, .dots = true,
                               .classes = "w-[180px] h-[120px]"}, chart_tooltip());
  });
  Rect box = screen.box(find_slot(screen.root(), "chart-marks")->parent);
  const u32 builds = iw_test_chart_mask_builds;
  for (int pass = 0; pass < 3; ++pass) {
    for (u32 i = 0; i < 4; ++i) {
      screen.pointer_move({box.x0 + box.w() * i / 3 + (i == 3 ? -1.0f : 0.0f), box.y0 + 40});
      EXPECT(screen.query_by_role(testing::Role::Tooltip));
      if (pass == 2) EXPECT_EQ(screen.rt.stats.allocs, 0u);
    }
  }
  EXPECT_EQ(find_slot(screen.root(), "chart-active-dot") != nullptr, true);
  EXPECT_EQ(iw_test_chart_mask_builds, builds);
  screen.unhover();
  EXPECT(!screen.query_by_role(testing::Role::Tooltip));
}
TEST(ui_charts_tooltip_and_legend_are_opt_in_parts) {
  using namespace components;
  testing::Screen screen({.viewport = {200, 200}});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 v[] = {1, 2};
    ChartSeries s{"Sales", {v, 2}};
    return BarChart({.series = {&s, 1}, .classes = "w-[160px] h-[100px]"});
  });
  Rect frame = screen.box(find_slot(screen.root(), "chart-frame"));
  screen.pointer_move({frame.x0 + frame.w() * 0.25f, frame.y0 + frame.h() * 0.5f});
  EXPECT(!screen.query_by_role(testing::Role::Tooltip));
  EXPECT(!find_slot(screen.root(), "chart-interaction"));
  EXPECT(!find_slot(screen.root(), "chart-legend"));
  EXPECT(!screen.query_by_text("Sales"));
}

TEST(ui_charts_axis_width_overrides_the_measured_gutter) {
  using namespace components;
  for (int fixed = 0; fixed < 2; ++fixed) {
    testing::Screen screen({.viewport = {240, 200}});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(+[](const int& f) {
      f32 v[] = {100, 200};
      ChartSeries s{"Sales", {v, 2}};
      return BarChart({.series = {&s, 1}, .axis_width = f ? 60.0f : 0.0f, .classes = "w-[200px] h-[100px]"});
    }, fixed);
    Rect plot = screen.box(find_slot(screen.root(), "chart-plot"));
    Rect frame = screen.box(find_slot(screen.root(), "chart-frame"));
    Element* tick = screen.get_by_text("200");
    REQUIRE(tick);
    // The widest tick label hugs the plot's edge.
    if (fixed) EXPECT(abs(frame.x0 - plot.x0 - 60) < 0.5f);
    else EXPECT(screen.box(tick).x0 >= plot.x0 - 0.5f && screen.box(tick).x0 < plot.x0 + 3 && frame.x0 - plot.x0 < 40);
  }
}

TEST(ui_charts_stacked_bar_radius_rounds_outer_ends_only) {
  using namespace components;
  testing::Screen screen({.viewport = {160, 160}, .pixels = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 a[] = {4}, b[] = {4};
    ChartSeries s[] = {{"A", {a, 1}, "#ff0000"}, {"B", {b, 1}, "#0000ff"}};
    return BarChart({.series = {s, 2}, .stacked = true, .grid = false, .axes = false, .bar_radius = 10,
                         .classes = "w-[100px] h-[100px] bg-white"});
  });
  Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
  auto pixel = [&](f32 x, f32 y) { return screen.pixel((i32)(box.x0 + x), (i32)(box.y0 + y)); };
  // The bar spans x 10..90; A is 0..4 (y 50..100), B 4..8 (y 0..50).
  EXPECT(close_to(pixel(11, 1), 0xffffff));    // B's top corner is round
  EXPECT(close_to(pixel(11, 98), 0xffffff));   // A's bottom corner is round
  EXPECT(close_to(pixel(11, 48), 0x0000ff));   // the joint is square on both sides
  EXPECT(close_to(pixel(11, 52), 0xff0000));
  EXPECT(close_to(pixel(50, 1), 0x0000ff));
}

TEST(ui_charts_hovered_pie_sector_grows) {
  using namespace components;
  testing::Screen screen({.viewport = {140, 140}, .pixels = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 v[] = {2, 2};
    ChartSeries s{"Share", {v, 2}};
    return PieChart({.series = {&s, 1}, .classes = "w-[100px] h-[100px] bg-white"}, chart_tooltip());
  });
  Rect plot = screen.box(find_slot(screen.root(), "chart-plot"));
  const V2 center{(plot.x0 + plot.x1) * 0.5f, (plot.y0 + plot.y1) * 0.5f};
  // The pie's radius is 50 less the 6px it grows into: 47 is past its edge.
  // Probes sit below the tooltip, which the 100px plot pins to its top.
  const V2 east = polar_point(center, 47, 0.375), west = polar_point(center, 47, 0.625);
  const Color base = screen.pixel((i32)center.x + 20, (i32)center.y);
  EXPECT(close_to(screen.pixel((i32)east.x, (i32)east.y), 0xffffff));
  const u32 builds = iw_test_chart_mask_builds;
  screen.pointer_move({center.x + 20, center.y});
  REQUIRE(tooltip_row(screen, "1", "2"));
  EXPECT(close_to(screen.pixel((i32)east.x, (i32)east.y), (u32)base.r << 16 | (u32)base.g << 8 | base.b, 2));
  EXPECT(close_to(screen.pixel((i32)west.x, (i32)west.y), 0xffffff));
  EXPECT_EQ(iw_test_chart_mask_builds, builds + 1);  // only the hovered sector
  // Warm hovers between sectors neither allocate nor build more than that one sector.
  for (int pass = 0; pass < 3; ++pass)
    for (int side = 0; side < 2; ++side) {
      screen.pointer_move({center.x + (side ? -20.0f : 20.0f), center.y});
      if (pass == 2) EXPECT_EQ(screen.rt.stats.allocs, 0u);
    }
  screen.unhover();
  EXPECT(close_to(screen.pixel((i32)east.x, (i32)east.y), 0xffffff));
}

TEST(ui_charts_data_changes_tween_on_the_frame_clock) {
  using namespace components;
  StateHandle<int> change;
  testing::Screen screen({.viewport = {160, 160}, .pixels = true, .animate = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[](StateHandle<int>* const& handle) {
    *handle = use_state(0);
    f32 v[] = {handle->get() ? 8.0f : 2.0f};
    f32 cap[] = {8};
    ChartSeries s[] = {{"Value", {v, 1}, "#ff0000"}, {"Cap", {cap, 1}, "#ffffff"}};
    return BarChart({.series = {s, 2}, .grid = false, .axes = false, .classes = "w-[100px] h-[100px] bg-white"});
  }, &change);
  screen.advance(2000);
  Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
  // Value's bar is the left half of the band, on a fixed 0..8 domain.
  auto red = [&](f64 v) { return close_to(screen.pixel((i32)(box.x0 + 30), (i32)(box.y1 - box.h() * v / 8)), 0xff0000); };
  EXPECT(red(1) && !red(3));
  change.set(1);
  screen.act();
  screen.advance(100);
  EXPECT(red(1) && !red(7.5));  // part way
  screen.advance(1000);
  EXPECT(red(7.5));
  u64 frame = screen.rt.stats.frame;
  u32 requests = screen.frames_requested;
  screen.advance(1000);
  EXPECT_EQ(screen.rt.stats.frame, frame);
  EXPECT_EQ(screen.frames_requested, requests);
}

// A tween rebuilds its mask every frame; the growing crop must reuse one atlas
// slot, not reserve a new one per frame until the atlas grows and evicts.
TEST(ui_charts_tweens_reuse_their_atlas_slot) {
  using namespace components;
  for (int pie = 0; pie < 2; ++pie) {
    StateHandle<int> change;
    testing::Screen screen({.viewport = {920, 300}, .scale = 1.5f, .animate = true});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    struct Props { StateHandle<int>* handle; bool pie; };
    screen.mount(+[](const Props& p) {
      *p.handle = use_state(0);
      const bool grown = p.handle->get() != 0;
      // The bar's share of its shrinking domain grows; the pie's first sector sweeps wider.
      f32 v[] = {p.pie ? (grown ? 9.0f : 0.25f) : (grown ? 1.0f : 9.0f), 0.25f, 0.25f, 0.25f};
      ChartSeries s{"Value", {v, 4}, "#ff0000"};
      return p.pie ? PieChart({.series = {&s, 1}, .classes = "w-[900px] h-[256px]"})
                   : BarChart({.series = {&s, 1}, .grid = false, .axes = false, .classes = "w-[900px] h-[256px]"});
    }, Props{&change, pie != 0});
    screen.advance(2000);
    const u32 grows = screen.rt.atlas.grows, evictions = screen.rt.atlas.evictions, reserves = iw_test_chart_slot_reserves;
    change.set(1);
    screen.act();
    const u64 frame = screen.rt.stats.frame;
    for (int i = 0; i < 90; ++i) screen.advance(16);
    EXPECT(screen.rt.stats.frame > frame + 10);  // the tween ran frame by frame
    EXPECT_EQ(screen.rt.atlas.grows, grows);
    EXPECT_EQ(screen.rt.atlas.evictions, evictions);
    // Each new slot at least doubles a side: one for the bar, a few for the widening sector.
    EXPECT(iw_test_chart_slot_reserves - reserves <= (pie ? 6u : 1u));
  }
}

TEST(ui_charts_gradient_spans_the_area_not_the_frame) {
  using namespace components;
  testing::Screen screen({.viewport = {160, 240}, .pixels = true});
  screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  screen.mount(+[]() {
    f32 v[] = {3.3f, 3.3f};
    ChartSeries s{"Level", {v, 2}, "#ff0000"};
    return AreaChart({.series = {&s, 1}, .fill = ChartFill::Gradient, .grid = false, .axes = false,
                          .classes = "w-[100px] h-[200px] bg-white"});
  });
  TickRange ticks = nice_ticks(0, 3.3f, 5);
  const f64 hi = ticks.at(ticks.count - 1);
  REQUIRE(hi > 3.3 * 1.15);
  Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
  const f32 top = box.y1 - (f32)(box.h() * 3.3f / hi);
  // 80% of the ink just under the area's top edge (and its line), 10% at its bottom.
  Color under = screen.pixel((i32)(box.x0 + 50), (i32)(top + 5)), bottom = screen.pixel((i32)(box.x0 + 50), (i32)(box.y1 - 1));
  EXPECT(under.r > 250 && under.g < 70);
  EXPECT(bottom.r > 250 && bottom.g > 220);
}

TEST(ui_charts_nice_ticks_handles_subnormal_overflow_and_ulp_ranges) {
  auto check_range = [](f64 from, f64 to, u32 intervals, TickRange* out = nullptr) {
    TickRange ticks = nice_ticks(from, to, intervals);
    REQUIRE(ticks.count >= 2 && ticks.count <= 513);
    for (u32 i = 0; i < ticks.count; ++i) {
      const f64 v = ticks.at(i);
      EXPECT(__builtin_isfinite(v));
      if (i) EXPECT(from < to ? ticks.at(i - 1) < v : ticks.at(i - 1) > v);
    }
    if (from < to) EXPECT(ticks.at(0) <= from && ticks.at(ticks.count - 1) >= to);
    else EXPECT(ticks.at(0) >= from && ticks.at(ticks.count - 1) <= to);
    if (out) *out = ticks;
  };
  // Subnormal underflow: raw or unit would reach 0 without guards.
  check_range(0.0, 5e-324, 5);
  check_range(1e-323, 2e-323, 5);
  check_range(0.0, 5e-324, 1);
  check_range(5e-324, 0.0, 5);
  // Overflow in span, step, or endpoint multiples.
  TickRange huge{};
  check_range(-1e308, 1e308, 5, &huge);
  if (huge.count >= 2) {
    EXPECT_EQ((LinearScale{huge.at(0), huge.at(huge.count - 1), 100, 0}).at(0.0), 50.0f);
    EXPECT_EQ((LinearScale{huge.at(0), huge.at(huge.count - 1), 100, 0}).at(huge.at(huge.count - 1)), 0.0f);
  }
  check_range(-1e308, 1e308, 1);
  check_range(0.0, 1.2e308, 1);
  check_range(0.0, 1.7976931348623157e308, 5);
  TickRange dbl_span{};
  check_range(-1.7976931348623157e308, 1.7976931348623157e308, 5, &dbl_span);
  if (dbl_span.count >= 2) EXPECT_EQ((LinearScale{dbl_span.at(0), dbl_span.at(dbl_span.count - 1), 100, 0}).at(0.0), 50.0f);
  check_range(1.7976931348623157e308, -1.7976931348623157e308, 5);
  // High-offset narrow range: step must clear the endpoint ULP so ticks stay distinct.
  check_range(1e20, 1e20 + 16384.0, 256);
  check_range(1e20 + 16384.0, 1e20, 256);
  // A degenerate single-tick range must center its line and label at 50% (not pin to the far edge).
  const bool orientations[] = {true, false};
  for (bool horizontal : orientations) {
    using namespace components;
    testing::Screen screen({.viewport = {120, 120}});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(
        +[](const bool& horiz) {
          chart_detail::ChartModel m{};
          chart_detail::ChartOptions o{};
          o.grid = true;
          o.axes = true;
          m.horizontal = horiz;
          return div("relative w-[100px] h-[100px]", chart_detail::value_axis(m, nice_ticks(5.0, 5.0, 5), o))
              ->test_id("axis");
        },
        horizontal);
    Element* axis = screen.get_by_test_id("axis");
    REQUIRE(axis && axis->first);
    const Attr* pos = find_attr(axis->first, "--chart-pos");
    REQUIRE(pos);
    EXPECT(pos->value == "50%");
    const Rect frame = screen.box(axis);
    const Rect line = screen.box(axis->first);
    if (horizontal) {
      EXPECT_EQ(line.x0 - frame.x0, 50.0f);
      REQUIRE(axis->first->next);
      const Rect label = screen.box(axis->first->next);
      EXPECT(fabsf((label.x0 + label.x1) * 0.5f - line.x0) <= 0.5f);
    } else {
      EXPECT_EQ(line.y0 - frame.y0, 50.0f);
      EXPECT(!axis->first->next);
    }
  }
}

TEST(ui_charts_tween_jump_keeps_domain_and_geometry_finite) {
  using namespace components;
  // 1. LineChart length jump {1} -> {1e10, 1e10}: frame 0 must not overflow rect_cover.
  {
    StateHandle<int> step;
    testing::Screen screen({.viewport = {240, 160}, .pixels = true, .animate = true});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(
        +[](StateHandle<int>* const& h) {
          *h = use_state(0);
          f32 v0[] = {1.0f};
          f32 v1[] = {1e10f, 1e10f};
          ChartSeries s{"Value", h->get() ? Slice<const f32>{v1, 2} : Slice<const f32>{v0, 1}, "#ff0000"};
          return LineChart({.series = {&s, 1}, .grid = false, .axes = false, .classes = "w-[200px] h-[100px] bg-white"});
        },
        &step);
    screen.advance(2000);
    step.set(1);
    screen.act();
    Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
    bool saw_red = false;
    for (i32 y = (i32)box.y0; y < (i32)box.y0 + 12; ++y)
      if (close_to(screen.pixel((i32)(box.x0 + box.w() * 0.5f), y), 0xff0000, 40)) saw_red = true;
    EXPECT(saw_red);
    screen.advance(1000);
  }
  // 2. BarChart NaN -> 3e38 jump: frame 0 must stay finite and keep the bar visible.
  {
    StateHandle<int> step;
    testing::Screen screen({.viewport = {240, 160}, .pixels = true, .animate = true});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(
        +[](StateHandle<int>* const& h) {
          *h = use_state(0);
          f32 v0[] = {__builtin_nanf(""), 1.0f};
          f32 v1[] = {3e38f, 1.0f};
          ChartSeries s{"Value", h->get() ? Slice<const f32>{v1, 2} : Slice<const f32>{v0, 2}, "#ff0000"};
          return BarChart({.series = {&s, 1}, .grid = false, .axes = false, .classes = "w-[200px] h-[100px] bg-white"});
        },
        &step);
    screen.advance(2000);
    step.set(1);
    screen.act();
    Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
    EXPECT(close_to(screen.pixel((i32)(box.x0 + box.w() * 0.25f), (i32)(box.y0 + box.h() * 0.6f)), 0xff0000));
    screen.advance(100);
    EXPECT(close_to(screen.pixel((i32)(box.x0 + box.w() * 0.25f), (i32)(box.y0 + box.h() * 0.6f)), 0xff0000));
    screen.advance(1000);
  }
  // 3. Natural spline NaN -> 1e37 jump: frame 0 must keep the spline visible and finite.
  {
    StateHandle<int> step;
    testing::Screen screen({.viewport = {240, 160}, .pixels = true, .animate = true});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(
        +[](StateHandle<int>* const& h) {
          *h = use_state(0);
          f32 v0[] = {1.0f, __builtin_nanf(""), 1.0f};
          f32 v1[] = {1.0f, 1e37f, 1.0f};
          ChartSeries s{"Value", h->get() ? Slice<const f32>{v1, 3} : Slice<const f32>{v0, 3}, "#ff0000"};
          return LineChart({.series = {&s, 1},
                                .curve = ChartCurve::Natural,
                                .grid = false,
                                .axes = false,
                                .classes = "w-[200px] h-[100px] bg-white"});
        },
        &step);
    screen.advance(2000);
    step.set(1);
    screen.act();
    Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
    bool saw_ink = false;
    for (i32 x = (i32)box.x0 + 2; x < (i32)box.x1 - 2 && !saw_ink; x += 4)
      for (i32 y = (i32)box.y0 + 2; y < (i32)box.y1 - 2 && !saw_ink; y += 4)
        if (!close_to(screen.pixel(x, y), 0xffffff, 20)) saw_ink = true;
    EXPECT(saw_ink);
    screen.advance(1000);
  }
  // 4. Shrinking domain NaN -> finite jump: easing sample keeps its old domain headroom.
  {
    StateHandle<int> step;
    testing::Screen screen({.viewport = {240, 160}, .pixels = true, .animate = true});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(
        +[](StateHandle<int>* const& h) {
          *h = use_state(0);
          f32 v0[] = {__builtin_nanf(""), 1e38f};
          f32 v1[] = {1.0f, 1.0f};
          ChartSeries s{"Value", h->get() ? Slice<const f32>{v1, 2} : Slice<const f32>{v0, 2}, "#ff0000"};
          return BarChart({.series = {&s, 1}, .grid = false, .axes = false, .classes = "w-[200px] h-[100px] bg-white"});
        },
        &step);
    screen.advance(2000);
    step.set(1);
    screen.act();
    Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
    EXPECT(close_to(screen.pixel((i32)(box.x0 + box.w() * 0.75f), (i32)(box.y0 + box.h() * 0.5f)), 0xff0000));
    screen.advance(1000);
  }
  // 5. Multi-series composite tween across length change and NaN -> finite jump.
  {
    StateHandle<int> step;
    testing::Screen screen({.viewport = {240, 160}, .pixels = true, .animate = true});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    screen.mount(
        +[](StateHandle<int>* const& h) {
          *h = use_state(0);
          const int k = h->get();
          f32 a0[] = {1.0f}, b0[] = {1.0f};
          f32 a1[] = {1e10f, __builtin_nanf("")}, b1[] = {1e10f, 1e10f};
          f32 a2[] = {1e10f, 3e38f}, b2[] = {1e10f, 1e10f};
          ChartSeries s[] = {
              {"A",
               k == 0   ? Slice<const f32>{a0, 1}
               : k == 1 ? Slice<const f32>{a1, 2}
                        : Slice<const f32>{a2, 2},
               "#ff0000"},
              {"B",
               k == 0   ? Slice<const f32>{b0, 1}
               : k == 1 ? Slice<const f32>{b1, 2}
                        : Slice<const f32>{b2, 2},
               "#0000ff"},
          };
          return LineChart({.series = {s, 2},
                                .curve = ChartCurve::Natural,
                                .grid = false,
                                .axes = false,
                                .classes = "w-[200px] h-[100px] bg-white"});
        },
        &step);
    auto has_ink = [&](i32 x, u32 hex) {
      const Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
      for (i32 y = (i32)box.y0; y < (i32)box.y1; ++y)
        if (close_to(screen.pixel(x, y), hex, 40)) return true;
      return false;
    };
    screen.advance(2000);
    step.set(1);
    screen.act();
    Rect box = screen.box(find_slot(screen.root(), "chart-marks"));
    EXPECT(has_ink((i32)(box.x0 + box.w() * 0.5f), 0x0000ff));
    screen.advance(100);
    step.set(2);
    screen.act();
    box = screen.box(find_slot(screen.root(), "chart-marks"));
    EXPECT(has_ink((i32)(box.x1 - 2), 0xff0000));
    screen.advance(1000);
    EXPECT(has_ink((i32)(box.x1 - 2), 0xff0000));
  }
  // 6. Direct geometry and mask guards: offscreen mask build, f32-narrowing spline fallback, and non-finite inputs.
  {
    ChartMask m;
    m.shape = {.low = 0, .high = 1, .categories = 2, .mark = Mark::Line};
    m.low = 0;
    m.high = 1;
    const f64 offscreen[] = {1e10, 1e10};
    m.show[kValues] = {offscreen, 2};
    m.build(200, 100, 2.0f);
    EXPECT(m.crop.empty());

    gfx::Path p;
    bar_path(&p, {0, -__builtin_inff(), 10, 100}, 4, true, true, false);
    EXPECT_EQ(p.points.len, 0u);
    bar_path(&p, {0, 0, 10, 20}, __builtin_nanf(""), true, true, false);
    EXPECT(p.points.len > 0);
    for (V2 q : p.points) EXPECT(__builtin_isfinite(q.x) && __builtin_isfinite(q.y));

    p.clear();
    const V2 huge_pts[] = {{0, 1e38f}, {50, -1e38f}, {100, 1e38f}};
    p.move_to(huge_pts[0]);
    curve_to(&p, huge_pts, 3, LineShape::Natural);
    for (V2 q : p.points) EXPECT(__builtin_isfinite(q.x) && __builtin_isfinite(q.y));

    p.clear();
    const V2 narrow_pts[] = {{0, -3e38f}, {50, 3e38f}, {100, 3e38f}};
    p.move_to(narrow_pts[0]);
    curve_to(&p, narrow_pts, 3, LineShape::Natural);
    REQUIRE(p.verbs.len == 3u);
    EXPECT_EQ(p.verbs[2], gfx::Verb::Line);
    for (V2 q : p.points) EXPECT(__builtin_isfinite(q.x) && __builtin_isfinite(q.y));

    p.clear();
    const V2 bad_pts[] = {{0, 10}, {50, -__builtin_inff()}, {100, 10}};
    p.move_to(bad_pts[0]);
    curve_to(&p, bad_pts, 3, LineShape::Natural);
    for (V2 q : p.points) EXPECT(!__builtin_isnan(q.x) && !__builtin_isnan(q.y));

    const f64 nonfinite_vals[] = {__builtin_nan(""), __builtin_inff(), 1e40};
    p.clear();
    series_path(&p, {nonfinite_vals, 3}, {0, 2, 0, 100}, {0, 1, 100, 0}, LineShape::Linear, false);
    EXPECT_EQ(p.points.len, 0u);
    const f64 area_vals[] = {0.5, 0.5};
    const f64 bad_lower[] = {1e40, 0.2};
    series_path(&p, {area_vals, 2}, {0, 1, 0, 100}, {0, 1, __builtin_nanf(""), 0}, LineShape::Linear, true);
    EXPECT_EQ(p.points.len, 0u);
    series_path(&p, {area_vals, 2}, {0, 1, 0, 100}, {0, 1, 100, 0}, LineShape::Linear, true, {bad_lower, 2});
    EXPECT(p.points.len > 0);
    for (V2 q : p.points) EXPECT(__builtin_isfinite(q.x) && __builtin_isfinite(q.y));

    p.clear();
    dots_path(&p, {area_vals, 2}, {0, 1, 0, 100}, {0, 1, 100, 0}, __builtin_nanf(""));
    dots_path(&p, {area_vals, 2}, {0, 1, 0, 100}, {0, 1, 100, 0}, __builtin_inff());
    dots_path(&p, {nonfinite_vals, 3}, {0, 2, 0, 100}, {0, 1, 100, 0}, 3.0f);
    EXPECT_EQ(p.points.len, 0u);

    p.clear();
    sector_path(&p, {__builtin_nanf(""), 16}, 4, 12, 0, 0.5);
    sector_path(&p, {16, __builtin_inff()}, 4, 12, 0, 0.5);
    sector_path(&p, {16, 16}, __builtin_nanf(""), 12, 0, 0.5);
    sector_path(&p, {16, 16}, 4, __builtin_inff(), 0, 0.5);
    sector_path(&p, {16, 16}, 4, 12, __builtin_nan(""), 0.5);
    sector_path(&p, {16, 16}, 4, 12, 0, __builtin_inff());
    EXPECT_EQ(p.points.len, 0u);

    p.clear();
    const f64 radar_ok[] = {1, 2, 3};
    const f64 radar_nan[] = {1, __builtin_nan(""), 3};
    const f64 radar_huge[] = {1, 1e40, 3};
    radar_path(&p, {__builtin_nanf(""), 16}, {0, 4, 0, 12}, {radar_ok, 3}, 3);
    radar_path(&p, {16, __builtin_inff()}, {0, 4, 0, 12}, {radar_ok, 3}, 3);
    radar_path(&p, {16, 16}, {0, 4, 0, 12}, {radar_nan, 3}, 3);
    radar_path(&p, {16, 16}, {0, 1, 0, 12}, {radar_huge, 3}, 3);
    EXPECT_EQ(p.points.len, 0u);
  }
}

TEST(ui_charts_nonfinite_style_props_stay_stable_and_visible) {
  using namespace components;
  const f32 bad_values[] = {__builtin_nanf(""), __builtin_inff(), -__builtin_inff()};
  // PieChart with non-finite inner_radius renders visibly and caches its mask across parent renders.
  for (f32 bad : bad_values) {
    StateHandle<int> tick;
    testing::Screen screen({.viewport = {160, 160}, .pixels = true});
    screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    struct Props {
      StateHandle<int>* tick;
      f32 hole;
    };
    screen.mount(
        +[](const Props& p) {
          *p.tick = use_state(0);
          static const ChartConfigEntry config[] = {{"a", "A", "#ff0000"}, {"b", "B", "#0000ff"}};
          f32 v[] = {1, 1};
          Str labels[] = {"a", "b"};
          ChartSeries s{"Share", {v, 2}};
          return div("", PolarChart({.series = {&s, 1},
                                        .labels = {labels, 2},
                                        .inner_radius = p.hole,
                                        .value_labels = true,
                                        .config = {config, 2},
                                        .classes = "w-[120px] h-[120px] bg-white"},
                                       chart_tooltip()));
        },
        Props{&tick, bad});
    Rect plot = screen.box(find_slot(screen.root(), "chart-plot"));
    const V2 center{(plot.x0 + plot.x1) * 0.5f, (plot.y0 + plot.y1) * 0.5f};
    EXPECT(close_to(screen.pixel((i32)(center.x + 25), (i32)center.y), 0xff0000));
    EXPECT(close_to(screen.pixel((i32)(center.x - 25), (i32)center.y), 0x0000ff));
    const u32 builds = iw_test_chart_mask_builds;
    for (int i = 1; i <= 3; ++i) {
      tick.set(i);
      screen.act();
    }
    EXPECT_EQ(iw_test_chart_mask_builds, builds);
  }
  // Single-series and multi-series BarChart with non-finite bar_radius / axis_width.
  for (int multi = 0; multi < 2; ++multi) {
    for (f32 bad : bad_values) {
      StateHandle<int> tick;
      testing::Screen screen({.viewport = {220, 160}, .pixels = true});
      screen.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
      struct Props {
        StateHandle<int>* tick;
        f32 value;
        bool multi;
      };
      screen.mount(
          +[](const Props& p) {
            *p.tick = use_state(0);
            f32 a[] = {10, 20}, b[] = {15, 25};
            ChartSeries s[] = {{"A", {a, 2}, "#ff0000"}, {"B", {b, 2}, "#0000ff"}};
            return div("", BarChart({.series = {s, p.multi ? 2u : 1u},
                                            .bar_radius = p.value,
                                            .axis_width = p.value,
                                            .classes = "w-[180px] h-[100px] bg-white"}));
          },
          Props{&tick, bad, multi != 0});
      Rect plot = screen.box(find_slot(screen.root(), "chart-plot"));
      Rect frame = screen.box(find_slot(screen.root(), "chart-frame"));
      EXPECT(frame.x0 > plot.x0 && frame.x0 - plot.x0 < 80);
      Rect marks = screen.box(find_slot(screen.root(), "chart-marks"));
      bool saw_red = false;
      for (i32 x = (i32)marks.x0; x < (i32)marks.x1 && !saw_red; ++x)
        if (close_to(screen.pixel(x, (i32)(marks.y1 - 10)), 0xff0000)) saw_red = true;
      EXPECT(saw_red);
      const u32 builds = iw_test_chart_mask_builds;
      for (int i = 1; i <= 3; ++i) {
        tick.set(i);
        screen.act();
      }
      EXPECT_EQ(iw_test_chart_mask_builds, builds);
    }
  }
}
}  // namespace iw::ui::test_charts
