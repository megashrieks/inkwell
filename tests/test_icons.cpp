// Vector icons: SVG path data and shapes, the stroker, the exact filler, and inkwell icons.
#include "test.h"
#include "gfx/stroke.h"
#include "gfx/weighted_internal.h"
#include "gfx/svg.h"
#include "ui/icons.h"
#include "ui/style.h"

// Internals of ui/icons.cpp (compiled later in this unity build).
namespace iw::ui::icon_data {
Str elements(IconId id);
bool is_tag(char c);
bool decode(Str data, gfx::Path* stroke, gfx::Path* fill, Array<u32>* starts, f32 covered);
usize static_bytes();
usize name_map_bytes();
Slice<gfx::FillLayer> prepare(IconId id, f32 size, f32 stroke_width, f32 tolerance, IconPaint paint);
}  // namespace iw::ui::icon_data
namespace iw::ui::caption_data {
void stand_in(u32 glyph, bool win11, gfx::Path* p);
}  // namespace iw::ui::caption_data

namespace iw::test_icons {

using gfx::FillLayer;
using gfx::FillRule;
using gfx::Path;
using gfx::Verb;

TEST(icons_mask_inventory) {
  // Measured on 3a17ce13 at its production width of 2. At 16 and 24 px
  // every ID has the same budget. Count the actual layers sent to the sweep.
  constexpr u8 ceilings[] = {
      1, 7, 5, 4, 2, 6, 2, 2, 2, 4, 6, 2, 3, 1, 3, 2, 3, 2, 8, 3, 3, 2, 7, 4, 2, 11, 5, 11, 4, 5, 3, 4,
      4, 2, 3, 1, 2, 1, 1, 1, 1, 2, 2, 2, 2, 3, 2, 3, 4, 7, 3, 4, 4, 5, 4, 3, 4, 6, 6, 3, 1, 2, 3, 3,
      1, 4, 3, 2, 4, 4, 4, 5, 2, 1, 3, 3, 3, 2, 8, 3, 3, 4, 5, 3, 8, 7, 5, 9, 6, 7, 6, 8, 5, 5, 7, 5,
      5, 6, 5, 7, 5, 4, 1, 2, 3, 4, 1, 4, 5, 4, 6, 4, 2, 4, 2, 4, 5, 4, 9, 6, 6, 8, 4, 5, 4, 4, 4, 5,
      5, 1, 2, 3, 5, 6, 2, 4, 3, 4, 10, 6, 3, 4, 8, 8, 1, 8, 6, 3, 6, 3, 6, 5, 3, 4, 4, 6, 6, 5, 8, 1, 3,
      3, 3, 3, 3, 4, 3, 4, 4, 3, 1, 2, 4, 4, 4, 1, 4, 1, 3, 6, 8, 7, 4, 2, 5, 6, 3, 4, 4, 3, 1, 4, 3,
      5, 1, 3, 3, 2, 2, 5, 2, 4, 4, 4, 2, 2, 4, 4, 5, 8, 2, 2, 3, 2, 3, 4, 7, 3, 3, 3, 6, 3, 6, 3, 8,
      2, 3, 4, 6, 12, 1, 9, 3, 6, 3, 2, 3, 3, 3, 4, 4, 4, 2, 3, 3, 3, 10, 5, 3, 5, 3, 6, 2, 3, 3, 3, 3,
      5, 4, 4, 4, 4, 5, 2, 2, 4, 3, 2, 2, 2, 3, 6, 3, 5, 3, 5, 12, 3, 4, 4, 8, 4, 2, 2, 5, 4,
  };
  static_assert(IW_COUNT(ceilings) == ui::kIconCount);
  const f32 width = ui::TextStyle{}.stroke_width;
  u64 hash = 14695981039346656037ull;
  for (int size = 16; size <= 24; size += 8) {
    for (ui::IconId id = 1; id <= ui::kIconCount; ++id) {
      u8 m[24 * 24];
      ui::icon_raster(id, (f32)size, width, 0, 0, m, size, size, size);
      for (int i = 0; i < size * size; ++i) hash = (hash ^ m[i]) * 1099511628211ull;
      u32 contours = 0;
      auto layers = ui::icon_data::prepare(id, (f32)size, width, gfx::kFillTolerance, ui::IconPaint::Duotone);
      for (const auto& layer : layers)
        for (auto v : layer.path->verbs) contours += v == Verb::Move;
      EXPECTF(contours <= ceilings[id - 1], "icon %u at %d px: %u contours, budget %u", id, size, contours, ceilings[id - 1]);
      if (test::verbose()) {
        Str name = ui::icon_name(id);
        printf("mask %d %.*s %u ", size, (int)name.len(), name.ptr, contours);
        for (int i = 0; i < size * size; ++i) printf("%02x", m[i]);
        puts("");
      }
    }
  }
  printf("icon masks: %016llx\n", (unsigned long long)hash);
  Path a, b;
  gfx::svg_rect(3, 5, 15, 11, 1, 1, &a);
  gfx::svg_circle(13, 12, 6, &b);
  FillLayer layers[] = {{&a}, {&b}};
  u8 m[24 * 24];
  hash = 14695981039346656037ull;
  for (u32 n = 1; n <= 2; ++n) {
    gfx::fill_layers({layers, n}, m, 24, 24, 24);
    for (u8 c : m) hash = (hash ^ c) * 1099511628211ull;
  }
  printf("path masks: %016llx\n", (unsigned long long)hash);
  EXPECT_EQ(hash, 0xdd567e9abfeba0a5ull);
}

TEST(icons_weighted_boundaries) {
  Path path, outline;
  gfx::svg_circle(12, 12, 8, &path);
  gfx::weighted::Interior inner;
  gfx::weighted::stroke(path, {.width = 1.75f, .cap = gfx::LineCap::Round, .join = gfx::LineJoin::Round},
                        gfx::kFillTolerance * 1.5f, &outline, &inner);
  u32 contours = 0;
  for (auto v : outline.verbs) contours += v == Verb::Move;
  EXPECT_EQ(contours, 2u);
  FillLayer l{&outline, {2.f / 3, 0, 0, 2.f / 3, 0, 0}};
  u8 m[16 * 16];
  gfx::weighted::fill({&l, 1}, inner, m, 16, 16, 16, gfx::kFillTolerance);
  EXPECT_EQ(m[8 * 16 + 8], 46);
  EXPECT_EQ(m[0], 0);
}

TEST(icons_dot_production_budget) {
  for (int size = 16; size <= 24; size += 8) {
    auto layers = ui::icon_data::prepare(ui::icons::CircleDot, (f32)size, ui::TextStyle{}.stroke_width,
                                         gfx::kFillTolerance, ui::IconPaint::Duotone);
    u32 count = 0;
    for (const auto& layer : layers)
      for (auto v : layer.path->verbs) count += v == Verb::Move;
    EXPECTF(count <= 3, "%d px: %u contours, base budget 3", size, count);
  }
}

TEST(icons_arrow_body_tint) {
  const ui::IconId ids[] = {ui::icons::Forward, ui::icons::Reply};
  for (u32 i = 0; i < 2; ++i) {
    u8 mask[24 * 24];
    ui::icon_raster(ids[i], 24, ui::TextStyle{}.stroke_width, 0, 0, mask, 24, 24, 24);
    EXPECT_EQ(mask[11 * 24 + (i ? 7 : 16)], 46);
    EXPECT_EQ(mask[3 * 24 + (i ? 5 : 18)], 0);
  }

}

TEST(icons_design_inventory) {
  // Independent art direction: physical surfaces, container bodies, control faces
  // and solid arrow bodies have an interior. Letter counters, finger holes,
  // open navigation arrows, broken rings and line diagrams remain line work.
  constexpr ui::IconId surfaces[] = {
      ui::icons::AlarmClock, ui::icons::AppWindow, ui::icons::Archive, ui::icons::AtSign, ui::icons::Award,
      ui::icons::BadgeCheck, ui::icons::Ban, ui::icons::Bell, ui::icons::BookOpen, ui::icons::Bookmark,
      ui::icons::Bot, ui::icons::Box, ui::icons::Calculator, ui::icons::Calendar, ui::icons::CalendarDays,
      ui::icons::Camera, ui::icons::ChartArea, ui::icons::ChartPie, ui::icons::Circle, ui::icons::CircleCheck,
      ui::icons::CircleDot, ui::icons::CircleAlert, ui::icons::CircleMinus, ui::icons::CirclePlus,
      ui::icons::CircleHelp, ui::icons::CircleUserRound, ui::icons::CircleX, ui::icons::Clipboard,
      ui::icons::ClipboardCheck, ui::icons::ClipboardCopy, ui::icons::ClipboardPaste, ui::icons::Clock,
      ui::icons::Cloud, ui::icons::Columns2, ui::icons::Contrast, ui::icons::Copy, ui::icons::CreditCard,
      ui::icons::Database, ui::icons::Delete, ui::icons::Eraser, ui::icons::Eye, ui::icons::FaceSlightlySmiling,
      ui::icons::File, ui::icons::FileCode, ui::icons::FilePlus, ui::icons::FileText, ui::icons::Files,
      ui::icons::Flag, ui::icons::Folder, ui::icons::FolderCode, ui::icons::FolderOpen, ui::icons::FolderPlus,
      ui::icons::FolderTree, ui::icons::Forward, ui::icons::Frame, ui::icons::Funnel, ui::icons::GalleryVerticalEnd,
      ui::icons::GitBranch, ui::icons::Globe, ui::icons::Group, ui::icons::Hand, ui::icons::Heart,
      ui::icons::Highlighter, ui::icons::House, ui::icons::Image, ui::icons::ImagePlus, ui::icons::Inbox,
      ui::icons::Info, ui::icons::Key, ui::icons::Keyboard, ui::icons::Laptop, ui::icons::Layers,
      ui::icons::LayoutDashboard, ui::icons::LayoutGrid, ui::icons::LifeBuoy, ui::icons::Lightbulb, ui::icons::ListTodo,
      ui::icons::Lock, ui::icons::LockOpen, ui::icons::Mail, ui::icons::Map, ui::icons::MapPin,
      ui::icons::MessageCircle, ui::icons::MessageSquare, ui::icons::Mic, ui::icons::Monitor, ui::icons::Moon,
      ui::icons::MousePointer, ui::icons::NotebookPen, ui::icons::OctagonX, ui::icons::Package,
      ui::icons::Palette, ui::icons::PanelLeft, ui::icons::PanelLeftClose, ui::icons::PanelLeftOpen,
      ui::icons::PanelRight, ui::icons::Pause, ui::icons::Pencil, ui::icons::Phone, ui::icons::Pin,
      ui::icons::Play, ui::icons::Popcorn, ui::icons::Printer, ui::icons::Quote, ui::icons::Replace,
      ui::icons::Reply, ui::icons::Rows2, ui::icons::Save, ui::icons::Search, ui::icons::Send, ui::icons::Server,
      ui::icons::Settings, ui::icons::Settings2, ui::icons::Share2, ui::icons::Shield, ui::icons::ShieldCheck,
      ui::icons::ShieldAlert, ui::icons::ShoppingCart, ui::icons::Smartphone, ui::icons::Sparkles,
      ui::icons::Square, ui::icons::SquareCheck, ui::icons::SquareMinus, ui::icons::SquarePen, ui::icons::SquarePlus,
      ui::icons::SquareTerminal, ui::icons::SquareX, ui::icons::Star, ui::icons::StickyNote, ui::icons::Sun,
      ui::icons::SunMoon, ui::icons::Table, ui::icons::Tag, ui::icons::Target, ui::icons::Timer,
      ui::icons::ToggleRight, ui::icons::Trash, ui::icons::TriangleAlert, ui::icons::User, ui::icons::UserPlus,
      ui::icons::UserRound, ui::icons::Users, ui::icons::Vault, ui::icons::Video, ui::icons::Volume2,
      ui::icons::VolumeX, ui::icons::WandSparkles, ui::icons::Zap, ui::icons::ZoomIn, ui::icons::ZoomOut,
      // The files app's file types, folders and volumes.
      ui::icons::Book, ui::icons::Disc, ui::icons::FileArchive, ui::icons::FileBox, ui::icons::FileCog,
      ui::icons::FileImage, ui::icons::FileKey, ui::icons::FileLock, ui::icons::FileMusic, ui::icons::FilePen,
      ui::icons::FileSpreadsheet, ui::icons::FileSymlink, ui::icons::FileTerminal, ui::icons::FileType,
      ui::icons::FileVideoCamera, ui::icons::FileX, ui::icons::FolderClosed, ui::icons::FolderSearch,
      ui::icons::FolderSymlink, ui::icons::FolderUp, ui::icons::HardDrive, ui::icons::Network,
  };
  bool surface[ui::kIconCount + 1]{};
  for (auto id : surfaces) surface[id] = true;
  for (ui::IconId id = 1; id <= ui::kIconCount; ++id) {
    u8 mask[24 * 24];
    ui::icon_raster(id, 24, 0, 0, 0, mask, 24, 24, 24);
    u8 peak = 0;
    for (u8 c : mask) peak = max(peak, c);
    Str name = ui::icon_name(id);
    EXPECTF(peak == (surface[id] ? 46 : 0), "%.*s: interior coverage %u", (int)name.len(), name.ptr, peak);
  }
}

TEST(icons_object_surfaces) {
  struct Probe { ui::IconId id; int x, y, outside_x, outside_y; };
  const Probe probes[] = {{ui::icons::Hand, 15, 17, 4, 9}, {ui::icons::ShoppingCart, 12, 11, 12, 19},
                          {ui::icons::FolderTree, 16, 9, 8, 13}, {ui::icons::Group, 9, 9, 4, 5},
                          {ui::icons::Frame, 12, 12, 2, 12}, {ui::icons::GitBranch, 6, 6, 12, 5},
                          {ui::icons::Replace, 5, 13, 12, 12}, {ui::icons::SquarePen, 15, 8, 7, 11}};
  u8 m[24 * 24];
  for (const auto& p : probes) {
    ui::icon_raster(p.id, 24, ui::TextStyle{}.stroke_width, 0, 0, m, 24, 24, 24);
    EXPECTF(m[p.y * 24 + p.x] == 46 && m[p.outside_y * 24 + p.outside_x] == 0,
            "id %u: interior %u, exterior %u", p.id, m[p.y * 24 + p.x], m[p.outside_y * 24 + p.outside_x]);
  }
}

// ---------------------------------------------------------------------------------------------
// The exact filler against an independent reference: S sub-scanlines per pixel row, each with the
// exact horizontal extent of its filled spans (crossings sorted, winding numbers walked). Exact
// wherever the covered width is linear in y, so the error is tiny with S = 256.

struct Seg {
  V2 a, b;
  u32 layer;
};

void add_segs(const Path& p, u32 layer, Array<Seg>* out) {
  V2 start = {}, cur = {};
  u32 i = 0;
  for (Verb v : p.verbs) {
    switch (v) {
      case Verb::Move:
        if (!(cur == start)) out->push({cur, start, layer});
        start = cur = p.points[i++];
        break;
      case Verb::Line:
        out->push({cur, p.points[i], layer});
        cur = p.points[i++];
        break;
      case Verb::Close:
        out->push({cur, start, layer});
        cur = start;
        break;
      default:
        IW_PANIC("add_segs: lines only");
    }
  }
  if (!(cur == start)) out->push({cur, start, layer});
}

struct Reference {
  Array<f64> cov;     // w x h, 0..1
  i32 max_wind = 0;   // the largest winding number seen (strokes: never positive)
  i32 min_wind = 0;
};

void reference(Slice<const Seg> segs, Slice<const FillRule> rules, i32 w, i32 h, u32 S, Reference* r) {
  r->cov.clear();
  r->cov.resize((u32)(w * h));
  for (f64& c : r->cov) c = 0;
  struct X {
    f64 x;
    i32 dir;
    u32 layer;
  };
  Array<X> xs;
  Array<i32> wind;
  wind.resize((u32)rules.len);
  for (i32 y = 0; y < h; y++) {
    for (u32 s = 0; s < S; s++) {
      f64 ys = y + (s + 0.5) / S;
      xs.clear();
      for (const Seg& g : segs) {
        f64 y0 = g.a.y, y1 = g.b.y;
        if (y0 == y1) continue;
        i32 dir = y1 > y0 ? 1 : -1;
        if (!(ys >= min(y0, y1) && ys < max(y0, y1))) continue;
        xs.push({g.a.x + (ys - y0) * ((f64)g.b.x - g.a.x) / (y1 - y0), dir, g.layer});
      }
      for (u32 i = 1; i < xs.len; i++)
        for (u32 j = i; j > 0 && xs[j - 1].x > xs[j].x; j--) swap(xs[j - 1], xs[j]);
      for (i32& v : wind) v = 0;
      u32 inside = 0;
      f64 from = 0;
      for (const X& x : xs) {
        i32& v = wind[x.layer];
        bool eo = rules[x.layer] == FillRule::EvenOdd;
        bool was = eo ? (v & 1) != 0 : v != 0;
        v += x.dir;
        r->max_wind = max(r->max_wind, v);
        r->min_wind = min(r->min_wind, v);
        bool now = eo ? (v & 1) != 0 : v != 0;
        if (was == now) continue;
        if (now && inside++ == 0) from = x.x;
        if (!now && --inside == 0) {
          f64 a = max(from, 0.0), b = min(x.x, (f64)w);
          if (a >= w) continue;
          for (i32 px = (i32)floor(a); px < w && px < b; px++) {
            f64 o = min(b, px + 1.0) - max(a, (f64)px);
            if (o > 0) r->cov[(u32)(y * w + px)] += o / S;
          }
        }
      }
    }
  }
}

// Fills the layers both ways and returns the largest difference in coverage levels (0..255).
// Also checks that nothing outside w x h is written.
i32 compare_with_reference(Slice<const FillLayer> layers, i32 w, i32 h, Reference* ref = nullptr, u32 S = 256) {
  Array<Seg> segs;
  Array<FillRule> rules;
  for (u32 i = 0; i < layers.len; i++) {
    add_segs(*layers[i].path, i, &segs);
    rules.push(layers[i].rule);
  }
  Reference local;
  Reference& r = ref ? *ref : local;
  reference(segs.slice(), rules.slice(), w, h, S, &r);
  i32 stride = w + 3;
  Array<u8> m;
  m.resize((u32)(stride * (h + 1)));
  memset(m.data, 0xAB, m.len);
  gfx::fill_layers(layers, m.data, w, h, stride);
  i32 worst = 0;
  for (i32 y = 0; y <= h; y++) {
    for (i32 x = 0; x < stride; x++) {
      u8 got = m[(u32)(y * stride + x)];
      if (y == h || x >= w) {
        worst = max(worst, got == 0xAB ? 0 : 1000);  // canary
        continue;
      }
      i32 want = (i32)(r.cov[(u32)(y * w + x)] * 255 + 0.5);
      worst = max(worst, abs(got - want));
    }
  }
  return worst;
}

Path polygon(const V2* v, u32 n) {
  Path p;
  p.move_to(v[0]);
  for (u32 i = 1; i < n; i++) p.line_to(v[i]);
  p.close();
  return p;
}

// Random triangles (convex, one direction): the sweep must equal the exact area like fill_path.
TEST(fill_exact_triangles) {
  constexpr i32 w = 10, h = 8;
  Rng rng;
  rng.state = 5;
  u32 bad = 0;
  i32 worst = 0;
  for (u32 t = 0; t < 300; t++) {
    V2 v[3];
    for (V2& q : v) q = {rng.range(-6, 16), rng.range(-6, 14)};
    Path p = polygon(v, 3);
    u8 m[w * h];
    FillLayer l = {&p};
    gfx::fill_layers(Slice<const FillLayer>(&l, 1), m, w, h, w);
    for (i32 y = 0; y < h; y++) {
      for (i32 x = 0; x < w; x++) {
        i32 want = (i32)(test_gfx::pixel_coverage(v, 3, x, y) * 255.0 + 0.5);
        i32 err = abs(m[y * w + x] - want);
        worst = max(worst, err);
        bad += err > 1;
      }
    }
  }
  EXPECTF(bad == 0, "%u pixels off by more than 1/255 (worst %d)", bad, worst);
}

// Random self-intersecting polygons, both rules, against the reference.
TEST(fill_exact_self_intersecting_polygons) {
  Rng rng;
  rng.state = 77;
  i32 worst[2] = {};
  for (u32 t = 0; t < 120; t++) {
    V2 v[8];
    u32 n = 3 + rng.below(6);
    for (u32 i = 0; i < n; i++) v[i] = {rng.range(-3, 15), rng.range(-3, 13)};
    Path p = polygon(v, n);
    for (u32 rule = 0; rule < 2; rule++) {
      FillLayer l = {&p, {}, rule ? FillRule::EvenOdd : FillRule::NonZero};
      worst[rule] = max(worst[rule], compare_with_reference(Slice<const FillLayer>(&l, 1), 12, 10, nullptr, 128));
    }
  }
  EXPECTF(worst[0] <= 1 && worst[1] <= 1, "worst difference: non-zero %d, even-odd %d", worst[0], worst[1]);
}

// Layers unite: a contour and its reverse in two layers cover the shape once, and random pairs
// of layers match the reference's union.
TEST(fill_exact_layers_unite) {
  V2 sq[4] = {{1.25f, 1.5f}, {6.75f, 1.5f}, {6.75f, 5.5f}, {1.25f, 5.5f}};
  V2 rev[4] = {sq[3], sq[2], sq[1], sq[0]};
  Path a = polygon(sq, 4), b = polygon(rev, 4);
  FillLayer two[2] = {{&a}, {&b}};
  u8 m[8 * 7], one[8 * 7];
  gfx::fill_layers(Slice<const FillLayer>(two, 2), m, 8, 7, 8);
  gfx::fill_layers(Slice<const FillLayer>(two, 1), one, 8, 7, 8);
  EXPECT(memcmp(m, one, sizeof m) == 0);
  // In one layer the two directions cancel.
  Path both = polygon(sq, 4);
  both.move_to(rev[0]);
  for (u32 i = 1; i < 4; i++) both.line_to(rev[i]);
  both.close();
  FillLayer single = {&both};
  gfx::fill_layers(Slice<const FillLayer>(&single, 1), m, 8, 7, 8);
  u32 ink = 0;
  for (u8 c : m) ink += c;
  EXPECT_EQ(ink, 0);

  Rng rng;
  rng.state = 3;
  i32 worst = 0;
  for (u32 t = 0; t < 100; t++) {
    V2 v[2][6];
    Path p[2];
    FillLayer l[2];
    for (u32 k = 0; k < 2; k++) {
      u32 n = 3 + rng.below(4);
      for (u32 i = 0; i < n; i++) v[k][i] = {rng.range(-2, 12), rng.range(-2, 10)};
      p[k] = polygon(v[k], n);
      l[k] = {&p[k], {}, rng.below(2) ? FillRule::EvenOdd : FillRule::NonZero};
    }
    worst = max(worst, compare_with_reference(Slice<const FillLayer>(l, 2), 10, 8, nullptr, 128));
  }
  EXPECTF(worst <= 1, "worst difference %d", worst);
}

// Overlapping same-direction pieces with edges inside pixels: fill_path adds their partial
// coverages (darker edges), fill_layers covers the union exactly.
TEST(fill_exact_overlaps_do_not_darken) {
  V2 a[4] = {{1, 1.25f}, {9, 1.25f}, {9, 3.25f}, {1, 3.25f}};
  V2 b[4] = {{5, 1.25f}, {12, 1.25f}, {12, 3.25f}, {5, 3.25f}};
  Path p = polygon(a, 4);
  for (u32 i = 0; i < 4; i++) {
    p.verbs.push(i ? Verb::Line : Verb::Move);
    p.points.push(b[i]);
  }
  p.close();
  u8 old[14 * 5], exact[14 * 5];
  gfx::fill_path(p, {}, old, 14, 5, 14);
  FillLayer l = {&p};
  gfx::fill_layers(Slice<const FillLayer>(&l, 1), exact, 14, 5, 14);
  // Pixel (6, 1): the union covers 0.75 of it; both rects do, so fill_path says 1.5 (clamped).
  EXPECT_EQ(exact[1 * 14 + 6], 191);
  EXPECT_EQ(old[1 * 14 + 6], 255);
  EXPECT_EQ(exact[3 * 14 + 6], 64);
  EXPECT_EQ(old[3 * 14 + 6], 128);
  EXPECT_EQ(exact[2 * 14 + 6], 255);
  EXPECT_EQ(exact[1 * 14 + 2], 191);  // where only one rect is, both agree
  EXPECT_EQ(old[1 * 14 + 2], 191);
}

// Clipping, degenerate and malformed input: the right coverage or nothing, never out of range.
TEST(fill_exact_clipping_and_bad_input) {
  // A triangle far larger than the mask, crossing every side.
  V2 big[3] = {{-1e6f, -5}, {1e6f, 2.5f}, {-3, 1e7f}};
  Path p = polygon(big, 3);
  FillLayer l = {&p};
  EXPECT(compare_with_reference(Slice<const FillLayer>(&l, 1), 9, 7) <= 1);
  // Huge, infinite, NaN and subnormal coordinates (subnormal heights near y = 0 give infinite slopes).
  const f32 bad[] = {1e30f, -1e30f, 3.4e38f, __builtin_inff(), -__builtin_inff(), __builtin_nanf(""), 1e-45f,
                     -1e-45f, 1e-40f, 0, 4.5f, 2.25f};
  Rng rng;
  rng.state = 9;
  for (u32 t = 0; t < 300; t++) {
    Path g;
    g.move_to({bad[rng.below(IW_COUNT(bad))], bad[rng.below(IW_COUNT(bad))]});
    for (u32 k = 0; k < 4; k++) {
      V2 q = {bad[rng.below(IW_COUNT(bad))], bad[rng.below(IW_COUNT(bad))]};
      if (rng.below(2)) q = {rng.range(-2, 8), rng.range(-2, 8)};
      if (rng.below(3) == 0) g.cubic_to(q, {q.y, q.x}, {q.x * 0.5f, 1e-45f});
      else g.line_to(q);
    }
    u8 m[6 * 7];
    memset(m, 0xAB, sizeof m);
    FillLayer gl = {&g, {}, rng.below(2) ? FillRule::EvenOdd : FillRule::NonZero};
    gfx::fill_layers(Slice<const FillLayer>(&gl, 1), m, 6, 6, 6);
    for (u32 i = 36; i < 42; i++) EXPECT_EQ(m[i], 0xAB);
  }
  // Nothing to fill, or nowhere to fill it.
  u8 m[4] = {1, 2, 3, 4};
  Path empty;
  FillLayer el = {&empty};
  gfx::fill_layers(Slice<const FillLayer>(&el, 1), m, 2, 2, 2);
  EXPECT(m[0] == 0 && m[3] == 0);
  gfx::fill_layers(Slice<const FillLayer>(&l, 1), m, 0, 2, 2);
  gfx::fill_layers(Slice<const FillLayer>(), m, 2, 2, 2);
  EXPECT(m[0] == 0 && m[3] == 0);
}

// ---------------------------------------------------------------------------------------------
// SVG path data and shapes

// Path as text, one verb per token: "M10,20 L30,40 C1,2 3,4 5,6 Z".
String dump(const Path& p) {
  String s;
  u32 i = 0;
  for (Verb v : p.verbs) {
    u32 n = v == Verb::Move || v == Verb::Line ? 1 : v == Verb::Quad ? 2 : v == Verb::Cubic ? 3 : 0;
    if (s.len()) s.append(' ');
    s.append("MLQCZ"[(u32)v]);
    for (u32 k = 0; k < n && i < p.points.len; k++, i++) {
      if (k) s.append(' ');
      s.appendf("%g,%g", (f64)p.points[i].x, (f64)p.points[i].y);
    }
  }
  return s;
}

// Every subpath starts with a moveto and the point count matches the verbs.
bool well_formed(const Path& p) {
  u32 points = 0;
  bool open = false;
  for (Verb v : p.verbs) {
    if (v == Verb::Move) open = true;
    else if (!open) return false;
    if (v == Verb::Close) open = false;
    points += v == Verb::Move || v == Verb::Line ? 1 : v == Verb::Quad ? 2 : v == Verb::Cubic ? 3 : 0;
  }
  return points == p.points.len;
}

struct Parsed {
  Path p;
  bool ok;
  String text;
};
Parsed parse(Str d) {
  Parsed r;
  r.ok = gfx::svg_path(d, &r.p);
  r.text = dump(r.p);
  return r;
}

TEST(svg_path_commands) {
  struct Row {
    Str d;
    Str want;
  };
  const Row rows[] = {
      {"M10 20 L30 40 H50 V60 Z", "M10,20 L30,40 L50,40 L50,60 Z"},
      {"m10 20 l20 20 h20 v20 z m5 5 l1 1", "M10,20 L30,40 L50,40 L50,60 Z M15,25 L16,26"},
      {"M0 0 10 10 20 0", "M0,0 L10,10 L20,0"},     // coordinates after a moveto are linetos
      {"m1 1 10 10 20 0", "M1,1 L11,11 L31,11"},     // relative ones too
      {"M1.5.5L-1-2l1e-3,2E1", "M1.5,0.5 L-1,-2 L-0.999,18"},
      {"M0,0C1,2,3,4,5,6S9,10,11,12", "M0,0 C1,2 3,4 5,6 C7,8 9,10 11,12"},  // S reflects C's control
      {"M0 0Q1 2 3 4T5 6t1 1", "M0,0 Q1,2 3,4 Q5,6 5,6 Q5,6 6,7"},           // T reflects Q's control
      {"M0 0L1 1S2 2 3 3", "M0,0 L1,1 C1,1 2,2 3,3"},  // S after a line: the control is the current point
      {"M1 1L2 2ZL3 3", "M1,1 L2,2 Z M1,1 L3,3"},      // after Z a subpath starts at the closed one's start
      {"M1 1ZZm1 1", "M1,1 Z M2,2"},                    // a second Z closes nothing
      {"  M 1 , 2  L 3 , 4  ", "M1,2 L3,4"},
      {"", ""},
      {"M+1-.5e1", "M1,-5"},
  };
  for (const Row& r : rows) {
    Parsed p = parse(r.d);
    EXPECTF(p.ok && p.text.str() == r.want, "\"%.*s\": ok %d, got \"%s\", want \"%.*s\"", (int)r.d.len(), r.d.ptr,
            (int)p.ok, p.text.c_str(), (int)r.want.len(), r.want.ptr);
    EXPECT(well_formed(p.p));
  }
}

// Malformed data keeps the commands before the error (SVG error handling).
TEST(svg_path_errors_keep_prefix) {
  struct Row {
    Str d;
    Str want;
  };
  const Row rows[] = {
      {"L10 10", ""},                      // must start with a moveto
      {"10 10", ""},
      {"M10 10 L20", "M10,10"},            // incomplete command: dropped
      {"M10 10 Z 5 5", "M10,10 Z"},        // closepath takes no arguments
      {"M1e 5", ""},                       // an exponent needs digits
      {"M0 0 L1 1e", "M0,0"},
      {"M0 0 L1 1 #", "M0,0 L1,1"},
      {"M0 0 A5 5 0 2 0 9 9", "M0,0"},     // flags are 0 or 1
      {"M0 0 L1 1 L. 2", "M0,0 L1,1"},     // "." is not a number
      {"M,0 0", ""},                       // no comma after a command letter
      {"M0 0 L1e39 0", "M0,0"},            // not a finite float
      {"M0 0 X", "M0,0"},
  };
  for (const Row& r : rows) {
    Parsed p = parse(r.d);
    EXPECTF(!p.ok && p.text.str() == r.want, "\"%.*s\": ok %d, got \"%s\", want \"%.*s\"", (int)r.d.len(), r.d.ptr,
            (int)p.ok, p.text.c_str(), (int)r.want.len(), r.want.ptr);
  }
}

// Samples the cubics of p (after its moveto) at many t: for arc and shape checks.
template<typename F> void each_curve_point(const Path& p, F&& f) {
  V2 cur = {};
  u32 i = 0;
  for (Verb v : p.verbs) {
    if (v == Verb::Move || v == Verb::Line) {
      cur = p.points[i++];
      f(cur);
    } else if (v == Verb::Cubic) {
      V2 a = cur, b = p.points[i], c = p.points[i + 1], d = p.points[i + 2];
      for (u32 k = 1; k <= 16; k++) {
        f32 t = (f32)k / 16, mt = 1 - t;
        f(a * (mt * mt * mt) + b * (3 * mt * mt * t) + c * (3 * mt * t * t) + d * (t * t * t));
      }
      cur = d;
      i += 3;
    } else if (v == Verb::Quad) {
      cur = p.points[i + 1];
      i += 2;
    }
  }
}

TEST(svg_arc_flags_pick_the_four_arcs) {
  // From (0, 0) to (10, 10) with radius 10: centers (0, 10) or (10, 0), the 90 or the 270 degree
  // arc, clockwise (sweep 1) or counterclockwise on screen.
  struct Row {
    Str d;
    V2 center, mid;
  };
  const Row rows[] = {
      {"M0 0A10 10 0 0 1 10 10", {0, 10}, {7.0711f, 2.9289f}},
      {"M0 0A10 10 0 0 0 10 10", {10, 0}, {2.9289f, 7.0711f}},
      {"M0 0A10 10 0 1 1 10 10", {10, 0}, {17.0711f, -7.0711f}},
      {"M0 0A10 10 0 1 0 10 10", {0, 10}, {-7.0711f, 17.0711f}},
      {"M0 0a10 10 0 0110 10", {0, 10}, {7.0711f, 2.9289f}},  // flags run into the next number
  };
  for (const Row& r : rows) {
    Parsed p = parse(r.d);
    REQUIRE(p.ok);
    f32 worst = 0, nearest = 1e9f;
    each_curve_point(p.p, [&](V2 q) {
      worst = max(worst, fabsf(length(q - r.center) - 10));
      nearest = min(nearest, length(q - r.mid));
    });
    EXPECTF(worst < 0.01f && nearest < 0.05f, "\"%.*s\": off the circle by %g, %g from the expected midpoint",
            (int)r.d.len(), r.d.ptr, (f64)worst, (f64)nearest);
    EXPECT(p.p.points.last() == (V2{10, 10}));  // the end point is exact
  }
}

TEST(svg_arc_radii_rotation_and_degenerate_cases) {
  // Radii too small to reach the end scale up: a semicircle of radius 10 over the top.
  Parsed p = parse("M0 0A1 1 0 0 1 20 0");
  REQUIRE(p.ok);
  f32 worst = 0, top = 0;
  each_curve_point(p.p, [&](V2 q) {
    worst = max(worst, fabsf(length(q - V2{10, 0}) - 10));
    top = min(top, q.y);
  });
  EXPECT(worst < 0.01f);
  EXPECT_NEAR(top, -10, 0.01);
  EXPECT_EQ(p.p.verbs.len, 3);  // move + two 90 degree cubics

  // A rotated ellipse (rx 20, ry 10, 30 degrees) around the origin, a quarter from its x axis.
  f32 c30 = cosf(3.14159265f / 6), s30 = sinf(3.14159265f / 6);
  Path e;
  e.move_to({20 * c30, 20 * s30});
  gfx::svg_arc({20 * c30, 20 * s30}, 20, 10, 30, false, true, {-10 * s30, 10 * c30}, &e);
  worst = 0;
  each_curve_point(e, [&](V2 q) {
    f32 x = q.x * c30 + q.y * s30, y = -q.x * s30 + q.y * c30;  // back in the ellipse's frame
    worst = max(worst, fabsf(sqrtf(x * x / 400 + y * y / 100) - 1));
  });
  EXPECT(worst < 0.001f);

  EXPECT_EQ(parse("M5 5A5 5 0 0 1 5 5").text.str(), "M5,5");        // same end point: no arc
  EXPECT_EQ(parse("M0 0A0 5 0 0 1 20 0").text.str(), "M0,0 L20,0");  // zero radius: a line
  EXPECT_EQ(parse("M0 0A-10 -10 0 0 1 20 0").p.verbs.len, 3);        // negative radii count as positive
}

TEST(svg_shapes) {
  struct Row {
    Str want;
    void (*make)(Path*);
  };
  const Row rows[] = {
      {"M3,3 L21,3 L21,21 L3,21 Z", [](Path* p) { gfx::svg_rect(3, 3, 18, 18, -1, -1, p); }},
      {"M1,2 L3,4", [](Path* p) { gfx::svg_line(1, 2, 3, 4, p); }},
      {"M22,12 L16,12 L14,15", [](Path* p) { EXPECT(gfx::svg_polyline("22 12 16 12 14 15", false, p)); }},
      {"M15,9 L18,9 L18,11 Z", [](Path* p) { EXPECT(gfx::svg_polyline("15,9 18,9 18,11", true, p)); }},
      {"M1,2 L3,4", [](Path* p) { EXPECT(!gfx::svg_polyline("1 2 3 4 5", false, p)); }},  // odd count
      {"M1,2", [](Path* p) { EXPECT(!gfx::svg_polyline(" 1,2 x", false, p)); }},
      {"", [](Path* p) { gfx::svg_circle(5, 5, 0, p); }},  // r = 0 does not render
      {"", [](Path* p) { gfx::svg_rect(0, 0, 0, 5, 1, 1, p); }},
      {"", [](Path* p) { gfx::svg_ellipse(0, 0, -1, -1, p); }},  // both radii auto: 0
  };
  for (const Row& r : rows) {
    Path p;
    r.make(&p);
    String s = dump(p);
    EXPECTF(s.str() == r.want, "got \"%s\", want \"%.*s\"", s.c_str(), (int)r.want.len(), r.want.ptr);
  }

  // Rounded rect: edges and corner arcs, clockwise from the top edge; ry alone sets rx too.
  Path a, b;
  gfx::svg_rect(3, 3, 18, 18, 2, -1, &a);
  gfx::svg_rect(3, 3, 18, 18, -1, 2, &b);
  EXPECT_EQ(dump(a).str(), dump(b).str());
  String verbs;
  for (Verb v : a.verbs) verbs.append("MLQCZ"[(u32)v]);
  EXPECT_EQ(verbs.str(), "MLCLCLCLCZ");
  EXPECT(a.points[0] == (V2{5, 3}) && a.points[1] == (V2{19, 3}) && a.points[4] == (V2{21, 5}));
  // Radii clamp to half the size: a fully rounded side has no straight edge.
  Path c;
  gfx::svg_rect(0, 0, 10, 6, 9, 2, &c);
  verbs.clear();
  for (Verb v : c.verbs) verbs.append("MLQCZ"[(u32)v]);
  EXPECT_EQ(verbs.str(), "MCLCCLCZ");

  // Circles and ellipses: four cubics within 0.03% of the curve.
  Path e;
  gfx::svg_ellipse(12, 12, 9, 3, &e);
  f32 worst = 0;
  each_curve_point(e, [&](V2 q) { worst = max(worst, fabsf(sqrtf((q.x - 12) * (q.x - 12) / 81 + (q.y - 12) * (q.y - 12) / 9) - 1)); });
  EXPECT(worst < 0.0003f);
  EXPECT(e.points[0] == (V2{21, 12}) && e.verbs.len == 6);
}

// Untrusted path data: random bytes and mutated real paths, in exact-size heap copies so that a
// read past the end is an ASan error. Whatever parses must be well formed and safe to stroke and
// fill.
TEST(svg_path_fuzz) {
  Rng rng;
  rng.state = 31;
  const char alphabet[] = "MmLlHhVvCcSsQqTtAaZz0123456789.,-+eE \t\n";
  Path p, o;
  // icon_data wraps each SVG d attribute in an element tag and can prefix the
  // first element with '~'. Only the path payload belongs to the SVG grammar.
  Array<Str> paths;
  for (ui::IconId id = 1; id <= ui::kIconCount; ++id) {
    Str data = ui::icon_data::elements(id);
    for (usize i = 0; i < data.len();) {
      char tag = data[i++];
      if (tag != 'P' && tag != 'p') continue;
      usize start = i;
      while (i < data.len() && !ui::icon_data::is_tag(data[i])) ++i;
      Str path = sub(data, start, i - start);
      p.clear();
      REQUIRE(gfx::svg_path(path, &p) && p.verbs.len > 1 && well_formed(p));
      paths.push(path);
    }
  }
  REQUIRE(paths.len);
  u32 parsed = 0, drawn = 0;
  for (u32 t = 0; t < 4000; t++) {
    u32 n = rng.below(120);
    Str src = paths[rng.below(paths.len)];
    if (t % 3 == 0) n = (u32)min<usize>(src.len(), n + 8);
    char* d = (char*)heap_alloc(max(n, 1u));  // exact size: ASan sees reads past the end
    if (t % 3 == 0) {
      // A real icon path, mutated.
      memcpy(d, src.ptr, n);
      for (u32 k = rng.below(5); k > 0 && n; k--) {
        u32 at = rng.below(n);
        d[at] = rng.below(4) ? alphabet[rng.below(sizeof alphabet - 1)] : (char)rng.next();
      }
    } else {
      for (u32 i = 0; i < n; i++) d[i] = rng.below(6) ? alphabet[rng.below(sizeof alphabet - 1)] : (char)rng.next();
    }
    p.clear();
    parsed += gfx::svg_path(Str(d, n), &p);
    drawn += p.verbs.len > 1;
    EXPECT(well_formed(p));
    Path q;
    gfx::svg_polyline(Str(d, n), (t & 1) != 0, &q);
    EXPECT(well_formed(q));
    Str rest(d, n);
    f32 v;
    while (gfx::svg_number(&rest, &v)) EXPECT(__builtin_isfinite(v));
    heap_free(d);
    if (t % 8 == 0) {
      o.clear();
      gfx::stroke_path(p, {.width = 1.5f, .cap = (gfx::LineCap)(t % 3), .join = (gfx::LineJoin)(t / 3 % 3)}, 0.05f, &o);
      FillLayer l[2] = {{&o, {0.5f, 0, 0, 0.5f, 0, 0}}, {&p, {0.5f, 0, 0, 0.5f, 0, 0}, FillRule::EvenOdd}};
      u8 m[12 * 13];
      memset(m, 0xAB, sizeof m);
      gfx::fill_layers(Slice<const FillLayer>(l, 2), m, 12, 12, 12);
      for (u32 i = 144; i < sizeof m; i++) EXPECT_EQ(m[i], 0xAB);
    }
  }
  EXPECTF(parsed > 100 && drawn > 400, "%u inputs parsed without error, %u drew something", parsed, drawn);
  if (test::verbose()) printf("  %u original SVG paths, %u inputs parsed, %u had drawing verbs\n", paths.len, parsed, drawn);
}

TEST(svg_path_overflow_and_arc_nonfinite_inputs) {
  auto all_finite = [](const Path& p) {
    for (V2 pt : p.points)
      if (!__builtin_isfinite(pt.x) || !__builtin_isfinite(pt.y)) return false;
    return true;
  };
  // Relative coordinate overflow and smooth-curve reflections must fail cleanly without poisoning
  // Path::points or invoking UBSan in svg_arc.
  const Str bad[] = {
      "M3e38 0a1 1 0 013e38 0",
      "M3e38 0l3e38 0A1 1 0 0 1 0 0",
      "M3e38 0c0 0 3e38 0 3e38 0S0 0 0 0",
      "M0 0C0 0 0 0 3e38 0S0 0 0 0",
      "M0 0Q0 0 3e38 0T0 0",
      "M3e38 0h3e38",
      "M0 3e38v3e38",
      "M3e38 0m3e38 0",
      "M3e38 0q3e38 0 0 0",
  };
  for (Str d : bad) {
    Path p;
    EXPECTF(!gfx::svg_path(d, &p), "expected failure for \"%.*s\"", (int)d.len(), d.ptr);
    EXPECTF(well_formed(p) && all_finite(p), "non-finite or malformed path for \"%.*s\"", (int)d.len(), d.ptr);
  }
  // Overflowing relative command after Z must not append a stray move_to.
  {
    Path p;
    EXPECT(!gfx::svg_path("M3e38 0L0 0Zl3e38 0", &p));
    EXPECT(well_formed(p) && all_finite(p));
    EXPECT_EQ(p.verbs.len, 3u);
    if (p.verbs.len == 3) EXPECT(p.verbs[0] == Verb::Move && p.verbs[1] == Verb::Line && p.verbs[2] == Verb::Close);
  }
  // Direct svg_arc calls with non-finite endpoints must be no-ops (no (u32)NaN UBSan).
  const f32 inf = __builtin_huge_valf();
  const f32 nan = __builtin_nanf("");
  {
    Path p;
    gfx::svg_arc({inf, 0}, 1, 1, 0, false, true, {0, 0}, &p);
    gfx::svg_arc({0, 0}, 1, 1, 0, false, true, {inf, 0}, &p);
    gfx::svg_arc({nan, 0}, 1, 1, 0, false, true, {0, 0}, &p);
    gfx::svg_arc({0, 0}, 1, 1, 0, false, true, {0, nan}, &p);
    EXPECT_EQ(p.verbs.len, 0u);
    EXPECT_EQ(p.points.len, 0u);
  }
  // Finite inputs whose F.6.6 radius scaling exceeds 1e30 must fall back to line_to(p1) with finite points.
  {
    Path p;
    p.move_to({0, 0});
    gfx::svg_arc({0, 0}, 1e29f, 1e-45f, 0, false, true, {0, 1e20f}, &p);
    EXPECT(well_formed(p) && all_finite(p));
    EXPECT_EQ(p.verbs.len, 2u);
    EXPECT(p.verbs[1] == Verb::Line && p.points.last() == (V2{0, 1e20f}));
  }
  {
    Path p;
    p.move_to({-3e38f, -3e38f});
    gfx::svg_arc({-3e38f, -3e38f}, 1, 1, 0, false, true, {3e38f, 3e38f}, &p);
    EXPECT(well_formed(p) && all_finite(p));
    EXPECT_EQ(p.verbs.len, 2u);
    EXPECT(p.verbs[1] == Verb::Line && p.points.last() == (V2{3e38f, 3e38f}));
  }
}
// ---------------------------------------------------------------------------------------------
// Stroking

f64 stroke_area(Str d, gfx::StrokeStyle style, i32 size = 24, f32 tolerance = 0.001f, u8* out = nullptr) {
  Path p, o;
  gfx::svg_path(d, &p);
  gfx::stroke_path(p, style, tolerance, &o);
  Array<u8> m;
  m.resize((u32)(size * size));
  FillLayer l = {&o};
  gfx::fill_layers(Slice<const FillLayer>(&l, 1), m.data, size, size, size);
  if (out) memcpy(out, m.data, m.len);
  f64 sum = 0;
  for (u8 c : m) sum += c / 255.0;
  return sum;
}

TEST(stroke_caps_and_dots) {
  using gfx::LineCap;
  const f64 pi = 3.14159265358979;
  struct Row {
    Str d;
    gfx::StrokeStyle style;
    f64 area;
  };
  const Row rows[] = {
      {"M4 6H14", {.width = 2}, 20},
      {"M4 6H14", {.width = 2, .cap = LineCap::Square}, 24},
      {"M4 6H14", {.width = 2, .cap = LineCap::Round}, 20 + pi},
      {"M14 6H4", {.width = 2, .cap = LineCap::Round}, 20 + pi},
      {"M8 8Z", {.width = 4, .cap = LineCap::Round}, 4 * pi},     // zero-length subpaths: dots
      {"M8 8L8 8", {.width = 4, .cap = LineCap::Round}, 4 * pi},
      {"M8 8h0", {.width = 4, .cap = LineCap::Square}, 16},
      {"M8 8Z", {.width = 4}, 0},                                 // butt caps draw nothing
      {"M8 8", {.width = 4, .cap = LineCap::Round}, 0},           // a lone moveto draws nothing
      {"M8 8h.01", {.width = 2, .cap = LineCap::Round}, pi + 0.02},  // the set's dots
      {"M4 8H16H4", {.width = 2, .cap = LineCap::Round, .join = gfx::LineJoin::Round}, 24 + pi},  // there and back
  };
  for (const Row& r : rows) {
    f64 a = stroke_area(r.d, r.style);
    EXPECTF(fabs(a - r.area) < 0.01, "\"%.*s\": area %.4f, want %.4f", (int)r.d.len(), r.d.ptr, a, r.area);
  }
  // Pixel exact where the outline is on pixel edges.
  u8 m[24 * 24];
  stroke_area("M4 6H14", {.width = 2}, 24, 0.001f, m);
  u32 bad = 0;
  for (i32 y = 0; y < 24; y++)
    for (i32 x = 0; x < 24; x++) bad += m[y * 24 + x] != ((x >= 4 && x < 14 && (y == 5 || y == 6)) ? 255 : 0);
  EXPECT_EQ(bad, 0);
  stroke_area("M8 8Z", {.width = 4, .cap = LineCap::Square}, 24, 0.001f, m);
  bad = 0;
  for (i32 y = 0; y < 24; y++)
    for (i32 x = 0; x < 24; x++) bad += m[y * 24 + x] != ((x >= 6 && x < 10 && y >= 6 && y < 10) ? 255 : 0);
  EXPECT_EQ(bad, 0);
}

TEST(stroke_joins_and_miter_limit) {
  using gfx::LineJoin;
  const f64 pi = 3.14159265358979;
  struct Row {
    Str d;
    gfx::StrokeStyle style;
    f64 area;
  };
  const Row rows[] = {
      {"M4 4H14V14", {.width = 2}, 40},  // miter: the corner square is filled
      {"M4 4H14V14", {.width = 2, .join = LineJoin::Bevel}, 39.5},
      {"M4 4H14V14", {.width = 2, .join = LineJoin::Round}, 39 + pi / 4},
      {"M14 14V4H4", {.width = 2, .join = LineJoin::Round}, 39 + pi / 4},  // the other turn direction
      {"M4 4H14V14H4Z", {.width = 2}, 144 - 64},                          // closed: a square ring
      {"M4 4H14V14H4Z", {.width = 2, .join = LineJoin::Round}, 80 - 4 * (1 - pi / 4)},
      {"M4 4H14V14H4", {.width = 2}, 60},                                  // open: no fourth side, no join at the start
      {"M4 4L20 20M4 20L20 4", {.width = 2}, 2 * 2 * 16 * 1.41421356 - 4},  // crossing strokes unite
  };
  for (const Row& r : rows) {
    f64 a = stroke_area(r.d, r.style);
    EXPECTF(fabs(a - r.area) < 0.03, "\"%.*s\": area %.4f, want %.4f", (int)r.d.len(), r.d.ptr, a, r.area);
  }
  // A sharp turn: its miter is 18 widths long, so the limit decides between miter and bevel.
  Str sharp = "M2 10H20L2 12";
  f64 bevel = stroke_area(sharp, {.width = 2, .join = LineJoin::Bevel}, 40);
  f64 limited = stroke_area(sharp, {.width = 2, .miter_limit = 4}, 40);
  f64 mitered = stroke_area(sharp, {.width = 2, .miter_limit = 20}, 40);
  EXPECT_NEAR(limited, bevel, 0.001);
  EXPECT(mitered > bevel + 10);
}

TEST(stroke_leading_draw_and_invalid_miter_limit) {
  using gfx::LineJoin;
  // Paths starting with Line or Close without a leading Move must ignore verbs before the first Move.
  Path no_move, out;
  no_move.line_to({10, 0});
  gfx::stroke_path(no_move, {.width = 2}, 0.01f, &out);
  EXPECT_EQ(out.verbs.len, 0u);

  Path close_then_line;
  close_then_line.close();
  close_then_line.line_to({10, 0});
  out.clear();
  gfx::stroke_path(close_then_line, {.width = 2, .cap = gfx::LineCap::Round}, 0.01f, &out);
  EXPECT_EQ(out.verbs.len, 0u);

  // Negative or NaN miter_limit must bevel rather than squaring positive.
  Str sharp = "M2 10H20L2 12";
  f64 bevel = stroke_area(sharp, {.width = 2, .join = LineJoin::Bevel}, 40);
  EXPECT_NEAR(stroke_area(sharp, {.width = 2, .miter_limit = -20.0f}, 40), bevel, 0.001);
  EXPECT_NEAR(stroke_area(sharp, {.width = 2, .miter_limit = 0.5f}, 40), bevel, 0.001);
  EXPECT_NEAR(stroke_area(sharp, {.width = 2, .miter_limit = __builtin_nanf("")}, 40), bevel, 0.001);

  // +Inf / huge miter_limit on a near-180 reversal must stay bounded and finite.
  Path reversal;
  reversal.move_to({0, 0});
  reversal.line_to({100, 0});
  reversal.line_to({0, 0.05f});
  const f32 limits[] = {__builtin_inff(), 1e20f};
  for (f32 limit : limits) {
    out.clear();
    gfx::stroke_path(reversal, {.width = 2, .join = LineJoin::Miter, .miter_limit = limit}, 0.01f, &out);
    REQUIRE(out.points.len > 0);
    for (V2 pt : out.points) {
      EXPECT(__builtin_isfinite(pt.x) && __builtin_isfinite(pt.y));
      EXPECT(fabsf(pt.x) < 1000.0f && fabsf(pt.y) < 1000.0f);
    }
    out.clear();
    gfx::stroke_path(reversal, {.width = 1e16f, .join = LineJoin::Miter, .miter_limit = limit}, 1e13f, &out);
    for (V2 pt : out.points) {
      EXPECT(__builtin_isfinite(pt.x) && __builtin_isfinite(pt.y));
      EXPECT(fabsf(pt.x) < 1e18f && fabsf(pt.y) < 1e18f);
    }
  }
}

// Circles: the annulus area within the flattening tolerance.
TEST(stroke_curves) {
  const f64 pi = 3.14159265358979;
  Path p, o;
  gfx::svg_circle(12, 12, 8, &p);
  const f32 tolerances[] = {0.1f, 0.01f};
  for (f32 tol : tolerances) {
    o.clear();
    gfx::stroke_path(p, {.width = 2}, tol, &o);
    u8 m[24 * 24];
    FillLayer l = {&o};
    gfx::fill_layers(Slice<const FillLayer>(&l, 1), m, 24, 24, 24);
    f64 sum = 0;
    for (u8 c : m) sum += c / 255.0;
    EXPECTF(fabs(sum - 32 * pi) < 2 * pi * 9 * tol, "tolerance %g: area %.3f, want %.3f", (f64)tol, sum, 32 * pi);
  }
}

// Random polylines with round caps and joins: the stroke is exactly the set of points within half
// the width of the polyline. Grid samples farther than the tolerance from that boundary must be
// inside or outside accordingly. Every outline piece winds the same way (positive winding numbers
// with y down, counting downward edges left of the point), so pieces never cancel.
TEST(stroke_round_matches_distance_field) {
  Rng rng;
  rng.state = 21;
  u32 wrong = 0, samples = 0;
  i32 max_wind = 0, min_wind = 0;
  for (u32 t = 0; t < 120; t++) {
    V2 v[7];
    u32 n = 2 + rng.below(6);
    for (u32 i = 0; i < n; i++) v[i] = {rng.range(3, 21), rng.range(3, 21)};
    if (rng.below(4) == 0) v[n - 1] = v[n - 2];  // a zero-length last segment
    bool closed = rng.below(3) == 0;
    f32 hw = rng.range(0.3f, 3);
    Path p, o;
    p.move_to(v[0]);
    for (u32 i = 1; i < n; i++) p.line_to(v[i]);
    if (closed) p.close();
    constexpr f32 tol = 0.01f;
    gfx::stroke_path(p, {.width = 2 * hw, .cap = gfx::LineCap::Round, .join = gfx::LineJoin::Round}, tol, &o);
    Array<Seg> segs;
    add_segs(o, 0, &segs);
    for (u32 s = 0; s < 400; s++) {
      V2 q = {rng.range(0, 24), rng.range(0, 24)};
      f32 dist = 1e9f;
      for (u32 i = 0; i + 1 < n + (closed ? 1 : 0); i++) {
        V2 a = v[i], b = v[(i + 1) % n], ab = b - a;
        f32 len2 = dot(ab, ab);
        f32 u = len2 > 0 ? clamp(dot(q - a, ab) / len2, 0.0f, 1.0f) : 0;
        dist = min(dist, length(q - (a + ab * u)));
      }
      if (fabsf(dist - hw) < 2 * tol) continue;
      i32 wind = 0;
      for (const Seg& g : segs) {
        if ((g.a.y <= q.y) == (g.b.y <= q.y)) continue;
        f32 x = g.a.x + (q.y - g.a.y) * (g.b.x - g.a.x) / (g.b.y - g.a.y);
        if (x < q.x) wind += g.b.y > g.a.y ? 1 : -1;
      }
      max_wind = max(max_wind, wind);
      min_wind = min(min_wind, wind);
      samples++;
      if ((wind != 0) != (dist < hw)) wrong++;
    }
  }
  EXPECTF(wrong == 0, "%u of %u samples on the wrong side", wrong, samples);
  EXPECTF(min_wind == 0 && max_wind > 0, "winding numbers from %d to %d: outline pieces can cancel", min_wind, max_wind);
}

// Random curved paths and every style: outline pieces always wind the same way, and the stroke
// stays within reach of the path (half the width, the miter limit for miter joins).
TEST(stroke_random_paths_wind_one_way) {
  Rng rng;
  rng.state = 4;
  i32 max_wind = 0, min_wind = 0;
  for (u32 t = 0; t < 100; t++) {
    Path p, o;
    p.move_to({rng.range(2, 22), rng.range(2, 22)});
    for (u32 k = 0, n = 1 + rng.below(5); k < n; k++) {
      V2 a = {rng.range(2, 22), rng.range(2, 22)}, b = {rng.range(2, 22), rng.range(2, 22)},
         c = {rng.range(2, 22), rng.range(2, 22)};
      switch (rng.below(4)) {
        case 0: p.line_to(a); break;
        case 1: p.quad_to(a, b); break;
        case 2: p.cubic_to(a, b, c); break;
        default: p.close(); p.move_to(a); break;
      }
    }
    gfx::StrokeStyle style = {.width = rng.range(0.5f, 5), .cap = (gfx::LineCap)rng.below(3),
                              .join = (gfx::LineJoin)rng.below(3), .miter_limit = rng.range(1, 10)};
    gfx::stroke_path(p, style, 0.05f, &o);
    Reference r;
    FillLayer l = {&o};
    i32 err = compare_with_reference(Slice<const FillLayer>(&l, 1), 24, 24, &r, 64);
    max_wind = max(max_wind, r.max_wind);
    min_wind = min(min_wind, r.min_wind);
    EXPECTF(err <= 2, "path %u: the filled outline differs from the reference by %d", t, err);
  }
  EXPECTF(min_wind == 0 && max_wind > 0, "winding numbers from %d to %d", min_wind, max_wind);
}

// ---------------------------------------------------------------------------------------------
// inkwell icons

struct IconAtlas {
  text::GlyphAtlas a;
  explicit IconAtlas(i32 size) { text::atlas_init(&a, size); }
  ~IconAtlas() { text::atlas_destroy(&a); }
};

TEST(icons_decode_every_icon) {
  REQUIRE(ui::kIconCount > 200);
  u32 bad = 0;
  Path stroke, fill;
  for (ui::IconId id = 1; id <= ui::kIconCount; id++) {
    stroke.clear();
    fill.clear();
    bool ok = ui::icon_paths(id, &stroke, &fill);
    Rect r = gfx::bounds(stroke, {});
    bool sane = ok && stroke.verbs.len > 1 && well_formed(stroke) && well_formed(fill) && r.x0 >= 0 && r.y0 >= 0 &&
                r.x1 <= 24 && r.y1 <= 24;
    if (!sane) {
      bad++;
      Str name = ui::icon_name(id);
      test::fail(__FILE__, __LINE__, "icon %u (%.*s): ok %d, %u verbs, bounds [%g %g %g %g]", id, (int)name.len(),
                 name.ptr, (int)ok, stroke.verbs.len, (f64)r.x0, (f64)r.y0, (f64)r.x1, (f64)r.y1);
    }
  }
  EXPECT_EQ(bad, 0);
  EXPECT(!ui::icon_paths(ui::icons::None, &stroke, &fill));
  EXPECT(!ui::icon_paths(ui::kIconCount + 1, &stroke, &fill));
}

TEST(icons_names_and_aliases) {
  EXPECT_EQ(ui::icon_find("chevron-down"), ui::icons::ChevronDown);
  EXPECT_EQ(ui::icon_find("ChevronDown"), ui::icons::ChevronDown);
  EXPECT_EQ(ui::icon_find("loader-2"), ui::icons::LoaderCircle);  // previous names
  EXPECT_EQ(ui::icon_find("Loader2"), ui::icons::LoaderCircle);
  EXPECT_EQ(ui::icons::Loader2, ui::icons::LoaderCircle);
  EXPECT_EQ(ui::icon_find("MoreHorizontal"), ui::icons::Ellipsis);
  EXPECT_EQ(ui::icons::Trash2, ui::icons::Trash);
  EXPECT_EQ(ui::icons::CircleAlert, ui::icons::CircleExclamationPoint);
  EXPECT_EQ(ui::icon_find("chevron"), ui::icons::None);
  EXPECT_EQ(ui::icon_find(""), ui::icons::None);
  EXPECT_EQ(ui::icon_name(ui::icons::ChevronDown), "chevron-down");
  EXPECT(ui::icon_name(ui::icons::None).empty() && ui::icon_name(ui::kIconCount + 1).empty());
  u32 bad = 0;
  for (ui::IconId id = 1; id <= ui::kIconCount; id++) bad += ui::icon_find(ui::icon_name(id)) != id;
  EXPECT_EQ(bad, 0);
  // Ids follow the names' order.
  for (ui::IconId id = 2; id <= ui::kIconCount; id++) {
    Str a = ui::icon_name(id - 1), b = ui::icon_name(id);
    i32 c = memcmp(a.ptr, b.ptr, min(a.len(), b.len()));
    bad += c > 0 || (c == 0 && a.len() >= b.len());
  }
  EXPECT_EQ(bad, 0);
}

TEST(icons_bitmap_cache_and_atlas) {
  IconAtlas at(256);
  text::GlyphAtlas& a = at.a;
  text::GlyphBitmap b, c;
  // The arms run from x=5 to x=19; with 2-unit round caps the bitmap covers columns 2..13.
  REQUIRE(ui::icon_bitmap(&a, ui::icons::ChevronDown, 16, 2, 1, &b));
  EXPECT(b.ox == 2 && b.oy == 5 && b.w == 12 && b.h == 6);
  EXPECT_EQ(a.rasterized, 1);
  REQUIRE(ui::icon_bitmap(&a, ui::icons::ChevronDown, 16, 2, 1, &c));
  EXPECT(c.x == b.x && c.y == b.y && a.rasterized == 1);  // cached
  REQUIRE(ui::icon_bitmap(&a, ui::icons::ChevronDown, 8, 2, 2, &c));
  EXPECT(c.x == b.x && c.y == b.y && a.rasterized == 1);  // same device size, same bitmap
  REQUIRE(ui::icon_bitmap(&a, ui::icons::ChevronDown, 16, 1.5f, 1, &c));
  EXPECT_EQ(a.rasterized, 2);                             // another stroke width
  REQUIRE(ui::icon_bitmap(&a, ui::icons::ChevronDown, 16.25f, 2, 1, &c));
  EXPECT_EQ(a.rasterized, 3);                             // another 1/4 px size step

  // The texels are the icon rasterized directly, and the ring around them is zero.
  REQUIRE(ui::icon_bitmap(&a, ui::icons::Settings, 20, 2, 1.5f, &b));
  Array<u8> direct;
  direct.resize((u32)(b.w * b.h));
  ui::icon_raster(ui::icons::Settings, 30, 2, -(f32)b.ox, -(f32)b.oy, direct.data, b.w, b.h, b.w);
  u32 differ = 0, ring = 0, ink = 0;
  for (i32 y = max(b.y - 1, 0); y <= b.y + b.h; y++) {  // the ring is clipped at the atlas edges
    for (i32 x = max(b.x - 1, 0); x <= b.x + b.w; x++) {
      u8 t = a.pixels[y * a.size + x];
      bool inside = x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h;
      if (inside) {
        differ += t != direct[(u32)((y - b.y) * b.w + (x - b.x))];
        ink += t;
      } else {
        ring += t != 0;
      }
    }
  }
  EXPECT_EQ(differ, 0);
  EXPECT_EQ(ring, 0);
  EXPECT(ink > 0);
  EXPECT((unite(a.dirty, test_text::with_ring(b)) == a.dirty));  // the renderer uploads the dirty rect

  // Nothing to draw: no texels, no error.
  EXPECT(ui::icon_bitmap(&a, ui::icons::None, 16, 2, 1, &b) && b.w == 0);
  EXPECT(ui::icon_bitmap(&a, ui::kIconCount + 7, 16, 2, 1, &b) && b.w == 0);
  EXPECT(ui::icon_bitmap(&a, ui::icons::Check, 0, 2, 1, &b) && b.w == 0);
  EXPECT(ui::icon_bitmap(&a, ui::icons::Check, 400, 2, 1, &b) && b.w == 0);  // larger than the atlas

  // Space never runs out: the atlas grows (at its limit it evicts least recently used plots), so
  // every icon gets a bitmap, and the frame is flagged for a rebuild.
  u32 refused = 0;
  for (ui::IconId id = 1; id <= ui::kIconCount; id++) refused += !ui::icon_bitmap(&a, id, 48, 2, 1, &b) || b.w == 0;
  EXPECT_EQ(refused, 0);
  EXPECT(a.size > 256 && a.grows > 0 && a.redraw);

  // At the size limit, an icon whose plot was evicted is forgotten with its plot (atlas_remember)
  // and rasterized again, never drawn from texels that now belong to something else.
  text::GlyphAtlas s;
  text::atlas_init(&s, 256, 256);  // one plot, no growth
  text::atlas_begin_frame(&s);
  REQUIRE(ui::icon_bitmap(&s, ui::icons::ChevronDown, 16, 2, 1, &b));
  text::atlas_begin_frame(&s);
  u32 epoch = s.epoch;
  for (ui::IconId id = 1; id <= ui::kIconCount && s.epoch == epoch; id++) (void)ui::icon_bitmap(&s, id, 48, 2, 1, &c);
  REQUIRE(s.epoch != epoch && s.evictions > 0);
  u32 rasterized = s.rasterized;
  REQUIRE(ui::icon_bitmap(&s, ui::icons::ChevronDown, 16, 2, 1, &c));
  EXPECT_EQ(s.rasterized, rasterized + 1);
  direct.resize((u32)(c.w * c.h));
  ui::icon_raster(ui::icons::ChevronDown, 16, 2, -(f32)c.ox, -(f32)c.oy, direct.data, c.w, c.h, c.w);
  differ = 0;
  for (i32 y = 0; y < c.h; y++)
    for (i32 x = 0; x < c.w; x++) differ += s.pixels[(c.y + y) * s.size + c.x + x] != direct[(u32)(y * c.w + x)];
  EXPECT_EQ(differ, 0);
  text::atlas_destroy(&s);
}

// Fill utilities cover every element, each on its own with its open subpaths closed
// (SVG), and the coverage is the union with the stroke.
TEST(icons_fill_modes) {
  u8 no_stroke[16 * 16];
  ui::icon_raster(ui::icons::CirclePlus, 16, 0, 0, 0, no_stroke, 16, 16, 16);
  EXPECT_EQ(no_stroke[8 * 16 + 8], 46);
  EXPECT_EQ(no_stroke[0], 0);
  const f64 pi = 3.14159265358979;
  struct Row {
    ui::IconId id;
    ui::IconPaint paint;
    f64 area;
  };
  const Row rows[] = {
      {ui::icons::Circle, ui::IconPaint::Duotone, (34 + .18 * 7.5 * 7.5) * pi},
      {ui::icons::Circle, ui::IconPaint::Stroke, 34 * pi},
      {ui::icons::Circle, ui::IconPaint::Fill, 8.5 * 8.5 * pi},
      {ui::icons::Circle, ui::IconPaint::StrokeAndFill, 9.5 * 9.5 * pi},
      {ui::icons::ChevronDown, ui::IconPaint::Fill, 42},
      {ui::icons::CircleCheck, ui::IconPaint::Fill, 10.0 * 10.0 * pi},
  };
  u8 m[24 * 24];
  for (const Row& r : rows) {
    ui::icon_raster(r.id, 24, 2, 0, 0, m, 24, 24, 24, r.paint);
    f64 sum = 0;
    for (u8 c : m) sum += c / 255.0;
    Str name = ui::icon_name(r.id);
    EXPECTF(fabs(sum - r.area) < 0.3, "%.*s, paint %d: area %.3f, want %.3f", (int)name.len(), name.ptr, (int)r.paint, sum,
            r.area);
  }
  // Each paint has its own atlas entry; Fill ignores the stroke width.
  IconAtlas at(256);
  text::GlyphBitmap b;
  const ui::IconPaint modes[] = {ui::IconPaint::Stroke, ui::IconPaint::Fill, ui::IconPaint::StrokeAndFill,
                                 ui::IconPaint::Duotone};
  for (int pass = 0; pass < 2; ++pass) {
    for (auto paint : modes) REQUIRE(ui::icon_bitmap(&at.a, ui::icons::Circle, 16, 2, 1, &b, paint));
    EXPECT_EQ(at.a.rasterized, 4);
  }
  REQUIRE(ui::icon_bitmap(&at.a, ui::icons::Circle, 16, 1.5f, 1, &b, ui::IconPaint::Fill));
  EXPECT_EQ(at.a.rasterized, 4);
}
TEST(icons_public_fill_then_stroke) {
  IconAtlas at(128);
  gpu::Backend* be = gpu::create_cpu_backend(nullptr);
  be->resize({48, 24});
  auto texture = be->texture_create(128, 128, gpu::TexFormat::R8);
  gpu::DrawList dl;
  dl.reset();
  dl.clear = rgb(0);
  dl.damage.push({0, 0, 48, 24});
  Rect plain{0, 0, 24, 24}, explicit_fill{24, 0, 48, 24};
  ui::icon_draw(&dl, &at.a, texture, ui::icons::Circle, plain, rgb(0xff0000));
  ui::icon_draw(&dl, &at.a, texture, ui::icons::Circle, explicit_fill, rgb(0x0000ff), 1.75f, ui::IconPaint::Fill);
  ui::icon_draw(&dl, &at.a, texture, ui::icons::Circle, explicit_fill, rgb(0xff0000), 1.75f, ui::IconPaint::Stroke);
  be->texture_update(texture, at.a.dirty, at.a.pixels + at.a.dirty.y0 * 128 + at.a.dirty.x0, 128);
  be->render(dl);
  u8 rgba[48 * 24 * 4];
  REQUIRE(be->read_pixels({0, 0, 48, 24}, rgba));
  auto color = [&](int x, int y) {
    const u8* p = rgba + 4 * (y * 48 + x);
    return Color{p[0], p[1], p[2], p[3]};
  };
  EXPECT_EQ(color(12, 12), rgb(0x2e0000));
  EXPECT_EQ(color(36, 12), rgb(0x0000ff));
  EXPECT_EQ(color(36, 3), rgb(0xff0000));
  be->texture_destroy(texture);
  heap_delete(be);
}

// An icon drawn through the renderer: a glyph quad tinting atlas coverage, 1:1 at whole pixels.
TEST(icons_draw_with_the_cpu_renderer) {
  IconAtlas at(128);
  gpu::Backend* be = gpu::create_cpu_backend(nullptr);
  be->resize({40, 32});
  gpu::Texture tex = be->texture_create(128, 128, gpu::TexFormat::R8);
  gpu::DrawList dl;
  dl.reset();
  dl.clear = rgb(0x000000);
  dl.damage.push({0, 0, 40, 32});
  REQUIRE(ui::icon_draw(&dl, &at.a, tex, ui::icons::Search, {10.4f, 3.6f, 34.4f, 27.6f}, rgb(0xFFFFFF)));
  be->texture_update(tex, at.a.dirty, at.a.pixels + at.a.dirty.y0 * 128 + at.a.dirty.x0, 128);
  be->render(dl);
  Array<u8> px;
  px.resize(40 * 32 * 4);
  REQUIRE(be->read_pixels({0, 0, 40, 32}, px.data));
  u8 want[40 * 32];
  ui::icon_raster(ui::icons::Search, 24, 1.75f, 10, 4, want, 40, 32, 40);  // the box rounds to (10, 4)
  i32 worst = 0;
  for (u32 i = 0; i < 40 * 32; i++) worst = max(worst, abs(px[i * 4] - want[i]));
  EXPECT(worst <= 1);
  EXPECT(dl.quads.len == 1 && dl.quads[0].kind == gpu::QuadGlyph);
  be->texture_destroy(tex);
  heap_delete(be);
}

// Windows' caption glyphs: outlines in their em box, from the system's font where it is, vector
// stand-ins of the same shapes otherwise; the minimize bar one crisp device row.
TEST(icons_caption_glyphs) {
  Path p;
  EXPECT(!ui::icon_caption_path(ui::icons::X, &p));
  EXPECT(!ui::icon_caption_path(ui::icons::CaptionEnd_, &p));
  EXPECT_EQ(p.verbs.len, 0);
  constexpr i32 kSize = 40;
  u32 fonts = 0;
  for (ui::IconId id = ui::icons::CaptionMinimize; id < ui::icons::CaptionEnd_; id++) {
    p.clear();
    bool from_font = false;
    REQUIRE(ui::icon_caption_path(id, &p, &from_font));
    Rect r = gfx::bounds(p, {});
    EXPECT(p.verbs.len > 1 && well_formed(p));
    EXPECT(r.x0 >= -0.01f && r.y0 >= -0.01f && r.x1 <= 1.01f && r.y1 <= 1.01f && r.w() > 0.75f);
    fonts += from_font;
    // The stand-in covers what the font's glyph does (the system's fonts on Windows).
    Path s;
    u32 glyph = (id - ui::icons::CaptionMinimize) % 4;
    ui::caption_data::stand_in(glyph, id < ui::icons::Caption10Minimize, &s);
    u8 a[kSize * kSize] = {}, b[kSize * kSize] = {};
    FillLayer la = {&p, {kSize, 0, 0, kSize, 0, 0}};
    FillLayer lb = {&s, {kSize / 2048.0f, 0, 0, -kSize / 2048.0f, 0, kSize}};
    gfx::fill_layers({&la, 1}, a, kSize, kSize, kSize);
    gfx::fill_layers({&lb, 1}, b, kSize, kSize, kSize);
    u32 ink = 0, differ = 0;
    for (u32 i = 0; i < kSize * kSize; i++) {
      ink += a[i];
      differ += (u32)abs(a[i] - b[i]);
    }
    EXPECT(ink > 0);
    if (from_font) EXPECT(differ * 10 < ink);  // within 10% of the ink
  }
#if IW_OS_WINDOWS
  EXPECT(fonts == 8 || fonts == 4);  // Windows 11 ships both fonts, 10 Segoe MDL2 Assets only
#else
  EXPECT_EQ(fonts, 0u);  // no Windows system fonts: all eight glyphs use their stand-in
#endif

  // Minimize: whole device rows from the box's middle, as wide as the box (the system's at 100%
  // and 150%: one row; 200%: two).
  IconAtlas at(256);
  text::GlyphBitmap g;
  const f32 scales[] = {1, 1.5f, 2};
  const i32 rows[] = {1, 1, 2};
  for (u32 k = 0; k < 3; k++) {
    REQUIRE(ui::icon_bitmap(&at.a, ui::icons::CaptionMinimize, 10, 2, scales[k], &g));
    i32 device = (i32)(10 * scales[k]);
    EXPECT_EQ(g.oy, device / 2);
    EXPECT_EQ(g.ox, 0);
    EXPECT_EQ(g.w, device);
    EXPECT_EQ(g.h, rows[k]);
    u32 full = 0;
    for (i32 y = 0; y < g.h; y++)
      for (i32 x = 0; x < g.w; x++) full += at.a.pixels[(g.y + y) * at.a.size + g.x + x] == 255;
    EXPECT_EQ(full, (u32)(g.w * g.h));
  }
  // Cached by id and device size; the stroke width does not apply.
  u32 n = at.a.rasterized;
  REQUIRE(ui::icon_bitmap(&at.a, ui::icons::CaptionMinimize, 15, 1, 1, &g));
  EXPECT_EQ(at.a.rasterized, n);
  REQUIRE(ui::icon_bitmap(&at.a, ui::icons::CaptionClose, 10, 2, 1.5f, &g));
  EXPECT(g.w >= 14 && g.w <= 16 && g.h >= 14 && g.h <= 16);
  EXPECT_EQ(at.a.rasterized, n + 1);
}

// The element decoder takes the generated data only, but stays safe on anything.
TEST(icons_decoder_survives_garbage) {
  Rng rng;
  rng.state = 12;
  const char alphabet[] = "PORUIYGporuiygMmLlHhVvCcSsQqTtAaZz0123456789.,-+eE  \t";
  Path s, f;
  char buf[96];
  u32 decoded = 0;
  for (u32 t = 0; t < 3000; t++) {
    u32 n = rng.below(sizeof buf);
    if (t % 3 == 0) {
      // A real icon's data, mutated.
      Str d = ui::icon_data::elements(1 + rng.below(ui::kIconCount));
      n = (u32)min<usize>(d.len(), sizeof buf);
      memcpy(buf, d.ptr, n);
      for (u32 k = rng.below(4); k > 0 && n; k--) buf[rng.below(n)] = alphabet[rng.below(sizeof alphabet - 1)];
    } else {
      for (u32 i = 0; i < n; i++) buf[i] = rng.below(8) ? alphabet[rng.below(sizeof alphabet - 1)] : (char)rng.next();
    }
    s.clear();
    f.clear();
    decoded += ui::icon_data::decode(Str(buf, n), &s, &f, nullptr, t % 2 ? 1.0f : 0.0f);
    EXPECT(well_formed(s) && well_formed(f));
    if (t % 10 == 0) {  // and rasterizing what came out
      Path o;
      gfx::stroke_path(s, {.width = 2, .cap = gfx::LineCap::Round, .join = gfx::LineJoin::Round}, 0.1f, &o);
      FillLayer l[2] = {{&o, {0.5f, 0, 0, 0.5f, 0, 0}}, {&f, {0.5f, 0, 0, 0.5f, 0, 0}}};
      u8 m[12 * 13];
      memset(m, 0xAB, sizeof m);
      gfx::fill_layers(Slice<const FillLayer>(l, 2), m, 12, 12, 12);
      for (u32 i = 144; i < sizeof m; i++) EXPECT_EQ(m[i], 0xAB);
    }
  }
  EXPECT(decoded > 100);
}

// ---------------------------------------------------------------------------------------------
// Benchmarks: they run with every test run and print with -v; release numbers are the ones that
// count. Each item takes the fastest of several repetitions, which stays meaningful on a busy
// machine.

constexpr u32 kReps = IW_DEBUG ? 1 : 7;

// The fastest of kReps runs of f, ns.
template<typename F> u64 fastest(F&& f) {
  u64 best = ~0ull;
  for (u32 r = 0; r < kReps; r++) {
    u64 t = time_ns();
    f();
    best = min(best, time_ns() - t);
  }
  return best;
}

TEST(icons_bench_decode_and_memory) {
  Path s, f;
  usize verbs = 0, points = 0;
  u64 total = 0;
  for (ui::IconId id = 1; id <= ui::kIconCount; id++) {
    total += fastest([&] {
      s.clear();
      f.clear();
      ui::icon_paths(id, &s, &f);
    });
    verbs += s.verbs.len + f.verbs.len;
    points += s.points.len + f.points.len;
  }
  ui::icon_find("x");  // builds the name map
  if (test::verbose()) {
    printf("  decode: all %u icons in %.1f us, %.2f us per icon\n", ui::kIconCount, total * 1e-3,
           total * 1e-3 / ui::kIconCount);
    printf("  memory: %zu bytes of read-only icon data (elements, names, offsets), name map %zu bytes (on first "
           "lookup), all icons decoded %zu bytes (%zu verbs, %zu points; decoded on use, not kept)\n",
           ui::icon_data::static_bytes(), ui::icon_data::name_map_bytes(), verbs + points * sizeof(V2), verbs,
           points);
  }
}

TEST(icons_bench_raster) {
  const i32 sizes[] = {16, 24, 48};
  u8 buf[48 * 48];
  for (i32 size : sizes) {
    u64 total = 0, slowest = 0;
    ui::IconId slowest_id = 1;
    for (ui::IconId id = 1; id <= ui::kIconCount; id++) {
      u64 ns = fastest([&] { ui::icon_raster(id, (f32)size, 2, 0, 0, buf, size, size, size); });
      total += ns;
      if (ns > slowest) {
        slowest = ns;
        slowest_id = id;
      }
    }
    Str name = ui::icon_name(slowest_id);
    if (test::verbose())
      printf("  raster %2d px: %.2f us per icon (mean over %u icons), slowest %.*s %.2f us\n", size,
             total * 1e-3 / ui::kIconCount, ui::kIconCount, (int)name.len(), name.ptr, slowest * 1e-3);
  }
  // Through the atlas: rasterize, pack and cache every icon at 24 px, then hit the cache.
  IconAtlas at(1024);
  text::GlyphBitmap b;
  u64 first = fastest([&] {
    text::atlas_clear(&at.a);
    for (ui::IconId id = 1; id <= ui::kIconCount; id++) EXPECT(ui::icon_bitmap(&at.a, id, 24, 2, 1, &b));
  });
  u64 hit = fastest([&] {
    for (ui::IconId id = 1; id <= ui::kIconCount; id++) ui::icon_bitmap(&at.a, id, 24, 2, 1, &b);
  });
  if (test::verbose())
    printf("  icon_bitmap 24 px: %.2f us per icon on first use (rasterize and pack), %.0f ns per cache hit\n",
           first * 1e-3 / ui::kIconCount, (f64)hit / ui::kIconCount);
}
// Replaces the quads of a glyph outline with 16 lines each: both fillers then see the same
// polygon (they flatten curves differently).
Path polygonize(const Path& p) {
  Path out;
  V2 cur = {};
  u32 i = 0;
  for (Verb v : p.verbs) {
    switch (v) {
      case Verb::Move: out.move_to(cur = p.points[i++]); break;
      case Verb::Line: out.line_to(cur = p.points[i++]); break;
      case Verb::Quad:
        for (u32 k = 1; k <= 16; k++) {
          f32 t = (f32)k / 16, mt = 1 - t;
          out.line_to(cur * (mt * mt) + p.points[i] * (2 * mt * t) + p.points[i + 1] * (t * t));
        }
        cur = p.points[i + 1];
        i += 2;
        break;
      case Verb::Cubic: IW_PANIC("polygonize: TrueType outlines have no cubics");
      case Verb::Close: out.close(); break;
    }
  }
  return out;
}

// fill_path (glyphs) and fill_layers (exact) on the same glyph outlines: speed, and agreement
// within one level on the same polygon (glyph contours never overlap with mixed directions, so
// both are exact there).
TEST(icons_bench_glyph_fill) {
  test_text::LoadedFont lf(test_text::kSans);
  REQUIRE(lf.ok);
  struct Job {
    Path p, poly;
    gfx::Xform m;
    i32 w, h;
  };
  Array<Job> jobs;
  const f32 sizes[] = {13, 16, 24, 48};
  for (f32 px : sizes) {
    for (u32 c = 33; c < 127; c++) {
      Job j;
      if (!text::font_outline(lf.f, text::font_glyph(lf.f, c), &j.p) || !j.p.verbs.len) continue;
      f32 s = px / lf.f.upem;
      j.m = {s, 0, 0, -s, 0, 0};
      RectI r = rect_cover(gfx::bounds(j.p, j.m));
      j.m.e = -(f32)r.x0;
      j.m.f = -(f32)r.y0;
      j.w = r.w();
      j.h = r.h();
      j.poly = polygonize(j.p);
      jobs.push(move(j));
    }
  }
  Array<u8> a, b;
  a.resize(64 * 64);
  b.resize(64 * 64);
  i32 worst = 0;
  for (const Job& j : jobs) {
    gfx::fill_path(j.poly, j.m, a.data, j.w, j.h, j.w);
    FillLayer l = {&j.poly, j.m};
    gfx::fill_layers(Slice<const FillLayer>(&l, 1), b.data, j.w, j.h, j.w);
    for (i32 i = 0; i < j.w * j.h; i++) worst = max(worst, abs(a[(u32)i] - b[(u32)i]));
  }
  u64 best[2] = {};
  for (const Job& j : jobs) {
    best[0] += fastest([&] { gfx::fill_path(j.p, j.m, a.data, j.w, j.h, j.w); });
    FillLayer l = {&j.p, j.m};
    best[1] += fastest([&] { gfx::fill_layers(Slice<const FillLayer>(&l, 1), b.data, j.w, j.h, j.w); });
  }
  EXPECTF(worst <= 1, "fill_path and fill_layers differ by %d on glyphs", worst);
  if (test::verbose())
    printf("  glyphs (%u outlines, 13 to 48 px): fill_path %.2f us, fill_layers %.2f us per glyph; largest difference "
           "on the same polygons %d\n",
           jobs.len, best[0] / jobs.len * 1e-3, best[1] / jobs.len * 1e-3, worst);
}

// ---------------------------------------------------------------------------------------------
// The browser reference: inkwell icons rendered by headless Edge (tools/icons.ps1 -Reference)

struct RefImage {
  Str name;
  i32 size;
  Str direct;  // drawn at size: hex, size x size bytes, rows top down
  Str exact;   // drawn 16 times larger, averaged over 16 x 16 blocks
};
const RefImage kRefImages[] = {
#define IW_REF(name, size, direct, exact) {name, size, direct, exact},
#include "icons_ref.inc"
#undef IW_REF
};

IW_INLINE u32 hex_digit(char c) { return c <= '9' ? (u32)(c - '0') : (u32)(c - 'a' + 10); }

struct IconDiff {
  i32 max = 0;      // largest difference in coverage levels (0..255)
  f64 mean = 0;     // mean absolute difference over all pixels
  i32 x = 0, y = 0; // where the largest one is
  u32 over16 = 0;   // pixels off by more than 16 levels
};

// The icon and paint of a reference name: "circle", or "circle:fill" (drawn with fill="currentColor").
ui::IconId ref_icon(Str name, ui::IconPaint* paint) {
  *paint = ends_with(name, ":fill") ? ui::IconPaint::StrokeAndFill : ui::IconPaint::Duotone;
  return ui::icon_find(*paint == ui::IconPaint::Duotone ? name : sub(name, 0, name.len() - 5));
}

// icon_raster against a browser rendering of the same icon at size x size.
IconDiff compare_icon(ui::IconId id, i32 size, Str alpha, ui::IconPaint paint = ui::IconPaint::Duotone) {
  IconDiff d;
  u8 m[64 * 64];
  IW_CHECK(size <= 64 && alpha.len() == (usize)(2 * size * size));
  ui::icon_raster(id, (f32)size, 1.75f, 0, 0, m, size, size, size, paint);
  u64 sum = 0;
  for (i32 i = 0; i < size * size; i++) {
    i32 want = (i32)(hex_digit(alpha[2 * i]) << 4 | hex_digit(alpha[2 * i + 1]));
    i32 e = abs(m[i] - want);
    sum += (u64)e;
    d.over16 += e > 16;
    if (e > d.max) {
      d.max = e;
      d.x = i % size;
      d.y = i / size;
    }
  }
  d.mean = (f64)sum / (size * size);
  return d;
}

// Against the exact images (the browser's geometry with near-exact coverage) icons must match
// closely. Against the direct ones the differences are Chrome's: 4 x 4 supersampling for small
// paths (coverage in steps of 1/16) and curves flattened about 1/8 px inside, so the bounds are
// looser and only guard against gross errors.
TEST(icons_match_browser_reference) {
  f64 worst_mean[2] = {}, sum_mean[2] = {};
  i32 worst_max[2] = {};
  for (const RefImage& r : kRefImages) {
    ui::IconPaint paint;
    ui::IconId id = ref_icon(r.name, &paint);
    REQUIRE(id != ui::icons::None);
    IconDiff d[2] = {compare_icon(id, r.size, r.exact, paint), compare_icon(id, r.size, r.direct, paint)};
    for (u32 k = 0; k < 2; k++) {
      worst_mean[k] = max(worst_mean[k], d[k].mean);
      worst_max[k] = max(worst_max[k], d[k].max);
      sum_mean[k] += d[k].mean;
    }
    EXPECTF(d[0].mean < 1.5 && d[0].max <= 20, "%.*s at %d px: exact mean %.2f, max %d at (%d, %d)", (int)r.name.len(),
            r.name.ptr, r.size, d[0].mean, d[0].max, d[0].x, d[0].y);
    EXPECTF(d[1].mean < 10 && d[1].max <= 128, "%.*s at %d px: direct mean %.2f, max %d at (%d, %d)", (int)r.name.len(),
            r.name.ptr, r.size, d[1].mean, d[1].max, d[1].x, d[1].y);
    if (test::verbose())
      printf("  %-28.*s %2d px: exact: mean %.2f, max %3d at (%2d, %2d) | direct: mean %.2f, max %3d\n", (int)r.name.len(),
             r.name.ptr, r.size, d[0].mean, d[0].max, d[0].x, d[0].y, d[1].mean, d[1].max);
  }
  u32 n = (u32)IW_COUNT(kRefImages);
  EXPECT(sum_mean[0] / n < 0.5);
  EXPECT(sum_mean[1] / n < 4);
  if (test::verbose()) {
    printf("  %u images, exact: mean %.2f, worst mean %.2f, worst max %d | direct: mean %.2f, worst mean %.2f, worst max %d\n", n,
           sum_mean[0] / n, worst_mean[0], worst_max[0], sum_mean[1] / n, worst_mean[1], worst_max[1]);
  }
}

// Every listed icon at 16, 20, 24 and 32 px when tools/icons.ps1 -Reference has left
// build/icons/reference.txt (not committed): the same bounds, and with -v a summary per size and
// the icons that differ most. Run from the repository root (build.bat and build.sh do).
TEST(icons_browser_report) {
  Array<u8> file;
  if (!file_read("build/icons/reference.txt", &file)) {
    return test::skip("build/icons/reference.txt not found: run tools/icons.ps1 -Reference");
  }
  struct Row {
    Str name;
    i32 size;
    IconDiff exact, direct;
  };
  Array<Row> rows;
  Str text((const char*)file.data, file.len);
  usize at = 0;
  while (at < text.len()) {
    isize nl = find(text, '\n', at);
    Str line = sub(text, at, (nl < 0 ? text.len() : (usize)nl) - at);
    at = nl < 0 ? text.len() : (usize)nl + 1;
    if (line.empty() || line[0] == '#') continue;
    Str parts[4];
    u32 np = 0;
    for (usize i = 0, start = 0; i <= line.len() && np < 4; i++) {
      if (i == line.len() || line[i] == ' ') {
        parts[np++] = sub(line, start, i - start);
        start = i + 1;
      }
    }
    REQUIRE(np == 4);
    Row r = {parts[0], 0};
    for (char c : parts[1]) r.size = c >= '0' && c <= '9' && r.size < 1000 ? r.size * 10 + (c - '0') : -1;
    ui::IconPaint paint;
    ui::IconId id = ref_icon(r.name, &paint);
    REQUIRE(id != ui::icons::None && r.size > 0 && r.size <= 64);
    r.direct = compare_icon(id, r.size, parts[2], paint);
    r.exact = compare_icon(id, r.size, parts[3], paint);
    EXPECTF(r.exact.mean < 1.5 && r.exact.max <= 24, "%.*s at %d px: exact mean %.2f, max %d", (int)r.name.len(),
            r.name.ptr, r.size, r.exact.mean, r.exact.max);
    rows.push(r);
  }
  if (!test::verbose()) return;
  const i32 sizes[] = {16, 20, 24, 32};
  for (i32 size : sizes) {
    f64 mean[2] = {};
    i32 worst[2] = {};
    u32 n = 0, over2 = 0;
    for (const Row& r : rows) {
      if (r.size != size) continue;
      n++;
      mean[0] += r.exact.mean;
      mean[1] += r.direct.mean;
      worst[0] = max(worst[0], r.exact.max);
      worst[1] = max(worst[1], r.direct.max);
      over2 += r.direct.mean >= 2;
    }
    if (n)
      printf("  %2d px, %u icons: exact mean %.2f, max %d | direct mean %.2f, max %d, %u icons with a mean of 2 or more\n",
             size, n, mean[0] / n, worst[0], mean[1] / n, worst[1], over2);
  }
  // The largest single-pixel differences from Chrome's direct images, and where the exact images
  // stand there.
  for (u32 k = 0; k < 4 && k < rows.len; k++) {
    u32 w = k;
    for (u32 i = k + 1; i < rows.len; i++)
      if (rows[i].direct.max > rows[w].direct.max) w = i;
    swap(rows[k], rows[w]);
    const Row& r = rows[k];
    printf("  direct worst %u: %.*s at %d px: max %d at (%d, %d), mean %.2f | exact mean %.2f, max %d\n", k + 1,
           (int)r.name.len(), r.name.ptr, r.size, r.direct.max, r.direct.x, r.direct.y, r.direct.mean, r.exact.mean,
           r.exact.max);
  }
  // The icons that differ most from the exact images.
  for (u32 k = 0; k < 8 && k < rows.len; k++) {
    u32 w = k;
    for (u32 i = k + 1; i < rows.len; i++)
      if (rows[i].exact.mean > rows[w].exact.mean) w = i;
    swap(rows[k], rows[w]);
    const Row& r = rows[k];
    printf("  worst %u: %.*s at %d px: exact mean %.2f, max %d at (%d, %d) | direct mean %.2f, max %d\n", k + 1,
           (int)r.name.len(), r.name.ptr, r.size, r.exact.mean, r.exact.max, r.exact.x, r.exact.y, r.direct.mean,
           r.direct.max);
  }
}

}  // namespace iw::test_icons