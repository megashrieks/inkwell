#include "test.h"
#include "codec/png.h"
#include "../apps/gallery/screenshot.h"

namespace gallery::test_shots {
TEST(gallery_screenshot_teardown_typo_never_reaches_output) {
  String err;
  u32 saves = 0;
  int result = capture::capture_and_save("gallery", "/probe", "memory.png", {.width = 64, .height = 48}, err,
      [&saves](Str, Slice<const u8>) { ++saves; return true; }, [](testing::Screen& s) {
        s.mount(+[]() { return div(fmt("%s", "capture-class-typo")); });
      });
  EXPECT_EQ(result, 1);
  EXPECT_EQ(saves, 0u);
  EXPECT(find(err.str(), "unknown classes: capture-class-typo") >= 0);
}

template <usize N>
int run(const char* const (&args)[N], String& err, Array<u8>& bytes) {
  bytes.clear();
  err.clear();
  return shots::command({args, N}, err, [&bytes](Str, Slice<const u8> png) {
    bytes.append(png.data, (u32)png.len);
    return true;
  });
}

void expect_second_pose(const codec::Image& frames, const codec::Image& at) {
  REQUIRE_EQ(frames.w, at.w * 2);
  REQUIRE_EQ(frames.h, at.h);
  bool moved = false;
  for (i32 y = 0; y < at.h; y++) {
    const u8* left = frames.rgba.data + y * frames.w * 4;
    const u8* right = left + at.w * 4;
    EXPECT_EQ(memcmp(right, at.rgba.data + y * at.w * 4, at.w * 4), 0);
    moved |= memcmp(left, right, at.w * 4) != 0;
  }
  EXPECT(moved);
}

TEST(gallery_art_screenshot_matches_ready_streams) {
  const char* args[] = {"aspect-ratio", "picture.png", "--element", "role=img:Portrait"};
  String err;
  Array<u8> captured;
  REQUIRE_EQ(run(args, err, captured), 0);
  art::Artwork ready;
  ready.start();
  ready.join();
  Router router(routes::kTable, {.initial = "/aspect-ratio"});
  ArenaScope scope(scratch());
  Slice<const u8> expected;
  REQUIRE(capture::render_png({.element = "role=img:Portrait"}, scratch(), expected, err, [&](testing::Screen& s) {
    s.mount(Gallery, GalleryProps{.router = &router, .artwork = &ready, .stats = false});
    auto* portrait = s.get_by_role(Role::Img, "Portrait");
    if (portrait && scroll_into_view(portrait)) s.act();
    EXPECT(image_bytes(&s.doc, kHeadlandImage) > 0);
  }));
  REQUIRE_EQ(captured.len, expected.len);
  EXPECT_EQ(memcmp(captured.data, expected.data, expected.len), 0);
}

TEST(gallery_screenshot_animated_route_hash_and_scaled_element_strip) {
  const char* strip[] = {"spinner", "strip.png", "--element", "spinners", "--scale", "1.5", "--frames", "0,100"};
  const char* still[] = {"/spinner", "still.png", "--element", "spinners", "--scale", "1.5", "--at", "100"};
  String err;
  Array<u8> a, b;
  REQUIRE_EQ(run(strip, err, a), 0);
  REQUIRE_EQ(run(strip, err, b), 0);
  EXPECT_EQ(hash_bytes(a.data, a.len), hash_bytes(b.data, b.len));
  REQUIRE_EQ(run(still, err, b), 0);
  codec::Image frames, at;
  REQUIRE_EQ(codec::png_decode(a.slice(), &frames), codec::PngError::None);
  REQUIRE_EQ(codec::png_decode(b.slice(), &at), codec::PngError::None);
  // The row size is fixed, but surrounding text can put its origin between device pixels.
  // Cover both edges of the border box plus the four logical pixels of screenshot padding.
  Router router(routes::kTable, {.initial = "/spinner"});
  testing::Screen screen({.viewport = {1280, 820}, .scale = 1.5f, .animate = true});
  screen.rt.theme.set_mode(ThemeMode::Light);
  screen.window_frame({.title_bar = platform::TitleBar::Custom, .active = true});
  screen.mount(Gallery, GalleryProps{.router = &router, .stats = false});
  auto* row = screen.get_by_test_id("spinners");
  REQUIRE(row);
  if (scroll_into_view(row)) screen.act();
  Rect border = element_box(row, &screen.doc).border;
  EXPECT_EQ(border.w(), 12 + 16 + 24 + 32 + 3 * 24);
  EXPECT_EQ(border.h(), 32);
  EXPECT_EQ(at.w, ceilf((border.x1 + 4) * 1.5f) - floorf((border.x0 - 4) * 1.5f));
  EXPECT_EQ(at.h, ceilf((border.y1 + 4) * 1.5f) - floorf((border.y0 - 4) * 1.5f));
  expect_second_pose(frames, at);
#if IW_OS_WINDOWS
  // Preserve the original vector golden using its reference ink and paper. It fixes the
  // coverage at every pixel in both poses, independently of the current theme's colors.
  capture::Options o{.scale = 1.5f, .element = "spinners"};
  o.times.push(0);
  o.times.push(100);
  ArenaScope scope(scratch());
  Slice<const u8> png;
  Router reference(routes::kTable, {.initial = "/spinner"});
  REQUIRE(capture::render_png(o, scratch(), png, err, [&](testing::Screen& s) {
    s.rt.theme.set_root_classes("[--background:#fff] [--primary-text:#0a0a0a]");
    s.mount(Gallery, GalleryProps{.router = &reference, .stats = false});
  }));
  codec::Image mask;
  REQUIRE_EQ(codec::png_decode(png, &mask), codec::PngError::None);
  REQUIRE_EQ(mask.w, frames.w);
  REQUIRE_EQ(mask.h, frames.h);
  // With compact h-7 Small buttons beside the row, the spinner centers cleanly at 1.5x.
  // The Loader2 coverage is the #164 icon set's (1.75 unit round stroke).
  REQUIRE_EQ(codec::crc32(0, mask.rgba.data, mask.rgba.len), 0xb46c1a97u);
  Element* first_spinner = screen.get_by_test_id("spinners")->first;
  REQUIRE(first_spinner && first_spinner->style);
  Color ink = first_spinner->style->text.color, paper = screen.doc.root->style->background;
  for (u32 j = 0; j < mask.rgba.len; j += 4) {
    f32 coverage = (255 - mask.rgba[j]) / (255.0f - 10);  // #fff paper, #0a0a0a ink
    Color want = mix_srgb(paper, ink, coverage);
    auto* p = frames.rgba.data + j;
    // Both the reference coverage and the themed blend are rounded to 8 bits.
    REQUIRE(abs(p[0] - want.r) <= 1 && abs(p[1] - want.g) <= 1 && abs(p[2] - want.b) <= 1 && p[3] == want.a);
  }
#endif
}

TEST(gallery_screenshot_reports_route_size_and_selector_misuse) {
  String err;
  Array<u8> out;
  const char* route[] = {"typo", "out.png"};
  EXPECT(run(route, err, out) != 0);
  EXPECT(find(err.str(), "Valid routes:") >= 0 && find(err.str(), "code-block") >= 0);
  const char* size[] = {"code-block", "out.png", "--size", "200x300extra"};
  EXPECT(run(size, err, out) != 0);
  EXPECT(find(err.str(), "WIDTHxHEIGHT") >= 0);
  const char* selector[] = {"button", "out.png", "--state", "hover=missing-trigger"};
  EXPECT(run(selector, err, out) != 0);
  EXPECT(find(err.str(), "missing-trigger") >= 0 && find(err.str(), "matched 0") >= 0);
  const char* hidden[] = {"native-select", "out.png", "--size", "500x600", "--element", "text=Tab moves the focus, the wheel scrolls"};
  EXPECT(run(hidden, err, out) != 0);
  EXPECT(find(err.str(), "text=Tab moves the focus") >= 0 && find(err.str(), "no visible painted border box") >= 0);
  EXPECT(out.empty());
}

// --theme takes a theme id and --mode the mode (#393). The fixture is all background: the color of
// the theme's row for the mode, and a theme with one mode keeps it.
TEST(capture_theme_takes_an_id_and_mode_the_mode) {
  struct Case {
    const char* args[4];
    u32 n, background;
  };
  const Case cases[] = {
      {{}, 0, 0xFAFAFA},                                           // Inkwell light (row 0), the default
      {{"--mode", "dark"}, 2, 0x09090B},                           // Inkwell dark (row 1)
      {{"--theme", "paper-leaf"}, 2, 0xF4F1E9},                    // row 57
      {{"--theme", "paper-leaf", "--mode", "dark"}, 4, 0x162421},  // row 58
      {{"--theme", "graphite-lime"}, 2, 0x191A1B},                 // dark only: row 114 in Light mode
  };
  for (const Case& c : cases) {
    String flags, err;
    for (u32 i = 0; i < c.n; i++) flags.appendf("%s%s", i ? " " : "", c.args[i]);
    capture::Options o{.width = 32, .height = 24};
    const bool parsed = capture::parse(o, {c.args, c.n}, err);
    EXPECTF(parsed, "'%s': %s", flags.c_str(), err.c_str());
    if (!parsed) continue;
    ArenaScope scope(scratch());
    Slice<const u8> png;
    REQUIRE(capture::render_png(o, scratch(), png, err, [](testing::Screen& s) {
      s.mount(+[]() { return div("h-full w-full bg-background"); });
    }));
    codec::Image image;
    REQUIRE_EQ(codec::png_decode(png, &image), codec::PngError::None);
    const u8* p = image.rgba.data + (image.h / 2 * image.w + image.w / 2) * 4;
    const u32 got = (u32)p[0] << 16 | (u32)p[1] << 8 | p[2];
    EXPECTF(got == c.background, "'%s': background #%06X, expected #%06X", flags.c_str(), got, c.background);
  }
  struct Bad {
    const char* args[2];
    const char* message;
  };
  const Bad bad[] = {
      {{"--theme", "dark"}, "unknown theme \"dark\" (the mode is --mode dark)"},
      {{"--theme", "Graphite Lime"}, "unknown theme \"Graphite Lime\" (ids are lowercase with hyphens: --theme graphite-lime)"},
      {{"--theme", "bleu"}, "unknown theme \"bleu\" (use an id such as --theme blue or --theme graphite-lime)"},
      {{"--mode", "system"}, "invalid --mode 'system'; options: --size WxH, --scale N, --theme ID, --mode light|dark, "},
  };
  for (const Bad& b : bad) {
    capture::Options o;
    String err;
    EXPECTF(!capture::parse(o, {b.args, 2}, err), "%s %s parsed", b.args[0], b.args[1]);
    EXPECTF(starts_with(err.str(), cstr(b.message)), "%s %s: %s", b.args[0], b.args[1], err.c_str());
  }
}

TEST(gallery_screenshot_offscreen_spinner_single_matches_strip) {
  const char* strip[] = {"spinner", "strip.png", "--size", "800x180", "--element", "spinners", "--frames", "0,1200"};
  const char* still[] = {"spinner", "at.png", "--size", "800x180", "--element", "spinners", "--at", "1200"};
  String err;
  Array<u8> bytes;
  codec::Image frames, at;
  REQUIRE_EQ(run(strip, err, bytes), 0);
  REQUIRE_EQ(codec::png_decode(bytes.slice(), &frames), codec::PngError::None);
  REQUIRE_EQ(run(still, err, bytes), 0);
  REQUIRE_EQ(codec::png_decode(bytes.slice(), &at), codec::PngError::None);
  expect_second_pose(frames, at);
}
TEST(gallery_screenshot_context_menu_right_click) {
  const char* args[] = {"context-menu", "menu.png", "--state", "right-click=context-demo", "--element", "role=menu"};
  String err;
  Array<u8> bytes;
  EXPECTF(run(args, err, bytes) == 0, "%s", err.c_str());
  EXPECT(bytes.len > 0);
}
TEST(gallery_screenshot_select_and_drag_states) {
  const char* plain[] = {"code-block", "a.png", "--element", "role=tabpanel"};
  const char* lines[] = {"code-block", "b.png", "--element", "role=tabpanel", "--state",
                         "select=5-36:role=tabpanel"};
  const char* past[] = {"code-block", "c.png", "--element", "role=tabpanel", "--state",
                        "select=5-999:role=tabpanel"};
  const char* drag[] = {"code-block", "d.png", "--element", "code-scrolling", "--state",
                        "drag=text=def schedule(tasks, limit):", "--frames", "0,300"};
  String err;
  Array<u8> a, b;
  REQUIRE_EQ(run(plain, err, a), 0);
  EXPECTF(run(lines, err, b) == 0, "%s", err.c_str());
  EXPECT(hash_bytes(a.data, a.len) != hash_bytes(b.data, b.len));
  EXPECT(run(past, err, b) != 0);
  EXPECT(find(err.str(), "FROM-TO") >= 0);
  EXPECTF(run(drag, err, b) == 0, "%s", err.c_str());
  codec::Image strip;
  REQUIRE_EQ(codec::png_decode(b.slice(), &strip), codec::PngError::None);
  bool moved = false;  // the second frame has scrolled
  for (i32 y = 0; y < strip.h && !moved; y++) {
    const u8* row = strip.rgba.data + y * strip.w * 4;
    moved = memcmp(row, row + strip.w / 2 * 4, strip.w / 2 * 4) != 0;
  }
  EXPECT(moved);
}
TEST(gallery_screenshot_slider_vertical_and_focus) {
  const char* plain[] = {"slider", "a.png", "--element", "role=slider:Level"};
  const char* focus[] = {"slider", "b.png", "--element", "role=slider:Level", "--state", "focus=role=slider:Level"};
  String err;
  Array<u8> a, b;
  REQUIRE_EQ(run(plain, err, a), 0);
  REQUIRE_EQ(run(focus, err, b), 0);
  codec::Image img;
  REQUIRE_EQ(codec::png_decode(a.slice(), &img), codec::PngError::None);
  EXPECT(img.h > 3 * img.w);
  EXPECT(hash_bytes(a.data, a.len) != hash_bytes(b.data, b.len));
}
TEST(gallery_screenshot_range_slider_maximum_focus) {
  const char* plain[] = {"range-slider", "a.png", "--element", "role=slider:Maximum"};
  const char* focus[] = {"range-slider", "b.png", "--element", "role=slider:Maximum", "--state", "focus=role=slider:Maximum"};
  String err;
  Array<u8> a, b;
  REQUIRE_EQ(run(plain, err, a), 0);
  REQUIRE_EQ(run(focus, err, b), 0);
  codec::Image img;
  REQUIRE_EQ(codec::png_decode(b.slice(), &img), codec::PngError::None);
  // Cropping a fractional-positioned square rounds each edge out to a device pixel.
  EXPECT(img.h >= 16 && img.w >= img.h - 1 && img.w <= img.h + 1);
  EXPECT(hash_bytes(a.data, a.len) != hash_bytes(b.data, b.len));
}
}  // namespace gallery::test_shots
