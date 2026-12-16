// ui paint: draw list emission, paint order, clips, damage, hit testing, overlay scrollbars.
#include "test.h"
#include "ui/anim.h"
#include "ui/cascade.h"  // style generations (sweeps)
#include "ui/events.h"
#include "ui/layout.h"
#include "platform/platform_util.h"
#include "ui/paint.h"
#include "ui/paint_px_internal.h"
#include "ui/pointer_hit_internal.h"
#include "ui/testing.h"
#include "ui/transient_labels_internal.h"
#include "gpu_canvas.h"

#include <stdio.h>
#include <stdlib.h>

// Process arguments outside main (benchmarks print with -v only; the runner keeps argv to itself).
#if IW_OS_WINDOWS
extern "C" __declspec(dllimport) char* __stdcall GetCommandLineA(void);
#elif IW_OS_MACOS
extern "C" int* _NSGetArgc(void);
extern "C" char*** _NSGetArgv(void);
#endif

namespace iw::ui::test_paint {

bool verbose() {
  static int v = -1;
  if (v >= 0) return v != 0;
  v = 0;
#if IW_OS_LINUX
  if (FILE* f = fopen("/proc/self/cmdline", "rb")) {
    char buf[4096];
    usize n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    for (usize i = 0; i < n; i += strlen(buf + i) + 1)
      if (strcmp(buf + i, "-v") == 0) v = 1;
  }
#elif IW_OS_WINDOWS
  const char* cl = GetCommandLineA();
  for (const char* p = cl; (p = strstr(p, "-v")) != nullptr; p += 2)
    if ((p == cl || p[-1] == ' ') && (p[2] == 0 || p[2] == ' ')) v = 1;
#elif IW_OS_MACOS
  int argc = *_NSGetArgc();
  char** argv = *_NSGetArgv();
  for (int i = 1; i < argc; i++)
    if (strcmp(argv[i], "-v") == 0) v = 1;
#endif
  return v != 0;
}

// A test document: elements and their styles in fixed storage (append_child keeps pointers).
struct Doc {
  Element* els;
  Style* styles;
  u32 n = 0, cap;
  Document doc;
  gpu::DrawList dl;
  PaintContext ctx;

  explicit Doc(u32 capacity = 64, V2 viewport = {200, 100}, f32 scale = 1) : cap(capacity) {
    els = (Element*)heap_alloc(sizeof(Element) * cap);
    styles = (Style*)heap_alloc(sizeof(Style) * cap);
    doc.viewport = viewport;
    doc.scale = scale;
    ctx.now = 1'000'000'000;
  }
  ~Doc() {
    paint_shutdown(&doc);
    for (u32 i = 0; i < n; i++) els[i].~Element();
    heap_free(els);
    heap_free(styles);
  }
  Doc(const Doc&) = delete;
  Doc& operator=(const Doc&) = delete;

  // A new element at rect r (relative to the parent's border box), style s. Null parent: the root.
  Element* add(Element* parent, Rect r, const Style& s = {}) {
    IW_CHECK(n < cap);
    Style* st = IW_NEW(&styles[n]) Style(s);
    Element* el = IW_NEW(&els[n]) Element();
    n++;
    el->style = st;
    el->rect = r;
    if (parent) append_child(parent, el);
    else doc.root = el;
    return el;
  }
  Style& style(Element* el) { return *const_cast<Style*>(el->style); }
  PaintStats paint() { return ui::paint(&doc, &dl, ctx); }
};

Style bg(u32 hex) {
  Style s = {};
  s.background = rgb(hex);
  return s;
}

// The quads of a paint, compared field by field.
const gpu::Quad* find_quad(const gpu::DrawList& dl, Color c) {
  for (const gpu::Quad& q : dl.quads)
    if (q.color == c) return &q;
  return nullptr;
}
i32 quad_index(const gpu::DrawList& dl, Color c) {
  for (u32 i = 0; i < dl.quads.len; i++)
    if (dl.quads[i].color == c) return (i32)i;
  return -1;
}
Rect quad_rect(const gpu::Quad& q) { return {q.x0, q.y0, q.x1, q.y1}; }

Style bordered(u32 bg_hex, f32 w, Color c, f32 radius = 0) {
  Style s = bg(bg_hex);
  for (f32& v : s.layout.border) v = w;
  for (Color& v : s.border_color) v = c;
  for (f32& v : s.radius) v = radius;
  return s;
}

// Offscreen CPU raster of a paint (the backend semantics every GPU backend matches).
struct Shot {
  gpu::Backend* b;
  i32 w, h;
  Array<u8> px;
  Shot(i32 w_, i32 h_) : b(gpu::create_cpu_backend(nullptr)), w(w_), h(h_) {
    b->resize({w, h});
    px.resize((u32)(w * h * 4));
  }
  ~Shot() { heap_delete(b); }
  Shot(const Shot&) = delete;
  Shot& operator=(const Shot&) = delete;
  void render(const gpu::DrawList& dl) {
    b->render(dl);
    IW_CHECK(b->read_pixels({0, 0, w, h}, px.data));
  }
  Color at(i32 x, i32 y) const {
    const u8* p = &px[(u32)((y * w + x) * 4)];
    return {p[0], p[1], p[2], p[3]};
  }
  void scrollbar_evidence(const char* path) {
    if (!getenv("IW_SCROLLBAR_PAINT_EVIDENCE")) return;
    Arena arena;
    auto png = platform::util::png_encode_rgba(arena, px.data, w, h, (usize)w * 4);
    FILE* file = fopen(path, "wb");
    EXPECT(file);
    if (file) {
      EXPECT_EQ(fwrite(png.data, 1, png.len, file), (usize)png.len);
      fclose(file);
    }
    arena_destroy(arena);
  }
};

TEST(ui_paint_ordinary_cache_growth) {
  Doc d(257);
  Element* parent = d.add(nullptr, {0, 0, 10, 10});
  // Keep each parent below the child-index threshold, and the draw list empty.
  Element* branch = parent;
  for (u32 n = 1; n <= 257; ++n) {
    Element* el = n == 1 ? parent : d.add(branch, {0, 0, 10, 10});
    if (n % 16 == 0) branch = el;
    if (n != 32 && n != 33 && n != 256 && n != 257) continue;
    mark_dirty(el, DirtyPaint);
    paint_invalidate(&d.doc);
    u64 before = heap_alloc_count();
    d.paint();
    u64 allocs = heap_alloc_count() - before;
    if (test::verbose() && (n == 33 || n == 257))
      printf("  %u -> %u ordinary caches: %llu allocations\n", n - 1, n, (unsigned long long)allocs);
    REQUIRE(el->paint_cache && !el->paint_cache->scrolled);
    if (n == 33) EXPECT_EQ(allocs, 0u);
    if (n == 257) EXPECT(allocs > 0);  // the next ordinary chunk really was needed
  }
}

TEST(ui_paint_menu_prepares_cache_growth_outside_paint) {
  Doc d(132);
  Element* root = d.add(nullptr, {0, 0, 10, 10});
  Element* branch = root;
  u32 painted = 0;
  for (u32 n = 1; n <= 132; ++n) {
    Element* el = n == 1 ? root : d.add(branch, {0, 0, 10, 10});
    if (n % 16 == 0) branch = el;
    if (n != 60 && n != 68 && n != 132) continue;
    mark_dirty(el, DirtyPaint);
    paint_invalidate(&d.doc);
    u64 reserve = heap_alloc_count();
    paint_detail::reserve_menu_slots(&d.doc, n - painted);
    painted = n;
    u64 before = heap_alloc_count();
    EXPECT_EQ(before - reserve, 1u);
    d.paint();
    u64 allocs = heap_alloc_count() - before;
    REQUIRE(el->paint_cache);
    if (n != 60) EXPECT_EQ(allocs, 0u);
  }
}

TEST(ui_paint_document_releases_unused_menu_reservation) {
  HeapUse before = heap_use();
  {
    Document doc;
    paint_prepare_menu(&doc, 132);
    REQUIRE(doc.paint_state);
  }
  HeapUse after = heap_use();
  if (after.exact) EXPECT_EQ(after.live, before.live);
}

enum class PositionedTablePart { Cell, Row, Group, TableContext };

void check_positioned_table_edge(PositionedTablePart part) {
  Doc d(10, {160, 80});
  auto node = [&](Element* parent, Str classes) {
    Element* el = d.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* root = node(nullptr, "bg-white p-2");
  node(root, "absolute top-2 left-2 w-8 h-2 bg-[#667788]");
  bool table_context = part == PositionedTablePart::TableContext;
  Element* table = node(root, table_context ? Str{"relative z-0 table table-fixed w-32 border-collapse"}
                                           : Str{"table table-fixed w-32 border-collapse"});
  Element* group = node(table, part == PositionedTablePart::Group ? Str{"relative table-row-group"} : "table-row-group");
  Element* row = node(group, part == PositionedTablePart::Row ? Str{"relative table-row"} : "table-row");
  Element* left = node(row, part == PositionedTablePart::Cell
                                ? Str{"relative table-cell w-12 h-8 bg-[#dbeafe] border-r-4 border-[#154f75]"}
                                : "table-cell w-12 h-8 bg-[#dbeafe] border-r-4 border-[#154f75]");
  Element* anchor = node(left, "relative w-0 h-0");
  node(anchor, "absolute z-10 top-0 left-10 w-6 h-2 bg-[#551177]");
  node(left, "w-4 h-2 bg-[#884422]");
  node(row, part == PositionedTablePart::Cell ? Str{"relative table-cell bg-[#ecfccb] border-l-2 border-[#d97706]"}
                                              : "table-cell bg-[#ecfccb] border-l-2 border-[#d97706]");
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  Shot image(160, 80);
  image.render(d.dl);
  EXPECT_EQ(image.at(53, 18), rgb(0xdbeafe));
  EXPECT_EQ(image.at(58, 18), rgb(0xecfccb));
  for (i32 x = 54; x < 58; ++x) EXPECT_EQ(image.at(x, 18), rgb(0x154f75));
  EXPECT_EQ(image.at(56, 12), rgb(0x551177));  // positioned content still covers the edge
  EXPECT_EQ(image.at(62, 12), rgb(0x551177));  // and the neighboring cell
  EXPECT_EQ(image.at(12, 12), rgb(0x884422));  // in-flow content of the positioned part stays above the earlier layer
  EXPECT_EQ(image.at(32, 12), rgb(table_context ? 0xdbeafe : 0x667788));  // the table context is above the earlier layer
  layout_release_tree(root);
  for (u32 i = 0; i < d.n; ++i) style_release(&d.els[i]);
}

enum class DepartingTablePart { Column, Row };

static void check_departing_table_part(DepartingTablePart part) {
  bool column = part == DepartingTablePart::Column;
  Doc d(8, {128, 96});
  auto node = [&](Element* parent, Str classes) {
    Element* el = d.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* root = node(nullptr, "relative bg-white w-[128px] h-[96px]");
  Element* table = node(root, "table table-fixed w-[80px] border-collapse");
  Element* target = nullptr;
  if (column) target = node(node(table, "table-column-group"), "table-column border-r-[12px] border-[#cc2200]");
  Element* row = node(table, column ? Str("table-row") : Str("table-row border-4 border-[#cc2200] bg-[#dbeafe]"));
  if (!column) target = row;
  node(row, column ? Str("table-cell h-[24px] bg-[#dbeafe] border-r-2 border-[#154f75]") : Str("table-cell h-[24px]"));
  Shot image(128, 96);
  auto frame = [&] {
    resolve_styles(&d.doc);
    layout(&d.doc, {});
    paint_invalidate(&d.doc);
    d.paint();
    image.render(d.dl);
  };
  frame();
  EXPECT_EQ(image.at(79, 12), rgb(0xcc2200));
  target->classes = column ? Str("absolute left-[96px] top-[50px] table-column border-r-[12px] border-[#cc2200]")
                           : Str("absolute left-[12px] top-[50px] w-[48px] h-[20px] table-row border-4 border-[#cc2200] bg-[#dbeafe]");
  mark_dirty(target, DirtyStyle);
  frame();
  if (column) {
    EXPECT_EQ(image.at(79, 12), rgb(0x154f75));
    EXPECT_EQ(image.at(75, 12), rgb(0xdbeafe));
  } else {
    EXPECT_EQ(image.at(14, 60), rgb(0xcc2200));
    EXPECT_EQ(image.at(18, 60), rgb(0xdbeafe));
    EXPECT_EQ(image.at(79, 12), rgb(0xffffff));
  }
  layout_release_tree(root);
  for (u32 i = 0; i < d.n; i++) style_release(&d.els[i]);
}

TEST(ui_paint_table_departing_column) { check_departing_table_part(DepartingTablePart::Column); }
TEST(ui_paint_table_departing_row) { check_departing_table_part(DepartingTablePart::Row); }

TEST(ui_paint_table_storage_gate) {
  Doc d(1001, {100, 100});
  Element* root = d.add(nullptr, {0, 0, 100, 100});
  Attr attr{"id", "ordinary"};
  for (u32 i = 0; i < 1000; ++i) {
    f32 x = (f32)(i % 50), y = (f32)(i / 50);
    auto* box = d.add(root, {x, y, x + 1, y + 1}, bg(0x113355));
    box->set_attrs({&attr, 1});
  }
  iw_test_table_layout_paths = 0;
  iw_test_table_paint_walks = 0;
  d.paint();
  EXPECT_EQ(iw_test_table_layout_paths, 0u);
  REQUIRE(find_quad(d.dl, rgb(0x113355)));
  d.style(root->first).background = rgb(0x227744);
  mark_dirty(root->first, DirtyPaint);
  iw_test_table_layout_paths = 0;
  d.paint();
  EXPECT_EQ(iw_test_table_layout_paths, 0u);
  REQUIRE(find_quad(d.dl, rgb(0x227744)));
  // A grid appearing after an ordinary first paint switches the walk on this frame.
  EXPECT_EQ(iw_test_table_paint_walks, 0u);
  d.style(root->first).layout.display = Display::Table;
  mark_dirty(root->first, DirtyPaint);
  d.paint();
  EXPECT_EQ(iw_test_table_paint_walks, 1u);
  REQUIRE(find_quad(d.dl, rgb(0x227744)));
  d.style(root->first).layout.display = Display::Block;
  paint_invalidate(&d.doc);
  iw_test_table_layout_paths = 0;
  iw_test_table_paint_walks = 0;
  d.paint();
  EXPECT_EQ(iw_test_table_layout_paths, 0u);
  EXPECT_EQ(iw_test_table_paint_walks, 0u);
}

TEST(ui_paint_table_anonymous_collapsed_runs) {
  Doc d(18, {100, 88});
  auto node = [&](Element* parent, Str classes) {
    Element* el = d.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* host = node(nullptr, "p-2 bg-white border-collapse");
  auto cells = [&](Element* parent, bool reversed) {
    node(parent, reversed ? Str{"table-cell w-8 h-4 border-r-2 border-[#0000ff]"}
                          : Str{"table-cell w-8 h-4 border-r-[6px] border-[#ff0000]"});
    node(parent, reversed ? Str{"table-cell w-8 border-l-[6px] border-[#ff0000]"}
                          : Str{"table-cell w-8 border-l-2 border-[#0000ff]"});
  };
  cells(node(node(host, "table"), "table-row"), false);
  cells(host, false);
  node(host, "h-2");
  cells(host, true);
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  iw_test_table_layout_paths = 0;
  d.paint();
  EXPECT(iw_test_table_layout_paths > 0);
  Shot image(100, 88);
  image.render(d.dl);
  int first = 0, second = 0, red = 0;
  for (int x = 8; x < 72; x++) {
    Color ref = image.at(x, 12);
    red += ref == rgb(0xff0000);
    first += image.at(x, 28) != ref;
    second += image.at(x, 52) != ref;
  }
  EXPECT_EQ(red, 6);
  EXPECT_EQ(first, 0);
  EXPECT_EQ(second, 0);
  host->classes = "p-2 bg-white border-separate";
  mark_dirty(host, DirtyStyle);
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  image.render(d.dl);
  EXPECT_EQ(image.at(40, 28), rgb(0x0000ff));
  EXPECT_EQ(image.at(39, 52), rgb(0x0000ff));
  layout_release_tree(host);
  for (u32 i = 0; i < d.n; ++i) style_release(&d.els[i]);
}

enum class AnonymousCase { Perimeter, Order, Center };
static void check_anonymous_grid(AnonymousCase which) {
  Shot control(80, 64), actual(80, 64);
  for (int anon = 0; anon <= 1; ++anon) {
    Doc d(12, {80, 64});
    auto node = [&](Element* parent, Str classes) {
      Element* el = d.add(parent, {});
      el->style = nullptr;
      el->classes = classes;
      return el;
    };
    Element* root = node(nullptr, "bg-white border-collapse");
    Element* host = node(root, which == AnonymousCase::Center ? Str{"block p-0 border-0 h-12 w-20"} : Str{"p-2"});
    if (which == AnonymousCase::Center) host->tag = Tag::Button;
    auto row = [&](Element* parent, bool later) {
      node(parent, which == AnonymousCase::Perimeter ? Str{"table-cell w-8 h-4 border-[6px] border-[#ff0000]"}
                                                     : Str{"table-cell w-8 h-4 border-r-[6px] border-[#ff0000]"});
      node(parent, later ? Str{"table-cell w-8 border-l-[8px] border-[#0000ff]"} : Str{"table-cell w-8"});
    };
    Element* sequence = which == AnonymousCase::Order ? node(host, "contents") : host;
    row(anon ? sequence : node(sequence, "table"), false);
    if (which == AnonymousCase::Order) row(node(sequence, "table mt-[-16px]"), true);
    resolve_styles(&d.doc);
    layout(&d.doc, {});
    d.paint();
    (anon ? actual : control).render(d.dl);
    layout_release_tree(root);
    for (u32 i = 0; i < d.n; ++i) style_release(&d.els[i]);
  }
  u32 changed = 0, red = 0, blue = 0;
  for (int y = 0; y < 64; ++y) for (int x = 0; x < 80; ++x) {
    Color c = control.at(x, y);
    changed += c != actual.at(x, y);
    red += c == rgb(0xff0000);
    blue += c == rgb(0x0000ff);
  }
  EXPECT(which == AnonymousCase::Order ? blue > 0 : red > 0);
  if (which == AnonymousCase::Center) {
    EXPECT_EQ(control.at(31, 20), rgb(0xff0000));
    EXPECT(control.at(31, 4) != rgb(0xff0000));
  }
  EXPECT_EQ(changed, 0u);
}
TEST(ui_paint_table_anonymous_perimeter) { check_anonymous_grid(AnonymousCase::Perimeter); }
TEST(ui_paint_table_anonymous_order) { check_anonymous_grid(AnonymousCase::Order); }
TEST(ui_paint_table_anonymous_center) { check_anonymous_grid(AnonymousCase::Center); }

struct GridEdgeDoc : Doc {
  using Doc::Doc;
  Element* box(Element* parent, Str classes) {
    Element* el = add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  }
  void resolve() {
    resolve_styles(&doc);
    layout(&doc, {});
  }
  ~GridEdgeDoc() {
    layout_release_tree(doc.root);
    for (u32 i = 0; i < n; ++i) style_release(&els[i]);
  }
};

static void check_anonymous_recolor_partial(Str wrapper = {}, int offset = 0) {
  GridEdgeDoc d(3, {96, 64});
  Element* host = d.box(nullptr, "bg-white p-2 border-collapse");
  if (wrapper.len()) host = d.box(host, wrapper);
  Element* cell = d.box(host, "table-cell w-8 h-4 border-l-[6px] border-[#ff0000]");
  d.resolve();
  d.paint();
  Shot image(96, 64), full(96, 64);
  image.render(d.dl);
  for (int x = 8 + offset; x <= 9 + offset; ++x) EXPECT_EQ(image.at(x, 12), rgb(0xff0000));
  paint_damage(&d.doc, {8.f + offset, 12, 9.f + offset, 13});
  d.paint();
  image.render(d.dl);
  EXPECT_EQ(image.at(8 + offset, 12), rgb(0xff0000));
  cell->classes = "table-cell w-8 h-4 border-l-[6px] border-[#0000ff]";
  mark_dirty(cell, DirtyStyle);
  d.resolve();
  d.paint();
  image.render(d.dl);
  paint_invalidate(&d.doc);
  d.paint();
  full.render(d.dl);
  for (int x = 8 + offset; x <= 9 + offset; ++x) {
    if (verbose()) printf("  perimeter (%d,12): partial red=%u blue=%u; full blue=%u\n",
                          x, image.at(x, 12).r, image.at(x, 12).b, full.at(x, 12).b);
    EXPECT_EQ(full.at(x, 12), rgb(0x0000ff));
    EXPECT_EQ(image.at(x, 12), full.at(x, 12));
  }
}
TEST(ui_paint_table_anonymous_recolor_partial) { check_anonymous_recolor_partial(); }
TEST(ui_paint_table_anonymous_isolated_recolor_partial) { check_anonymous_recolor_partial("contents isolate"); }
TEST(ui_paint_table_anonymous_translated_recolor_partial) {
  check_anonymous_recolor_partial("contents translate-x-10", 40);
}

TEST(ui_paint_table_anonymous_culled_layer) {
  GridEdgeDoc d(4, {96, 64});
  Element* host = d.box(nullptr, "bg-white p-2 border-collapse");
  Element* outer = d.box(host, "contents");
  outer->set_offset({40, 0});
  d.box(d.box(outer, "contents isolate"), "table-cell w-8 h-4 border-l-[6px] border-[#ff0000]");
  d.resolve();
  d.paint();
  Shot image(96, 64);
  image.render(d.dl);
  EXPECT_EQ(image.at(8, 12), rgb(0xffffff));
  EXPECT_EQ(image.at(48, 12), rgb(0xff0000));
  paint_damage(&d.doc, {8, 12, 9, 13});
  PaintStats partial = d.paint();
  EXPECT(!partial.full);
  REQUIRE(d.dl.damage.len == 1 && d.dl.damage[0].x1 < 48);
  image.render(d.dl);
  Color c = image.at(8, 12);
  if (verbose()) printf("  partial (8,12): #%02x%02x%02x, %llu damaged px\n", c.r, c.g, c.b,
                        (unsigned long long)partial.damage_px);
  EXPECT_EQ(c, rgb(0xffffff));
  EXPECT_EQ(image.at(48, 12), rgb(0xff0000));
}

static void check_anonymous_clipped_route(Str hidden) {
  GridEdgeDoc d(4, {96, 64});
  Element* host = d.box(nullptr, "bg-white p-2 border-collapse");
  Element* outer = d.box(host, "contents");
  outer->set_offset({40, 0});
  Element* inner = d.box(outer, hidden);
  d.box(inner, "table-cell w-8 h-4 border-l-[6px] border-[#ff0000]");
  d.resolve();
  d.paint();
  Shot image(96, 64), full(96, 64);
  image.render(d.dl);
  EXPECT_EQ(image.at(8, 12), rgb(0xffffff));
  EXPECT_EQ(image.at(48, 12), rgb(0xffffff));

  paint_damage(&d.doc, {8, 12, 9, 13});
  PaintStats partial = d.paint();
  EXPECT(!partial.full);
  REQUIRE(d.dl.damage.len == 1 && d.dl.damage[0].x1 < 48);
  image.render(d.dl);
  paint_invalidate(&d.doc);
  d.paint();
  full.render(d.dl);
  u32 changed = 0;
  for (int y = 0; y < image.h; ++y) for (int x = 0; x < image.w; ++x)
    changed += image.at(x, y) != full.at(x, y);
  Color c = image.at(8, 12);
  if (verbose()) printf("  clipped partial (8,12): #%02x%02x%02x, %u pixels differ from full\n",
                        c.r, c.g, c.b, changed);
  EXPECT_EQ(c, rgb(0xffffff));
  EXPECT_EQ(changed, 0u);

  inner->classes = "contents isolate";
  mark_dirty(inner, DirtyStyle);
  d.resolve();
  d.paint();
  full.render(d.dl);
  EXPECT_EQ(full.at(8, 12), rgb(0xffffff));
  EXPECT_EQ(full.at(48, 12), rgb(0xff0000));
}
TEST(ui_paint_table_anonymous_clipped_layer) { check_anonymous_clipped_route("contents isolate sr-only"); }
TEST(ui_paint_table_anonymous_clipped_contents) { check_anonymous_clipped_route("contents sr-only"); }

static void check_anonymous_group_opacity(bool on_host) {
  GridEdgeDoc d(4, {96, 64});
  Element* root = d.box(nullptr, "bg-white");
  Element* host = d.box(root, on_host ? Str{"p-2 border-collapse opacity-50"} : Str{"p-2 border-collapse"});
  Element* parent = on_host ? host : d.box(host, "contents opacity-50");
  d.box(parent, "table-cell w-8 h-4 bg-[#ff0000] border-[6px] border-[#0000ff]");
  d.resolve();
  d.paint();
  Shot image(96, 64);
  image.render(d.dl);
  Color c = image.at(11, 11);
  if (verbose()) printf("  %s opacity (11,11): #%02x%02x%02x\n", on_host ? "host" : "contents", c.r, c.g, c.b);
  EXPECT_EQ(c, rgb(0x7f7fff));
  EXPECT_EQ(image.at(20, 17), rgb(0xff7f7f));
}
TEST(ui_paint_table_anonymous_contents_opacity) { check_anonymous_group_opacity(false); }
TEST(ui_paint_table_anonymous_host_opacity) { check_anonymous_group_opacity(true); }

TEST(ui_paint_table_anonymous_isolated_order) {
  Shot control(80, 64), actual(80, 64);
  for (int anon = 0; anon <= 1; ++anon) {
    GridEdgeDoc d(10, {80, 64});
    Element* host = d.box(nullptr, "bg-white p-2 border-collapse");
    Element* wrapper = d.box(host, "contents isolate");
    Element* first = d.box(wrapper, "table mb-[-16px]");
    d.box(first, "table-cell w-8 h-4 border-r-[6px] border-[#ff0000]");
    d.box(first, "table-cell w-8");
    Element* later = anon ? wrapper : d.box(wrapper, "table");
    d.box(later, "table-cell w-8 h-4");
    d.box(later, "table-cell w-8 border-l-[8px] border-[#0000ff]");
    d.resolve();
    EXPECT(wrapper->style->isolate);
    d.paint();
    (anon ? actual : control).render(d.dl);
  }
  if (verbose()) printf("  overlap (39,12): actual red=%u blue=%u; control blue=%u\n",
                        actual.at(39, 12).r, actual.at(39, 12).b, control.at(39, 12).b);
  EXPECT_EQ(control.at(39, 12), rgb(0x0000ff));
  EXPECT_EQ(actual.at(39, 12), control.at(39, 12));
  EXPECT_EQ(memcmp(actual.px.data, control.px.data, actual.px.len), 0);
}

TEST(ui_paint_table_anonymous_split_wrapper) {
  GridEdgeDoc d(4, {80, 64});
  Element* host = d.box(nullptr, "bg-white p-2 border-collapse");
  d.box(host, "table-cell w-8 h-4 border-r-[6px] border-[#ff0000]");
  d.box(d.box(host, "contents opacity-0"), "table-cell w-8");
  d.resolve();
  d.paint();
  Shot image(80, 64);
  image.render(d.dl);
  EXPECT_EQ(image.at(39, 12), rgb(0xff0000));
}

static void check_anonymous_anchor_depth(bool isolated) {
  constexpr u32 depths[] = {8, 32, 128};
  for (u32 depth : depths) {
    GridEdgeDoc d(depth + 2, {80, 64});
    Element* parent = d.box(nullptr, "bg-white p-2 border-collapse");
    for (u32 i = 0; i < depth; ++i) parent = d.box(parent, isolated ? Str{"contents isolate"} : Str{"contents"});
    Element* cell = d.box(parent, "table-cell w-8 h-4 border-l-[6px] border-[#ff0000]");
    iw_test_run_route_build_steps = 0;
    d.resolve();
    u32 built = iw_test_run_route_build_steps;
    d.paint();
    paint_damage(&d.doc, {8, 12, 10, 13});
    iw_test_run_anchor_steps = 0;
    d.paint();
    EXPECT(find_quad(d.dl, rgb(0xff0000)));
    if (verbose()) printf("  %s depth %u: %u layout ascents, %u paint route steps\n",
                          isolated ? "isolated" : "plain", depth, built, iw_test_run_anchor_steps);
    EXPECT_EQ(built, depth);
    EXPECT(iw_test_run_anchor_steps > 0);
    EXPECT(iw_test_run_anchor_steps <= 2 * depth + 2);
    if (isolated) {
      cell->classes = "block w-8 h-4 bg-[#334455]";
      mark_dirty(cell, DirtyStyle);
      d.resolve();
      iw_test_run_anchor_steps = 0;
      d.paint();
      EXPECT(find_quad(d.dl, rgb(0x334455)));
      EXPECT_EQ(iw_test_run_anchor_steps, 0u);
    }
  }
}

TEST(ui_paint_table_anonymous_anchor_depth) { check_anonymous_anchor_depth(false); }
TEST(ui_paint_table_anonymous_isolated_anchor_depth) { check_anonymous_anchor_depth(true); }

TEST(ui_paint_table_positioned_cell_edge) { check_positioned_table_edge(PositionedTablePart::Cell); }
TEST(ui_paint_table_positioned_row_edge) { check_positioned_table_edge(PositionedTablePart::Row); }
TEST(ui_paint_table_positioned_group_edge) { check_positioned_table_edge(PositionedTablePart::Group); }
TEST(ui_paint_table_context_edge) { check_positioned_table_edge(PositionedTablePart::TableContext); }

TEST(ui_paint_table_caption_outside_grid) {
  Doc d(4, {120, 100});
  auto node = [&](Element* parent, Str classes) {
    Element* el = d.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* root = node(nullptr, "bg-white");
  Element* table = node(root, "table w-[100px] h-[60px] border-2 border-[#123456] bg-[#abcdef]");
  Element* cap = node(table, "table-caption caption-bottom w-[40px] h-[10px] ml-2");
  Element* sibling = node(root, "h-1");
  Shot image(120, 100);
  for (int pass = 0; pass < 2; ++pass) {
    bool below = pass == 0;
    if (!below) {
      cap->classes = "table-caption caption-top w-[40px] h-[10px] ml-2";
      mark_dirty(cap, DirtyStyle);
    }
    resolve_styles(&d.doc);
    layout(&d.doc, {});
    d.paint();
    image.render(d.dl);
    EXPECT_EQ(cap->rect, rect_xywh(8, below ? 60.f : 0.f, 40, 10));
    EXPECT_EQ(sibling->rect.y0, 70.f);
    EXPECT_EQ(image.at(0, below ? 65 : 5), rgb(0xffffff));
    EXPECT_EQ(image.at(50, below ? 59 : 10), rgb(0x123456));
    EXPECT_EQ(image.at(50, 30), rgb(0xabcdef));
  }
  layout_release_tree(root);
  for (u32 i = 0; i < d.n; i++) style_release(&d.els[i]);
}

TEST(ui_paint_table_shared_edge) {
  Doc d(9, {160, 80});
  auto node = [&](Element* parent, Str classes) {
    Element* el = d.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* root = node(nullptr, "bg-white p-2");
  Element* wrapper = node(root, "");
  Element* table = node(wrapper, "table table-fixed w-32 border-collapse");
  Element* first = node(table, "table-row");
  Element* left = node(first, "table-cell w-12 h-8 bg-[#dbeafe] border-r-[6px] border-[#154f75]");
  node(first, "table-cell bg-[#ecfccb] border-l-2 border-[#d97706]");
  Element* second = node(table, "table-row");
  node(second, "table-cell w-20 h-6 bg-[#bfdbfe]");
  node(second, "table-cell bg-[#d9f99d]");
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  Shot image(160, 80);
  image.render(d.dl);
  EXPECT_EQ(image.at(52, 18), rgb(0xdbeafe));
  EXPECT_EQ(image.at(53, 18), rgb(0x154f75));
  EXPECT_EQ(image.at(58, 18), rgb(0x154f75));
  EXPECT_EQ(image.at(59, 18), rgb(0xecfccb));
  EXPECT_EQ(image.at(56, 48), rgb(0xd9f99d));
  // A full paint while hidden cannot reclassify the clean descendants.
  const Style* shown = wrapper->style;
  Style hidden = *shown;
  hidden.layout.display = Display::None;
  wrapper->style = &hidden;
  mark_dirty(wrapper, DirtyPaint);
  paint_invalidate(&d.doc);
  d.paint();
  image.render(d.dl);
  EXPECT_EQ(image.at(53, 18), rgb(0xffffff));
  wrapper->style = shown;
  mark_dirty(wrapper, DirtyPaint);
  d.paint();
  image.render(d.dl);
  EXPECT_EQ(image.at(53, 18), rgb(0x154f75));
  left->classes = "table-cell w-12 h-8 bg-[#dbeafe] border-r-[6px] border-dashed border-[#154f75]";
  mark_dirty(left, DirtyStyle);
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  image.render(d.dl);
  u32 ink = 0, gaps = 0;
  for (i32 y = 8; y < 40; ++y) {
    Color pixel = image.at(55, y);
    ink += pixel == rgb(0x154f75);
    gaps += pixel == rgb(0xdbeafe);
  }
  EXPECT(ink && gaps);
  layout_release_tree(root);
  for (u32 i = 0; i < d.n; i++) style_release(&d.els[i]);
}

TEST(ui_paint_table_row_border_stops_at_rowspan) {
  Doc d(8, {128, 64});
  auto node = [&](Element* parent, Str classes) {
    Element* el = d.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* table = node(nullptr, "table table-fixed w-32 border-collapse bg-white");
  Element* first = node(table, "table-row h-8 border-b-4 border-[#154f75]");
  Element* left = node(first, "table-cell w-16 bg-[#dbeafe]");
  Attr span{"rowspan", "2"};
  left->set_attrs({&span, 1});
  node(first, "table-cell");
  node(node(table, "table-row h-8"), "table-cell");
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  Shot image(128, 64);
  image.render(d.dl);
  for (i32 y = 30; y < 34; ++y) {
    EXPECT_EQ(image.at(32, y), rgb(0xdbeafe));
    EXPECT_EQ(image.at(96, y), rgb(0x154f75));
  }
  layout_release_tree(table);
  for (u32 i = 0; i < d.n; i++) style_release(&d.els[i]);
}

TEST(ui_paint_table_collapsed_style_winner) {
  Doc d(4, {96, 32});
  auto node = [&](Element* parent, Str classes) {
    Element* el = d.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* table = node(nullptr, "table table-fixed w-24 border-collapse");
  Element* row = node(table, "table-row");
  // Only the table's border-collapse controls this grid, not the cell's value.
  Element* left = node(row, "table-cell border-separate w-12 h-8 border-r-4 border-dotted border-[#ff0000]");
  node(row, "table-cell border-l-4 border-solid border-[#0000ff]");
  auto winner = [&]() {
    resolve_styles(&d.doc);
    layout(&d.doc, {});
    const TableBorders* borders = table->table_borders();
    if (!borders || borders->segments.len != 1) return Color{};
    const TableEdge& edge = borders->segments[0].edge;
    return edge.owner->style->border_color[edge.side];
  };
  EXPECT_EQ(winner(), rgb(0x0000ff));
  left->classes = "table-cell border-separate w-12 h-8 border-r-4 border-double border-[#ff0000]";
  mark_dirty(left, DirtyStyle);
  EXPECT_EQ(winner(), rgb(0xff0000));
  layout_release_tree(table);
  for (u32 i = 0; i < d.n; i++) style_release(&d.els[i]);
}

static void check_protruding_edge_damage(bool anonymous) {
  Doc d(6, {160, 80});
  auto node = [&](Element* parent, Str classes) {
    Element* el = d.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* root = node(nullptr, "bg-white pl-5");
  Element* table = node(root, anonymous ? Str{"block w-[100px] h-16 p-0 border-0 border-collapse"}
                                        : Str{"table table-fixed w-[100px] border-collapse"});
  if (anonymous) table->tag = Tag::Button;
  node(node(table, "table-row"), anonymous ? Str{"table-cell w-[97px] h-4 border-l-2 border-r-4"}
                                          : Str{"table-cell h-4 border-l-2 border-r-4"});
  Element* later = node(node(table, "table-row"),
                        "table-cell h-4 border-l-[10px] border-r-[12px] border-[#154f75]");
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  Shot image(160, 80);
  d.paint();
  image.render(d.dl);
  const int y = anonymous ? 40 : 24;
  const Color full = image.at(16, y);
  EXPECT_EQ(full, rgb(0x154f75));
  paint_damage(&d.doc, {16, (f32)y, 17, (f32)y + 1});
  d.paint();
  REQUIRE_EQ(d.dl.damage.len, 1u);
  EXPECT(d.dl.damage[0].x1 < table->rect.x0);
  image.render(d.dl);
  EXPECT_EQ(image.at(16, y), full);
  auto change = [&](Str classes) {
    later->classes = classes;
    mark_dirty(later, DirtyStyle);
    resolve_styles(&d.doc);
    layout(&d.doc, {});
    d.paint();
    image.render(d.dl);
  };
  change("table-cell h-4 border-l-[10px] border-r-[12px] border-[#cc4400]");
  EXPECT_EQ(image.at(16, y), rgb(0xcc4400));
  EXPECT_EQ(image.at(123, y), rgb(0xcc4400));
  change("table-cell h-4 border-l-2 border-r-4 border-[#cc4400]");
  EXPECT_EQ(image.at(16, y), rgb(0xffffff));
  EXPECT_EQ(image.at(123, y), rgb(0xffffff));
  layout_release_tree(root);
  for (u32 i = 0; i < d.n; ++i) style_release(&d.els[i]);
}

TEST(ui_paint_table_protruding_edge_damage) { check_protruding_edge_damage(false); }
TEST(ui_paint_table_anonymous_centered_edge_damage) { check_protruding_edge_damage(true); }

static void check_table_damage_range(bool rtl, bool anonymous = false) {
  constexpr u32 n = 32;
  Doc d(2 + n * (n + 1), {640, 640});
  auto node = [&](Element* parent, Str classes) {
    Element* el = d.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* root = node(nullptr, "p-2");
  Element* table = node(root, anonymous ? Str{"block h-[610px] p-0 border-0 border-collapse"}
                                        : Str{"table table-fixed w-[514px] border-collapse"});
  if (anonymous) table->tag = Tag::Button;
  Attr dir{"dir", "rtl"};
  if (rtl) table->set_attrs({&dir, 1});
  for (u32 r = 0; r < n; ++r) {
    Element* row = node(table, "table-row");
    for (u32 c = 0; c < n; ++c)
      node(row, anonymous ? Str{"table-cell w-4 h-4 border-2 border-[#154f75]"}
                          : rtl && c == 0 ? Str{"table-cell w-16 h-4 border-2 border-[#154f75]"}
                              : Str{"table-cell h-4 border-2 border-[#154f75]"});
  }
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  const Color ink = rgb(0x154f75);
  Array<Rect> full;
  for (const auto& q : d.dl.quads)
    if (q.color == ink) full.push(quad_rect(q));
  EXPECT_EQ(full.len, 2 * n * (n + 1));
  if (anonymous) {
    f32 top = 640;
    for (Rect q : full) top = min(top, q.y0);
    EXPECT_EQ(top, 56.f);  // 8px host padding plus (610 - 514) / 2
  }
  if (rtl) {
    // Sample two distant vertical edges using their actual nonuniform physical positions.
    const f32 targets[] = {137, 393};
    for (f32 target : targets) {
      for (Rect q : full)
        if (q.w() <= 2 && q.h() > 5 && q.x0 >= target && q.x0 < target + 20) {
          f32 x = q.x0, y = (q.y0 + q.y1) * 0.5f;
          paint_damage(&d.doc, {x, y, x + 1, y + 1});
          break;
        }
    }
  } else {
    paint_damage(&d.doc, {137, 82, 138, 83});
    paint_damage(&d.doc, {393, 402, 394, 403});
  }
  iw_test_table_segment_visits = 0;
  d.paint();
  Array<Rect> expected, actual;
  for (Rect r : full)
    for (RectI a : d.dl.damage)
      if (!intersect(r, Rect{(f32)a.x0, (f32)a.y0, (f32)a.x1, (f32)a.y1}).empty()) {
        expected.push(r);
        break;
      }
  for (const auto& q : d.dl.quads)
    if (q.color == ink) actual.push(quad_rect(q));
  if (verbose()) printf("  table damage: %u visits, %u emitted, %u expected of %u\n",
                        iw_test_table_segment_visits, actual.len, expected.len, full.len);
  EXPECT(expected.len >= 2 && expected.len <= 8);
  EXPECT(iw_test_table_segment_visits <= 256);
  EXPECT_EQ(actual.len, expected.len);
  for (u32 i = 0; i < min(actual.len, expected.len); ++i) EXPECT_EQ(actual[i], expected[i]);
  layout_release_tree(root);
  for (u32 i = 0; i < d.n; i++) style_release(&d.els[i]);
}

TEST(ui_paint_table_damage_range) { check_table_damage_range(false); }
TEST(ui_paint_table_damage_range_rtl) { check_table_damage_range(true); }
TEST(ui_paint_table_anonymous_centered_damage_range) { check_table_damage_range(false, true); }

TEST(ui_paint_table_damage_background_and_sparse_edge) {
  constexpr u32 n = 100;
  Doc d(4 + n * (n + 2), {810, 810});
  auto node = [](Doc& doc, Element* parent, Str classes) {
    Element* el = doc.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* table = node(d, nullptr, "table table-fixed w-[802px] border-collapse");
  Attr width{"colspan", "2"}, height{"rowspan", "2"};
  for (u32 c = 0; c < n; ++c)
    node(d, table, c == 50 ? Str{"table-column bg-[#123456]"} : Str{"table-column bg-[#235678]"});
  Element* body = node(d, table, "table-row-group bg-[#654321]");
  Element *spanning = nullptr, *tall = nullptr;
  for (u32 r = 0; r < n; ++r) {
    Element* row = node(d, body, "table-row");
    for (u32 c = 0; c < n; ++c) {
      if ((r == 50 && c == 51) || (r == 51 && c == 0)) continue;
      Element* cell = node(d, row, "table-cell h-2 border border-black");
      if (r == 50 && c == 50) (spanning = cell)->set_attrs({&width, 1});
      if (r == 50 && c == 0) (tall = cell)->set_attrs({&height, 1});
    }
  }
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  V2 origin{body->rect.x0 + spanning->parent->rect.x0, body->rect.y0 + spanning->parent->rect.y0};
  Rect target = translate(spanning->rect, origin);
  Rect expected{floorf(target.x0 + .5f), floorf(target.y0 + .5f), floorf(target.x1 + .5f), floorf(target.y1 + .5f)};
  f32 x = floorf(target.x1 - 4), y = floorf(target.y0 + 4);
  paint_damage(&d.doc, {x, y, x + 1, y + 1});
  iw_test_table_bg_checks[0] = iw_test_table_bg_checks[1] = 0;
  d.paint();
  const Color colors[] = {rgb(0x123456), rgb(0x654321)};
  for (Color color : colors) {
    const auto* quad = find_quad(d.dl, color);
    EXPECT(quad != nullptr);
    if (quad) EXPECT_EQ(quad_rect(*quad), expected);
  }
  EXPECT(iw_test_table_bg_checks[0] <= 128);
  EXPECT(iw_test_table_bg_checks[1] <= 128);
  Doc tiny(3);
  Element* small = node(tiny, nullptr, "table table-fixed w-8 border-collapse");
  node(tiny, node(tiny, small, "table-row"), "table-cell h-4 border-l-2 border-[#337755]");
  resolve_styles(&tiny.doc);
  iw_test_edge_scan = iw_test_edge_clear = 0;
  layout(&tiny.doc, {});
  tiny.paint();
  EXPECT(find_quad(tiny.dl, rgb(0x337755)) != nullptr);
  if (verbose()) printf("  background row/column checks %u/%u; tiny edge scan/clear %u/%u\n",
                        iw_test_table_bg_checks[0], iw_test_table_bg_checks[1], iw_test_edge_scan, iw_test_edge_clear);
  EXPECT(iw_test_edge_scan > 0 && iw_test_edge_scan <= 16);
  EXPECT(iw_test_edge_clear > 0 && iw_test_edge_clear <= 32);

  // Rebuild in RTL below a caption. The indexed origin row must draw into the
  // next row and the originating column into the next column, without drawing
  // the many cells between two disjoint damage rectangles.
  Attr dir{"dir", "rtl"};
  table->set_attrs({&dir, 1});
  mark_dirty(table, DirtyStyle | DirtyLayout);
  node(d, table, "table-caption h-3");
  Element* row = tall->parent;
  row->classes = "table-row bg-[#996633]";
  mark_dirty(row, DirtyStyle);
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  // In RTL the 802px table sits at the right of the 810px viewport.
  origin = {table->rect.x0 + body->rect.x0 + row->rect.x0, table->rect.y0 + body->rect.y0 + row->rect.y0};
  Rect wide_box = translate(spanning->rect, origin), tall_box = translate(tall->rect, origin);
  EXPECT(body->rect.y0 > 0);
  EXPECT(wide_box.x1 <= tall_box.x0);
  const Rect boxes[] = {wide_box, tall_box};
  for (Rect box : boxes) {
    x = floorf(box.x0 + 4);
    y = floorf(box.y1 - 4);
    paint_damage(&d.doc, {x, y, x + 1, y + 1});
  }
  iw_test_table_bg_checks[0] = iw_test_table_bg_checks[1] = 0;
  d.paint();
  const Color other_col = rgb(0x235678);
  const Color layers[] = {colors[0], other_col, colors[1], rgb(0x996633)};
  for (Color color : layers) {
    u32 wide_hits = 0, tall_hits = 0, count = 0;
    for (const auto& q : d.dl.quads) if (q.color == color) {
      Rect rect = quad_rect(q);
      wide_hits += rect.contains({wide_box.x0 + 4, wide_box.y1 - 4});
      tall_hits += rect.contains({tall_box.x0 + 4, tall_box.y1 - 4});
      ++count;
    }
    u32 wide_expected = color != other_col, tall_expected = color != colors[0];
    EXPECT_EQ(count, wide_expected + tall_expected);
    EXPECT_EQ(wide_hits, wide_expected);
    EXPECT_EQ(tall_hits, tall_expected);
  }
  if (verbose()) printf("  disjoint RTL row+group/column checks %u/%u\n",
                        iw_test_table_bg_checks[0], iw_test_table_bg_checks[1]);
  EXPECT(iw_test_table_bg_checks[0] <= 384 && iw_test_table_bg_checks[1] <= 192);
  x = floorf(wide_box.x0 - 4);
  y = floorf(wide_box.y1 - 4);
  paint_damage(&d.doc, {x, y, x + 1, y + 1});
  d.paint();
  EXPECT(find_quad(d.dl, colors[0]) == nullptr);
  const Color neighbors[] = {other_col, colors[1], rgb(0x996633)};
  for (Color color : neighbors) {
    const auto* quad = find_quad(d.dl, color);
    EXPECT(quad && quad_rect(*quad).contains({x, y}));
  }
  layout_release_tree(table);
  layout_release_tree(small);
  for (u32 i = 0; i < d.n; ++i) style_release(&d.els[i]);
  for (u32 i = 0; i < tiny.n; ++i) style_release(&tiny.els[i]);
}

static Element* table_part(Doc& d, Element* parent, Str classes) {
  Element* el = d.add(parent, {});
  el->style = nullptr;
  el->classes = classes;
  return el;
}

TEST(ui_paint_table_scaled_background_damage) {
  Doc d(68, {128, 32});
  Element* root = table_part(d, nullptr, "bg-white");
  Element* table = table_part(d, root, "table table-fixed w-24 border-collapse origin-top-left scale-x-[16]");
  Element* body = table_part(d, table, "table-row-group bg-[#337755]");
  Element* row = table_part(d, body, "table-row");
  for (u32 c = 0; c < 64; ++c) table_part(d, row, "table-cell h-4");
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  Shot image(128, 32);
  d.paint();
  image.render(d.dl);
  paint_damage(&d.doc, {12, 8, 13, 9});
  paint_damage(&d.doc, {78, 8, 79, 9});
  d.paint();
  EXPECT_EQ(d.dl.damage.len, 2u);
  image.render(d.dl);
  Color partial = image.at(78, 8);
  EXPECT_EQ(image.at(12, 8), rgb(0x337755));
  paint_invalidate(&d.doc);
  d.paint();
  image.render(d.dl);
  Color full = image.at(78, 8);
  if (verbose()) printf("  scaled row group (78,8), partial #%02x%02x%02x, full #%02x%02x%02x\n",
                        partial.r, partial.g, partial.b, full.r, full.g, full.b);
  EXPECT_EQ(full, rgb(0x337755));
  EXPECT_EQ(partial, full);
  layout_release_tree(root);
  for (u32 i = 0; i < d.n; ++i) style_release(&d.els[i]);
}

TEST(ui_paint_table_scaled_empty_backgrounds) {
  Doc d(11, {64, 32});
  Element* root = table_part(d, nullptr, "bg-white");
  Element* table = table_part(d, root, "table table-fixed w-8 border-collapse origin-top-left scale-x-200");
  table_part(d, table, "table-column bg-linear-to-r from-[#337755] from-50% to-[#995522]");
  for (u32 i = 0; i < 3; ++i)
    table_part(d, table_part(d, table, "table-row"), "table-cell h-0");
  table_part(d, table_part(d, table, "table-row"), "table-cell h-4");
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  Shot image(64, 32);
  d.paint();
  u32 full_gradients = d.dl.gradients.len;
  image.render(d.dl);
  Color full = image.at(8, 1);
  paint_damage(&d.doc, {8, 1, 9, 2});
  d.paint();
  EXPECT(d.dl.damage.len == 1 && d.dl.damage[0].area() < 64 * 32);
  image.render(d.dl);
  Color partial = image.at(8, 1);
  if (verbose()) printf("  empty rows, full/partial gradients %u/%u; pixel #%02x%02x%02x/#%02x%02x%02x\n",
                        full_gradients, d.dl.gradients.len, full.r, full.g, full.b, partial.r, partial.g, partial.b);
  EXPECT_EQ(full_gradients, 1u);
  EXPECT_EQ(d.dl.gradients.len, 1u);
  EXPECT_EQ(full, rgb(0x337755));
  EXPECT_EQ(partial, full);
  layout_release_tree(root);
  for (u32 i = 0; i < d.n; ++i) style_release(&d.els[i]);
}

TEST(ui_paint_table_scaled_row_background_snap) {
  // At 1.5x, indexed row and row group layers must add the row and cell offsets as the cells do.
  // Summed in table space instead, an edge at 1051.4999 device px can round to 1051.5 and snap
  // a pixel lower. Third-pixel rows below a body at 139.3333 in a table at 328.3333 sweep such edges.
  constexpr u32 rows = 256;
  Doc d(6 + rows * 2, {32, 8192}, 1.5f);
  Element* root = table_part(d, nullptr, "bg-white");
  Element* table = table_part(d, root, "table table-fixed w-8 border-collapse mt-[328.3333px]");
  table_part(d, table_part(d, table_part(d, table, "table-row-group"), "table-row"), "table-cell h-[139.33333px]");
  Element* body = table_part(d, table, "table-row-group bg-[#113355]");
  const Str cells[] = {"table-cell h-[23.333334px] bg-[#995522]", "table-cell h-[7.333333px] bg-[#995522]",
                       "table-cell h-[7.666667px] bg-[#995522]", "table-cell h-[5px] bg-[#995522]"};
  for (u32 i = 0; i < rows; ++i)
    table_part(d, table_part(d, body, "table-row bg-[#337755]"), cells[i < 16 ? 0 : i % 4]);
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  Array<Rect> group, row, cell;
  for (const auto& q : d.dl.quads) {
    if (q.color == rgb(0x113355)) group.push(quad_rect(q));
    if (q.color == rgb(0x337755)) row.push(quad_rect(q));
    if (q.color == rgb(0x995522)) cell.push(quad_rect(q));
  }
  REQUIRE_EQ(cell.len, rows);
  REQUIRE_EQ(row.len, rows);
  REQUIRE_EQ(group.len, rows);
  u32 row_off = 0, group_off = 0;
  for (u32 i = 0; i < rows; ++i) {
    row_off += row[i].y0 != cell[i].y0 || row[i].y1 != cell[i].y1;
    group_off += group[i].y0 != cell[i].y0 || group[i].y1 != cell[i].y1;
  }
  if (verbose()) printf("  1.5x rows/groups off the cell edges %u/%u of %u\n", row_off, group_off, rows);
  EXPECT_EQ(row_off, 0u);
  EXPECT_EQ(group_off, 0u);
  layout_release_tree(root);
  for (u32 i = 0; i < d.n; ++i) style_release(&d.els[i]);
}

TEST(ui_paint_table_short_row_background_work) {
  constexpr u32 rows = 1024;
  Doc d(1 + rows * 2, {32, rows});
  Element* table = table_part(d, nullptr, "table table-fixed w-8 border-collapse");
  for (u32 i = 0; i < rows; ++i)
    table_part(d, table_part(d, table, "table-row bg-[#337755]"), "table-cell h-px");
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  iw_test_table_bg_checks[0] = 0;
  d.paint();
  u32 painted = 0;
  for (const auto& q : d.dl.quads) painted += q.color == rgb(0x337755);
  if (verbose()) printf("  single-cell rows: %u painted, %u background checks\n", painted, iw_test_table_bg_checks[0]);
  EXPECT_EQ(painted, rows);
  EXPECT(iw_test_table_bg_checks[0] > 0 && iw_test_table_bg_checks[0] <= rows);
  layout_release_tree(table);
  for (u32 i = 0; i < d.n; ++i) style_release(&d.els[i]);
}

TEST(ui_paint_table_same_table_shrink) {
  constexpr u32 rows = 8192;
  Doc d(1 + rows * 2);
  Element* table = table_part(d, nullptr, "table table-fixed w-8 border-collapse");
  for (u32 i = 0; i < rows; ++i)
    table_part(d, table_part(d, table, "table-row"), "table-cell h-4 border-l-2 border-[#337755]");
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  while (table->last != table->first) {
    Element* row = table->last;
    remove_child(row);
    layout_release_tree(row);
  }
  for (u32 pass = 1; pass <= 2; ++pass) {
    mark_dirty(table, DirtyLayout);
    u64 before = iw_test_clear_slots;
    iw_test_edge_scan = iw_test_edge_clear = 0;
    layout(&d.doc, {});
    u64 cleared = iw_test_clear_slots - before;
    if (verbose()) printf("  shrunk table, pass %u: generic clear %llu slots; edge scan/clear %u/%u\n",
                          pass, (unsigned long long)cleared, iw_test_edge_scan, iw_test_edge_clear);
    EXPECT(cleared <= 32);
    EXPECT_EQ(iw_test_edge_scan, 1u);
    EXPECT_EQ(iw_test_edge_clear, 1u);
  }
  d.paint();
  EXPECT(find_quad(d.dl, rgb(0x337755)) != nullptr);
  layout_release_tree(table);
  for (u32 i = 0; i < d.n; ++i) style_release(&d.els[i]);
}

TEST(ui_paint_table_background_coverage) {
  Doc d(24, {112, 80});
  auto node = [&](Element* parent, Str classes) {
    Element* el = d.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* root = node(nullptr, "bg-black");
  Element* table = node(root, "table table-fixed w-[100px] bg-white border-spacing-1");
  Element* body = node(table, "table-row-group bg-[#008800]");
  Element* first = node(body, "table-row");
  Attr span{"rowspan", "2"};
  node(first, "table-cell bg-[#ff0000]")->set_attrs({&span, 1});
  node(first, "table-cell h-4");
  Element* second = node(body, "table-row bg-[#0000ff] border-2 border-black");
  node(second, "table-cell h-4");
  Element* third = node(table, "table-row");
  node(third, "table-cell h-4");
  node(third, "table-cell");
  Attr wide{"colspan", "2"};
  node(node(table, "table-row"), "table-cell h-3")->set_attrs({&wide, 1});
  // Column boxes can follow the rows in tree order; stacking follows table layers instead.
  Element* cols = node(table, "table-column-group bg-[#ffff00]");
  Element* col = node(cols, "table-column bg-[#880088]");
  node(cols, "table-column");
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  Shot image(112, 80);
  image.render(d.dl);
  EXPECT_EQ(image.at(12, 30), rgb(0xff0000));  // lower half of the spanning cell
  EXPECT_EQ(image.at(50, 30), rgb(0xffffff));  // column gap inside the colored row
  EXPECT_EQ(image.at(75, 22), rgb(0xffffff));  // row gap inside the colored group
  EXPECT_EQ(image.at(75, 24), rgb(0x0000ff));  // row background, no separate row border
  EXPECT_EQ(image.at(75, 10), rgb(0x008800));  // group through a transparent row and cell
  EXPECT_EQ(image.at(12, 50), rgb(0x880088));  // column over column group
  EXPECT_EQ(image.at(75, 50), rgb(0xffff00));  // column group through transparent column
  EXPECT_EQ(image.at(75, 70), rgb(0x880088));  // colspan belongs to its originating column
  col->classes = "table-column bg-[#008888]";
  mark_dirty(col, DirtyStyle);
  resolve_styles(&d.doc);
  d.paint();
  image.render(d.dl);
  EXPECT_EQ(image.at(75, 70), rgb(0x008888));  // paint-only edit damages the far end of the span
  second->classes = "table-row bg-size-[20px_20px] bg-[linear-gradient(90deg,red_50%,transparent_50%),linear-gradient(blue,blue)]";
  col->classes = "table-column bg-[#008888] bg-no-repeat bg-[linear-gradient(90deg,red_50%,transparent_50%),linear-gradient(blue,blue)]";
  mark_dirty(second, DirtyStyle);
  mark_dirty(col, DirtyStyle);
  resolve_styles(&d.doc);
  d.paint();
  image.render(d.dl);
  u32 red = 0, blue = 0;
  for (i32 x = 60; x < 80; x++) {
    red += image.at(x, 30) == rgb(0xff0000);
    blue += image.at(x, 30) == rgb(0x0000ff);
  }
  EXPECT_EQ(red, 10u);
  EXPECT_EQ(blue, 10u);
  EXPECT_EQ(image.at(60, 30), rgb(0x0000ff));  // phase is relative to the row at x=4, not the cell at x=52
  EXPECT_EQ(image.at(68, 30), rgb(0xff0000));
  EXPECT_EQ(image.at(50, 30), rgb(0xffffff));  // both row images leave the cell gap clear
  EXPECT_EQ(image.at(12, 50), rgb(0xff0000));
  EXPECT_EQ(image.at(40, 50), rgb(0x0000ff));
  EXPECT_EQ(image.at(75, 70), rgb(0x008888));  // colspan outside the non-repeating column images
  u32 plain_images = 0;
  for (const auto& q : d.dl.quads)
    if (q.kind == gpu::QuadRect && q.v0 && quad_rect(q).contains({12, 50})) {
      EXPECT_EQ(d.dl.gradients[q.v0 - 1].tiled, 0);
      plain_images++;
    }
  EXPECT_EQ(plain_images, 2u);  // neither column image needs tile sampling for this unspanned cell
  layout_release_tree(root);
  for (u32 i = 0; i < d.n; i++) style_release(&d.els[i]);
}

TEST(ui_paint_table_column_background_opacity) {
  struct Column { Str classes; bool scaled = false; };
  auto check = [](Column p, Color right, bool single_image = false) {
    testing::Screen screen({.viewport = {96, 56}, .pixels = true});
    screen.mount(+[](const Column& col) {
      Str grid = col.scaled ? Str("table table-fixed w-[48px] bg-white border-spacing-1 origin-top-left scale-200")
                            : "table table-fixed w-[48px] bg-white border-spacing-1";
      return div(grid, div("table-column-group", div(col.classes)), div("table-row", div("table-cell h-[20px]")));
    }, p);
    i32 k = p.scaled ? 2 : 1;
    EXPECT_EQ(screen.pixel(12 * k, 12 * k), rgb(0x7f7f7f));
    EXPECT_EQ(screen.pixel(36 * k, 12 * k), right);
    EXPECT_EQ(screen.pixel(k, 12 * k), rgb(0xffffff));
    if (single_image) EXPECT_EQ(screen.rt.dl.layers.len, 0u);  // one image needs no compositing layer
  };
  check({"table-column opacity-50 bg-[linear-gradient(black,black)]"}, rgb(0x7f7f7f), true);
  check({"table-column opacity-50 bg-[linear-gradient(black,black),linear-gradient(black,black)]"}, rgb(0x7f7f7f));
  check({"table-column opacity-50 bg-[#0000ff] bg-[linear-gradient(90deg,black_50%,transparent_50%)]", true}, rgb(0x7f7fff));
}

TEST(ui_paint_table_outer_corners) {
  Doc d(4, {80, 64});
  auto node = [&](Element* parent, Str classes) {
    Element* el = d.add(parent, {});
    el->style = nullptr;
    el->classes = classes;
    return el;
  };
  Element* root = node(nullptr, "bg-white p-2");
  Element* table = node(root, "table table-fixed w-12 border-collapse border-4 border-[#154f75]");
  Element* row = node(table, "table-row");
  Element* cell = node(row, "table-cell h-8 bg-white");
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  Shot image(80, 64);
  image.render(d.dl);
  const Color ink = rgb(0x154f75);
  const i32 right = (i32)table->rect.x1 - 1, bottom = (i32)table->rect.y1 - 1;
  for (i32 dy = 0; dy < 2; ++dy) {
    for (i32 dx = 0; dx < 2; ++dx) {
      EXPECT_EQ(image.at(8 + dx, 8 + dy), ink);
      EXPECT_EQ(image.at(right - dx, 8 + dy), ink);
      EXPECT_EQ(image.at(8 + dx, bottom - dy), ink);
      EXPECT_EQ(image.at(right - dx, bottom - dy), ink);
    }
  }
  EXPECT_EQ(image.at(7, 8), rgb(0xffffff));
  EXPECT_EQ(image.at(right + 1, bottom), rgb(0xffffff));
  EXPECT_EQ(image.at(12, 12), rgb(0xffffff));
  cell->classes = "table-cell h-8 bg-white border-l-8 border-double border-[#d97706]";
  mark_dirty(cell, DirtyStyle);
  resolve_styles(&d.doc);
  layout(&d.doc, {});
  d.paint();
  image.render(d.dl);
  const i32 ends[] = {8, bottom};
  for (i32 y : ends) {
    EXPECT_EQ(image.at(8, y), rgb(0xd97706));
    EXPECT_EQ(image.at(11, y), rgb(0xffffff));
    EXPECT_EQ(image.at(15, y), rgb(0xd97706));
    EXPECT_EQ(image.at(16, y), ink);
  }
  layout_release_tree(root);
  for (u32 i = 0; i < d.n; ++i) style_release(&d.els[i]);
}

TEST(ui_paint_scroll_fade_cross_axis_move) {
  struct Case { Side side; f32 depth; f32 scale = 1; };
  const Case cases[] = {{SideRight, 16}, {SideLeft, 16}, {SideRight, 3}, {SideLeft, 3},
                        {SideRight, 16, 1.5f}, {SideLeft, 16, 1.5f}};
  for (Case c : cases) {
    Doc d(3, {128, 128}, c.scale);
    Element* root = d.add(nullptr, {0, 0, 128, 128}, bg(0xffffff));
    Style s = bg(0xffffff);
    s.layout.overflow_x = s.layout.overflow_y = Overflow::Hidden;
    s.layout.border[SideTop] = .25f;
    s.border_color[SideTop] = rgb(0);
    if (c.scale != 1) {
      s.layout.border[SideLeft] = .5f;
      s.layout.border[SideRight] = 1.75f;
      s.layout.border[SideBottom] = .75f;
      s.radius[0] = 7.25f; s.radius[1] = 4.5f; s.radius[2] = 10.25f; s.radius[3] = 2.25f;
    }
    s.scroll_fade = 1 << c.side;
    Element* port = d.add(root, {0, .5f, 64, 64.5f}, s);
    d.add(port, {0, .25f, 64 + c.depth, 128.25f}, bg(0));
    port->set_scroll_size({64 + c.depth, 128});
    f32 x = c.side == SideLeft ? c.depth : 0.f;
    port->set_scroll({x, 0});
    d.ctx.move_pixels = true;
    i32 size = (i32)(128 * c.scale);
    Shot incremental(size, size), full(size, size);
    d.paint();
    incremental.render(d.dl);
    i32 edge = c.scale == 1 ? (c.side == SideLeft ? 0 : 63) : (c.side == SideLeft ? 1 : 93);
    if (c.depth == 16 && c.scale == 1) REQUIRE_EQ(incremental.at(edge, 9).r, 247u);
    const f32 offsets[] = {8, 0};
    for (f32 y : offsets) {
      port->set_scroll({x, y});
      mark_dirty(port, DirtyPaint);
      auto stats = d.paint();
      EXPECT(stats.moved_px > 0);
      incremental.render(d.dl);
      paint_invalidate(&d.doc);
      d.paint();
      full.render(d.dl);
      u32 different = 0;
      for (u32 i = 0; i < full.px.len; i += 4)
        different += memcmp(incremental.px.data + i, full.px.data + i, 4) != 0;
      if (c.scale == 1) EXPECT_EQ(full.at(edge, 1), rgb(0));
      EXPECT(full.at(edge, c.scale == 1 ? 9 : 32).r > 200);
      if (test::verbose())
        printf("  scale=%.1f depth=%.0f y=%.0f (%d,1)=%u/%u, %u pixels differ, %llu moved\n", c.scale, c.depth, y, edge,
               incremental.at(edge, 1).r, full.at(edge, 1).r, different, (unsigned long long)stats.moved_px);
      EXPECTF(different == 0, "%u different pixels; (%d,1) incremental %u, full %u; moved %llu",
              different, edge, incremental.at(edge, 1).r, full.at(edge, 1).r, (unsigned long long)stats.moved_px);
    }
  }
}

TEST(ui_paint_scroll_fade_asymmetric_own_contour) {
  struct Case { f32 width; int zoom; };
  const Case cases[] = {{92, 1}, {80, 1}, {86, 1}, {87, 1}, {88, 1}, {86, 2}};
  for (Case c : cases) {
    f32 width = c.width;
    i32 size = 100 * c.zoom;
    Doc d(2, {(f32)size, (f32)size});
    Style s = bg(0xffffff);
    for (f32& r : s.radius) r = 50;
    s.layout.border[SideRight] = width;
    s.border_color[SideRight] = {};
    s.layout.overflow_x = s.layout.overflow_y = Overflow::Hidden;
    s.opacity = .5f;
    if (c.zoom != 1) {
      s.has_transform = true;
      s.transform.origin_x = s.transform.origin_y = len_pct(0);
      s.transform.scale_x = s.transform.scale_y = (f32)c.zoom;
    }
    s.scroll_fade = 1 << SideBottom;
    Element* port = d.add(nullptr, {0, 0, 100, 100}, s);
    d.add(port, {0, 0, 8, 116});
    port->set_scroll_size({100 - width, 116});
    d.paint();
    bool visible = width <= 86;
    EXPECT_EQ(d.dl.gradients.len, (u32)visible);
    EXPECT_EQ(d.dl.layers.len, (u32)visible);
    // Isolate the emitted gradient on transparent black, preserving its actual clip and layer.
    d.dl.clear = {};
    for (gpu::Quad& q : d.dl.quads)
      if (q.kind != gpu::QuadRect || !q.v0) q = {};
    Shot shot(size, size);
    shot.render(d.dl);
    u32 ink = 0, peak = 0;
    for (u32 i = 3; i < shot.px.len; i += 4) {
      ink += shot.px[i] != 0;
      peak = max(peak, (u32)shot.px[i]);
    }
    if (test::verbose())
      printf("  right border %.0f at %dx: %u gradients, %u layers, %u nontransparent fade pixels, peak alpha %u\n",
             width, c.zoom, d.dl.gradients.len, d.dl.layers.len, ink, peak);
    EXPECT_EQ(ink != 0, visible);
    if (width == 86 && c.zoom == 1) { EXPECT_EQ(ink, 1u); EXPECT_EQ(peak, 1u); }
  }
}

TEST(ui_paint_scroll_fade_dirty_policy_work) {
  const u32 tails[] = {0, 10000};
  u32 reference[3]{};
  for (u32 tail : tails) {
    Doc d(66 + tail, {128, 128});
    Style group;
    group.opacity = .5f;
    Element* root = d.add(nullptr, {0, 0, 64, 64}, group);
    Style hidden = bg(0xff0000);
    hidden.layout.display = Display::None;
    Element* extra = nullptr;
    for (u32 i = 0; i < 63; ++i) extra = d.add(root, {0, 0, 8, 8}, hidden);
    Style port;
    port.layout.overflow_x = port.layout.overflow_y = Overflow::Hidden;
    port.scroll_fade = 1 << SideBottom;
    Element* scroller = d.add(root, {0, 0, 64, 64}, port);
    scroller->set_scroll_size({64, 64.25f});
    Element* child = d.add(scroller, {0, 0, 64, 64.25f}, bg(0));
    for (u32 i = 0; i < tail; ++i) extra = d.add(root, {0, 0, 8, 8}, hidden);
    Shot shot(128, 128);
    d.paint();
    shot.render(d.dl);
    for (u32 step = 0; step < 3; ++step) {
      if (!step) d.style(child).background = rgb(0x0000ff);
      else d.style(extra).layout.display = step == 1 ? Display::Block : Display::None;
      mark_dirty(step ? extra : child, DirtyPaint);
      u32 before = iw_test_group_policy_visits;
      d.paint();
      u32 visits = iw_test_group_policy_visits - before;
      if (test::verbose()) printf("  %u trailing, step %u: %u policy visits, %u layers\n", tail, step, visits, d.dl.layers.len);
      EXPECTF(visits <= 65, "%u trailing, step %u: %u policy visits", tail, step, visits);
      if (tail) EXPECT_EQ(visits, reference[step]);
      else reference[step] = visits;
      EXPECT_EQ(d.dl.gradients.len, 0u);
      EXPECT_EQ(d.dl.layers.len, (u32)(step == 1));
      shot.render(d.dl);
      EXPECT_EQ(shot.at(32, 32), rgb(0x7f7fff));
      if (tail) EXPECT_EQ(shot.at(4, 4), step == 1 ? rgb(0xff7f7f) : rgb(0x7f7fff));
    }
  }
}

TEST(ui_paint_scroll_fade_group_deferred_membership) {
  Doc d(70, {64, 64});
  Style port;
  port.layout.overflow_x = port.layout.overflow_y = Overflow::Hidden;
  Element* scroll = d.add(nullptr, {0, 0, 64, 64}, port);
  scroll->set_scroll_size({64, 576});
  Style group = bg(0);
  group.opacity = .5f;
  Element* g = d.add(scroll, {0, 0, 64, 576}, group);
  Element* row = d.add(g, {0, 512, 64, 576});
  Style hidden = bg(0x0000ff);
  hidden.layout.display = Display::None;
  Element* last = nullptr;
  for (u32 i = 0; i < 64; ++i) last = d.add(row, {0, 0, 64, 64}, hidden);
  d.ctx.defer = true;
  Shot shot(64, 64);
  d.paint();
  shot.render(d.dl);
  d.style(last).layout.display = Display::Block;
  mark_dirty(last, DirtyPaint);
  REQUIRE(d.paint().deferred > 0);
  shot.render(d.dl);
  scroll->set_scroll({0, 512});
  mark_dirty(scroll, DirtyPaint);
  d.paint();
  shot.render(d.dl);
  EXPECT_EQ(d.dl.layers.len, 1u);
  EXPECT_EQ(shot.at(32, 32), rgb(0x7f7fff));
}

void add_thin_fade(Doc& d, Element* group, Rect box) {
  Style s;
  s.layout.overflow_x = s.layout.overflow_y = Overflow::Hidden;
  s.scroll_fade = 1 << SideBottom;
  Element* port = d.add(group, box, s);
  port->set_scroll_size({64, 32});
  d.add(port, {0, 0, 64, 32}, bg(0));
}

void check_thin_fade(Doc& d, Shot& shot, i32 x, i32 y, bool visible) {
  d.paint();
  shot.render(d.dl);
  EXPECT_EQ(d.dl.gradients.len, (u32)visible);
  EXPECT_EQ(d.dl.layers.len, (u32)visible);
  EXPECT_EQ(shot.at(x, y), visible ? rgb(0xbfbfbf) : rgb(0x7f7f7f));
  if (test::verbose()) printf("  (%d,%d): %u gradients, %u layers, edge %u\n",
                              x, y, d.dl.gradients.len, d.dl.layers.len, shot.at(x, y).r);
}

TEST(ui_paint_scroll_fade_dpi_change) {
  Doc d(3, {64, 64});
  Style group;
  group.opacity = .5f;
  add_thin_fade(d, d.add(nullptr, {0, 0, 64, 64}, group), {0, 0, 64, 1});
  Shot one(64, 64), two(128, 128);
  check_thin_fade(d, one, 32, 0, false);
  d.doc.scale = 2;  // no logical geometry or style changed
  check_thin_fade(d, two, 64, 1, true);
  d.doc.scale = 1;
  check_thin_fade(d, one, 32, 0, false);
}

TEST(ui_paint_scroll_fade_zero_opacity_dpi) {
  Doc d(6, {64, 64});
  Element* root = d.add(nullptr, {0, 0, 64, 64}, bg(0xffffff));
  Style group;
  group.background = {176, 176, 176, 192};
  group.opacity = .5f;
  Element* g = d.add(root, {0, 0, 64, 64}, group);
  Style port;
  port.layout.overflow_x = port.layout.overflow_y = Overflow::Hidden;
  port.scroll_fade = 1 << SideBottom;
  port.opacity = 0;
  Element* hidden = d.add(g, {0, 0, 64, 1}, port);
  hidden->set_scroll_size({64, 32});
  Element* child = d.add(hidden, {0, 0, 64, 32});
  Shot one(64, 64), two(128, 128);
  auto frame = [&](Shot& shot, u32 active) {
    d.paint();
    shot.render(d.dl);
    Color center = shot.at(shot.w / 2, shot.h / 2);
    if (test::verbose()) printf("  %.0fx: %u gradients, %u layers, center (%u,%u,%u,%u)\n", d.doc.scale,
                                d.dl.gradients.len, d.dl.layers.len, center.r, center.g, center.b, center.a);
    EXPECT_EQ(d.dl.gradients.len, active);
    EXPECT_EQ(d.dl.layers.len, active);
    return center;
  };
  Color warm = frame(one, 0);
  d.doc.scale = 2;
  EXPECT_EQ(frame(two, 0), warm);

  // Ordinary paint inside the invisible port must not force a layer either.
  d.style(child).background = rgb(0);
  mark_dirty(child, DirtyPaint);
  EXPECT_EQ(frame(two, 0), warm);

  // The skipped subtree precedes the only drawable fade in the cached prefix.
  d.doc.scale = 1;
  port.opacity = 1;
  Element* active = d.add(g, {0, 4, 64, 6}, port);
  active->set_scroll_size({64, 32});
  d.add(active, {0, 0, 64, 32});
  mark_dirty(active, DirtyPaint);
  Color layered = frame(one, 1);
  EXPECT(one.at(32, 5).r > layered.r);
}

TEST(ui_paint_scroll_fade_fractional_span) {
  const u32 prefixes[] = {0, 3};
  for (u32 prefix : prefixes) {
    Doc d(4 + 23 * prefix, {64, 64}, 1.25f);
    Element* root = d.add(nullptr, {0, 0, 64, 64});
    Style group;
    group.opacity = .5f;
    Element* g = d.add(root, {0, 4, 64, 36}, group);
    // Hidden children of small, unindexed lists must not force a layer for the empty band.
    Style hidden;
    hidden.layout.display = Display::None;
    for (u32 branch = 0; branch < prefix; ++branch) {
      Element* spacer = d.add(g, {});
      for (u32 i = 0; i < 22; ++i) d.add(spacer, {}, hidden);
    }
    add_thin_fade(d, g, {0, .2f, 64, 1});
    Shot shot(80, 80);
    check_thin_fade(d, shot, 40, 5, false);
    // Moving the ancestor leaves the port's extent unchanged but its two edges now snap to 5 and 7.
    g->rect = {0, 4.2f, 64, 36.2f};
    mark_dirty(g, DirtyPaint);
    check_thin_fade(d, shot, 40, 6, true);
  }
}

TEST(ui_paint_scroll_fade_deferred_hidden_edits) {
  struct Case { u32 edits; bool show_one; };
  const Case cases[] = {{64, false}, {65, false}, {65, true}};
  for (Case c : cases) {
    Doc d(3 + c.edits, {64, 64});
    Style port;
    port.layout.overflow_x = port.layout.overflow_y = Overflow::Hidden;
    Element* scroll = d.add(nullptr, {0, 0, 64, 64}, port);
    scroll->set_scroll_size({64, 576});
    Style group = bg(0);
    group.opacity = .5f;
    Element* g = d.add(scroll, {0, 0, 64, 576}, group);
    port.scroll_fade = 1 << SideBottom;
    Element* row = d.add(g, {0, 512, 64, 576}, port);
    row->set_scroll_size({64, 64.25f});  // subpixel overflow: no drawable band, even on reveal
    Style hidden = bg(0xff0000);
    hidden.layout.display = Display::None;
    for (u32 i = 0; i < c.edits; ++i) d.add(row, {0, 0, 64, 64}, hidden);
    Shot shot(64, 64);
    auto check = [&](u32 layers, Color color) {
      shot.render(d.dl);
      EXPECT_EQ(d.dl.gradients.len, 0u);
      EXPECT_EQ(d.dl.layers.len, layers);
      if (!c.show_one) EXPECT_EQ(shot.b->stats().layers, 0u);
      EXPECT_EQ(shot.at(32, 32), color);
      if (test::verbose()) printf("  %u edits, show %u: %u layers, center %u,%u,%u\n", c.edits, (u32)c.show_one,
          d.dl.layers.len, shot.at(32, 32).r, shot.at(32, 32).g, shot.at(32, 32).b);
    };
    d.paint();
    check(0, rgb(0x7f7f7f));
    for (Element* e = row->first; e; e = e->next) {
      d.style(e).background = rgb(0x0000ff);
      if (c.show_one && e == row->first) d.style(e).layout.display = Display::Block;
      mark_dirty(e, DirtyPaint);
    }
    paint_damage(&d.doc, {24, 24, 40, 40});
    REQUIRE(d.paint().deferred > 0);
    check(c.show_one, rgb(0x7f7f7f));
    scroll->set_scroll({0, 512});
    mark_dirty(scroll, DirtyPaint);
    d.paint();
    Color revealed = c.show_one ? rgb(0x7f7fff) : rgb(0x7f7f7f);
    check(c.show_one, revealed);
    paint_damage(&d.doc, {24, 24, 40, 40});
    d.paint();
    check(c.show_one, revealed);
    if (c.show_one) {
      d.style(row->first).layout.display = Display::None;
      mark_dirty(row->first, DirtyPaint);
      d.paint();
      check(0, rgb(0x7f7f7f));
    }
  }
}

TEST(ui_background_plain_div_owner_work_control) {
  const bool modes[] = {false, true};
  for (bool clipped : modes) {
    Doc d;
    const ColorStop stops[] = {{rgb(0xff0000), len_pct(0)}, {rgb(0x0000ff), len_pct(100)}};
    Gradient gradient;
    gradient.stops = stops;
    gradient.count = 2;
    Element* div = d.add(nullptr, {0, 0, 32, 24});
    u32 sampled = 0;
    if (clipped) {
      d.style(div).bg_clip_text = true;
      d.style(div).gradient = &gradient;
      Element* span = d.add(div, {2, 0, 30, 24});
      Element* label = d.add(span, {1, 0, 24, 20});
      label->tag = Tag::Text;
      label->text = "Ink";
      d.ctx.draw_text = [&sampled](const ContentPaint& cp) { sampled += cp.text_gradient != 0; };
    }
    iw_test_glyph_mappings = 0;
    PaintStats st = d.paint();
    REQUIRE(st.updated && st.visited);
    EXPECT_EQ(d.dl.gradients.len, (u32)clipped);
    EXPECT_EQ(sampled, (u32)clipped);
    EXPECT_EQ(d.dl.quads.len, 0u);
    EXPECT(!div->cold);
    EXPECT_EQ(sizeof(Element), 280u);
    EXPECT_EQ(sizeof(PaintCache), 112u);
    EXPECT_EQ(iw_test_glyph_mappings, (u32)clipped);
    iw_test_glyph_mappings = 0;
    EXPECT_EQ(d.paint().damage_rects, 0u);
    EXPECT_EQ(iw_test_glyph_mappings, 0u);
  }

  for (bool clipped : modes) {
    testing::Screen screen({.viewport = {96, 48}, .pixels = true});
    iw_test_glyph_mappings = 0;
    screen.mount(+[](const bool& use_clip) {
      Node* nested = div("", txt("", "Ink"));
      return use_clip ? div("bg-clip-text bg-[linear-gradient(red,blue)]", nested) : div("", nested);
    }, clipped);
    EXPECT_EQ(iw_test_glyph_mappings > 0, clipped);
  }
}

TEST(ui_paint_backgrounds_in_tree_order) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 200, 100}, bg(0xFFFFFF));
  Element* a = d.add(root, {10, 10, 60, 40}, bg(0xFF0000));
  d.add(a, {5, 5, 20, 20}, bg(0x00FF00));
  d.add(root, {50, 20, 120, 80}, bg(0x0000FF));
  PaintStats st = d.paint();
  EXPECT(st.full);
  REQUIRE_EQ(d.dl.damage.len, 1);
  EXPECT_EQ(d.dl.damage[0], (RectI{0, 0, 200, 100}));
  REQUIRE_EQ(d.dl.quads.len, 4);
  EXPECT_EQ(d.dl.quads[0].color, rgb(0xFFFFFF));
  EXPECT_EQ(d.dl.quads[1].color, rgb(0xFF0000));
  EXPECT_EQ(d.dl.quads[2].color, rgb(0x00FF00));
  EXPECT_EQ(d.dl.quads[3].color, rgb(0x0000FF));
  EXPECT_EQ(quad_rect(d.dl.quads[2]), (Rect{15, 15, 30, 30}));  // child rects are relative to the parent
  EXPECT_EQ(quad_rect(d.dl.quads[3]), (Rect{50, 20, 120, 80}));
  EXPECT_EQ(d.dl.clear, rgb(0xFFFFFF));
  // Nothing changed: no damage, nothing emitted (the app skips rendering).
  st = d.paint();
  EXPECT_EQ(st.damage_rects, 0);
  EXPECT_EQ(d.dl.quads.len, 0);
  EXPECT_EQ(d.dl.damage.len, 0);
  // The clear color is the root's background (the runtime's canvas): the root paints none.
  d.ctx.clear_is_root_background = true;
  paint_invalidate(&d.doc);
  d.paint();
  REQUIRE_EQ(d.dl.quads.len, 3);
  EXPECT_EQ(d.dl.quads[0].color, rgb(0xFF0000));
}

TEST(ui_paint_snaps_edges_and_border_widths) {
  const f32 scales[] = {1, 1.5f, 2};
  const u16 widths[] = {16, 16, 32};  // a 1 px border: 1, 1.5 -> 1, 2 device px (12.4 fixed point)
  for (u32 i = 0; i < 3; i++) {
    Doc d(8, {100, 100}, scales[i]);
    Element* root = d.add(nullptr, {0, 0, 100, 100});
    d.add(root, {10.3f, 10.3f, 30.7f, 20.9f}, bordered(0xFF0000, 1, rgb(0x000000)));
    d.paint();
    const gpu::Quad* q = find_quad(d.dl, rgb(0xFF0000));
    REQUIRE(q);
    f32 s = scales[i];
    EXPECT_EQ(quad_rect(*q), (Rect{floorf(10.3f * s + 0.5f), floorf(10.3f * s + 0.5f), floorf(30.7f * s + 0.5f),
                                   floorf(20.9f * s + 0.5f)}));
    EXPECT_EQ(q->border, widths[i]);
  }
  Doc d(8, {100, 100}, 1);
  Element* root = d.add(nullptr, {0, 0, 100, 100});
  d.add(root, {10, 10, 30, 30}, bordered(0xFF0000, 0.5f, rgb(0x000000)));
  d.paint();
  const gpu::Quad* q = find_quad(d.dl, rgb(0xFF0000));
  REQUIRE(q);
  EXPECT_EQ(q->border, gpu::fx(1));  // hairlines round up to one device pixel
}

// 1 px borders cover whole device pixel rows at 1x, 1.5x and 2x: no blurred edge.
TEST(ui_paint_screenshot_crisp_borders) {
  const f32 scales[] = {1, 1.5f, 2};
  for (f32 s : scales) {
    Doc d(8, {40, 40}, s);
    Element* root = d.add(nullptr, {0, 0, 40, 40}, bg(0xFFFFFF));
    d.add(root, {10, 10, 30, 30}, bordered(0xFFFFFF, 1, rgb(0x000000)));
    d.paint();
    Shot shot((i32)ceilf(40 * s), (i32)ceilf(40 * s));
    shot.render(d.dl);
    i32 x0 = (i32)floorf(10 * s + 0.5f), x1 = (i32)floorf(30 * s + 0.5f), bw = s >= 2 ? 2 : 1, mid = (x0 + x1) / 2;
    for (i32 k = 0; k < bw; k++) {
      EXPECTF(shot.at(mid, x0 + k) == rgb(0x000000), "scale %g: top border row %d", (f64)s, x0 + k);
      EXPECTF(shot.at(x0 + k, mid) == rgb(0x000000), "scale %g: left border column %d", (f64)s, x0 + k);
      EXPECTF(shot.at(mid, x1 - 1 - k) == rgb(0x000000), "scale %g: bottom border row", (f64)s);
    }
    EXPECTF(shot.at(mid, x0 - 1) == rgb(0xFFFFFF), "scale %g: above the border", (f64)s);
    EXPECTF(shot.at(mid, x0 + bw) == rgb(0xFFFFFF), "scale %g: inside the border", (f64)s);
    EXPECTF(shot.at(x1, mid) == rgb(0xFFFFFF), "scale %g: right of the border", (f64)s);
  }
}

TEST(ui_paint_radii_clamp_like_css) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 200, 100});
  Style pill = bg(0xFF0000);
  for (f32& r : pill.radius) r = 3.0e38f;  // rounded-full
  d.add(root, {0, 0, 100, 20}, pill);
  Style tab = bg(0x00FF00);
  tab.radius[CornerTopLeft] = tab.radius[CornerTopRight] = 3.0e38f;
  d.add(root, {0, 30, 100, 50}, tab);
  Style over = bg(0x0000FF);
  over.radius[CornerTopLeft] = 30;
  over.radius[CornerTopRight] = 10;
  d.add(root, {0, 60, 40, 80}, over);
  d.paint();
  const gpu::Quad* q = find_quad(d.dl, rgb(0xFF0000));
  REQUIRE(q);
  for (u16 r : q->radius) EXPECT_EQ(r, gpu::fx(10));
  q = find_quad(d.dl, rgb(0x00FF00));
  REQUIRE(q);
  // Each side fits its two radii: the left side (20 px) takes the top-left radius alone.
  EXPECT_EQ(q->radius[0], gpu::fx(20));
  EXPECT_EQ(q->radius[1], gpu::fx(20));
  EXPECT_EQ(q->radius[2], 0);
  EXPECT_EQ(q->radius[3], 0);
  q = find_quad(d.dl, rgb(0x0000FF));
  REQUIRE(q);
  EXPECT_EQ(q->radius[0], gpu::fx(20));          // 30 * 20/30
  EXPECT_EQ(q->radius[1], gpu::fx(10 * 20 / 30.0f));  // scaled by the same factor
}

TEST(ui_paint_borders) {
  Doc d(16, {300, 100});
  Element* root = d.add(nullptr, {0, 0, 300, 100});
  // Uniform opaque border over a background: one quad.
  d.add(root, {0, 0, 40, 30}, bordered(0x0000FF, 2, rgb(0xFF0000), 4));
  // Translucent border: the background, then a band over it (CSS draws borders over the background).
  d.add(root, {50, 0, 90, 30}, bordered(0x00FF00, 1, rgba(0x00000080)));
  // border-b only: the background and one rect.
  Style c = bg(0xFFFF00);
  c.layout.border[SideBottom] = 1;
  c.border_color[SideBottom] = rgb(0x000000);
  d.add(root, {100, 0, 140, 30}, c);
  // Distinct colors share one contour, even at square corners.
  Style e = bordered(0x000000, 2, rgb(0));
  e.background = Color{};
  e.border_color[SideTop] = rgb(0xFF0001);
  e.border_color[SideRight] = rgb(0xFF0002);
  e.border_color[SideBottom] = rgb(0xFF0003);
  e.border_color[SideLeft] = rgb(0xFF0004);
  d.add(root, {150, 0, 190, 30}, e);
  // Per-side colors with radius: both colors reach their side tangencies.
  Style f = bordered(0x000000, 2, rgb(0x0000AA), 6);
  f.background = Color{};
  f.border_color[SideTop] = rgb(0xAA0000);
  d.add(root, {200, 0, 240, 30}, f);
  d.paint();

  i32 i = quad_index(d.dl, rgb(0x0000FF));
  REQUIRE(i >= 0);
  const gpu::Quad& a = d.dl.quads[(u32)i];
  EXPECT_EQ(a.border, gpu::fx(2));
  EXPECT_EQ(a.border_color, rgb(0xFF0000));
  EXPECT_EQ(a.radius[0], gpu::fx(4));

  i = quad_index(d.dl, rgb(0x00FF00));
  REQUIRE(i >= 0);
  EXPECT_EQ(d.dl.quads[(u32)i].border, 0);
  const gpu::Quad& b = d.dl.quads[(u32)i + 1];
  EXPECT_EQ(b.color.a, 0);
  EXPECT_EQ(b.border, gpu::fx(1));
  EXPECT_EQ(b.border_color, rgba(0x00000080));
  EXPECT_EQ(quad_rect(b), (Rect{50, 0, 90, 30}));

  i = quad_index(d.dl, rgb(0xFFFF00));
  REQUIRE(i >= 0);
  EXPECT_EQ(d.dl.quads[(u32)i].border, 0);
  EXPECT_EQ(quad_rect(d.dl.quads[(u32)i + 1]), (Rect{100, 29, 140, 30}));
  EXPECT_EQ(d.dl.quads[(u32)i + 1].color, rgb(0x000000));

  const gpu::Quad* t = find_quad(d.dl, rgb(0xFF0001));
  REQUIRE(t && t->v1);
  EXPECT_EQ(quad_rect(*t), (Rect{150, 0, 190, 30}));

  Shot shot(300, 100);
  shot.render(d.dl);
  EXPECT_EQ(shot.at(170, 0), e.border_color[SideTop]);
  EXPECT_EQ(shot.at(189, 15), e.border_color[SideRight]);
  EXPECT_EQ(shot.at(170, 29), e.border_color[SideBottom]);
  EXPECT_EQ(shot.at(150, 15), e.border_color[SideLeft]);
  EXPECT_EQ(shot.at(206, 0), rgb(0xAA0000));
  EXPECT_EQ(shot.at(200, 6), rgb(0x0000AA));
}

TEST(ui_paint_asymmetric_corner_geometry) {
  const Color colors[] = {rgb(0xCA2200), rgb(0x009944), rgb(0x2288EE), rgb(0x110077)};
  for (u32 turn = 0; turn < 4; turn++) {
    for (u32 rounded = 0; rounded <= 1; rounded++) {
      Doc d(2, {64, 64});
      Style st = {};
      f32 widths[] = {2, 4, 1, 0};
      for (u32 i = 0; i < 4; i++) {
        st.layout.border[(i + turn) % 4] = widths[i];
        st.border_color[(i + turn) % 4] = colors[i];
      }
      if (rounded) {
        st.radius[turn] = 12;            // between 0 and 2
        st.radius[(turn + 1) % 4] = 6;   // between 2 and 4
        st.radius[(turn + 2) % 4] = 4;   // opposite the square corner
      }
      d.add(nullptr, {0, 0, 64, 64}, st);
      d.paint();
      auto rotate = [turn](V2 p) {
        for (u32 i = 0; i < turn; i++) p = {64 - p.y, p.x};
        return p;
      };
      Shot cpu(64, 64);
      cpu.render(d.dl);
      auto color_at = [&](V2 p) {
        p = rotate(p);
        return cpu.at((i32)p.x, (i32)p.y);
      };
      EXPECT_EQ(color_at({0.5f, 60.5f}), d.ctx.clear);
      EXPECT_EQ(color_at({0.5f, 63.5f}), colors[2]);
      EXPECT_EQ(color_at({32.5f, 1.5f}), colors[0]);
      EXPECT_EQ(color_at({60.5f, 32.5f}), colors[1]);
      EXPECT_EQ(color_at({59.5f, 32.5f}), d.ctx.clear);
      if (rounded) {
        REQUIRE_EQ(d.dl.quads.len, 1u);
        for (const auto& q : d.dl.quads) {
          EXPECT_EQ(q.kind, gpu::QuadBorder);
          u16 recorded[] = {q.u0, q.v0, q.u1, q.softness};
          for (u32 i = 0; i < 4; i++) EXPECT_EQ(recorded[(i + turn) % 4], gpu::fx(widths[i]));
          EXPECT_EQ(q.radius[turn], gpu::fx(12));
          EXPECT_EQ(q.radius[(turn + 3) % 4], 0);
        }
      }
    }
  }
}

TEST(ui_paint_otp_divider_pixels) {
  Color red = rgb(0xE11D48), paper = rgb(0x171717);
  const f32 scales[] = {1, 1.25f, 1.5f, 2};
  for (f32 scale : scales) {
    Doc d(3, {80, 40}, scale);
    auto* root = d.add(nullptr, {0, 0, 80, 40}, bg(0x171717));
    Style slot = bordered(0x171717, 1, red);
    slot.radius[CornerTopLeft] = slot.radius[CornerBottomLeft] = 6;
    d.add(root, {4, 2, 40, 38}, slot);
    slot.layout.border[SideLeft] = 0;
    slot.radius[CornerTopLeft] = slot.radius[CornerBottomLeft] = 0;
    slot.radius[CornerTopRight] = slot.radius[CornerBottomRight] = 6;
    d.add(root, {40, 2, 76, 38}, slot);
    d.paint();
    i32 w = (i32)(80 * scale), h = (i32)(40 * scale), x = w / 2, bw = (i32)scale;
    test_gpu::Canvas cpu(w, h);
    cpu.render(d.dl);
    for (i32 y = (i32)floorf(2 * scale + 0.5f) + bw; y < (i32)floorf(38 * scale + 0.5f) - bw; y++) {
      EXPECT_EQ(cpu.at(x - bw - 1, y), paper);
      for (i32 i = 1; i <= bw; i++) EXPECT_EQ(cpu.at(x - i, y), red);
      EXPECT_EQ(cpu.at(x, y), paper);
    }
    if (scale == 1.5f) {
      gpu::Backend* backends[8];
      u32 n = test_gpu::gpu_backends(backends, IW_COUNT(backends));
      for (u32 i = 0; i < n; i++) {
        test_gpu::Canvas gpu(backends[i], w, h);
        gpu.render(d.dl);
        EXPECT_EQ(test_gpu::compare(cpu, gpu, 2).over, 0u);
      }
    }
  }
}

// WARP runs even on Windows machines with no hardware adapter.
void check_border_parity(gpu::DrawList& dl, test_gpu::Canvas& cpu, void (*check)(const test_gpu::Canvas&) = nullptr,
                         u8 tolerance = 2) {
  cpu.render(dl);
  if (check) check(cpu);
  gpu::Backend* backends[8];
  u32 n = test_gpu::gpu_backends(backends, IW_COUNT(backends) - 1);
#if IW_OS_WINDOWS
  String error;
  auto* device = gpu::d3d11_create_device({.debug = false, .warp = true}, &error);
  REQUIRE(device);
  auto* warp = gpu::create_d3d11_backend(device, nullptr, &error);
  REQUIRE(warp);
  backends[n++] = warp;
#endif
  Array<u8> low, high;
  if (check) {
    low.append(cpu.px.data, cpu.px.len);
    high.append(cpu.px.data, cpu.px.len);
  }
  for (u32 i = 0; i < n; i++) {
    test_gpu::Canvas gpu(backends[i], cpu.w, cpu.h);
    gpu.render(dl);
    if (check) {
      check(gpu);
      for (u32 k = 0; k < gpu.px.len; k++) {
        low[k] = min(low[k], gpu.px[k]);
        high[k] = max(high[k], gpu.px[k]);
      }
    }
    auto diff = test_gpu::compare(cpu, gpu, tolerance);
    EXPECTF(!diff.over, "%.*s: %u pixels, worst %u at %d,%d", (int)gpu.backend->name().len(), gpu.backend->name().ptr,
            diff.over, diff.worst, diff.x, diff.y);
  }
  // The range of each channel checks every pair, not just GPUs against CPU.
  for (u32 k = 0; k < low.len; k++)
    REQUIRE(high[k] - low[k] <= tolerance);
}

void check_border_pixels(Doc& d, test_gpu::Canvas& cpu) {
  d.paint();
  check_border_parity(d.dl, cpu);
}

Style top_stroke(f32 width, f32 radius) {
  Style st = {};
  st.layout.border[SideTop] = width;
  st.border_color[SideTop] = rgb(0xFF0000);
  st.radius[CornerTopLeft] = radius;
  return st;
}

TEST(ui_paint_border_clip_budget) {
  Doc d(344, {64, 64});
  auto* root = d.add(nullptr, {0, 0, 64, 64});
  Style st = bordered(0, 1, rgb(0), 32);
  st.background = {};
  st.layout.border[SideTop] = st.layout.border[SideBottom] = 2;
  st.border_style = LineStyle::Dashed;
  Color colors[] = {rgb(0xFF0000), rgb(0x008800), rgb(0x0000FF), rgb(0x663300)};
  for (u32 i = 0; i < 4; i++) st.border_color[i] = colors[i];
  d.add(root, {0, 0, 64, 64}, st);
  test_gpu::Canvas cpu(64, 64);
  check_border_pixels(d, cpu);
  u32 seen = 0;
  for (i32 y = 0; y < 64; y++)
    for (i32 x = 0; x < 64; x++)
      for (u32 i = 0; i < 4; i++) {
        Color p = cpu.at(x, y), c = colors[i];
        if (abs((i32)p.r - c.r) + abs((i32)p.g - c.g) + abs((i32)p.b - c.b) <= 10) seen |= 1u << i;
      }
  EXPECT_EQ(seen, 15u);
  REQUIRE(d.dl.clips.len <= 2);
  for (u32 i = 1; i < 342; i++) d.add(root, {0, 0, 64, 64}, st);
  paint_invalidate(&d.doc);
  d.paint();
  EXPECT(d.dl.clips.len <= 2);
  EXPECT_EQ(d.dl.quads.len, 342u);
}

TEST(ui_paint_border_thick_single_side) {
  Doc d(1, {64, 20});
  auto st = top_stroke(14, 4);
  for (auto& r : st.radius) r = 4;
  d.add(nullptr, {0, 0, 64, 20}, st);
  test_gpu::Canvas cpu(64, 20);
  check_border_pixels(d, cpu);
  for (i32 y = 0; y < 20; y++) EXPECT_EQ(cpu.at(32, y), y < 14 ? rgb(0xFF0000) : d.ctx.clear);
}

TEST(ui_paint_border_skewed_padding) {
  Doc d(2, {64, 192});
  auto* root = d.add(nullptr, {0, 0, 64, 192});
  auto st = top_stroke(14, 16);
  st.has_transform = true;
  st.transform.skew_y = 63.4349488f;
  st.transform.origin_x = st.transform.origin_y = len_pct(0);
  d.add(root, {0, 0, 64, 64}, st);
  test_gpu::Canvas cpu(64, 192);
  check_border_pixels(d, cpu);
  EXPECT_EQ(cpu.at(14, 47), d.ctx.clear);
  EXPECT_EQ(cpu.at(14, 35), rgb(0xFF0000));
}

TEST(ui_paint_border_rounded_ancestor) {
  Doc d(2, {64, 64});
  Style clip = {};
  for (auto& r : clip.radius) r = 12;
  clip.layout.overflow_x = clip.layout.overflow_y = Overflow::Hidden;
  auto* parent = d.add(nullptr, {0, 0, 64, 64}, clip);
  auto st = top_stroke(2, 2);
  st.radius[CornerTopRight] = 24;
  d.add(parent, {0, 0, 64, 64}, st);
  test_gpu::Canvas cpu(64, 64);
  check_border_pixels(d, cpu);
  EXPECT_EQ(cpu.at(3, 0), d.ctx.clear);
  EXPECT_EQ(cpu.at(17, 0), rgb(0xFF0000));
}

TEST(ui_paint_border_continuous_dash_phase) {
  Doc d(1, {512, 100});
  auto st = bordered(0, 4, rgb(0xFF0000), 32);
  st.background = {};
  st.layout.border[SideTop] = st.layout.border[SideBottom] = 8;
  st.border_style = LineStyle::Dashed;
  d.add(nullptr, {0, 0, 512, 100}, st);
  test_gpu::Canvas cpu(512, 100);
  check_border_pixels(d, cpu);
  u32 gaps = 0;
  for (i32 x = 455; x < 500; x++) {
    if (cpu.at(x, 5) != d.ctx.clear) continue;
    gaps++;
    EXPECT(!(cpu.at(x-1, 5) == rgb(0xFF0000) && cpu.at(x+1, 5) == rgb(0xFF0000)));
  }
  EXPECT(gaps > 5 && gaps < 40);
}

TEST(ui_paint_border_elliptical_padding) {
  Doc d(1, {64, 64});
  d.add(nullptr, {0, 0, 64, 64}, top_stroke(30, 32));
  test_gpu::Canvas cpu(64, 64);
  check_border_pixels(d, cpu);
  EXPECT_EQ(cpu.at(5, 31), d.ctx.clear);
  EXPECT_EQ(cpu.at(5, 27), rgb(0xFF0000));
}

TEST(ui_paint_asymmetric_padding_clip_and_inset) {
  static const Shadow ring = {.spread = 1, .color = rgb(0x008000), .inset = true};
  static const ShadowList shadows = {&ring, 1};
  static const Shadow blur = {.blur = 4, .spread = 1, .color = rgb(0x008000), .inset = true};
  static const ShadowList blurred = {&blur, 1};
  enum Layer { Border, Child, Inset, Blurred };
  const Layer layers[] = {Border, Child, Inset, Blurred};
  for (int pose = 0; pose < 3; pose++) {
    int sx = pose == 1 ? 2 : 1;
    for (Layer layer : layers) {
      Doc d(3, {(f32)(64 * sx), 64});
      auto* root = d.add(nullptr, {0, 0, (f32)(64 * sx), 64}, bg(0xFFFFFF));
      auto st = top_stroke(30, 32);
      if (sx != 1) {
        st.has_transform = true;
        st.transform.scale_x = (f32)sx;
        st.transform.origin_x = st.transform.origin_y = len_pct(0);
      } else if (pose == 2) {
        st.has_transform = true;
        st.transform.rotate = 90;
      }
      if (layer == Child) st.layout.overflow_x = st.layout.overflow_y = Overflow::Hidden;
      if (layer == Inset || layer == Blurred) {
        st.border_color[SideTop] = {};
        st.shadows = layer == Inset ? &shadows : &blurred;
      }
      auto* box = d.add(root, {0, 0, 64, 64}, st);
      if (layer == Child) d.add(box, {0, 0, 64, 64}, bg(0x0000FF));
      test_gpu::Canvas cpu(64 * sx, 64);
      d.paint();
      check_border_parity(d.dl, cpu, nullptr, 1);
      // (2,30) lies in the border, outside the 32x2 padding ellipse.
      auto pixel = [&](int x, int y) {
        return pose == 2 ? cpu.at(63 - y, x) : cpu.at(x * sx, y);
      };
      Color corner = pixel(2, 30);
      Color expected = layer == Inset || layer == Blurred ? rgb(0xFFFFFF) : rgb(0xFF0000);
      EXPECTF(corner == expected, "layer %d pose %d at local (2,30): RGB %u/%u/%u",
              (int)layer, pose, corner.r, corner.g, corner.b);
      Color edge = pixel(40, 30);
      if (layer == Blurred) EXPECT(edge.r > 0 && edge.r < edge.g && edge.r == edge.b);
      else EXPECT_EQ(edge, layer == Child ? rgb(0x0000FF) : layer == Inset ? ring.color : rgb(0xFFFFFF));
      EXPECT_EQ(pixel(40, 48), layer == Child ? rgb(0x0000FF) : rgb(0xFFFFFF));
    }
  }
}

TEST(ui_paint_padding_mixed_radius_cap) {
  Doc d(3, {64, 64});
  auto* root = d.add(nullptr, {0, 0, 64, 64}, bg(0xFFFFFF));
  auto st = top_stroke(2, 48);
  st.layout.border[SideLeft] = 2;
  st.layout.border[SideBottom] = 4;
  st.radius[CornerBottomRight] = 8;
  st.layout.overflow_x = st.layout.overflow_y = Overflow::Hidden;
  auto* box = d.add(root, {0, 0, 64, 64}, st);
  d.add(box, {0, 0, 64, 64}, bg(0x0000FF));
  d.paint();
  test_gpu::Canvas cpu(64, 64);
  check_border_parity(d.dl, cpu, nullptr, 1);
  EXPECT_EQ(cpu.at(12, 12), rgb(0x0000FF));
  EXPECT_EQ(cpu.at(2, 2), rgb(0xFFFFFF));
}

TEST(ui_paint_padding_fractional_hard_clip) {
  for (int scene = 0; scene < 4; scene++) {
    int top = scene == 2 ? 2 : 0;
    Doc d(5, {64, 64});
    auto* root = d.add(nullptr, {0, 0, 64, 64}, bg(0xFFFFFF));
    Style ancestor = {};
    ancestor.layout.overflow_x = ancestor.layout.overflow_y = Overflow::Hidden;
    ancestor.radius[CornerTopRight] = scene ? 8 : 0;
    auto* parent = d.add(root, {8, (f32)top, 56, 64}, ancestor);
    auto st = top_stroke(1.8f, 32);
    st.layout.overflow_x = st.layout.overflow_y = Overflow::Hidden;
    auto* box = d.add(parent, {-8, (f32)-top, 56, (f32)(64 - top)}, st);
    if (scene == 3) {
      Style wrapper = {};
      wrapper.layout.overflow_x = wrapper.layout.overflow_y = Overflow::Hidden;
      box = d.add(box, {0, 1, 64, 64}, wrapper);
    }
    d.add(box, {0, 0, 64, 64}, bg(0x0000FF));
    d.paint();
    test_gpu::Canvas cpu(64, 64);
    check_border_parity(d.dl, cpu, nullptr, 1);
    EXPECT_EQ(cpu.at(40, 1), top == 0 ? rgb(0x0000FF) : rgb(0xFFFFFF));
    EXPECT_EQ(cpu.at(40, 2), rgb(0x0000FF));
    EXPECT_EQ(cpu.at(56, 2), rgb(0xFFFFFF));
    EXPECT_EQ(cpu.at(55, 2), scene ? rgb(0xFFFFFF) : rgb(0x0000FF));
  }
}

TEST(ui_paint_padding_dirty_child_bounds) {
  Doc d(3, {1000, 1000});
  Style ancestor = {};
  ancestor.layout.overflow_x = ancestor.layout.overflow_y = Overflow::Hidden;
  ancestor.radius[CornerTopRight] = 8;
  auto* root = d.add(nullptr, {0, 0, 1000, 1000}, ancestor);
  auto st = top_stroke(1.8f, 32);
  st.layout.overflow_x = st.layout.overflow_y = Overflow::Hidden;
  auto* box = d.add(root, {10, 10, 74, 74}, st);
  auto* child = d.add(box, {0, 0, 1000, 1000}, bg(0x0000FF));
  d.paint();
  d.style(child).background = rgb(0x00FF00);
  mark_dirty(child, DirtyPaint);
  auto update = d.paint();
  EXPECT(!update.full);
  REQUIRE_EQ(d.dl.damage.len, 1u);
  EXPECT_EQ(d.dl.damage[0], (RectI{9, 10, 75, 75}));
}

void check_padding_blur_work(gpu::CornerRadii radii, u32 sample_limit) {
  gpu::DrawList dl;
  dl.reset();
  dl.clear = rgb(0xFFFFFF);
  dl.shadow({0, 0, 1000, 1000}, radii, {}, 4, 1, rgb(0x008000), true);
  test_gpu::Canvas fast(gpu::create_cpu_backend(nullptr, {.threads = 1}), 1000, 1000);
  test_gpu::Canvas ref(gpu::create_cpu_backend(nullptr, {.reference = true, .threads = 1}), 1000, 1000);
  test_gpu::Canvas* canvases[] = {&fast, &ref};
  for (auto* canvas : canvases) {
    iw_test_ellipse_pixels = iw_test_ellipse_steps = 0;
    canvas->render(dl);
    if (canvas == &fast) {
      EXPECTF(iw_test_ellipse_pixels > 0 && iw_test_ellipse_pixels < sample_limit, "%llu samples", iw_test_ellipse_pixels);
    } else EXPECT_EQ(iw_test_ellipse_pixels, 1000000u);
    EXPECTF(iw_test_ellipse_steps > 0 && iw_test_ellipse_steps < 24 * 50000, "%llu steps", iw_test_ellipse_steps);
  }
  EXPECT_EQ(fast.at(500, 500), rgb(0xFFFFFF));
  EXPECT(fast.at(500, 0).g > fast.at(500, 0).r);
  EXPECT_EQ(memcmp(fast.px.data, ref.px.data, fast.px.len), 0);
}

TEST(ui_paint_padding_blur_perimeter_work) {
  check_padding_blur_work({.tl = {32, 2}}, 50000);
  // The cut-out corners are sampled, but only the narrow ring needs integration.
  check_padding_blur_work({{499, 498}, {499, 498}, {499, 498}, {499, 498}}, 300000);
}

TEST(ui_paint_border_anisotropic_missing_corner) {
  Doc d(2, {24, 256});
  auto* root = d.add(nullptr, {0, 0, 24, 256});
  Style s = {};
  s.layout.border[SideBottom] = 4;
  s.border_color[SideBottom] = rgb(0xFF0000);
  s.radius[CornerBottomRight] = 6;
  s.has_transform = true;
  s.transform.origin_x = s.transform.origin_y = len_pct(0);
  s.transform.scale_x = 0.25f;
  s.transform.scale_y = 4;
  s.transform.translate_x = len_px(0.25f);
  d.add(root, {0, 0, 64, 64}, s);
  test_gpu::Canvas cpu(24, 256);
  check_border_pixels(d, cpu);
  for (i32 y = 0; y < 240; y++) EXPECT_EQ(cpu.at(0, y), d.ctx.clear);
  EXPECT_EQ(cpu.at(8, 244), rgb(0xFF0000));
}

TEST(ui_paint_border_thin_large_box) {
  Doc d(1, {1024, 768});
  auto s = bordered(0, 1, rgb(0xFF0000));
  s.background = {};
  s.layout.border[SideLeft] = 0;
  s.radius[CornerTopRight] = s.radius[CornerBottomRight] = 6;
  d.add(nullptr, {0, 0, 1024, 768}, s);
  test_gpu::Canvas cpu(1024, 768), reference(1024, 768, true);
  check_border_pixels(d, cpu);
  reference.render(d.dl);
  EXPECT_EQ(test_gpu::compare(cpu, reference, 0).over, 0u);
  EXPECT_EQ(cpu.at(0, 384), d.ctx.clear);
  EXPECT_EQ(cpu.at(1023, 384), rgb(0xFF0000));
}

TEST(ui_paint_border_arc_adjacent_colors) {
  Doc d(1, {64, 64});
  auto s = top_stroke(1, 32);
  s.layout.border[SideLeft] = 1;
  s.border_color[SideLeft] = rgb(0xFF0000);
  s.layout.border[SideBottom] = 16;
  s.border_color[SideBottom] = rgb(0x0000FF);
  d.add(nullptr, {0, 0, 64, 64}, s);
  test_gpu::Canvas cpu(64, 64);
  check_border_pixels(d, cpu);
  Color arc = cpu.at(9, 9);
  EXPECT(arc.r == 255 && arc.g < 120 && arc.b == arc.g);
  EXPECT_EQ(cpu.at(24, 50), rgb(0x0000FF));
}

TEST(ui_paint_border_exact_color_join) {
  Doc d(1, {64, 64});
  auto s = bordered(0, 8, rgb(0xFF0000), 8);
  s.background = {};
  s.border_color[SideLeft] = s.border_color[SideRight] = rgb(0x0000FF);
  d.add(nullptr, {13, 7, 60, 58}, s);
  test_gpu::Canvas cpu(64, 64);
  check_border_pixels(d, cpu);
  Color tie = cpu.at(19, 13);
  EXPECT(tie.r >= 127 && tie.r <= 128 && tie.g == 0 && tie.b >= 127 && tie.b <= 128);
  EXPECT_EQ(cpu.at(18, 13), rgb(0x0000FF));
}

TEST(ui_paint_border_dots_owning_width) {
  Doc d(1, {200, 20});
  auto s = bordered(0, 1, rgb(0xFF0000));
  s.background = {};
  s.layout.border[SideRight] = 20;
  s.border_style = LineStyle::Dotted;
  d.add(nullptr, {0, 0, 200, 20}, s);
  test_gpu::Canvas cpu(200, 20);
  check_border_pixels(d, cpu);
  u32 dots = 0, gaps = 0;
  for (i32 x = 20; x < 180; x++) {
    dots += cpu.at(x, 0) == rgb(0xFF0000);
    gaps += cpu.at(x, 0) == d.ctx.clear;
  }
  EXPECT_EQ(dots, 80u);
  EXPECT_EQ(gaps, 80u);
}

TEST(ui_paint_border_thick_side_across_corner) {
  Doc d(1, {100, 20});
  Style s = top_stroke(14, 10);
  for (auto& r : s.radius) r = 10;
  d.add(nullptr, {0, 0, 100, 20}, s);
  test_gpu::Canvas cpu(100, 20);
  check_border_pixels(d, cpu);
  for (i32 x = 8; x <= 11; x++) {
    EXPECT_EQ(cpu.at(x, 12), rgb(0xFF0000));
    EXPECT_EQ(cpu.at(x, 14), d.ctx.clear);
  }
}

TEST(ui_paint_border_thick_dots_across_midpoint) {
  Doc d(1, {200, 20});
  Style s = top_stroke(16, 2);
  for (auto& r : s.radius) r = 2;
  s.border_style = LineStyle::Dotted;
  d.add(nullptr, {0, 0, 200, 20}, s);
  test_gpu::Canvas cpu(200, 20);
  check_border_pixels(d, cpu);
  for (i32 y = 10; y < 15; y++) {
    EXPECT_EQ(cpu.at(100, y), rgb(0xFF0000));
    EXPECT_EQ(cpu.at(116, y), d.ctx.clear);
  }
  EXPECT_EQ(cpu.at(100, 16), d.ctx.clear);
}

TEST(ui_paint_border_six_pixel_join) {
  Doc d(1, {128, 128});
  Style s = bordered(0, 6, rgb(0xFF0000), 1);
  s.background = {};
  s.border_color[SideLeft] = s.border_color[SideRight] = rgb(0x0000FF);
  d.add(nullptr, {0, 0, 128, 128}, s);
  test_gpu::Canvas cpu(128, 128);
  check_border_pixels(d, cpu);
  for (i32 i = 1; i < 6; i++) {
    Color tie = cpu.at(i, i);
    EXPECT(tie.r >= 127 && tie.r <= 128 && tie.g == 0 && tie.b >= 127 && tie.b <= 128);
    EXPECT_EQ(cpu.at(i - 1, i), rgb(0x0000FF));
  }
}

TEST(ui_paint_border_arc_over_opposite_band) {
  Doc d(1, {64, 64});
  auto s = top_stroke(1, 32);
  s.layout.border[SideLeft] = 1;
  s.border_color[SideLeft] = rgb(0xFF0000);
  s.layout.border[SideBottom] = 56;
  s.border_color[SideBottom] = rgb(0x0000FF);
  d.add(nullptr, {0, 0, 64, 64}, s);
  test_gpu::Canvas cpu(64, 64);
  check_border_pixels(d, cpu);
  Color arc = cpu.at(9, 9);
  EXPECT(arc.r == 255 && arc.g >= 81 && arc.g <= 83 && arc.b == arc.g);
  EXPECT_EQ(cpu.at(10, 10), rgb(0x0000FF));  // inside the adjoining sides' padding ellipse
}

TEST(ui_paint_border_square_round_dot_centerline) {
  Doc d(1, {192, 20});
  auto s = top_stroke(16, 0);
  s.border_style = LineStyle::Dotted;
  d.add(nullptr, {0, 0, 192, 20}, s);
  test_gpu::Canvas cpu(192, 20);
  check_border_pixels(d, cpu);
  EXPECT_EQ(cpu.at(86, 0), d.ctx.clear);
  EXPECT_EQ(cpu.at(86, 15), d.ctx.clear);
  EXPECT_EQ(cpu.at(86, 8), rgb(0xFF0000));
  for (i32 y = 0; y < 8; y++) EXPECT_EQ(cpu.at(86, y), cpu.at(86, 15 - y));
}

TEST(ui_paint_border_scaled_dash_end) {
  Doc d(1, {97, 80});
  auto s = top_stroke(4, 0);
  s.radius[CornerTopRight] = 4;
  s.border_style = LineStyle::Dashed;
  s.has_transform = true;
  s.transform.scale_y = 4;
  s.transform.origin_x = s.transform.origin_y = len_pct(0);
  s.transform.translate_x = len_px(0.25f);
  d.add(nullptr, {0, 0, 96, 20}, s);
  test_gpu::Canvas cpu(97, 80);
  check_border_pixels(d, cpu);
  EXPECT_EQ(cpu.at(3, 8), rgb(0xFF0000));
  EXPECT_EQ(cpu.at(4, 8), rgb(0xFFBFBF));
  EXPECT_EQ(cpu.at(5, 8), d.ctx.clear);
}

TEST(ui_paint_border_uniform_pattern_aa) {
  gpu::DrawList dl;
  dl.reset();
  const f32 square[4] = {}, curved[4] = {6,12,0,0};
  Color white = rgb(0xFFFFFF), red = rgb(0xFF0000);
  dl.clip = dl.add_transform({1, 0, 0, 4, 0.25f, 0});
  dl.bordered({0,0,96,20}, white, square, 4, red, gpu::BorderDashed);
  dl.clip = dl.add_transform({4, 0, 0, 1, 100, 0.25f});
  dl.bordered({0,0,20,96}, white, square, 4, red, gpu::BorderDashed);
  dl.clip = dl.add_transform({1, 0, 0, 4, 0.25f, 100});
  dl.bordered({0,0,96,20}, white, square, 4, red, gpu::BorderDotted);
  dl.clip = dl.add_transform({1, 0, 0, 4, 185.25f, 0});
  dl.bordered({0,0,24,30}, white, curved, 4, red, gpu::BorderDashed);
  // Both widths put the square top-left join on the seam of a rounded path.
  const f32 mixed[4] = {0,9,0,0};
  for (i32 copy = 0; copy < 2; copy++) {
    dl.clip = copy ? dl.add_transform({1, 0, 0, 1, 0, 24}) : 0;
    dl.bordered({100,120,136,138}, white, mixed, 8, red, gpu::BorderDashed);
    dl.bordered({140,120,178,138}, white, mixed, 8, red, gpu::BorderDashed);
  }
  const f32 small_radii[4] = {1,1,1,1};
  dl.clip = dl.add_transform({1, 1, 0, 1, 185, 130.375f});
  dl.bordered({0,0,7,41}, white, small_radii, 4, red, gpu::BorderDotted);
  test_gpu::Canvas cpu(212, 182);
  check_border_parity(dl, cpu, [](const test_gpu::Canvas& c) {
    // Both first dashes end a quarter pixel past the device pixel boundary.
    EXPECT_EQ(c.at(8,8), rgb(0xFFBFBF));
    EXPECT_EQ(c.at(108,8), rgb(0xFFBFBF));
    // Dot center (4,2), sample offset (1.25,-1.125): about 92% coverage.
    Color dot = c.at(5,103);
    EXPECT(dot.r == 255 && dot.g >= 20 && dot.g <= 22 && dot.b == dot.g);
    // At local x = 3.5 the right-side phase increases downward: 36.7% red under shear.
    Color center = c.at(188,142);
    EXPECT(center.r == 255 && center.g >= 160 && center.g <= 162 && center.b == center.g);
    // Six straight units then two along the radius-10 arc: about 25% coverage.
    Color arc = c.at(199,8);
    EXPECT(arc.r == 255 && arc.g >= 190 && arc.g <= 192 && arc.b == arc.g);
    const i32 rows[] = {121, 145}, columns[] = {101, 141};
    for (i32 y : rows) {
      for (i32 x : columns) {
        Color join = c.at(x,y);
        EXPECT(join.r == 255 && join.g >= 127 && join.g <= 128 && join.b == join.g);
      }
    }
  });
}

TEST(ui_paint_border_randomized_joins) {
  // Exercise the renderer directly: UI boxes and border widths normally snap to integer pixels.
  constexpr i32 cells = 6, pitch = 36;
  gpu::DrawList dl;
  dl.reset();
  Rng rng = {.state = 0x212};
  for (i32 i = 0; i < cells * cells + 4; i++) {
    f32 step = i % 2 ? 0.25f : 1.0f;
    f32 x = (f32)(i % cells * pitch) + step, y = (f32)(i / cells * pitch) + step;
    Rect box = {x, y, x + 16 + step * (1 + rng.below(14)), y + 16 + step * (1 + rng.below(14))};
    u16 w[4], r[4];
    for (u32 j = 0; j < 4; j++) {
      w[j] = gpu::fx(step * (f32)rng.below(14));
      r[j] = gpu::fx(step * (f32)(1 + rng.below(12)));
    }
    if (i % 3 == 0) w[0] = w[3] = gpu::fx((f32)(3 + 3 * rng.below(3)));  // exact and near diagonal ties
    auto pattern = i % 3 == 0 ? gpu::BorderSolid : (i % 3 == 1 ? gpu::BorderDotted : gpu::BorderDashed);
    dl.clip = 0;
    if (i >= cells * cells) {
      // The reviewed layouts occupy a separate band below the random grid.
      i32 fixture = i - cells * cells;
      for (u32 j = 0; j < 4; j++) w[j] = r[j] = 0;
      if (fixture == 0) {
        box = {0, 216, 64, 280};
        w[0] = w[3] = gpu::fx(1); w[2] = gpu::fx(56); r[0] = gpu::fx(32);
        pattern = gpu::BorderSolid;
      } else if (fixture == 1) {
        box = {0, 282, 192, 302};
        w[0] = gpu::fx(16);
        pattern = gpu::BorderDotted;
      } else if (fixture == 2) {
        box = {0, 0, 96, 20};
        w[0] = r[1] = gpu::fx(4);
        pattern = gpu::BorderDashed;
        dl.clip = dl.add_transform({1, 0, 0, 4, 0.25f, 304});
      } else {
        box = {0, 0, 32, 32};
        r[0] = gpu::fx(16); w[0] = w[3] = gpu::fx(1); w[2] = gpu::fx(29);
        pattern = gpu::BorderSolid;
        dl.clip = dl.add_transform({1, 0, 0, 1, 120.5f, 304.5f});
      }
    } else if (i % 3 != 0 && i % 4 == 1) {
      // Oblique, anisotropic frames exercise curved dash ends and dot normals too.
      box = {0, 0, box.w(), box.h()};
      dl.clip = dl.add_transform({0.75f, 0.125f, 0.125f, 1.25f, x, y});
    }
    f32 widths[4], radii[4];
    Color colors[4] = {};
    for (u32 j = 0; j < 4; j++) {
      widths[j] = w[j] / 16.0f; radii[j] = r[j] / 16.0f;
      if (w[j]) colors[j] = rgb(rng.next());
    }
    dl.side_border(box, widths, colors, radii, pattern);
  }
  // Same shape in two tiles, once with identity geometry and once translated.
  for (i32 copy = 0; copy < 2; copy++) {
    dl.clip = copy ? dl.add_transform({1, 0, 0, 1, 112, 0}) : 0;
    auto& q = dl.rect({1, 386, 101, 450}, rgb(0xFF0000));
    q.kind = gpu::QuadBorder;
    q.u0 = gpu::fx(12); q.radius[0] = gpu::fx(16);
    q.border = 16 * gpu::BorderDashed + 1;
    dl.batches.last().needs |= gpu::NeedsEffects | gpu::NeedsSideBorder;
  }
  dl.clip = 0;
  f32 wide[] = {16,0,136,1}, radius[] = {114,0,0,0};
  Color red_blue[] = {rgb(0xFF0000),{},rgb(0x0000FF),rgb(0xFF0000)};
  dl.side_border({0,452,228,680}, wide, red_blue, radius, gpu::BorderSolid);
  test_gpu::Canvas cpu(228, 680);
  check_border_parity(dl, cpu, [](const test_gpu::Canvas& c) {
    Color near = c.at(3,545);
    EXPECT(near.r >= 126 && near.r <= 129 && near.g == 0 && near.b >= 126 && near.b <= 129);
    for (i32 y = 385; y < 451; y++)
      EXPECTF(memcmp(c.px.data + 4 * y * c.w, c.px.data + 4 * (y * c.w + 112), 102 * 4) == 0,
              "%.*s: translated border differs on row %d", (int)c.backend->name().len(), c.backend->name().ptr, y);
  });
}

TEST(ui_paint_border_padding_ellipse_tie) {
  Doc d(1, {34, 34});
  auto s = top_stroke(1, 16);
  s.layout.border[SideLeft] = 1;
  s.border_color[SideLeft] = rgb(0xFF0000);
  s.layout.border[SideBottom] = 29;
  s.border_color[SideBottom] = rgb(0x0000FF);
  d.add(nullptr, {0, 0, 32, 32}, s);
  // Paint snaps pure UI translations. Set the renderer's transform directly
  // so the pixel center at (7.5,4.5) samples the exact local tie (7,4).
  d.paint();
  u16 clip = d.dl.add_transform({1, 0, 0, 1, 0.5f, 0.5f});
  for (auto& q : d.dl.quads) q.clip = clip;
  test_gpu::Canvas cpu(34, 34);
  check_border_parity(d.dl, cpu);
  Color tie = cpu.at(7, 4);  // 9^2 + 12^2 = 15^2: half red, half blue, no background.
  EXPECT(tie.r >= 127 && tie.r <= 128 && tie.g == 0 && tie.b >= 127 && tie.b <= 128);
  EXPECT_EQ(cpu.at(8, 4), rgb(0x0000FF));  // one pixel inside the padding circle
}

TEST(ui_paint_border_dash_integer_scroll) {
  for (i32 offset = 0; offset <= 1; offset++) {
    Doc d(1, {101, 64});
    auto s = top_stroke(12, 16);
    s.border_style = LineStyle::Dashed;
    d.add(nullptr, {0, 0, 100, 64}, s);
    d.paint();
    if (offset) {
      u16 clip = d.dl.add_transform({1, 0, 0, 1, (f32)offset, 0});
      for (auto& q : d.dl.quads) q.clip = clip;
    }
    test_gpu::Canvas cpu(101, 64);
    check_border_parity(d.dl, cpu);
    EXPECT_EQ(cpu.at(11 + offset, 11), rgb(0xFFB9B9));
  }
}

TEST(ui_paint_border_styles) {
  Doc d(16, {300, 100});
  Element* root = d.add(nullptr, {0, 0, 300, 100}, bg(0xFFFFFF));
  Style dashed = bordered(0, 1, rgb(0x00FF00));
  dashed.background = Color{};
  dashed.border_style = LineStyle::Dashed;
  d.add(root, {0, 0, 61, 31}, dashed);
  Style dotted = bordered(0, 4, rgb(0x0000FF));
  dotted.background = Color{};
  dotted.border_style = LineStyle::Dotted;
  d.add(root, {100, 0, 160, 40}, dotted);
  Style dbl = bordered(0, 3, rgb(0xFF0000));
  dbl.background = Color{};
  dbl.border_style = LineStyle::Double;
  d.add(root, {200, 0, 260, 40}, dbl);
  Style outline = {};
  outline.outline_style = LineStyle::Dashed;
  outline.outline_width = 1;
  outline.outline_color = rgb(0xFFFF00);
  d.add(root, {10, 50, 70, 80}, outline);
  Style bottom = bg(0xFFFFFF);  // border-b border-dashed: one side, clipped to it
  bottom.layout.border[SideBottom] = 2;
  bottom.border_color[SideBottom] = rgb(0xFF00FF);
  bottom.border_style = LineStyle::Dashed;
  d.add(root, {100, 60, 200, 90}, bottom);
  d.paint();
  // Dashed and dotted borders are the renderer's patterned rects: one quad each.
  u32 dashes = 0, dots = 0, outlines = 0, sides = 0;
  for (const gpu::Quad& q : d.dl.quads) {
    if (q.border_color == rgb(0x00FF00)) {
      dashes++;
      EXPECT_EQ(quad_rect(q), (Rect{0, 0, 61, 31}));
      EXPECT_EQ(q.u0, gpu::BorderDashed);
      EXPECT_EQ(q.border, gpu::fx(1));
    }
    if (q.border_color == rgb(0x0000FF)) {
      dots++;
      EXPECT_EQ(q.u0, gpu::BorderDotted);
      EXPECT_EQ(q.border, gpu::fx(4));
    }
    if (q.border_color == rgb(0xFFFF00)) {
      outlines++;
      EXPECT_EQ(quad_rect(q), (Rect{9, 49, 71, 81}));
      EXPECT_EQ(q.u0, gpu::BorderDashed);
    }
    if (q.kind == gpu::QuadBorder && q.color == rgb(0xFF00FF)) {
      sides++;
      EXPECT_EQ(q.border, 16 * gpu::BorderDashed + (1 << SideBottom));
      EXPECT_EQ(q.u1, gpu::fx(2));
    }
  }
  EXPECT_EQ(dashes, 1);
  EXPECT_EQ(dots, 1);
  EXPECT_EQ(outlines, 1);
  EXPECT_EQ(sides, 1);
  EXPECT(d.dl.batches[0].needs & gpu::NeedsEffects);
  // Double: two bands a third of the width each.
  u32 bands = 0;
  for (const gpu::Quad& q : d.dl.quads) {
    if (q.border_color != rgb(0xFF0000)) continue;
    EXPECT_EQ(q.border, gpu::fx(1));
    EXPECT(quad_rect(q) == (Rect{200, 0, 260, 40}) || quad_rect(q) == (Rect{202, 2, 258, 38}));
    bands++;
  }
  EXPECT_EQ(bands, 2);
  // Pixels: dashes and gaps along the top edge, nothing inside the box.
  Shot shot(300, 100);
  shot.render(d.dl);
  u32 on = 0;
  for (i32 x = 0; x < 61; x++) on += shot.at(x, 0) == rgb(0x00FF00);
  EXPECT(on > 20 && on < 50);
  EXPECT_EQ(shot.at(30, 15), rgb(0xFFFFFF));
  u32 bottom_on = 0;
  for (i32 x = 100; x < 200; x++) bottom_on += shot.at(x, 89) == rgb(0xFF00FF);
  EXPECT(bottom_on > 30 && bottom_on < 80);
  EXPECT_EQ(shot.at(150, 75), rgb(0xFFFFFF));
}
const Shadow kRingAndShadow[] = {
    {.x = 0, .y = 0, .blur = 0, .spread = 3, .color = rgba(0x3B82F680)},  // ring: first, on top
    {.x = 0, .y = 4, .blur = 6, .spread = -1, .color = rgba(0x0000001A)},
};
const ShadowList kRingAndShadowList = {kRingAndShadow, 2};

TEST(ui_paint_box_shadows_and_rings) {
  Doc d(8, {200, 100});
  Element* root = d.add(nullptr, {0, 0, 200, 100});
  Style s = bordered(0xFFFFFF, 0, Color{}, 4);
  s.shadows = &kRingAndShadowList;
  d.add(root, {20, 20, 60, 50}, s);
  d.paint();
  REQUIRE_EQ(d.dl.quads.len, 3);
  // Last layer first, all under the background: the renderer's shadow quads, cast by the border box.
  const gpu::Quad& shadow = d.dl.quads[0];
  EXPECT_EQ(shadow.kind, gpu::QuadShadow);
  EXPECT_EQ(shadow.color, rgba(0x0000001A));
  EXPECT_EQ(quad_rect(shadow), (Rect{20, 20, 60, 50}));
  EXPECT_EQ(shadow.u0, gpu::sfx(0));
  EXPECT_EQ(shadow.v0, gpu::sfx(4));     // offset 4 down
  EXPECT_EQ(shadow.u1, gpu::sfx(-1));    // spread -1
  EXPECT_EQ(shadow.softness, gpu::fx(6));  // the CSS blur radius
  EXPECT_EQ(shadow.radius[0], gpu::fx(4));
  EXPECT_EQ(shadow.border, 16);  // under an opaque background: the cut-out shrinks a pixel
  const gpu::Quad& ring = d.dl.quads[1];
  EXPECT_EQ(ring.kind, gpu::QuadShadow);
  EXPECT_EQ(quad_rect(ring), (Rect{20, 20, 60, 50}));
  EXPECT_EQ(ring.u1, gpu::sfx(3));
  EXPECT_EQ(ring.softness, 0);
  EXPECT_EQ(ring.color, rgba(0x3B82F680));
  EXPECT_EQ(d.dl.quads[2].color, rgb(0xFFFFFF));
  EXPECT(d.dl.batches[0].needs & gpu::NeedsEffects);
  // The shadow's reach is damage: a change repaints all of it.
  Rect shadow_px = gpu::quad_bounds(shadow, d.dl.clips[shadow.clip]);
  Rect painted = d.doc.root->first->painted;
  EXPECT(painted.x0 <= shadow_px.x0 + 1e-3f && painted.y0 <= shadow_px.y0 + 1e-3f &&
         painted.x1 >= shadow_px.x1 - 1e-3f && painted.y1 >= shadow_px.y1 - 1e-3f);
}

// Rings snap their width like borders and keep sharp corners sharp (CSS's spread radius), and both
// kinds of shadow are cut out under a transparent box.
TEST(ui_paint_spread_radius_keeps_sharp_corners) {
  static const Shadow ring[] = {{.spread = 4, .color = rgb(0x00FF00)}};
  static const ShadowList list = {ring, 1};
  static const Shadow soft[] = {{.blur = 6, .spread = 2, .color = rgb(0x000000)}};
  static const ShadowList soft_list = {soft, 1};
  Doc d(8, {200, 100}, 1.5f);
  Element* root = d.add(nullptr, {0, 0, 200, 100}, bg(0xFFFFFF));
  Style sharp = bg(0xFF0000);
  sharp.shadows = &list;
  d.add(root, {20, 20, 60, 50}, sharp);
  Style hollow = {};
  hollow.shadows = &soft_list;
  d.add(root, {80, 20, 120, 50}, hollow);
  d.paint();
  const gpu::Quad* q = nullptr;
  for (const gpu::Quad& c : d.dl.quads)
    if (c.color == rgb(0x00FF00)) q = &c;
  REQUIRE(q);
  EXPECT_EQ(q->kind, gpu::QuadShadow);
  EXPECT_EQ(q->radius[0], 0);
  EXPECT_EQ(q->u1, gpu::sfx(6));  // 4 px at 1.5x: 6 device px
  Shot shot(300, 150);
  shot.render(d.dl);
  EXPECT_EQ(shot.at(24, 24), rgb(0x00FF00));  // the ring's corner pixel: square
  EXPECT_EQ(shot.at(23, 23), rgb(0xFFFFFF));
  EXPECT_EQ(shot.at(45, 45), rgb(0xFF0000));
  EXPECT_EQ(shot.at(150, 52), rgb(0xFFFFFF));  // inside the transparent box: no shadow
  Color edge = shot.at(118, 52);              // just outside it
  EXPECT(edge.r < 200 && edge.r == edge.g);
}

TEST(ui_paint_inset_shadows) {
  static const Shadow layers[] = {
      {.spread = 1, .color = rgba(0xFF000080), .inset = true},                  // inset ring
      {.x = 0, .y = 2, .blur = 4, .color = rgba(0x0000000D), .inset = true},    // inset-shadow-sm
  };
  static const ShadowList list = {layers, 2};
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 200, 100});
  Style s = bordered(0xFFFFFF, 2, rgb(0x000000), 6);
  s.shadows = &list;
  d.add(root, {20, 20, 60, 50}, s);
  d.paint();
  // Background, inset layers (last first), then the border on top.
  REQUIRE_EQ(d.dl.quads.len, 4);
  EXPECT_EQ(d.dl.quads[0].color, rgb(0xFFFFFF));
  EXPECT_EQ(d.dl.quads[0].border, 0);
  const gpu::Quad& blurred = d.dl.quads[1];
  EXPECT_EQ(blurred.kind, gpu::QuadInsetShadow);
  EXPECT_EQ(quad_rect(blurred), (Rect{22, 22, 58, 48}));  // the padding box
  EXPECT_EQ(blurred.radius[0], gpu::fx(4));               // inner radius: 6 - 2
  EXPECT_EQ(blurred.v0, gpu::sfx(2));
  EXPECT_EQ(blurred.softness, gpu::fx(4));
  EXPECT_EQ(blurred.color, rgba(0x0000000D));
  const gpu::Quad& ring = d.dl.quads[2];
  EXPECT_EQ(ring.kind, gpu::QuadInsetShadow);
  EXPECT_EQ(quad_rect(ring), (Rect{22, 22, 58, 48}));
  EXPECT_EQ(ring.u1, gpu::sfx(1));
  EXPECT_EQ(ring.softness, 0);
  const gpu::Quad& border = d.dl.quads[3];
  EXPECT_EQ(border.border_color, rgb(0x000000));
  EXPECT_EQ(border.border, gpu::fx(2));
  // Pixels: the ring inside the padding edge, the blurred layer darker at the top than at the bottom.
  Shot shot(200, 100);
  shot.render(d.dl);
  Color top = shot.at(40, 22), mid = shot.at(40, 35);
  EXPECT(top.r > 200 && top.g < 200);  // red ring at half alpha over white
  EXPECT_EQ(mid, rgb(0xFFFFFF));
  EXPECT(shot.at(40, 24).g < shot.at(40, 46).g);
}

TEST(ui_paint_outline_follows_radius) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 200, 100});
  Style s = bordered(0xFFFFFF, 0, Color{}, 4);
  s.outline_style = LineStyle::Solid;
  s.outline_width = 2;
  s.outline_offset = 2;
  s.outline_color = rgb(0x00FF00);
  Element* el = d.add(root, {20, 20, 60, 50}, s);
  d.add(el, {5, 5, 10, 10}, bg(0xFF0000));
  d.paint();
  i32 child = quad_index(d.dl, rgb(0xFF0000));
  i32 outline = -1;
  for (u32 i = 0; i < d.dl.quads.len; i++)
    if (d.dl.quads[i].border_color == rgb(0x00FF00)) outline = (i32)i;
  REQUIRE(child >= 0 && outline > child);  // after the element's content
  const gpu::Quad& q = d.dl.quads[(u32)outline];
  EXPECT_EQ(quad_rect(q), (Rect{16, 16, 64, 54}));
  EXPECT_EQ(q.border, gpu::fx(2));
  EXPECT_EQ(q.radius[0], gpu::fx(8));  // 4 + offset 2 + width 2
}

TEST(ui_paint_opacity_visibility_and_skips) {
  Doc d(16);
  Element* root = d.add(nullptr, {0, 0, 200, 100});
  Style half = bg(0x000000);
  half.background.a = 200;
  half.opacity = 0.5f;
  Element* p = d.add(root, {0, 0, 100, 100}, half);
  Element* c = d.add(p, {0, 0, 50, 50}, bg(0xFF0000));
  Style quarter = bg(0x00FF00);
  quarter.opacity = 0.5f;
  d.add(c, {0, 0, 10, 10}, quarter);
  Style zero = bg(0x0000FF);
  zero.opacity = 0;
  Element* z = d.add(root, {100, 0, 150, 50}, zero);
  d.add(z, {0, 0, 10, 10}, bg(0x0000FE));
  Style hidden = bg(0xFFFF00);
  hidden.visibility = Visibility::Hidden;
  Element* h = d.add(root, {150, 0, 200, 50}, hidden);
  d.add(h, {0, 0, 10, 10}, bg(0xFFFF01));  // visible again
  Style sr = bg(0xFF00FF);
  sr.clip_all = true;
  Element* srel = d.add(root, {0, 50, 10, 60}, sr);
  d.add(srel, {0, 0, 5, 5}, bg(0xFF00FE));
  Style none = bg(0x00FFFF);
  none.layout.display = Display::None;
  d.add(root, {20, 50, 30, 60}, none);
  d.paint();
  // p's group (its background, red, green) overlaps itself: one layer at 0.5 over unfaded colors.
  // The green box alone is one piece: its 0.5 multiplies into its color inside the layer.
  EXPECT_EQ(d.dl.layers.len, 1u);
  EXPECT_NEAR(d.dl.layers[0].opacity, 0.5, 1e-6);
  EXPECT(find_quad(d.dl, rgba(0x000000C8)) != nullptr);
  EXPECT(find_quad(d.dl, rgba(0xFF0000FF)) != nullptr);
  EXPECT(find_quad(d.dl, rgba(0x00FF0080)) != nullptr);
  const gpu::Layer& l = d.dl.layers[0];
  i32 first = (i32)d.dl.batches[l.first_batch].first, end = (i32)d.dl.batches[l.end_batch].first;
  i32 red = quad_index(d.dl, rgba(0xFF0000FF));
  EXPECT(red >= first && red < end);
  for (const gpu::Quad& k : d.dl.quads) {
    EXPECT(k.color != rgb(0x0000FF) && k.color.b != 0xFE);  // opacity 0: the subtree is skipped
    EXPECT(k.color.r != 0xFF || k.color.g != 0xFF || k.color.b != 0x00);  // visibility: hidden
    EXPECT(k.color.r != 0xFF || k.color.g != 0x00 || k.color.b < 0xFE);   // clip_all
    EXPECT(k.color != rgb(0x00FFFF));                                    // display: none
  }
  EXPECT(find_quad(d.dl, rgb(0xFFFF01)) != nullptr);
}

// Group opacity in pixels: a translucent card's overlapping child does not show the card through
// it. When the group stops overlapping (the child loses its background) it multiplies its opacity
// into its colors instead, and that change repaints the whole group, so an incremental frame
// matches a full one.
TEST(ui_paint_group_opacity) {
  Doc d(8, {40, 20});
  Element* root = d.add(nullptr, {0, 0, 40, 20}, bg(0xFFFFFF));
  Style card = bg(0xFF0000);
  card.opacity = 0.5f;
  Element* c = d.add(root, {0, 0, 30, 20}, card);
  Element* child = d.add(c, {10, 0, 20, 20}, bg(0x0000FF));
  d.add(root, {30, 0, 40, 20}, bg(0x00FF00));
  Shot shot(40, 20);
  d.paint();
  EXPECT_EQ(d.dl.layers.len, 1u);
  shot.render(d.dl);
  EXPECT_EQ(shot.at(5, 5), rgb(0xFF7F7F));   // red at half over white
  EXPECT_EQ(shot.at(15, 5), rgb(0x7F7FFF));  // blue at half: no red under it
  EXPECT_EQ(shot.at(35, 5), rgb(0x00FF00));
  d.style(child).background = Color{};
  mark_dirty(child, DirtyPaint);
  d.paint();
  EXPECT_EQ(d.dl.layers.len, 0u);  // one piece left: its colors take the opacity
  bool covered = false;  // the group's change of mind repainted all of it
  for (RectI r : d.dl.damage) covered = covered || (r.x0 <= 0 && r.y0 <= 0 && r.x1 >= 30 && r.y1 >= 20);
  EXPECT(covered);
  shot.render(d.dl);
  EXPECT_EQ(shot.at(5, 5), rgb(0xFF7F7F));
  EXPECT_EQ(shot.at(15, 5), rgb(0xFF7F7F));
}

Style positioned(Position p, u32 hex, i32 z = 0, bool z_auto = true) {
  Style s = bg(hex);
  s.layout.position = p;
  s.z_index = z;
  s.z_auto = z_auto;
  return s;
}

// A container with many children (bounds recomputed lazily) stops being positioned: its absolutely
// positioned child, unmoved (static position, not even marked), now has the root for containing
// block and escapes the overflow clip around the container. Its bounds move from the container's
// children to its escapes, so the newly visible part is damaged and painted.
TEST(ui_paint_container_stops_containing_abs_children) {
  Doc d(64, {200, 200});
  Element* root = d.add(nullptr, {0, 0, 200, 200}, bg(0xFFFFFF));
  Style clip = {};
  clip.layout.overflow_x = clip.layout.overflow_y = Overflow::Hidden;
  Element* c = d.add(root, {0, 0, 100, 100}, clip);
  Style rel = {};
  rel.layout.position = Position::Relative;
  Element* box = d.add(c, {0, 0, 100, 100}, rel);
  for (u32 i = 0; i < 40; i++) d.add(box, {0, (f32)i * 2, 10, (f32)i * 2 + 1});
  d.add(box, {80, 80, 140, 140}, positioned(Position::Absolute, 0xFF0000));
  Shot shot(200, 200);
  d.paint();
  shot.render(d.dl);
  EXPECT_EQ(shot.at(90, 90), rgb(0xFF0000));
  EXPECT_EQ(shot.at(120, 120), rgb(0xFFFFFF));  // clipped by c
  Style unpositioned = {};
  box->style = &unpositioned;
  mark_dirty(box, DirtyPaint);
  d.paint();
  shot.render(d.dl);
  EXPECT_EQ(shot.at(120, 120), rgb(0xFF0000));
}

// Colors of the emitted quads in order, as 0xRRGGBB.
u32 order(const gpu::DrawList& dl, u32* out, u32 cap) {
  u32 n = 0;
  for (const gpu::Quad& q : dl.quads)
    if (n < cap) out[n++] = ((u32)q.color.r << 16) | ((u32)q.color.g << 8) | q.color.b;
  return n;
}

TEST(ui_paint_stacking_order) {
  Doc d(16);
  Element* root = d.add(nullptr, {0, 0, 200, 100}, bg(0xFFFFFF));
  d.add(root, {0, 0, 50, 50}, bg(0x000001));                                       // in flow
  d.add(root, {0, 0, 50, 50}, positioned(Position::Relative, 0x000002, -1, false));  // z -1
  d.add(root, {0, 0, 50, 50}, positioned(Position::Absolute, 0x000003));             // positioned, z auto
  d.add(root, {0, 0, 50, 50}, bg(0x000004));                                       // in flow
  d.add(root, {0, 0, 50, 50}, positioned(Position::Relative, 0x000005, 2, false));   // z 2
  d.add(root, {0, 0, 50, 50}, positioned(Position::Relative, 0x000006, 1, false));   // z 1
  Style faded = bg(0x000007);
  faded.opacity = 0.99f;  // a context with z-index 0: painted with the positioned ones, tree order
  d.add(root, {0, 0, 50, 50}, faded);
  d.paint();
  u32 got[16];
  u32 n = order(d.dl, got, 16);
  const u32 want[] = {0xFFFFFF, 2, 1, 4, 3, 7, 6, 5};
  REQUIRE_EQ(n, IW_COUNT(want));
  for (u32 i = 0; i < n; i++) EXPECTF(got[i] == want[i], "quad %u: got %06x, want %06x", i, got[i], want[i]);
}

// Positioned descendants of positioned (z-index auto) elements belong to the enclosing context,
// interleaved in tree order; contexts keep theirs.
TEST(ui_paint_stacking_nested) {
  Doc d(16);
  Element* root = d.add(nullptr, {0, 0, 200, 100}, bg(0xFFFFFF));
  Element* p = d.add(root, {0, 0, 50, 50}, positioned(Position::Relative, 0x000001));
  d.add(p, {0, 0, 50, 50}, positioned(Position::Relative, 0x000002, 5, false));  // z 5: above everything
  d.add(p, {0, 0, 50, 50}, positioned(Position::Absolute, 0x000003));
  d.add(root, {0, 0, 50, 50}, positioned(Position::Relative, 0x000004));
  Element* ctx = d.add(root, {0, 0, 50, 50}, positioned(Position::Relative, 0x000005, 1, false));
  d.add(ctx, {0, 0, 50, 50}, positioned(Position::Relative, 0x000006, 100, false));  // stays inside ctx
  d.add(ctx, {0, 0, 50, 50}, positioned(Position::Relative, 0x000007, -1, false));   // above ctx's own box
  d.add(root, {0, 0, 50, 50}, positioned(Position::Relative, 0x000008, 2, false));
  d.paint();
  u32 got[16];
  u32 n = order(d.dl, got, 16);
  const u32 want[] = {0xFFFFFF, 1, 3, 4, 5, 7, 6, 8, 2};
  REQUIRE_EQ(n, IW_COUNT(want));
  for (u32 i = 0; i < n; i++) EXPECTF(got[i] == want[i], "quad %u: got %06x, want %06x", i, got[i], want[i]);
}

struct ContentLog {
  u32 calls = 0;
  ContentPaint last;
  u16 clip = 0;
};

// The text callback draws a marker quad so content shows in the paint order.
Fn<void(const ContentPaint&)> marker(ContentLog* log, u32 hex) {
  return [log, hex](const ContentPaint& cp) {
    log->calls++;
    log->last = cp;
    log->clip = cp.dl->clip;
    cp.dl->rect(cp.content, with_alpha(rgb(hex), cp.opacity));
  };
}

// In block flow every block's background paints before any inline content (text) of the context;
// flex items paint whole (atomically), one after the other.
TEST(ui_paint_block_backgrounds_before_inline_content) {
  ContentLog log;
  Doc d(16);
  d.ctx.draw_text = marker(&log, 0x0000AA);
  Element* root = d.add(nullptr, {0, 0, 200, 100}, bg(0xFFFFFF));
  Element* p = d.add(root, {0, 0, 200, 20}, bg(0x000001));
  Style text = {};
  text.layout.display = Display::Inline;
  Element* t = d.add(p, {0, 0, 50, 20}, text);
  t->tag = Tag::Text;
  d.add(root, {0, 10, 200, 30}, bg(0x000002));  // overlaps the text: the text stays on top
  Style flex = bg(0x000003);
  flex.layout.display = Display::Flex;
  Element* f = d.add(root, {0, 40, 200, 60}, flex);
  Element* item = d.add(f, {0, 0, 50, 20}, bg(0x000004));
  Element* t2 = d.add(item, {0, 0, 50, 20}, text);
  t2->tag = Tag::Text;
  d.add(f, {40, 0, 90, 20}, bg(0x000005));  // the next item covers the first item's text
  d.paint();
  u32 got[16];
  u32 n = order(d.dl, got, 16);
  const u32 want[] = {0xFFFFFF, 1, 2, 3, 0xAA, 4, 0xAA, 5};
  REQUIRE_EQ(n, IW_COUNT(want));
  for (u32 i = 0; i < n; i++) EXPECTF(got[i] == want[i], "quad %u: got %06x, want %06x", i, got[i], want[i]);
  EXPECT_EQ(log.calls, 2);
}

TEST(ui_scrollbar_fix_textarea_paint) {
  ContentLog log;
  Doc d(8);
  d.ctx.draw_text = marker(&log, 0x0000AA);
  ScrollbarStyle bars;
  bars.gutter = ScrollbarGutter::Both;
  Style s;
  s.scrollbar = &bars;
  s.layout.overflow_x = s.layout.overflow_y = Overflow::Auto;
  Element* e = d.add(nullptr, {0,0,100,100}, s);
  e->tag = Tag::TextArea;
  e->gutters = GutterTop | GutterBottom | GutterLeft | GutterRight;
  d.paint();
  REQUIRE_EQ(log.calls, 1);
  EXPECT_EQ(log.last.content, (Rect{10,10,90,90}));
}

TEST(ui_paint_content_callbacks) {
  ContentLog text, icon, image;
  Doc d(16, {200, 100}, 2);
  d.ctx.draw_text = marker(&text, 0x0000AA);
  d.ctx.draw_icon = marker(&icon, 0x0000BB);
  d.ctx.draw_image = marker(&image, 0x0000CC);
  Element* root = d.add(nullptr, {0, 0, 200, 100});
  Style clip = {};
  clip.layout.overflow_x = clip.layout.overflow_y = Overflow::Hidden;
  clip.opacity = 0.5f;
  Element* box = d.add(root, {10, 10, 110, 60}, clip);
  Style padded = {};
  padded.layout.padding[SideLeft] = len_px(4);
  padded.layout.padding[SideTop] = len_px(2);
  padded.layout.border[SideLeft] = 1;
  Element* t = d.add(box, {5, 5, 65, 25}, padded);
  t->tag = Tag::Text;
  Element* i = d.add(box, {70, 5, 86, 21});
  i->tag = Tag::Icon;
  Element* img = d.add(box, {0, 30, 20, 50});
  img->tag = Tag::Img;
  d.paint();
  EXPECT_EQ(text.calls, 1);
  EXPECT_EQ(icon.calls, 1);
  EXPECT_EQ(image.calls, 1);
  EXPECT(text.last.el == t && icon.last.el == i && image.last.el == img);
  EXPECT_EQ(text.last.box, (Rect{30, 30, 150, 70}));      // device px at 2x
  EXPECT_EQ(text.last.content, (Rect{40, 34, 150, 70}));  // inside the border and padding
  EXPECT_NEAR(text.last.scale, 2, 0);
  EXPECT_NEAR(text.last.opacity, 0.5, 1e-6);
  REQUIRE(text.clip > 0);
  EXPECT_EQ(d.dl.clips[text.clip].rect, (Rect{20, 20, 220, 120}));
}

TEST(ui_paint_overflow_clips) {
  Doc d(16, {300, 200});
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Style clip = bordered(0x000000, 2, rgb(0x111111), 8);
  clip.background = Color{};
  clip.layout.overflow_x = clip.layout.overflow_y = Overflow::Hidden;
  Element* s = d.add(root, {10, 10, 110, 60}, clip);
  d.add(s, {-20, 5, 200, 30}, bg(0xFF0000));
  Style inner = clip;
  inner.layout.position = Position::Relative;
  Element* t = d.add(s, {20, 10, 60, 40}, inner);  // inside the outer clip's straight edges
  d.add(t, {0, 0, 100, 100}, bg(0x00FF00));
  d.add(s, {0, 0, 10, 10}, positioned(Position::Fixed, 0x0000FF));      // fixed: escapes the clip
  d.add(s, {0, 0, 10, 10}, positioned(Position::Absolute, 0x0000FE));   // containing block above s: escapes
  d.add(t, {0, 0, 10, 10}, positioned(Position::Absolute, 0x0000FD));   // containing block t: clipped
  d.paint();
  const gpu::Quad* a = find_quad(d.dl, rgb(0xFF0000));
  REQUIRE(a && a->clip > 0);
  const gpu::Clip& ca = d.dl.clips[a->clip];
  EXPECT_EQ(ca.rect, (Rect{12, 12, 108, 58}));  // the padding box
  EXPECT_NEAR(ca.radius[0], 6, 1e-4);           // inner radius: 8 - 2
  const gpu::Quad* b = find_quad(d.dl, rgb(0x00FF00));
  REQUIRE(b && b->clip > 0);
  const gpu::Clip& cb = d.dl.clips[b->clip];
  EXPECT_EQ(cb.rect, (Rect{32, 22, 68, 48}));  // nested: the intersection, the inner clip's corners
  EXPECT_NEAR(cb.radius[0], 6, 1e-4);
  const gpu::Quad* fixed = find_quad(d.dl, rgb(0x0000FF));
  REQUIRE(fixed);
  EXPECT_EQ(fixed->clip, 0);
  EXPECT_EQ(quad_rect(*fixed), (Rect{10, 10, 20, 20}));
  const gpu::Quad* abs = find_quad(d.dl, rgb(0x0000FE));
  REQUIRE(abs);
  EXPECT_EQ(abs->clip, 0);
  const gpu::Quad* abs2 = find_quad(d.dl, rgb(0x0000FD));
  REQUIRE(abs2);
  EXPECT_EQ(abs2->clip, b->clip);
}

TEST(ui_paint_single_axis_clip_and_contents) {
  Doc d(16, {300, 200});
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Style xclip = {};
  xclip.layout.overflow_x = Overflow::Clip;  // y stays visible
  Element* c = d.add(root, {10, 10, 60, 60}, xclip);
  d.add(c, {-20, -20, 100, 100}, bg(0xFF0000));
  Style contents = {};
  contents.layout.display = Display::Contents;
  contents.background = rgb(0x00FF00);  // no box: never painted
  Element* wrap = d.add(root, {0, 0, 0, 0}, contents);
  d.add(wrap, {100, 100, 120, 120}, bg(0x0000FF));
  d.paint();
  const gpu::Quad* q = find_quad(d.dl, rgb(0xFF0000));
  REQUIRE(q && q->clip > 0);
  Rect r = d.dl.clips[q->clip].rect;
  EXPECT(r.x0 == 10 && r.x1 == 60 && r.y0 < -1000 && r.y1 > 1000);
  EXPECT(find_quad(d.dl, rgb(0x00FF00)) == nullptr);
  q = find_quad(d.dl, rgb(0x0000FF));
  REQUIRE(q);
  EXPECT_EQ(quad_rect(*q), (Rect{100, 100, 120, 120}));
}
TEST(ui_paint_scroll_offsets) {
  Doc d(16, {300, 200});
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Style sc = {};
  sc.layout.overflow_x = sc.layout.overflow_y = Overflow::Auto;
  Element* s = d.add(root, {0, 0, 100, 50}, sc);
  s->set_scroll_size({100, 200});
  s->set_scroll({0, 30});
  Element* content = d.add(s, {0, 0, 100, 200});
  d.add(content, {0, 40, 100, 60}, bg(0xFF0000));
  d.add(content, {0, 0, 10, 10}, positioned(Position::Absolute, 0x00FF00));  // containing block: the root
  Style rel = sc;
  rel.layout.position = Position::Relative;
  Element* s2 = d.add(root, {150, 0, 250, 50}, rel);
  s2->set_scroll_size({100, 200});
  s2->set_scroll({0, 30});
  d.add(s2, {0, 40, 10, 50}, positioned(Position::Absolute, 0x0000FF));  // scrolls with its containing block
  d.paint();
  const gpu::Quad* a = find_quad(d.dl, rgb(0xFF0000));
  REQUIRE(a);
  EXPECT_EQ(quad_rect(*a), (Rect{0, 10, 100, 30}));
  const gpu::Quad* b = find_quad(d.dl, rgb(0x00FF00));
  REQUIRE(b);
  EXPECT_EQ(quad_rect(*b), (Rect{0, 0, 10, 10}));  // not scrolled, not clipped by s
  EXPECT_EQ(b->clip, 0);
  const gpu::Quad* c = find_quad(d.dl, rgb(0x0000FF));
  REQUIRE(c);
  EXPECT_EQ(quad_rect(*c), (Rect{150, 10, 160, 20}));
}

TEST(ui_paint_sticky_and_translate) {
  Doc d(16, {300, 200});
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Style sc = {};
  sc.layout.overflow_x = sc.layout.overflow_y = Overflow::Auto;
  Element* s = d.add(root, {0, 0, 100, 50}, sc);
  s->set_scroll_size({100, 300});
  s->set_scroll({0, 100});
  Element* list = d.add(s, {0, 0, 100, 300});
  Style sticky = positioned(Position::Sticky, 0xFF0000);
  sticky.layout.inset[SideTop] = len_px(0);
  Element* header = d.add(list, {0, 0, 100, 20}, sticky);
  Style moved = bg(0x00FF00);
  moved.has_transform = true;
  moved.transform.translate_x = len_px(5);
  moved.transform.translate_y = len_pct(50);
  d.add(root, {200, 100, 240, 120}, moved);
  d.paint();
  const gpu::Quad* h = find_quad(d.dl, rgb(0xFF0000));
  REQUIRE(h);
  EXPECT_EQ(quad_rect(*h), (Rect{0, 0, 100, 20}));  // stuck to the scrollport top
  s->set_scroll({0, 290});  // the list's end passes: the header leaves with it
  mark_dirty(s, DirtyPaint);
  d.paint();
  h = find_quad(d.dl, rgb(0xFF0000));
  REQUIRE(h);
  EXPECT_EQ(quad_rect(*h), (Rect{0, -10, 100, 10}));
  (void)header;
  d.ctx.now += 1;
  paint_invalidate(&d.doc);
  d.paint();
  const gpu::Quad* m = find_quad(d.dl, rgb(0x00FF00));
  REQUIRE(m);
  EXPECT_EQ(quad_rect(*m), (Rect{205, 110, 245, 130}));  // 5 px, 50% of the own height
}
bool has_damage(const gpu::DrawList& dl, RectI r) {
  for (RectI d : dl.damage)
    if (d == r) return true;
  return false;
}

TEST(ui_paint_damage_from_changes) {
  Doc d(16, {400, 200});
  Element* root = d.add(nullptr, {0, 0, 400, 200}, bg(0xFFFFFF));
  Element* a = d.add(root, {10, 10, 60, 40}, bg(0xFF0000));
  Element* b = d.add(root, {300, 100, 350, 150}, bg(0x0000FF));
  d.paint();

  // A style change damages the element's box (one device px of margin), and only quads touching the
  // damage are emitted.
  d.style(a).background = rgb(0x00FF00);
  mark_dirty(a, DirtyPaint);
  PaintStats st = d.paint();
  EXPECT(!st.full);
  REQUIRE_EQ(d.dl.damage.len, 1);
  EXPECT_EQ(d.dl.damage[0], (RectI{9, 9, 61, 41}));
  EXPECT(find_quad(d.dl, rgb(0x00FF00)) != nullptr);
  EXPECT(find_quad(d.dl, rgb(0xFFFFFF)) != nullptr);  // the root behind it
  EXPECT(find_quad(d.dl, rgb(0x0000FF)) == nullptr);  // culled
  EXPECT_EQ(st.updated, 1);

  // A move damages the old and the new rect.
  a->rect = {100, 10, 150, 40};
  mark_dirty(a, DirtyPaint);
  d.paint();
  EXPECT_EQ(d.dl.damage.len, 2);
  EXPECT(has_damage(d.dl, {9, 9, 61, 41}));
  EXPECT(has_damage(d.dl, {99, 9, 151, 41}));

  // Shadow overflow is part of the damage.
  static const Shadow soft[] = {{.y = 5, .blur = 10, .color = rgba(0x00000040)}};
  static const ShadowList list = {soft, 1};
  d.style(b).shadows = &list;
  mark_dirty(b, DirtyPaint);
  d.paint();
  REQUIRE_EQ(d.dl.damage.len, 1);
  RectI r = d.dl.damage[0];
  EXPECT(r.x0 <= 300 - 11 && r.y0 <= 105 - 11 && r.x1 >= 350 + 11 && r.y1 >= 155 + 11);

  // An element destroyed: its last painted area.
  paint_release(&d.doc, a);
  remove_child(a);
  d.paint();
  REQUIRE_EQ(d.dl.damage.len, 1);
  EXPECT_EQ(d.dl.damage[0], (RectI{99, 9, 151, 41}));
  EXPECT(find_quad(d.dl, rgb(0x00FF00)) == nullptr);

  // An element inserted (marked like the tree module does).
  Element* c = d.add(root, {200, 20, 220, 40}, bg(0x123456));
  mark_dirty(c, DirtyPaint);
  d.paint();
  REQUIRE_EQ(d.dl.damage.len, 1);
  EXPECT_EQ(d.dl.damage[0], (RectI{199, 19, 221, 41}));

  // Viewport and scale changes damage everything.
  d.doc.viewport = {300, 200};
  st = d.paint();
  EXPECT(st.full);
  REQUIRE_EQ(d.dl.damage.len, 1);
  EXPECT_EQ(d.dl.damage[0], (RectI{0, 0, 300, 200}));
  d.doc.scale = 2;
  st = d.paint();
  EXPECT(st.full);
  EXPECT_EQ(d.dl.damage[0], (RectI{0, 0, 600, 400}));

  // Damage past half the window becomes the whole window (fewer passes for the backend).
  d.doc.scale = 1;
  d.paint();
  d.style(root).background = rgb(0xEEEEEE);
  mark_dirty(root, DirtyPaint);
  st = d.paint();
  EXPECT(st.full);
  EXPECT_EQ(st.damage_rects, 1);
}

TEST(ui_paint_damage_clipped_and_scrolled) {
  Doc d(16, {400, 200});
  Element* root = d.add(nullptr, {0, 0, 400, 200}, bg(0xFFFFFF));
  Style sc = {};
  sc.layout.overflow_x = sc.layout.overflow_y = Overflow::Auto;
  Element* s = d.add(root, {0, 0, 100, 50}, sc);
  s->set_scroll_size({100, 500});
  Element* content = d.add(s, {0, 0, 100, 500});
  Element* far = d.add(content, {0, 300, 100, 320}, bg(0xFF0000));
  d.paint();
  // Out of view: no damage at all.
  d.style(far).background = rgb(0x00FF00);
  mark_dirty(far, DirtyPaint);
  PaintStats st = d.paint();
  EXPECT_EQ(st.damage_rects, 0);
  // Scrolling damages the scroller's area; the content comes into view.
  s->set_scroll({0, 280});
  mark_dirty(s, DirtyPaint);
  st = d.paint();
  REQUIRE_EQ(d.dl.damage.len, 1);
  // The scroller's bounds include half a device px of snapped scrollbar reach (bar_reach).
  EXPECT_EQ(d.dl.damage[0], (RectI{0, 0, 102, 52}));
  const gpu::Quad* q = find_quad(d.dl, rgb(0x00FF00));
  REQUIRE(q);
  EXPECT_EQ(quad_rect(*q), (Rect{0, 20, 100, 40}));
  EXPECT_EQ(st.updated, 1);  // the scroller only: its descendants' paint data is relative to it
}

// The damage rects of the last frame, "[x0,y0 x1,y1]" each, in order.
static String damage_text(const gpu::DrawList& dl) {
  String s;
  for (u32 i = 0; i < dl.damage.len; i++) {
    const RectI r = dl.damage[i];
    s.appendf("%s[%d,%d %d,%d]", i ? " " : "", r.x0, r.y0, r.x1, r.y1);
  }
  return s;
}

// Whether the last frame's pixels are what a full repaint draws (Screen with pixels).
static bool same_as_full_repaint(testing::Screen& s, RectI area) {
  Array<u8> incremental, full;
  incremental.resize((u32)(area.w() * area.h() * 4));
  full.resize(incremental.len);
  if (!s.canvas->read_pixels(area, incremental.data)) return false;
  s.rt.repaint();
  s.act();
  if (s.rt.stats.paint.damage_px < (u64)area.area()) return false;
  if (!s.canvas->read_pixels(area, full.data)) return false;
  return memcmp(incremental.data, full.data, full.len) == 0;
}

// A one-column window: an invisible clip box whose visible child shows one column of it, both
// moved by translation (an editor's caret, a selection rect). The box's own ink is empty, so its
// bounds are its kids' clipped to its padding box: a move damages the columns shown before and
// after, not the band from the window's edge to the box.
static detail::PaintRef g_window_box, g_window_fill;
static Node* clip_window(const bool& visible_box) {
  g_window_box = use_ref();
  g_window_fill = use_ref();
  Str box_classes = visible_box ? Str("pointer-events-none absolute inset-0 overflow-clip")
                                : Str("invisible pointer-events-none absolute inset-0 overflow-clip");
  Node* fill = div("visible h-full w-full bg-[#ff0000]")->ref(g_window_fill);
  Node* box = div(box_classes, fill)->ref(g_window_box);
  return div("p-4 bg-white", div("relative h-12 w-[600px]", box));
}
// The 600 x 48 box shows the fill's column [x, x + 1) over rows [y, y + 24) of its parent, at
// (16, 16) in the window; hidden moves the fill out of the box.
static void place_window(f32 x, f32 y, bool shown = true) {
  g_window_box->set_translate(x + 1 - 600, y - 24);
  g_window_fill->set_translate(599 + (shown ? 0 : 600), 24);
}

TEST(ui_paint_damage_invisible_clip_box_follows_its_kids) {
  testing::Screen s({.viewport = {800, 600}, .pixels = true});
  s.mount(clip_window, false);
  place_window(37, 24);
  s.act();
  place_window(45, 24);  // one 8 px character right
  s.act();
  EXPECT_EQ(s.rt.stats.paint.damage_px, 156u);
  EXPECT_EQ(damage_text(s.rt.dl).str(), "[52,39 55,65] [60,39 63,65]");
  EXPECT_EQ(s.pixel(61, 50), rgb(0xff0000));
  EXPECT_EQ(s.pixel(53, 50), rgb(0xffffff));
  EXPECT_EQ(s.pixel(60, 50), rgb(0xffffff));
  place_window(45, 0);  // a line up
  s.act();
  EXPECT_EQ(s.rt.stats.paint.damage_px, 150u);
  EXPECT_EQ(damage_text(s.rt.dl).str(), "[60,15 63,65]");
  place_window(45, 0, false);  // hidden
  s.act();
  EXPECT_EQ(s.rt.stats.paint.damage_px, 78u);
  EXPECT_EQ(damage_text(s.rt.dl).str(), "[60,15 63,41]");
  EXPECT_EQ(s.pixel(61, 30), rgb(0xffffff));
  EXPECT(same_as_full_repaint(s, {0, 0, 800, 600}));
}

// A visible clip box's own ink is its border box: moving it damages that box (clipped to the
// window), and a child moving inside it damages the child's old and new rects in the box.
TEST(ui_paint_damage_visible_clip_box_keeps_its_box) {
  testing::Screen s({.viewport = {800, 600}, .pixels = true});
  s.mount(clip_window, true);
  place_window(37, 24);
  s.act();
  place_window(45, 24);  // the box moves
  s.act();
  EXPECT_EQ(s.rt.stats.paint.damage_px, 3150u);
  EXPECT_EQ(damage_text(s.rt.dl).str(), "[0,15 63,65]");
  g_window_fill->set_translate(591, 24);  // its child moves 8 px left inside it: 9 columns show
  s.act();
  EXPECT_EQ(s.rt.stats.paint.damage_px, 286u);
  EXPECT_EQ(damage_text(s.rt.dl).str(), "[52,39 63,65]");
  EXPECT_EQ(s.pixel(53, 50), rgb(0xff0000));
  EXPECT_EQ(s.pixel(52, 50), rgb(0xffffff));
  place_window(45, 24, false);  // its child leaves it
  s.act();
  EXPECT_EQ(s.rt.stats.paint.damage_px, 286u);
  EXPECT_EQ(damage_text(s.rt.dl).str(), "[52,39 63,65]");
  EXPECT_EQ(s.pixel(53, 50), rgb(0xffffff));
  EXPECT(same_as_full_repaint(s, {0, 0, 800, 600}));
}

// A scroll container that scrolls by whole px still moves its pixels (the scroll path), with the
// damage of the strip it uncovers and of its scrollbar.
TEST(ui_paint_damage_scroll_container_moves_its_pixels) {
  testing::Screen s({.viewport = {192, 160}, .pixels = true});
  s.mount(+[]() {
    Node* port = div("w-24 h-20 overflow-auto bg-[#203040]", div("h-16 bg-white"), div("h-16 bg-[#fecc20]"),
                        div("h-16 bg-white"));
    return div("p-4 bg-white", port->test_id("port"));
  });
  Element* port = s.get_by_test_id("port");
  REQUIRE(port && scroll_to(port, {0, 8}));
  s.rt.frame(s.canvas);
  EXPECT_EQ(s.rt.stats.paint.moved_px, 7680u);
  EXPECT_EQ(s.rt.stats.paint.damage_px, 1182u);
  EXPECT_EQ(damage_text(s.rt.dl).str(), "[103,8 112,54] [16,88 112,96]");
  s.act();
  EXPECT(same_as_full_repaint(s, {0, 0, 192, 160}));
}

// A table clipping its own box, with its caption inside it, and a caption clipping its own box:
// the caption's new text repaints. The damage's right and bottom edges follow the font (its widths,
// and its metrics place the line), which differs between systems, so the test measures them.
static StateHandle<bool> g_short_caption;
static Node* clipped_caption_table(const bool& caption_clips) {
  g_short_caption = use_state(false);
  Node* caption = txt("", g_short_caption.get() ? Str("Cap") : Str("Caption text"))->test_id("caption");
  Str caption_classes = caption_clips ? Str("table-caption overflow-clip text-black") : Str("table-caption text-black");
  return div("p-2 bg-white", div("table w-[120px] overflow-clip border-2 border-[#123456] bg-[#abcdef]",
                                       div(caption_classes, caption), div("table-row", div("table-cell h-8"))));
}

TEST(ui_paint_damage_clipped_table_caption_repaints) {
  for (int caption_clips = 0; caption_clips < 2; caption_clips++) {
    testing::Screen s({.viewport = {160, 96}, .pixels = true});
    s.mount(clipped_caption_table, caption_clips == 1);
    // The old text's ink ("Cap" starts "Caption text": it spans the new one's), clipped to the
    // caption's box when that clips and to the table's padding box (from 10,10), then covered as
    // device_cover covers damage at scale 1, with a pixel to spare.
    Element* text = s.get_by_test_id("caption");
    REQUIRE(text);
    Rect box = s.box(text), ink = translate(s.rt.text_ink(text), {box.x0, box.y0});
    if (caption_clips) ink = intersect(ink, s.box(text->parent));
    i32 x1 = rect_cover(ink).x1 + 1, y1 = rect_cover(ink).y1 + 1;
    g_short_caption.set(true);
    s.rt.frame(s.canvas);
    String damage;
    damage.appendf("[9,9 %d,%d]", x1, y1);
    EXPECT_EQ(s.rt.stats.paint.damage_px, (u64)((x1 - 9) * (y1 - 9)));
    EXPECT_EQ(damage_text(s.rt.dl).str(), damage.str());
    s.act();
    EXPECT(same_as_full_repaint(s, {0, 0, 160, 96}));
  }
}

TEST(ui_paint_scroll_move_extreme_bounds) {
  Doc d(16, {400, 200});
  Element* root = d.add(nullptr, {0, 0, 400, 200}, bg(0xFFFFFF));
  Style sc = {};
  sc.layout.overflow_x = sc.layout.overflow_y = Overflow::Auto;
  Element* s = d.add(root, {0, 0, 100, 80}, sc);
  s->set_scroll_size({100, 1000});
  d.add(s, {0, 0, 100, 1000}, bg(0x224466));
  d.ctx.move_pixels = true;
  d.paint();
  // Huge float scroll delta must not trigger float-to-i32 UB in scroll_move; falls back cleanly.
  s->set_scroll({0, 3e9f});
  mark_dirty(s, DirtyPaint);
  d.paint();
  EXPECT(d.dl.move.rect.empty());
  // Negative huge delta and returning to normal scroll must also stay UB-free.
  s->set_scroll({-3e9f, -3e9f});
  mark_dirty(s, DirtyPaint);
  d.paint();
  EXPECT(d.dl.move.rect.empty());
  s->set_scroll({0, 10});
  mark_dirty(s, DirtyPaint);
  d.paint();
  s->set_scroll({0, 20});
  mark_dirty(s, DirtyPaint);
  d.paint();
  EXPECT(!d.dl.move.rect.empty());
  EXPECT_EQ(d.dl.move.delta.x, 0);
  EXPECT_EQ(d.dl.move.delta.y, -10);
}

TEST(ui_paint_device_cover_and_viewport_clamping) {
  const f32 nan = __builtin_nanf("");
  // Extreme viewport clamps safely to <= 1<<29 without float-to-i32 UB.
  {
    Doc d(4, {3e9f, 3e9f});
    d.add(nullptr, {0, 0, 100, 100}, bg(0xFFFFFF));
    PaintStats st = d.paint();
    EXPECT_EQ(st.damage_rects, 1u);
    EXPECT_EQ(d.dl.damage.len, 1u);
    EXPECT_EQ(d.dl.damage[0].x0, 0);
    EXPECT_EQ(d.dl.damage[0].y0, 0);
    EXPECT(d.dl.damage[0].x1 > 0 && d.dl.damage[0].x1 <= (1 << 29));
    EXPECT(d.dl.damage[0].y1 > 0 && d.dl.damage[0].y1 <= (1 << 29));
  }
  // NaN viewport clamps to empty without UB.
  {
    Doc d(4, {nan, nan});
    d.add(nullptr, {0, 0, 100, 100}, bg(0xFFFFFF));
    PaintStats st = d.paint();
    EXPECT_EQ(st.damage_rects, 0u);
    EXPECT_EQ(d.dl.damage.len, 0u);
  }
  // Incremental device_cover with 3e9f and NaN damage / element / opacity-group bounds.
  {
    Doc d(16, {200, 200});
    Element* root = d.add(nullptr, {0, 0, 200, 200}, bg(0xFFFFFF));
    Element* huge = d.add(root, {-3e9f, -3e9f, 3e9f, 3e9f}, bg(0x112233));
    Element* bad = d.add(root, {nan, nan, nan, nan}, bg(0x445566));
    Style grp = {};
    grp.opacity = 0.5f;
    Element* g = d.add(root, {-3e9f, -3e9f, 3e9f, 3e9f}, grp);
    d.add(g, {0, 0, 50, 50}, bg(0xAA0000));
    d.add(g, {25, 25, 75, 75}, bg(0x0000AA));
    d.paint();

    paint_damage(&d.doc, {-3e9f, -3e9f, 3e9f, 3e9f});
    paint_damage(&d.doc, {nan, nan, nan, nan});
    mark_dirty(huge, DirtyPaint);
    mark_dirty(bad, DirtyPaint);
    PaintStats st = d.paint();
    EXPECT_EQ(st.damage_rects, 1u);
    EXPECT_EQ(d.dl.damage[0], (RectI{0, 0, 200, 200}));
  }
}

// rect_cover and clamp_px as they were with a branch per edge (before #264): the new ones must match them.
RectI rect_cover_branchy(Rect r) {
  f32 x0 = floorf(r.x0), y0 = floorf(r.y0), x1 = ceilf(r.x1), y1 = ceilf(r.y1);
  constexpr f32 kLo = -2147483648.0f;
  constexpr f32 kHi = 2147483648.0f;
  if (x0 >= kLo && x0 < kHi && y0 >= kLo && y0 < kHi && x1 >= kLo && x1 < kHi && y1 >= kLo && y1 < kHi)
    return {(i32)x0, (i32)y0, (i32)x1, (i32)y1};
  if (x0 != x0 || y0 != y0 || x1 != x1 || y1 != y1) return {};
  auto sat = [](f32 v) -> i32 { return v < kLo ? INT32_MIN : (v >= kHi ? INT32_MAX : (i32)v); };
  return {sat(x0), sat(y0), sat(x1), sat(y1)};
}
i32 clamp_px_branchy(f32 v) {
  constexpr i32 kMax = paint_detail::kMaxPaintCoord;
  if (!(v == v)) return 0;
  if (v >= (f32)kMax) return kMax;
  if (v <= (f32)-kMax) return -kMax;
  return (i32)v;
}

TEST(ui_paint_rect_cover_and_clamp_px_match_reference) {
  // Signed zeros, infinities, quiet and signaling NaNs with payloads, denormals, the smallest normals, the
  // largest finite values, the bounds with both neighbors, and integers and halves around 0.
  static const u32 kBits[] = {0x00000000, 0x80000000, 0x7F800000, 0xFF800000, 0x7FC00000, 0xFFC00000, 0x7FC00001,
                              0x7F800001, 0x7FBFFFFF, 0x7FFFFFFF, 0xFF800001, 0xFFFFFFFF, 0x00000001, 0x80000001,
                              0x007FFFFF, 0x807FFFFF, 0x00800000, 0x80800000, 0x7F7FFFFF, 0xFF7FFFFF};
  static const f32 kBounds[] = {-2147483648.0f, 2147483648.0f, -536870912.0f, 536870912.0f, -16777216.0f, 16777216.0f};
  Array<f32> edge;
  for (u32 b : kBits) edge.push(__builtin_bit_cast(f32, b));
  for (f32 b : kBounds) {
    edge.push(b);
    edge.push(nextafterf(b, INFINITY));
    edge.push(nextafterf(b, -INFINITY));
  }
  for (i32 h = -8; h <= 8; h++) edge.push((f32)h * 0.5f);

  u64 inputs = 0, diffs = 0;
  u32 first[4] = {};
  auto px = [&](f32 v) {
    ++inputs;
    if (paint_detail::clamp_px(v) == clamp_px_branchy(v)) return;
    if (!diffs++) first[0] = __builtin_bit_cast(u32, v);
  };
  auto cover = [&](Rect r) {
    ++inputs;
    if (rect_cover(r) == rect_cover_branchy(r)) return;
    if (!diffs++) {
      const f32 e[4] = {r.x0, r.y0, r.x1, r.y1};
      for (u32 i = 0; i < 4; i++) first[i] = __builtin_bit_cast(u32, e[i]);
    }
  };
  for (f32 v : edge) {
    px(v);
    // One edge special, the others ordinary; then the value on every edge.
    for (u32 i = 0; i < 4; i++) {
      f32 e[4] = {-1.5f, 2.25f, 3.75f, 10.5f};
      e[i] = v;
      cover({e[0], e[1], e[2], e[3]});
    }
    cover({v, v, v, v});
  }
  Rng rng{0x264};
  for (u32 n = 0; n < 1000000; n++) {
    px(__builtin_bit_cast(f32, rng.next()));
    cover({__builtin_bit_cast(f32, rng.next()), __builtin_bit_cast(f32, rng.next()), __builtin_bit_cast(f32, rng.next()),
           __builtin_bit_cast(f32, rng.next())});
    // Mixed edges: special, raw bits or ordinary values with fractions.
    f32 e[4];
    for (f32& v : e) {
      u32 kind = rng.below(4);
      v = kind == 0 ? edge[rng.below(edge.len)] :
          kind == 1 ? __builtin_bit_cast(f32, rng.next()) : (f32)(i32)rng.next() * (1.0f / 4096.0f);
    }
    cover({e[0], e[1], e[2], e[3]});
  }
  EXPECTF(diffs == 0, "%llu of %llu inputs differ, first 0x%08x 0x%08x 0x%08x 0x%08x", (unsigned long long)diffs,
          (unsigned long long)inputs, first[0], first[1], first[2], first[3]);
}

TEST(ui_scrollbar_paint_parts_and_corner) {
  Doc d(3, {100, 80});
  ScrollbarStyle bars{};
  bars.size[0][0] = 8;
  bars.size[0][1] = 14;
  bars.track[0] = rgb(0x341235);
  bars.thumb[0] = rgb(0x985612);
  bars.thumb_set = 1;
  bars.track_radius = 3;
  bars.thumb_radius = 2;
  bars.min_thumb = 25;
  bars.margin[SideRight] = 2;
  bars.corner = rgb(0x876543);
  Style sc{};
  sc.layout.overflow_x = sc.layout.overflow_y = Overflow::Auto;
  sc.scrollbar = &bars;
  Element* el = d.add(nullptr, {0, 0, 100, 80}, sc);
  el->state |= StateHover;
  el->set_scroll_size({500, 500});
  d.paint();
  const gpu::Quad* v = nullptr;
  const gpu::Quad* h = nullptr;
  for (const gpu::Quad& q : d.dl.quads) {
    if (q.color == bars.track[0]) (q.x0 ? v : h) = &q;
  }

  REQUIRE(v && h);
  EXPECT_EQ(quad_rect(*v), (Rect{84, 0, 98, 70}));
  EXPECT_EQ(quad_rect(*h), (Rect{0, 70, 84, 78}));
  EXPECT_EQ(v->radius[0], gpu::fx(3));
  const gpu::Quad* thumb = find_quad(d.dl, bars.thumb[0]);
  REQUIRE(thumb);
  EXPECT_EQ(quad_rect(*thumb), (Rect{1, 72, 26, 77}));
  EXPECT_EQ(thumb->radius[0], gpu::fx(2));
  const gpu::Quad* corner = find_quad(d.dl, bars.corner);
  REQUIRE(corner);
  EXPECT_EQ(quad_rect(*corner), (Rect{84, 70, 98, 78}));
  Shot image(100, 80);
  image.render(d.dl);
  EXPECT_EQ(image.at(90, 74), bars.corner);
  EXPECT_EQ(image.at(10, 74), bars.thumb[0]);
  EXPECT_EQ(image.at(50, 74), bars.track[0]);
  image.scrollbar_evidence("build/scrollbar-parts.png");
  bars.hidden = 1;
  mark_dirty(el, DirtyPaint);
  d.paint();
  v = find_quad(d.dl, bars.track[0]);
  REQUIRE(v);
  EXPECT_EQ(quad_rect(*v), (Rect{84, 0, 98, 80}));
  EXPECT(!find_quad(d.dl, bars.corner));
  el->gutters = GutterRight | GutterLeft;
  bars.gutter = ScrollbarGutter::Both;
  el->set_scroll_size({68, 160});
  el->set_scroll({0, 80});
  mark_dirty(el, DirtyPaint);
  d.paint();
  thumb = find_quad(d.dl, bars.thumb[0]);
  REQUIRE(thumb);
  EXPECT_EQ(quad_rect(*thumb), (Rect{86, 40, 97, 79}));
}

TEST(ui_scrollbar_round_one_padding_clip) {
  for (u32 reserved = 0; reserved <= 1; ++reserved) {
    Doc d(2, {100, 80});
    ScrollbarStyle bars{};
    bars.track[0] = rgb(0x7d1123);
    bars.show = ScrollbarShow::Always;
    Style sc{};
    sc.layout.overflow_y = Overflow::Auto;
    sc.scrollbar = &bars;
    for (f32& r : sc.radius) r = 20;
    Element* el = d.add(nullptr, {0, 0, 100, 80}, sc);
    if (reserved) el->gutters = GutterRight;
    el->set_scroll_size({90, 300});
    d.paint();
    Shot image(100, 80);
    image.render(d.dl);
    EXPECT(!(image.at(99, 1) == bars.track[0]));
    EXPECT_EQ(image.at(99, 40), bars.track[0]);
    if (reserved) image.scrollbar_evidence("build/scrollbar-rounded-gutter.png");
    EXPECT(!hit_test(&d.doc, {99, 1}).scrollbar);
    EXPECT(hit_test(&d.doc, {99, 40}).scrollbar == el);
  }
}

TEST(ui_scrollbar_round_three_scaled_border) {
  const f32 scales[] = {1, 2};
  for (f32 scale : scales) {
    Doc d(3, {400, 320}, scale);
    Element* root = d.add(nullptr, {0, 0, 400, 320});
    ScrollbarStyle bars{};
    bars.track[0] = rgb(0x7d1123);
    bars.show = ScrollbarShow::Always;
    Style sc = bordered(0xffffff, 0, rgb(0x165987), 20);
    sc.layout.border[SideRight] = 0.25f;
    sc.layout.overflow_y = Overflow::Auto;
    sc.scrollbar = &bars;
    sc.has_transform = true;
    sc.transform.origin_x = sc.transform.origin_y = len_pct(0);
    sc.transform.scale_x = sc.transform.scale_y = 4;
    Element* el = d.add(root, {0, 0, 100, 80}, sc);
    el->set_scroll_size({100, 300});
    d.paint();
    Shot image((i32)(400 * scale), (i32)(320 * scale));
    image.render(d.dl);
    f32 edge = 400 - 4 / scale;
    f32 border_x = scale == 1 ? 398.f : 398.5f;
    EXPECT_EQ(image.at((i32)(border_x * scale), (i32)(160 * scale)), sc.border_color[SideRight]);
    EXPECT(!hit_test(&d.doc, {border_x, 160}).scrollbar);
    EXPECT_EQ(image.at((i32)((edge - 2) * scale), (i32)(160 * scale)), bars.track[0]);
    EXPECT(hit_test(&d.doc, {edge - 2, 160}).scrollbar == el);
    if (scale == 1) {
      d.style(el).layout.border[SideRight] = 1.5f;
      mark_dirty(el, DirtyPaint);
      d.paint();
      image.render(d.dl);
      // Local x=98.625 lies past the logical track (98.5) but inside its snapped end (99).
      EXPECT_EQ(image.at(394, 160), bars.track[0]);
      EXPECT(hit_test(&d.doc, {394.5f, 160}).scrollbar == el);
    }
  }
}

// The #341 scene: a 199x160 rounded overflow-hidden parent with a 1.5 px right border scaled by
// k, a borderless scroller of width w at its origin scaled by kc, optionally inside a borderless
// overflow-hidden 199x160 wrapper.
struct TrackScene {
  ScrollbarStyle bars{};
  Element* clip = nullptr;
  Element* el = nullptr;
  Color border;
};
static void track_scene(Doc& d, TrackScene& t, f32 w, f32 k, f32 kc, bool wrapper) {
  Element* root = d.add(nullptr, {0, 0, d.doc.viewport.x, d.doc.viewport.y});
  Style parent = bordered(0xffffff, 0, rgb(0x165987), 20);
  parent.layout.border[SideRight] = 1.5f;
  parent.layout.overflow_x = parent.layout.overflow_y = Overflow::Hidden;
  parent.has_transform = true;
  parent.transform.origin_x = parent.transform.origin_y = len_pct(0);
  parent.transform.scale_x = parent.transform.scale_y = k;
  t.clip = d.add(root, {0, 0, 199, 160}, parent);
  t.border = parent.border_color[SideRight];
  Element* host = t.clip;
  if (wrapper) {
    Style wrap{};
    wrap.layout.overflow_x = wrap.layout.overflow_y = Overflow::Hidden;
    host = d.add(host, {0, 0, 199, 160}, wrap);
  }
  t.bars.track[0] = rgb(0x7d1123);
  t.bars.show = ScrollbarShow::Always;
  Style sc{};
  sc.has_transform = true;
  sc.transform = parent.transform;
  sc.transform.scale_x = sc.transform.scale_y = kc;
  sc.layout.overflow_y = Overflow::Auto;
  sc.scrollbar = &t.bars;
  t.el = d.add(host, {0, 0, w, 80}, sc);
  t.el->set_scroll_size({w, 300});
}

// #341: the child's track ends at local 98.5, snaps to 99 and scales by 4 to x=396, where the
// parent's snapped scissor also ends. The unsnapped subtree ink ends at 394 + 1 fringe = 395.
TEST(ui_scrollbar_clipped_fractional_track_end) {
  Doc d(3, {400, 320});
  TrackScene t;
  track_scene(d, t, 98.5f, 2, 2, false);
  d.paint();
  Shot image(400, 320);
  image.render(d.dl);
  struct Row { f32 x; Color paint; Element* hit; bool bar; };
  const Row rows[] = {
      {394.5f, t.bars.track[0], t.el, true},
      {395.5f, t.bars.track[0], t.el, true},
      {396.5f, t.border, t.clip, false},
  };
  for (const Row& r : rows) {
    EXPECTF(image.at((i32)r.x, 160) == r.paint, "paint at x=%g", (f64)r.x);
    HitResult hit = hit_test(&d.doc, {r.x, 160.5f});
    EXPECTF(hit.el == r.hit && (hit.scrollbar == t.el) == r.bar, "hit at x=%g", (f64)r.x);
  }
}

// At DPI 1.25 a 98 px child's track ends at local 98.4 (122.5 device px snaps to 123), window
// device x=492. Its unsnapped ink ends at 491.25, inside the logical parent clip (493.75): the
// walk must not prune the scroller there.
TEST(ui_scrollbar_clipped_track_end_fractional_dpi) {
  Doc d(3, {400, 320}, 1.25f);
  TrackScene t;
  track_scene(d, t, 98, 2, 2, false);
  d.paint();
  Shot image(500, 400);
  image.render(d.dl);
  EXPECT_EQ(image.at(491, 200), t.bars.track[0]);
  HitResult hit = hit_test(&d.doc, {491.5f / 1.25f, 200.5f / 1.25f});
  EXPECT(hit.el == t.el && hit.scrollbar == t.el);
}

// A borderless overflow-hidden wrapper ending at x=398 changes nothing painted: the track still
// ends at 396. The inherited logical clip (395) excludes x=395.5 for the wrapper too, so the
// walk must reach the scroller below it.
TEST(ui_scrollbar_clipped_track_end_below_wrapper) {
  Doc d(4, {400, 320});
  TrackScene t;
  track_scene(d, t, 98.5f, 2, 2, true);
  d.paint();
  Shot image(400, 320);
  image.render(d.dl);
  EXPECT_EQ(image.at(395, 160), t.bars.track[0]);
  HitResult hit = hit_test(&d.doc, {395.5f, 160.5f});
  EXPECT(hit.el == t.el && hit.scrollbar == t.el);
  hit = hit_test(&d.doc, {396.5f, 160.5f});
  EXPECT(hit.el == t.clip && !hit.scrollbar);
}

// Parent scale 4, child scale 2: the track ends at 99 * 8 = 792 while the child's unsnapped
// ink ends at 788 + 1. Repainting damage over the last track pixel must draw the track again.
TEST(ui_scrollbar_clipped_track_end_damage) {
  Doc d(3, {800, 640});
  TrackScene t;
  track_scene(d, t, 98.5f, 4, 2, false);
  d.paint();
  Shot image(800, 640);
  image.render(d.dl);
  EXPECT_EQ(image.at(791, 320), t.bars.track[0]);
  paint_damage(&d.doc, {791, 320, 792, 321});
  d.paint();
  image.render(d.dl);
  EXPECT_EQ(image.at(791, 320), t.bars.track[0]);
  EXPECT(hit_test(&d.doc, {791.5f, 320.5f}).scrollbar == t.el);
}

TEST(ui_scrollbar_snapped_inherited_clip) {
  Doc d(4, {400, 320});
  Element* root = d.add(nullptr, {0, 0, 400, 320});
  Style parent = bordered(0xffffff, 0, rgb(0x165987), 20);
  parent.layout.border[SideRight] = 0.25f;
  parent.layout.overflow_x = parent.layout.overflow_y = Overflow::Hidden;
  parent.has_transform = true;
  parent.transform.origin_x = parent.transform.origin_y = len_pct(0);
  parent.transform.scale_x = parent.transform.scale_y = 2;
  Element* clip = d.add(root, {0, 0, 198, 160}, parent);
  ScrollbarStyle bars{};
  bars.track[0] = rgb(0x7d1123);
  bars.show = ScrollbarShow::Always;
  Style sc{};
  sc.has_transform = true;
  sc.transform = parent.transform;
  sc.layout.border[SideRight] = 1.5f;
  sc.layout.overflow_y = Overflow::Auto;
  sc.scrollbar = &bars;
  Element* el = d.add(clip, {0, 0, 100, 80}, sc);
  el->set_scroll_size({100, 300});
  d.paint();
  Shot image(400, 320);
  image.render(d.dl);
  EXPECT_EQ(image.at(393, 160), bars.track[0]);
  EXPECT(hit_test(&d.doc, {393.5f, 160}).scrollbar == el);
  EXPECT_EQ(image.at(394, 160), parent.border_color[SideRight]);
  HitResult hit = hit_test(&d.doc, {394.5f, 160});
  EXPECT(hit.el == el);  // ordinary boxes still use the logical padding edge
  EXPECT(!hit.scrollbar);
  EXPECT(!(image.at(393, 25) == bars.track[0]));  // inside the scissor, outside its rounded corner
  EXPECT(!hit_test(&d.doc, {393.5f, 25.5f}).scrollbar);

  d.style(clip).layout.border[SideRight] = 1.5f;
  mark_dirty(clip, DirtyPaint);
  d.paint();
  image.render(d.dl);
  EXPECT_EQ(image.at(393, 160), bars.track[0]);  // beyond the logical edge at x=393
  EXPECT(hit_test(&d.doc, {393.5f, 160}).scrollbar == el);
  EXPECT_EQ(image.at(394, 160), parent.border_color[SideRight]);
  hit = hit_test(&d.doc, {394.5f, 160});
  EXPECT(!hit.scrollbar && hit.el == clip);

  // The same exposed pixel on an in-flow bar, and an ordinary box painted above it.
  d.style(el).has_transform = false;
  el->rect = {0, 0, 200, 160};
  el->set_scroll_size({200, 600});
  paint_invalidate(&d.doc);
  d.paint();
  image.render(d.dl);
  EXPECT_EQ(image.at(393, 160), bars.track[0]);
  EXPECT(hit_test(&d.doc, {393.5f, 160}).scrollbar == el);
  Style overlay = bg(0x456789);
  overlay.layout.position = Position::Relative;
  overlay.z_auto = false;
  overlay.z_index = 1;
  Element* cover = d.add(root, {392, 159, 396, 162}, overlay);
  paint_invalidate(&d.doc);
  d.paint();
  image.render(d.dl);
  EXPECT_EQ(image.at(393, 160), overlay.background);
  hit = hit_test(&d.doc, {393.5f, 160});
  EXPECT(!hit.scrollbar && hit.el == cover);
}

TEST(rv299_offtrack_clipped_work) {
  Doc d(66, {100, 80});
  Element* root = d.add(nullptr, {0, 0, 100, 80});
  Style clip{};
  clip.layout.border[SideRight] = 12;
  clip.layout.overflow_x = clip.layout.overflow_y = Overflow::Hidden;
  Element* parent = d.add(root, {0, 0, 100, 80}, clip);
  Style sc{};
  sc.layout.overflow_y = Overflow::Auto;
  Element* last = nullptr;
  for (u32 i = 0; i < 64; ++i) {
    last = d.add(parent, {0, 0, 128, 80}, sc);
    last->set_scroll_size({128, 300});
  }
  d.paint();
  iw_test_scrollbar_parts = 0;
  auto outside = hit_test(&d.doc, {94.5f, 40.5f});
  EXPECT(outside.el == parent && !outside.scrollbar);
  EXPECT_EQ(iw_test_scrollbar_parts, 0u);
  iw_test_scrollbar_parts = 0;
  auto inside = hit_test(&d.doc, {40.5f, 40.5f});
  EXPECT(inside.el == last && !inside.scrollbar);
  EXPECT_EQ(iw_test_scrollbar_parts, 64u);
}

TEST(ui_scrollbar_snapped_plain_clip_edge) {
  Doc d(2, {100, 80}, 2);
  Style clip{};
  clip.layout.overflow_x = clip.layout.overflow_y = Overflow::Hidden;
  clip.layout.border[SideRight] = 11.6f;
  Element* parent = d.add(nullptr, {0, 0, 100, 80}, clip);
  Style sc{};
  sc.layout.overflow_y = Overflow::Auto;
  Element* el = d.add(parent, {0, 0, 90, 80}, sc);
  el->set_scroll_size({90, 300});
  d.paint();
  // The logical clip ends at x=88.4; its snapped right edge is device x=177.
  auto track = hit_test(&d.doc, {88.45f, 40});
  EXPECT(track.scrollbar == el && track.axis == 1);
  auto edge = hit_test(&d.doc, {88.5f, 40});
  EXPECT(edge.el == parent && !edge.scrollbar);
}

TEST(ui_scrollbar_overlapping_clip_work) {
  for (u32 depth = 32; depth <= 64; depth *= 2) {
    Doc d(depth + 2, {100, 80});
    Element* root = d.add(nullptr, {0, 0, 100, 80});
    Style clip = bordered(0xffffff, 0, rgb(0x165987), 20);
    clip.layout.border[SideRight] = 0.25f;
    clip.layout.overflow_x = clip.layout.overflow_y = Overflow::Hidden;
    Element* inner = d.add(root, {0, 0, 100, 80}, clip);
    Style sc{};
    sc.layout.overflow_y = Overflow::Auto;
    for (u32 i = 0; i < depth; ++i) {
      inner = d.add(inner, {0, 0, 100, 80}, sc);
      inner->set_scroll_size({100, 300});
    }
    d.paint();
    iw_test_paint_frames = 0;
    auto corner = hit_test(&d.doc, {98.5f, 1.5f});
    auto corner_work = iw_test_paint_frames;
    EXPECT(!corner.scrollbar && corner.el == root);
    iw_test_paint_frames = 0;
    auto center = hit_test(&d.doc, {40.5f, 40.5f});
    auto center_work = iw_test_paint_frames;
    EXPECT(!center.scrollbar && center.el == inner);
    EXPECTF(center_work <= 2 * depth + 3, "off-track depth %u: %llu frames", depth, center_work);
    EXPECTF(corner_work <= center_work + depth + 2, "corner depth %u: %llu vs %llu off-track frames",
            depth, corner_work, center_work);
    auto allocs = heap_alloc_count();
    hit_test(&d.doc, {98.5f, 1.5f});
    EXPECT_EQ(heap_alloc_count(), allocs);
    if (verbose()) printf("  overlapping depth %u: corner %llu, off-track %llu frames\n", depth, corner_work, center_work);
  }
}

TEST(ui_scrollbar_round_three_plain_batch) {
  Doc d(10002, {120, 80});
  Element* root = d.add(nullptr, {0, 0, 120, 80});
  Style solid = bg(0x012345);
  for (u32 i = 0; i < 10000; ++i) d.add(root, {0, 0, 10, 10}, solid);
  Style sc{};
  sc.layout.overflow_y = Overflow::Auto;
  for (f32& r : sc.radius) r = 20;
  Element* el = d.add(root, {20, 0, 120, 80}, sc);
  el->state |= StateHover;
  el->set_scroll_size({100, 320});
  el->set_scroll({0, 120});
  d.paint();
  REQUIRE_EQ(d.dl.quads.len, 10001u);
  REQUIRE_EQ(d.dl.batches.len, 1u);
  EXPECT_EQ(d.dl.quads.last().clip, d.dl.quads[0].clip);
  auto plain = [&]() {
    Array<u8> flags, needs;
    gpu::batch_needs(d.dl, &flags, &needs);
    EXPECT_EQ(gpu::quad_shader(needs.last()), gpu::ShaderPlain);
    EXPECT(!d.dl.transforms);
    for (const auto& clip : d.dl.clips) EXPECT_EQ(clip.contour, 0.f);
  };
  plain();
  el->set_scroll({});
  mark_dirty(el, DirtyPaint);
  d.paint();
  const gpu::Quad* thumb = find_quad(d.dl, d.ctx.scrollbar);
  REQUIRE(thumb);
  EXPECT_EQ(d.dl.clips[thumb->clip].radius[1], 20.f);
  plain();
}

TEST(ui_scrollbar_inherited_circular_clip) {
  struct Parent { f32 width, top_right; bool same; };
  const Parent parents[] = {{100, 20, true}, {100, 4, false}, {120, 20, false}};
  for (Parent parent : parents) {
    Doc d(2, {120, 80}, 1.5f);
    Style crop{};
    crop.layout.overflow_x = crop.layout.overflow_y = Overflow::Hidden;
    for (f32& r : crop.radius) r = 20;
    crop.radius[1] = parent.top_right;
    Element* outer = d.add(nullptr, {0.25f, 0, parent.width + 0.25f, 80}, crop);
    ScrollbarStyle bars{};
    bars.show = ScrollbarShow::Always;
    bars.thumb_radius = 0;
    Style sc{};
    sc.layout.overflow_y = Overflow::Auto;
    sc.scrollbar = &bars;
    for (f32& r : sc.radius) r = 20;
    Element* el = d.add(outer, {0, 0, 100, 80}, sc);
    el->tag = Tag::TextArea;
    el->set_scroll_size({100, 320});
    d.ctx.scrollbar = rgb(0x794e21);
    u32 clips_before = 0;
    d.ctx.draw_text = [&clips_before](const ContentPaint& cp) {
      clips_before = cp.dl->clips.len;
      for (u32 i = 0; i < 10000; ++i) cp.dl->rect({40, 40, 41, 41}, rgb(0x347018));
    };
    d.paint();
    REQUIRE_EQ(d.dl.quads.len, 10001u);
    REQUIRE_EQ(d.dl.batches.len, 1u);
    const gpu::Quad& thumb = d.dl.quads.last();
    REQUIRE_EQ(thumb.color, d.ctx.scrollbar);
    if (parent.same) {
      EXPECT_EQ(thumb.clip, d.dl.quads[0].clip);
      EXPECT_EQ(d.dl.clips.len, clips_before);
      EXPECT_EQ(d.dl.clips[thumb.clip].contour, 0.f);
      EXPECT(!d.dl.transforms);
      Array<u8> flags, needs;
      gpu::batch_needs(d.dl, &flags, &needs);
      EXPECT_EQ(gpu::quad_shader(needs.last()), gpu::ShaderPlain);
    } else {
      EXPECT(thumb.clip != d.dl.quads[0].clip);
      EXPECT(d.dl.clips[thumb.clip].contour != 0);
    }
    Shot image(180, 120);
    image.render(d.dl);
    EXPECT_EQ(image.at(146, 3), d.ctx.clear);  // Inside the square thumb, outside the curve.
    EXPECT_EQ(image.at(145, 24), d.ctx.scrollbar);
  }
}

TEST(ui_scrollbar_paint_work_control) {
  Doc d(66);
  ScrollbarStyle bars{};
  Style s = bg(0x546278);
  s.scrollbar = &bars;
  Element* root = d.add(nullptr, {0, 0, 100, 100}, s);
  for (int i = 0; i < 64; ++i) {
    Style child = s;
    if (i & 1) child.layout.overflow_y = Overflow::Hidden;
    d.add(root, {0, 0, 10, 10}, child)->state |= StateHover;
  }
  iw_test_scrollbar_parts = 0;
  EXPECT(d.paint().quads >= 64);
  EXPECT_EQ(iw_test_scrollbar_parts, 0u);
  usize storage = 0;
  for (Element* e = root->first; e; e = e->next)
    storage += scroll_painted_bytes(e->paint_cache->scrolled);
  EXPECT_EQ(storage, 32u * 32u);
  d.style(root).layout.overflow_y = Overflow::Auto;
  root->set_scroll_size({100, 400});
  root->state |= StateHover;
  mark_dirty(root, DirtyPaint);
  d.paint();
  EXPECT(iw_test_scrollbar_parts > 0);
  EXPECT(scroll_painted_bytes(root->paint_cache->scrolled) > sizeof(ScrollPainted));
  d.style(root).layout.overflow_y = Overflow::Hidden;
  mark_dirty(root, DirtyPaint);
  d.paint();
  EXPECT_EQ(scroll_painted_bytes(root->paint_cache->scrolled), sizeof(ScrollPainted));
}

// Overview markers (#13): a band per marker on its own axis's track, over the track and under the
// thumb, the later one on top, at its place in the content as the content grows.
TEST(ui_scrollbar_markers_paint_per_axis) {
  Doc d(3, {200, 100});
  ScrollbarStyle bars{};
  bars.track[0] = rgb(0x202020);
  Style ys{}, xs{};
  ys.scrollbar = xs.scrollbar = &bars;
  ys.layout.overflow_y = xs.layout.overflow_x = Overflow::Auto;
  Element* root = d.add(nullptr, {0, 0, 200, 100});
  Element* v = d.add(root, {0, 0, 100, 100}, ys);
  Element* h = d.add(root, {100, 0, 200, 100}, xs);
  v->set_scroll_size({100, 1000});
  h->set_scroll_size({1000, 100});
  v->state |= StateHover;
  h->state |= StateHover;
  const Color red = rgb(0xE5484D), blue = rgb(0x3E63DD), green = rgb(0x30A46C), gray = rgb(0x777777);
  ScrollbarMarker vm[] = {{.offset = 500, .length = 100, .color = red}, {.offset = 520, .length = 1, .color = blue}};
  ScrollbarMarker hm[] = {{.offset = 500, .length = 100, .color = green}};
  ScrollbarMarker off_axis[] = {{.offset = 0, .length = 1000, .color = gray}};
  scrollbar_markers(&d.doc, v, 1, {vm, IW_COUNT(vm)});
  scrollbar_markers(&d.doc, v, 0, {off_axis, 1});  // no horizontal rail there
  scrollbar_markers(&d.doc, h, 0, {hm, IW_COUNT(hm)});
  scrollbar_markers(&d.doc, h, 1, {off_axis, 1});
  d.paint();
  const gpu::Quad* r = find_quad(d.dl, red);
  const gpu::Quad* b = find_quad(d.dl, blue);
  const gpu::Quad* g = find_quad(d.dl, green);
  REQUIRE(r && b && g);
  EXPECT_EQ(quad_rect(*r), (Rect{90, 50, 100, 60}));
  EXPECT_EQ(quad_rect(*b), (Rect{90, 52, 100, 54}));  // at least 2 px
  EXPECT_EQ(quad_rect(*g), (Rect{150, 90, 160, 100}));
  EXPECT(!find_quad(d.dl, gray));
  i32 track = quad_index(d.dl, bars.track[0]), thumb = quad_index(d.dl, d.ctx.scrollbar);
  EXPECT(track >= 0 && track < quad_index(d.dl, red));
  EXPECT(quad_index(d.dl, red) < quad_index(d.dl, blue) && quad_index(d.dl, blue) < thumb);
  // Unchanged markers repaint without allocating.
  mark_dirty(v, DirtyPaint);
  d.paint();
  mark_dirty(v, DirtyPaint);
  u64 allocs = heap_alloc_count();
  d.paint();
  EXPECT_EQ(heap_alloc_count(), allocs);
  // Twice the content: the same range is half as far down the track.
  v->set_scroll_size({100, 2000});
  mark_dirty(v, DirtyPaint);
  d.paint();
  r = find_quad(d.dl, red);
  REQUIRE(r);
  EXPECT_EQ(quad_rect(*r), (Rect{90, 25, 100, 30}));
  Shot image(200, 100);
  image.render(d.dl);
  EXPECT_EQ(image.at(95, 29), red);
  EXPECT_EQ(image.at(95, 55), bars.track[0]);
  EXPECT_EQ(image.at(155, 95), green);
  // Cleared: no bands, and the record's hook bits are clear.
  scrollbar_markers(&d.doc, v, 1, {});
  scrollbar_markers(&d.doc, v, 0, {});
  d.paint();
  EXPECT(!find_quad(d.dl, red) && !find_quad(d.dl, blue));
  EXPECT_EQ(v->paint_cache->scrolled->hooks, 0);
}

// A rounded track clips its bands to its shape.
TEST(ui_scrollbar_markers_round_track) {
  Doc d(1, {100, 100});
  ScrollbarStyle bars{};
  bars.track_radius = 5;
  Style sc{};
  sc.layout.overflow_y = Overflow::Auto;
  sc.scrollbar = &bars;
  Element* el = d.add(nullptr, {0, 0, 100, 100}, sc);
  el->set_scroll_size({100, 1000});
  el->state |= StateHover;
  ScrollbarMarker m[] = {{.offset = 0, .length = 50, .color = rgb(0xE5484D)}};
  scrollbar_markers(&d.doc, el, 1, {m, 1});
  d.paint();
  const gpu::Quad* q = find_quad(d.dl, m[0].color);
  REQUIRE(q);
  EXPECT_EQ(quad_rect(*q), (Rect{90, 0, 100, 5}));
  EXPECT_EQ(d.dl.clips[q->clip].radius[0], 5.f);
}

struct PartLog {
  Document* doc;
  u32 tracks = 0, thumbs = 0;
  ScrollbarState state = ScrollbarNormal;
  Rect rect;
  Color color;
  ScrollbarMarker marker;
  Color mine;
  bool misuse = false;
};

// scrollbar_painters (#13): a list draws its own thumb; the callback replaces the default quad and
// sees the default rect, color and state. Setting hooks from it is ignored and reported.
TEST(ui_scrollbar_painters_replace_parts) {
  Doc d(2, {100, 100});
  Style sc{};
  sc.layout.overflow_y = Overflow::Auto;
  Element* el = d.add(nullptr, {0, 0, 100, 100}, sc);
  el->set_scroll_size({100, 400});
  el->state |= StateHover;
  d.paint();
  const gpu::Quad* def = find_quad(d.dl, d.ctx.scrollbar);
  REQUIRE(def);
  Rect default_rect = quad_rect(*def);
  u32 default_quads = d.dl.quads.len;
  const Color mine = rgb(0x3E63DD);
  PartLog log{.doc = &d.doc, .marker = {.offset = 0, .length = 400, .color = rgb(0x777777)}, .mine = mine};
  PartLog* lp = &log;
  scrollbar_painters(&d.doc, el,
                     {.track = [lp](const ScrollbarPartPaint&) { lp->tracks++; },
                      .thumb = [lp](const ScrollbarPartPaint& p) {
                        lp->thumbs++;
                        lp->state = p.state;
                        lp->rect = p.rect;
                        lp->color = p.color;
                        p.dl->rounded(p.rect, lp->mine, p.radius);
                        if (lp->misuse) scrollbar_markers(lp->doc, p.el, 1, {&lp->marker, 1});
                      }});
  d.paint();
  EXPECT_EQ(log.thumbs, 1u);
  EXPECT_EQ(log.tracks, 1u);  // even with the default (transparent) track color
  EXPECT(!find_quad(d.dl, d.ctx.scrollbar));
  const gpu::Quad* q = find_quad(d.dl, mine);
  REQUIRE(q);
  EXPECT_EQ(quad_rect(*q), default_rect);
  EXPECT_EQ(log.rect, default_rect);
  EXPECT_EQ(log.color, d.ctx.scrollbar);
  EXPECT_EQ((u32)log.state, (u32)ScrollbarNormal);
  EXPECT_EQ(d.dl.quads.len, default_quads);
  el->paint_cache->scrollbar_drag = 2;
  mark_dirty(el, DirtyPaint);
  d.paint();
  EXPECT_EQ((u32)log.state, (u32)ScrollbarActive);
  el->paint_cache->scrollbar_drag = 0;
  // Misuse from the callback: ignored (no marker appears), counted.
  u32 misuses = detail::g_scrollbar_hook_misuses;
  log.misuse = true;
  mark_dirty(el, DirtyPaint);
  d.paint();
  log.misuse = false;
  EXPECT_EQ(detail::g_scrollbar_hook_misuses, misuses + 1);
  mark_dirty(el, DirtyPaint);
  d.paint();
  EXPECT(!find_quad(d.dl, log.marker.color));
  // Cleared: the default thumb again, no callback.
  u32 thumbs = log.thumbs;
  scrollbar_painters(&d.doc, el, {});
  d.paint();
  EXPECT_EQ(log.thumbs, thumbs);
  def = find_quad(d.dl, d.ctx.scrollbar);
  REQUIRE(def);
  EXPECT_EQ(quad_rect(*def), default_rect);
  EXPECT_EQ(el->paint_cache->scrolled->hooks, 0);
}

// Markers on an element that is not a scroll container yet: reported, and kept until it scrolls.
// paint_release drops an element's markers.
TEST(ui_scrollbar_markers_misuse_and_release) {
  Doc d(2, {100, 100});
  Element* root = d.add(nullptr, {0, 0, 100, 100});
  Element* el = d.add(root, {0, 0, 100, 100});
  ScrollbarMarker m[] = {{.offset = 0, .length = 100, .color = rgb(0xE5484D)}};
  u32 misuses = detail::g_scrollbar_hook_misuses;
  scrollbar_markers(&d.doc, el, 1, {m, 1});
  EXPECT_EQ(detail::g_scrollbar_hook_misuses, misuses + 1);
  d.paint();
  EXPECT(!find_quad(d.dl, m[0].color));
  d.style(el).layout.overflow_y = Overflow::Auto;
  el->set_scroll_size({100, 1000});
  el->state |= StateHover;
  mark_dirty(el, DirtyPaint);
  d.paint();
  EXPECT(find_quad(d.dl, m[0].color));
  EXPECT_EQ(detail::g_scrollbar_hook_misuses, misuses + 1);
  // Released: an element made at the same address later starts without markers.
  remove_child(el);
  paint_release(&d.doc, el);
  append_child(root, el);
  mark_dirty(el, DirtyPaint);
  d.paint();
  EXPECT(el->paint_cache && !el->paint_cache->scrolled->hooks);
  EXPECT(!find_quad(d.dl, m[0].color));
}

TEST(ui_scrollbar_paint_growth_clock) {
  Doc d(2);
  ScrollbarStyle bars{};
  bars.size[2][1] = 20;
  bars.fade_ms = 100;
  Style sc{};
  sc.layout.overflow_y = Overflow::Auto;
  sc.scrollbar = &bars;
  Element* el = d.add(nullptr, {0, 0, 100, 80}, sc);
  el->state |= StateHover;
  el->set_scroll_size({100, 300});
  anim_tick(&d.doc, d.ctx.now, false);
  d.paint();
  el->paint_cache->scrollbar_drag = 2;
  mark_dirty(el, DirtyPaint);
  d.paint();
  EXPECT(anim_next_change(&d.doc) != 0);
  d.ctx.now += 50'000'000;
  anim_tick(&d.doc, d.ctx.now, false);
  d.paint();
  const gpu::Quad* q = find_quad(d.dl, d.ctx.scrollbar);
  EXPECT(q && q->x0 > 82 && q->x0 < 92);
  d.ctx.now += 50'000'000;
  anim_tick(&d.doc, d.ctx.now, false);
  d.paint();
  q = find_quad(d.dl, d.ctx.scrollbar);
  EXPECT(q && q->x0 == 82);
  EXPECT_EQ(anim_next_change(&d.doc), 0u);
  bars.size[1][1] = 14;
  el->paint_cache->scrollbar_drag = 0;
  el->paint_cache->scrolled->hover_axis = 2;
  mark_dirty(el, DirtyPaint);
  d.paint();
  EXPECT(anim_next_change(&d.doc) != 0);
  anim_tick(&d.doc, ++d.ctx.now, true);
  d.paint();
  q = find_quad(d.dl, d.ctx.scrollbar);
  EXPECT(q && q->x0 == 88);
  EXPECT_EQ(anim_next_change(&d.doc), 0u);
  anim_shutdown(&d.doc);
}

TEST(ui_scrollbar_round_one_retarget_and_shrink) {
  Doc d(2);
  ScrollbarStyle bars{};
  bars.size[1][1] = bars.size[2][1] = 20;
  bars.fade_ms = 100;
  Style sc{};
  sc.layout.overflow_y = Overflow::Auto;
  sc.scrollbar = &bars;
  Element* el = d.add(nullptr, {0, 0, 100, 80}, sc);
  el->state |= StateHover;
  el->set_scroll_size({100, 300});
  anim_tick(&d.doc, d.ctx.now, false);
  d.paint();
  el->paint_cache->scrolled->hover_axis = 2;
  mark_dirty(el, DirtyPaint);
  d.paint();
  d.ctx.now += 50'000'000;
  anim_tick(&d.doc, d.ctx.now, false);
  d.paint();
  const gpu::Quad* q = find_quad(d.dl, d.ctx.scrollbar);
  REQUIRE(q);
  f32 mid = q->x0;
  REQUIRE(mid > 82 && mid < 92);
  el->paint_cache->scrollbar_drag = 2;
  mark_dirty(el, DirtyPaint);
  d.paint();
  q = find_quad(d.dl, d.ctx.scrollbar);
  EXPECT(q && q->x0 == mid);
  d.ctx.now += 100'000'000;
  anim_tick(&d.doc, d.ctx.now, false);
  d.paint();
  ScrollbarGeometry g;
  REQUIRE(scrollbar_geometry(el, {0, 0, 100, 80}, 1, &g));
  EXPECT_EQ(g.track.w(), 20.f);
  el->paint_cache->scrollbar_drag = el->paint_cache->scrolled->hover_axis = 0;
  mark_dirty(el, DirtyPaint);
  d.paint();
  REQUIRE(anim_next_change(&d.doc));
  el->set_scroll_size({100, 80});
  mark_dirty(el, DirtyPaint);
  d.paint();
  EXPECT_EQ(anim_next_change(&d.doc), 0u);
  anim_tick(&d.doc, ++d.ctx.now, false);
  EXPECT_EQ(anim_next_change(&d.doc), 0u);
  anim_shutdown(&d.doc);
}

TEST(ui_scrollbar_interaction_modes) {
  Doc d(2, {100, 80});
  ScrollbarStyle bars{};
  bars.show = ScrollbarShow::Scroll;
  bars.delay_ms = 25;
  constexpr u64 delay = 25'000'000;
  bars.track[0] = rgb(0x263344);
  bars.track[1] = rgb(0x3577aa);
  bars.track[2] = rgb(0xaa6633);
  bars.size[1][1] = 15;
  bars.size[2][1] = 20;
  bars.fade_ms = 0;
  Style style = bg(0xe4e8eb);
  style.layout.overflow_y = Overflow::Auto;
  style.scrollbar = &bars;
  Element* el = d.add(nullptr, {0, 0, 100, 80}, style);
  el->set_scroll_size({100, 320});
  constexpr u32 width = 100, height = 80, frames = 6;
  Array<u8> strip;
  if (getenv("IW_SCROLLBAR_INTERACTION_EVIDENCE")) strip.resize(width * height * frames * 4);
  auto frame = [&](u32 index) {
    if (!strip.len) return;
    Shot shot(width, height);
    shot.render(d.dl);
    for (u32 row = 0; row < height; ++row)
      memcpy(strip.data + (row * frames + index) * width * 4, shot.px.data + row * width * 4, width * 4);
  };
  auto send = [&](platform::EventKind kind, f32 x, f32 y) {
    events_handle(&d.doc, {.kind = kind, .button = platform::MouseButton::Left,
                           .pos = {x, y}, .wheel = {0, -1}, .time = d.ctx.now});
  };
  using K = platform::EventKind;
  d.paint();
  send(K::MouseMove, 95, 5);
  d.paint();
  EXPECT(!find_quad(d.dl, bars.track[0]));
  EXPECT(!hit_test(&d.doc, {95, 5}).scrollbar);
  send(K::Wheel, 20, 20);
  EXPECT_EQ(d.paint().wake_at, d.ctx.now + delay);
  EXPECT(find_quad(d.dl, bars.track[0]));
  frame(0);
  send(K::MouseMove, 95, 5);
  d.ctx.now += delay;
  d.paint();
  EXPECT(find_quad(d.dl, bars.track[1]));
  send(K::MouseMove, 20, 20);
  EXPECT_EQ(d.paint().wake_at, d.ctx.now + delay);
  d.ctx.now += delay;
  EXPECT_EQ(d.paint().wake_at, 0u);
  EXPECT(!find_quad(d.dl, bars.track[0]));
  EXPECT(!hit_test(&d.doc, {95, 5}).scrollbar);
  frame(1);
  bars.show = ScrollbarShow::Hover;
  send(K::MouseMove, 95, 5);
  d.paint();
  EXPECT(find_quad(d.dl, bars.track[1]));
  frame(2);
  ScrollbarGeometry g;
  REQUIRE(scrollbar_geometry(el, {0, 0, 100, 80}, 1, &g));
  send(K::MouseDown, 95, g.thumb.y0 + 2);
  d.paint();
  EXPECT(find_quad(d.dl, bars.track[2]));
  frame(3);
  send(K::MouseMove, 130, 12);
  d.paint();
  EXPECT(el->scroll().y > 0 && el->scroll().y < 100);
  frame(4);
  send(K::MouseUp, 130, 12);
  send(K::MouseMove, 20, 20);
  d.paint();
  EXPECT(find_quad(d.dl, bars.track[0]));
  send(K::Wheel, 20, 20);
  send(K::MouseLeave, 110, 20);
  EXPECT_EQ(d.paint().wake_at, d.ctx.now + delay);
  EXPECT(find_quad(d.dl, bars.track[0]));
  d.ctx.now += delay;
  EXPECT_EQ(d.paint().wake_at, 0u);
  EXPECT(!find_quad(d.dl, bars.track[0]));
  bars.hidden = 2;
  f32 before = el->scroll().y;
  send(K::Wheel, 95, 5);
  EXPECT(el->scroll().y > before);
  EXPECT_EQ(d.paint().wake_at, 0u);
  EXPECT(!hit_test(&d.doc, {95, 5}).scrollbar);
  frame(5);
  if (strip.len) {
    Arena arena;
    auto png = platform::util::png_encode_rgba(arena, strip.data, width * frames, height, width * frames * 4);
    FILE* file = fopen("build/scrollbar-interaction.png", "wb");
    REQUIRE(file);
    EXPECT_EQ(fwrite(png.data, 1, png.len, file), (usize)png.len);
    fclose(file);
    arena_destroy(arena);
  }
  bars.hidden = 0;
  bars.show = ScrollbarShow::Auto;
  send(K::MouseLeave, 130, 20);
  mark_dirty(el, DirtyPaint);
  d.paint();
  EXPECT(find_quad(d.dl, bars.track[0]));
  el->set_scroll_size({100, 80});
  mark_dirty(el, DirtyPaint);
  d.paint();
  EXPECT(!find_quad(d.dl, bars.track[0]));
  bars.show = ScrollbarShow::Always;
  mark_dirty(el, DirtyPaint);
  d.paint();
  EXPECT(find_quad(d.dl, bars.track[0]));
  events_shutdown(&d.doc);
}

struct InteractionDoc : Doc {
  ScrollbarStyle bars{};
  Element* list;
  explicit InteractionDoc(ScrollbarShow mode, V2 size = {100, 80}) : Doc(2, size) {
    bars.show = mode;
    bars.delay_ms = 25;
    bars.track[0] = bars.track[1] = bars.track[2] = rgb(0x263344);
    Style sc = bg(0xf0f0f0);
    sc.layout.overflow_y = Overflow::Auto;
    sc.scrollbar = &bars;
    list = add(nullptr, {0, 0, size.x, size.y}, sc);
    list->set_scroll_size({size.x, size.y * 4});
    ctx.now = 100'000'000;
    paint();
  }
  ~InteractionDoc() { events_shutdown(&doc); }
  void input(platform::EventKind kind, V2 pos) {
    events_handle(&doc, {.kind = kind, .button = platform::MouseButton::Left, .pos = pos,
                         .wheel = {0, -1}, .time = ctx.now});
  }
};

TEST(ui_scrollbar_review_cancel_off_thumb) {
  using K = platform::EventKind;
  InteractionDoc d(ScrollbarShow::Scroll);
  d.input(K::Wheel, {20, 20});
  d.paint();
  ScrollbarGeometry g;
  REQUIRE(scrollbar_geometry(d.list, d.list->rect, 1, &g));
  f32 y = g.thumb.y0 + 2;
  d.input(K::MouseDown, {95, y});
  REQUIRE_EQ(d.list->paint_cache->scrollbar_drag, 2u);
  d.input(K::MouseMove, {20, y});
  d.input(K::MouseCancel, {20, y});
  d.paint();
  d.ctx.now += 25'000'000;
  EXPECT_EQ(d.paint().wake_at, 0u);
  EXPECT(!find_quad(d.dl, d.bars.track[0]));
  EXPECT(!hit_test(&d.doc, {95, y}).scrollbar);
}

// A thumb drag freezes element hover; a cancel after the pointer went sideways onto a sibling
// gives the sibling the hover, and the dragged hover-mode rail hides after its delay without
// another move. A cancel after the pointer left the window clears the hover.
TEST(ui_scrollbar_review_cancel_over_sibling) {
  using K = platform::EventKind;
  for (u32 outside = 0; outside < 2; outside++) {
    Doc d(4, {200, 80});
    ScrollbarStyle bars{};
    bars.show = ScrollbarShow::Hover;
    bars.delay_ms = 25;
    bars.track[0] = bars.track[1] = bars.track[2] = rgb(0x263344);
    Element* root = d.add(nullptr, {0, 0, 200, 80});
    Style sc = bg(0xf0f0f0);
    sc.layout.overflow_y = Overflow::Auto;
    sc.scrollbar = &bars;
    Element* list = d.add(root, {0, 0, 100, 80}, sc);
    list->set_scroll_size({100, 320});
    Element* sibling = d.add(root, {100, 0, 200, 80});
    d.ctx.now = 100'000'000;
    d.paint();
    auto input = [&d](K kind, V2 pos) {
      events_handle(&d.doc, {.kind = kind, .button = platform::MouseButton::Left, .pos = pos, .time = d.ctx.now});
    };
    input(K::MouseMove, {20, 20});
    d.paint();
    ScrollbarGeometry g;
    REQUIRE(scrollbar_geometry(list, list->rect, 1, &g));
    f32 y = g.thumb.y0 + 2;
    input(K::MouseDown, {95, y});
    REQUIRE_EQ(list->paint_cache->scrollbar_drag, 2u);
    input(K::MouseMove, {150, y + 10});
    if (outside) input(K::MouseLeave, {150, y + 10});
    REQUIRE(d.doc.hover == list);  // frozen while dragging
    input(K::MouseCancel, {150, y + 10});
    EXPECT(d.doc.hover == (outside ? nullptr : sibling));
    EXPECT(!(list->state & StateHover));
    EXPECT_EQ((sibling->state & StateHover) != 0, !outside);
    d.paint();
    d.ctx.now += 25'000'000;
    EXPECT_EQ(d.paint().wake_at, 0u);
    EXPECT(!find_quad(d.dl, bars.track[0]));
    events_shutdown(&d.doc);
  }
}

// Leaving a scroll-only rail whose hover looks the same only moves its hide deadline: no pixels
// repaint on leave, the wake moves with the deadline, and the hide repaints.
TEST(ui_scrollbar_review_leave_moves_deadline_only) {
  using K = platform::EventKind;
  InteractionDoc d(ScrollbarShow::Scroll, {800, 600});
  d.input(K::Wheel, {400, 300});
  EXPECT_EQ(d.paint().wake_at, 125'000'000u);
  d.ctx.now = 105'000'000;
  d.input(K::MouseMove, {795, 10});
  REQUIRE(hit_test(&d.doc, {795, 10}).scrollbar == d.list);
  d.paint();
  d.ctx.now = 110'000'000;
  d.input(K::MouseMove, {400, 300});
  auto st = d.paint();
  EXPECT_EQ(st.damage_px, 0u);
  EXPECT_EQ(st.wake_at, 135'000'000u);
  d.ctx.now = 125'000'000;
  st = d.paint();
  EXPECT_EQ(st.damage_px, 0u);
  EXPECT_EQ(st.wake_at, 135'000'000u);
  d.ctx.now = 135'000'000;
  st = d.paint();
  EXPECT(st.damage_px > 0);
  EXPECT_EQ(st.wake_at, 0u);
  EXPECT(!find_quad(d.dl, d.bars.track[0]));
}

TEST(ui_scrollbar_review_late_first_activity_paint) {
  InteractionDoc d(ScrollbarShow::Scroll);
  d.input(platform::EventKind::Wheel, {20, 20});
  EXPECT(hit_test(&d.doc, {95, 10}, d.ctx.now).scrollbar == d.list);
  d.ctx.now += 30'000'000;
  EXPECT_EQ(d.paint().wake_at, 0u);
  EXPECT(!find_quad(d.dl, d.bars.track[0]));
  EXPECT(!hit_test(&d.doc, {95, 10}).scrollbar);
}

TEST(ui_scrollbar_anchored_hit_observes_deadline_without_a_frame) {
  InteractionDoc d(ScrollbarShow::Scroll);
  d.doc.frame = 1;
  d.input(platform::EventKind::Wheel, {20, 20});
  u64 until = d.paint().wake_at;
  REQUIRE_EQ(until, d.ctx.now + 25'000'000);
  V2 p{95, 10};
  paint_detail::anchor_pointer(&d.doc, p);
  EXPECT(hit_test(&d.doc, p, until - 1).scrollbar == d.list);
  EXPECT(!hit_test(&d.doc, p, until).scrollbar);
  EXPECT(hit_test(&d.doc, p).scrollbar == d.list);  // the last paint predates expiry
}

TEST(ui_scrollbar_review_hover_pixel_work) {
  using K = platform::EventKind;
  InteractionDoc d(ScrollbarShow::Auto, {800, 600});
  d.input(K::MouseMove, {400, 300});
  d.paint();
  d.input(K::MouseMove, {795, 10});
  EXPECT_EQ(d.paint().damage_px, 0u);
  d.input(K::MouseMove, {400, 300});
  EXPECT_EQ(d.paint().damage_px, 0u);
  d.bars.size[1][1] = 18;
  d.input(K::MouseMove, {795, 10});
  EXPECT(d.paint().damage_px > 0);
  const gpu::Quad* rail = find_quad(d.dl, d.bars.track[0]);
  REQUIRE(rail);
  EXPECT_EQ(rail->x0, 782);
}

TEST(ui_scrollbar_interaction_idle_work) {
  Doc d(2, {100, 80});
  ScrollbarStyle bars{};
  bars.show = ScrollbarShow::Auto;
  Style style{};
  style.scrollbar = &bars;
  style.layout.overflow_y = Overflow::Auto;
  Element* el = d.add(nullptr, {0, 0, 100, 80}, style);
  d.paint();
  iw_test_scrollbar_parts = 0;
  events_handle(&d.doc, {.kind = platform::EventKind::MouseMove, .pos = {95, 5}});
  d.paint();
  EXPECT_EQ(iw_test_scrollbar_parts, 0u);
  el->set_scroll_size({100, 320});
  EXPECT(hit_test(&d.doc, {95, 5}).scrollbar == el);
  EXPECT(iw_test_scrollbar_parts > 0);
  events_shutdown(&d.doc);
}

TEST(ui_paint_overlay_scrollbars) {
  Doc d(8, {200, 100});
  d.ctx.scrollbar = rgb(0x777777);
  Element* root = d.add(nullptr, {0, 0, 200, 100});
  Style sc = {};
  sc.layout.overflow_x = Overflow::Hidden;
  sc.layout.overflow_y = Overflow::Auto;
  Element* s = d.add(root, {0, 0, 100, 50}, sc);
  s->set_scroll_size({100, 200});
  d.add(s, {0, 0, 100, 200});
  d.paint();
  EXPECT(find_quad(d.dl, rgb(0x777777)) == nullptr);  // not hovered, not scrolled
  s->state |= StateHover;
  mark_dirty(s, DirtyPaint);
  d.paint();
  const gpu::Quad* q = find_quad(d.dl, rgb(0x777777));
  REQUIRE(q);
  // 10 px track on the right; thumb 18 px (the minimum), inset 1 px (2 px on the content side).
  EXPECT_EQ(quad_rect(*q), (Rect{92, 1, 99, 19}));
  EXPECT_EQ(q->radius[0], gpu::fx(3.5f));
  s->set_scroll({0, 150});
  mark_dirty(s, DirtyPaint);
  d.paint();
  q = find_quad(d.dl, rgb(0x777777));
  REQUIRE(q);
  EXPECT_EQ(quad_rect(*q), (Rect{92, 31, 99, 49}));
  // Not hovered but just scrolled: shown until the hide delay, and paint asks for that frame.
  s->state &= ~(u32)StateHover;
  scrollbar_show(s, d.ctx.now + kScrollbarHideNs);
  PaintStats st = d.paint();
  EXPECT(find_quad(d.dl, rgb(0x777777)) != nullptr);
  EXPECT_EQ(st.wake_at, d.ctx.now + kScrollbarHideNs);
  d.ctx.now = st.wake_at;
  st = d.paint();
  EXPECT(st.damage_rects > 0);
  EXPECT(find_quad(d.dl, rgb(0x777777)) == nullptr);
  EXPECT_EQ(st.wake_at, 0);
}

TEST(ui_paint_screenshot_shadow_and_radius) {
  static const Shadow layers[] = {{.y = 0, .blur = 8, .color = rgb(0x000000)}};
  static const ShadowList list = {layers, 1};
  Doc d(8, {64, 64});
  Element* root = d.add(nullptr, {0, 0, 64, 64}, bg(0xFFFFFF));
  Style s = bordered(0xFF0000, 0, Color{}, 8);
  s.shadows = &list;
  d.add(root, {16, 16, 48, 48}, s);
  d.paint();
  Shot shot(64, 64);
  shot.render(d.dl);
  EXPECT_EQ(shot.at(32, 32), rgb(0xFF0000));
  EXPECT_EQ(shot.at(1, 32), rgb(0xFFFFFF));  // beyond the blur
  Color edge = shot.at(15, 32);              // just outside the box: about half the shadow
  EXPECT(edge.r > 64 && edge.r < 192 && edge.r == edge.g);
  Color corner = shot.at(16, 16);            // the rounded corner leaves the shadow visible, fainter
  EXPECT(corner.r < 250 && corner.r > edge.r && corner.r == corner.g);
}

TEST(ui_hit_test_reuses_only_exact_pointer_point) {
  Doc d(8, {160, 80});
  Element* root = d.add(nullptr, {0, 0, 160, 80});
  Element* lower = d.add(root, {10, 10, 140, 70});
  Element* upper = d.add(root, {70, 10, 100, 70});
  d.doc.frame = 1;
  d.paint();
  auto walks = iw_test_hit_walks;
  EXPECT(hit_test(&d.doc, {50, 40}).el == lower);
  EXPECT(hit_test(&d.doc, {51, 41}).el == lower);
  EXPECT_EQ(iw_test_hit_walks - walks, 2u);
  EXPECT(hit_test(&d.doc, {69, 40}).el == lower);
  paint_detail::anchor_pointer(&d.doc, {70, 40});
  EXPECT(hit_test(&d.doc, {70, 40}).el == upper);
  walks = iw_test_hit_walks;
  EXPECT(hit_test(&d.doc, {70, 40}).el == upper);
  EXPECT_EQ(iw_test_hit_walks, walks);
  d.style(upper).pointer_events = PointerEvents::None;
  mark_dirty(upper, DirtyPaint);
  EXPECT(hit_test(&d.doc, {70, 40}).el == lower);
  d.paint();
  EXPECT(hit_test(&d.doc, {70, 40}).el == lower);
  remove_child(lower);
  EXPECT(hit_test(&d.doc, {70, 40}).el == root);
  append_child(root, lower);
}

TEST(ui_hit_test_refills_after_another_document_mutates) {
  Doc a, b;
  Element* root = a.add(nullptr, {0, 0, 200, 100});
  Element* target = a.add(root, {10, 10, 60, 60});
  Element* other = b.add(nullptr, {0, 0, 200, 100});
  a.doc.frame = b.doc.frame = 1;
  a.paint();
  b.paint();
  V2 p{30, 30};
  paint_detail::anchor_pointer(&a.doc, p);
  EXPECT(hit_test(&a.doc, p).el == target);
  other->set_scroll({0, 10});
  EXPECT(hit_test(&a.doc, p).el == target);
  auto walks = iw_test_hit_walks;
  EXPECT(hit_test(&a.doc, p).el == target);
  EXPECT_EQ(iw_test_hit_walks, walks);
  target->set_offset({70, 0});
  EXPECT(hit_test(&a.doc, p).el == root);
  EXPECT_EQ(iw_test_hit_walks, walks + 1);
}

TEST(ui_hit_test_preserves_both_points_across_unchanged_frames) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 200, 100});
  Element* left = d.add(root, {0, 0, 80, 80});
  Element* right = d.add(root, {80, 0, 160, 80});
  V2 p{40, 40}, q{120, 40};
  d.doc.frame = 1;
  d.paint();
  paint_detail::anchor_pointer(&d.doc, p);
  EXPECT(paint_detail::pointer_hit(&d.doc, p, q, d.ctx.now).el == left);
  EXPECT(hit_test(&d.doc, q).el == right);
  auto walks = iw_test_hit_walks;
  for (u32 i = 0; i < 4; i++) {
    d.doc.frame++;
    d.paint();
    EXPECT(hit_test(&d.doc, i & 1 ? q : p).el == (i & 1 ? right : left));
  }
  EXPECT_EQ(iw_test_hit_walks, walks);
  right->rect = {160, 0, 200, 80};
  mark_dirty(right, DirtyPaint);
  d.doc.frame++;
  d.paint();
  walks = iw_test_hit_walks;
  EXPECT(hit_test(&d.doc, q).el == root);
  EXPECT_EQ(iw_test_hit_walks, walks + 1);
  EXPECT(hit_test(&d.doc, p).el == left);
  // Detachment changes the hit even before the old box has been reported as damage.
  remove_child(left);
  d.doc.frame++;
  EXPECT_EQ(d.paint().damage_rects, 0u);
  walks = iw_test_hit_walks;
  EXPECT(hit_test(&d.doc, p).el == root);
  EXPECT_EQ(iw_test_hit_walks, walks + 1);
  append_child(root, left);
}

TEST(ui_hit_test_animation_release_before_repaint) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 200, 100});
  Style rounded = {};
  rounded.transition_props = TransitionRadius;
  for (f32& r : rounded.radius) r = 30;
  Element* target = d.add(root, {0, 0, 60, 60}, rounded);
  d.doc.frame = 1;
  Style square = {};
  anim_tick(&d.doc, d.ctx.now, false);
  anim_style_changed(&d.doc, target, &square);
  d.paint();
  V2 corner{1, 1};
  paint_detail::anchor_pointer(&d.doc, corner);
  EXPECT(hit_test(&d.doc, corner).el == target);
  auto walks = iw_test_hit_walks;
  EXPECT(hit_test(&d.doc, corner).el == target);
  EXPECT_EQ(iw_test_hit_walks, walks);
  anim_release(&d.doc, target);  // uninstall(false) restores the computed radius without a paint mark
  EXPECT_EQ(root->dirty & (DirtyPaint | DirtyPaintBelow), 0);
  Element* released = hit_test(&d.doc, corner).el;
  d.doc.frame = 0;  // same tree, ordinary walk
  Element* uncached = hit_test(&d.doc, corner).el;
  EXPECT(uncached == root);
  EXPECT(released == uncached);
  anim_shutdown(&d.doc);
}

TEST(ui_hit_test_order_clips_and_states) {
  Doc d(32, {300, 200});
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* a = d.add(root, {10, 10, 110, 110});
  Element* b = d.add(root, {50, 50, 150, 150});
  EXPECT(hit_test(&d.doc, {20, 20}).el == a);
  EXPECT(hit_test(&d.doc, {60, 60}).el == b);  // the later sibling paints on top
  EXPECT(hit_test(&d.doc, {5, 5}).el == root);
  EXPECT(hit_test(&d.doc, {310, 5}).el == nullptr);

  Element* below = d.add(root, {200, 10, 260, 60}, positioned(Position::Relative, 0, -1, false));
  Element* flow = d.add(root, {200, 10, 260, 60});
  Element* above = d.add(root, {200, 30, 260, 60}, positioned(Position::Relative, 0, 1, false));
  d.add(root, {200, 30, 260, 60});  // later in flow, still under the z 1 context
  EXPECT(hit_test(&d.doc, {210, 20}).el == flow);
  EXPECT(hit_test(&d.doc, {210, 40}).el == above);
  (void)below;

  Element* target = d.add(root, {10, 150, 60, 190});
  Style none = {};
  none.pointer_events = PointerEvents::None;
  d.add(root, {10, 150, 60, 190}, none);
  EXPECT(hit_test(&d.doc, {20, 160}).el == target);  // pointer-events: none lets the pointer through
  Style hidden = {};
  hidden.visibility = Visibility::Hidden;
  Element* h = d.add(root, {70, 150, 120, 190}, hidden);
  Element* shown = d.add(h, {0, 0, 10, 10});
  EXPECT(hit_test(&d.doc, {100, 170}).el == root);
  EXPECT(hit_test(&d.doc, {75, 155}).el == shown);
  Style sr = {};
  sr.clip_all = true;
  d.add(root, {130, 150, 180, 190}, sr);
  EXPECT(hit_test(&d.doc, {140, 160}).el == root);
  Style zero = {};
  zero.opacity = 0;
  Element* invisible = d.add(root, {190, 150, 240, 190}, zero);
  EXPECT(hit_test(&d.doc, {200, 160}).el == invisible);  // opacity 0 is still hit, like CSS

  // Overflow clips and rounded corners.
  Style clip = bordered(0, 0, Color{}, 20);
  clip.background = Color{};
  clip.layout.overflow_x = clip.layout.overflow_y = Overflow::Hidden;
  Element* c = d.add(root, {250, 100, 290, 140}, clip);
  Element* inside = d.add(c, {-50, 0, 40, 40});
  EXPECT(hit_test(&d.doc, {270, 120}).el == inside);
  EXPECT(hit_test(&d.doc, {240, 120}).el == root);    // outside the clip: not the clipped child
  EXPECT(hit_test(&d.doc, {251, 101}).el == root);    // outside the rounded corner
  d.doc.frame = 1;
  d.paint();  // hit testing uses the paint bounds once they exist: same answers
  EXPECT(hit_test(&d.doc, {270, 120}).el == inside);
  EXPECT(hit_test(&d.doc, {251, 101}).el == root);
  EXPECT(hit_test(&d.doc, {75, 155}).el == shown);
  EXPECT(hit_test(&d.doc, {210, 40}).el == above);
}

// The root covers the viewport for hit testing, as CSS's root element does (its background paints
// the whole canvas): a point below a short document hits it, one outside the window nothing.
TEST(ui_hit_test_root_covers_the_viewport) {
  Doc d(32, {300, 200});
  Element* root = d.add(nullptr, {0, 0, 300, 50});
  Element* a = d.add(root, {10, 10, 110, 40});
  EXPECT(hit_test(&d.doc, {20, 20}).el == a);
  EXPECT(hit_test(&d.doc, {150, 150}).el == root);
  EXPECT(hit_test(&d.doc, {150, 250}).el == nullptr);
  d.style(root).pointer_events = PointerEvents::None;
  EXPECT(hit_test(&d.doc, {150, 150}).el == nullptr);
}

TEST(ui_hit_test_scroll_translate_scrollbar) {
  Doc d(16, {300, 200});
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Style sc = {};
  sc.layout.overflow_x = Overflow::Hidden;
  sc.layout.overflow_y = Overflow::Auto;
  Element* s = d.add(root, {0, 0, 100, 50}, sc);
  s->set_scroll_size({100, 200});
  s->set_scroll({0, 100});
  Element* content = d.add(s, {0, 0, 100, 200});
  Element* row = d.add(content, {0, 110, 100, 130});
  Style moved = {};
  moved.has_transform = true;
  moved.transform.translate_x = len_px(50);
  Element* m = d.add(root, {150, 100, 170, 120}, moved);
  d.doc.frame = 1;
  d.paint();
  EXPECT(hit_test(&d.doc, {20, 15}).el == row);       // 110 - 100
  EXPECT(hit_test(&d.doc, {20, 45}).el == content);
  EXPECT(hit_test(&d.doc, {210, 110}).el == m);       // translated 50 px
  EXPECT(hit_test(&d.doc, {160, 110}).el == root);
  HitResult h = hit_test(&d.doc, {95, 25});           // the vertical scrollbar track
  EXPECT(h.el == s && h.scrollbar == s && h.axis == 1);
  EXPECT(hit_test(&d.doc, {85, 25}).scrollbar == nullptr);
  events_handle(&d.doc, {.kind = platform::EventKind::MouseMove, .pos = {20, 15}});
  EXPECT(d.doc.hover == row);
  auto walks = iw_test_hit_walks;
  EXPECT(hit_test(&d.doc, {20, 15}).el == row);
  EXPECT_EQ(iw_test_hit_walks, walks);
  s->set_scroll({0, 0});
  EXPECT(hit_test(&d.doc, {20, 15}).el == content);
  EXPECT_EQ(iw_test_hit_walks, walks + 1);
  events_shutdown(&d.doc);
}

// Scales, rotations and skews: the subtree's quads stay in its own space and their clip entry
// carries the transform (composed around the transform origin); bounds, damage and clips follow
// the transformed boxes, and hit testing maps the point through the inverse.
TEST(ui_paint_transforms) {
  Doc d(16, {200, 100});
  Element* root = d.add(nullptr, {0, 0, 200, 100}, bg(0xFFFFFF));
  Style turned = bg(0xFF0000);
  turned.has_transform = true;
  turned.transform.rotate = 90;  // around its center (70, 50)
  Element* r = d.add(root, {50, 40, 90, 60}, turned);
  Element* child = d.add(r, {0, 0, 10, 10}, bg(0x00FF00));
  Style grown = bg(0x0000FF);
  grown.has_transform = true;
  grown.transform.scale_x = grown.transform.scale_y = 2;
  grown.transform.origin_x = grown.transform.origin_y = len_pct(0);
  Element* g = d.add(root, {110, 10, 130, 20}, grown);
  Style clipper = bordered(0, 0, Color{}, 4);
  clipper.background = Color{};
  clipper.layout.overflow_x = clipper.layout.overflow_y = Overflow::Hidden;
  clipper.has_transform = true;
  clipper.transform.scale_x = clipper.transform.scale_y = 2;
  clipper.transform.origin_x = clipper.transform.origin_y = len_pct(0);
  Element* c = d.add(root, {10, 60, 30, 70}, clipper);
  d.add(c, {-5, 0, 25, 10}, bg(0xFFFF00));
  Style flat = bg(0x00FFFF);
  flat.has_transform = true;
  flat.transform.scale_y = 0;
  Element* f = d.add(root, {150, 60, 190, 90}, flat);
  Style skewed = bg(0x808080);
  skewed.has_transform = true;
  skewed.transform.skew_x = 45;
  d.add(root, {160, 0, 180, 20}, skewed);
  d.paint();
  EXPECT(d.dl.transforms);

  const gpu::Quad* q = find_quad(d.dl, rgb(0xFF0000));
  REQUIRE(q);
  EXPECT_EQ(quad_rect(*q), (Rect{50, 40, 90, 60}));  // in its own space
  const gfx::Xform& m = d.dl.clips[q->clip].transform;  // x' = 120 - y, y' = x - 20
  EXPECT(m.a == 0 && m.b == 1 && m.c == -1 && m.d == 0);
  EXPECT_NEAR(m.e, 120, 1e-3);
  EXPECT_NEAR(m.f, -20, 1e-3);
  const gpu::Quad* k = find_quad(d.dl, rgb(0x00FF00));  // the child turns with it
  REQUIRE(k);
  EXPECT_EQ(quad_rect(*k), (Rect{50, 40, 60, 50}));
  EXPECT_NEAR(d.dl.clips[k->clip].transform.e, 120, 1e-3);
  const gpu::Quad* y = find_quad(d.dl, rgb(0xFFFF00));  // clipped by the scaled clip's bounds
  REQUIRE(y);
  const gpu::Clip& yc = d.dl.clips[y->clip];
  EXPECT_EQ(yc.rect, (Rect{10, 60, 50, 80}));
  EXPECT_NEAR(yc.radius[0], 8, 1e-4);
  EXPECT(yc.transform.a == 2 && yc.transform.d == 2 && yc.transform.e == -10 && yc.transform.f == -60);
  const gpu::Quad* sk = find_quad(d.dl, rgb(0x808080));
  REQUIRE(sk);
  const gfx::Xform& sm = d.dl.clips[sk->clip].transform;  // x' = x + (y - 10)
  EXPECT(sm.a == 1 && sm.b == 0 && sm.d == 1);
  EXPECT_NEAR(sm.c, 1, 1e-5);
  EXPECT_NEAR(sm.e, -10, 1e-4);
  EXPECT(find_quad(d.dl, rgb(0x00FFFF)) == nullptr);  // scaled to nothing: culled

  Shot shot(200, 100);
  shot.render(d.dl);
  EXPECT_EQ(shot.at(65, 60), rgb(0xFF0000));  // below the unrotated box, inside the turned one
  EXPECT_EQ(shot.at(55, 50), rgb(0xFFFFFF));  // inside the unrotated box, outside the turned one
  EXPECT_EQ(shot.at(75, 35), rgb(0x00FF00));
  EXPECT_EQ(shot.at(145, 25), rgb(0x0000FF));  // scaled from its top-left corner
  EXPECT_EQ(shot.at(12, 70), rgb(0xFFFF00));
  EXPECT_EQ(shot.at(5, 70), rgb(0xFFFFFF));  // the child sticks out left: clipped

  EXPECT(hit_test(&d.doc, {65.5f, 60.5f}).el == r);
  EXPECT(hit_test(&d.doc, {55.5f, 50.5f}).el == root);
  EXPECT(hit_test(&d.doc, {75.5f, 35.5f}).el == child);
  EXPECT(hit_test(&d.doc, {145, 25}).el == g);
  EXPECT(hit_test(&d.doc, {170, 75}).el == root);  // flat: hits nothing
  (void)f;
  ElementBox b = element_box(r, &d.doc);
  EXPECT(b.transformed);
  EXPECT(fabsf(b.border.x0 - 60) < 1e-3f && fabsf(b.border.y0 - 30) < 1e-3f && fabsf(b.border.x1 - 80) < 1e-3f &&
         fabsf(b.border.y1 - 70) < 1e-3f);
  EXPECT_EQ(element_box(g, &d.doc).border, (Rect{110, 10, 150, 30}));
  EXPECT(!element_box(root, &d.doc).transformed);

  // Turning back damages the turned box's bounds and the unturned box, and repaints them.
  d.style(r).has_transform = false;
  d.style(r).transform.rotate = 0;
  mark_dirty(r, DirtyPaint);
  PaintStats st = d.paint();
  EXPECT(!st.full);
  RectI u = {};
  for (RectI dr : d.dl.damage) u = u.empty() ? dr : RectI{min(u.x0, dr.x0), min(u.y0, dr.y0), max(u.x1, dr.x1), max(u.y1, dr.y1)};
  EXPECT(u.x0 <= 49 && u.y0 <= 29 && u.x1 >= 91 && u.y1 >= 71);
  shot.render(d.dl);
  EXPECT_EQ(shot.at(55, 50), rgb(0xFF0000));
  EXPECT_EQ(shot.at(65, 65), rgb(0xFFFFFF));
  EXPECT_EQ(shot.at(55, 45), rgb(0x00FF00));
}

TEST(ui_paint_singular_ancestor_stays_singular_after_child_rotation) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 200, 100}, bg(0xffffff));
  Style rotated = bg(0xff0000);
  rotated.has_transform = true;
  rotated.transform.rotate = 15;
  Style flat = rotated;
  flat.transform.scale_x = 0;
  auto* parent = d.add(root, {10, 10, 90, 90}, flat);
  auto* child = d.add(parent, {5, 5, 45, 45}, rotated);
  REQUIRE(!element_space(parent, &d.doc).ok);
  EXPECT(!element_space(child, &d.doc).ok);

  d.style(parent).transform.scale_x = -1;
  auto mirror = element_space(child, &d.doc);
  REQUIRE(mirror.ok);
  EXPECT_NEAR(gfx::apply_vector(mirror.to_local, {120, 0}).x, -120, 0.01);
}

TEST(ui_paint_reciprocal_scales_preserve_unit_mirror) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 200, 100}, bg(0xffffff));
  Style scaled = bg(0xff0000);
  scaled.has_transform = true;
  auto* parent = d.add(root, {0, 0, 80, 80}, scaled);
  auto* child = d.add(parent, {0, 0, 40, 40}, scaled);
  const f32 factors[] = {0x1p20f, 0x1p-20f};
  for (f32 factor : factors) {
    auto& p = d.style(parent).transform;
    auto& c = d.style(child).transform;
    p.scale_x = p.scale_y = factor;
    c.scale_x = -1 / factor;
    c.scale_y = 1 / factor;
    EXPECT_EQ(element_space(parent, &d.doc).ok, factor > 1);
    auto mirror = element_space(child, &d.doc);
    EXPECT(mirror.ok);
    if (mirror.ok) EXPECT_EQ(gfx::apply_vector(mirror.to_local, {120, 0}), (V2{-120, 0}));
  }

  // Both transforms pivot about (32,32). The child's mirror recovers at either
  // scale, but sampling its ancestor's padding ellipse needs the parent's inverse.
  const f32 clip_scales[] = {0.5f, 0x1p-20f};
  for (f32 factor : clip_scales) {
    Doc clipped;
    auto* back = clipped.add(nullptr, {0, 0, 200, 100}, bg(0xffffff));
    auto frame = top_stroke(30, 32);
    frame.has_transform = true;
    frame.transform.scale_x = frame.transform.scale_y = factor;
    auto* clip = clipped.add(back, {0, 0, 64, 64}, frame);
    auto restored = scaled;
    restored.transform.scale_x = -1 / factor;
    restored.transform.scale_y = 1 / factor;
    auto* target = clipped.add(clip, {0, 0, 64, 64}, restored);
    EXPECT_EQ(element_space(clip, &clipped.doc).ok, factor == 0.5f);
    EXPECT(element_space(target, &clipped.doc).ok);
    EXPECT(hit_test(&clipped.doc, {32, 32}).el == target);
    auto& layout = clipped.style(clip).layout;
    layout.overflow_x = layout.overflow_y = Overflow::Hidden;
    EXPECT(hit_test(&clipped.doc, {32, 32}).el == (factor == 0.5f ? target : back));
    if (factor == 0.5f) EXPECT(hit_test(&clipped.doc, {17, 31.25f}).el != target);
  }
}

TEST(ui_background_clip_reciprocal_owner_transform) {
  ContentLog log;
  Doc d;
  const ColorStop stops[] = {{rgb(0xff0000), len_pct(0)}, {rgb(0x0000ff), len_pct(100)}};
  Gradient gradient;
  gradient.stops = stops;
  gradient.count = 2;
  Style owner;
  owner.has_transform = owner.bg_clip_text = true;
  owner.gradient = &gradient;
  owner.transform.scale_x = owner.transform.scale_y = 0x1p-20f;
  owner.transform.origin_x = owner.transform.origin_y = len_px(0);
  Style child;
  child.has_transform = true;
  child.transform.scale_x = child.transform.scale_y = 0x1p20f;
  child.transform.origin_x = child.transform.origin_y = len_px(0);
  Element* root = d.add(nullptr, {0, 0, 200, 100}, bg(0xffffff));
  Element* clip = d.add(root, {0, 0, 80, 80}, owner);
  Element* label = d.add(clip, {0, 0, 40, 40}, child);
  label->tag = Tag::Text;
  label->text = "Ink";
  d.ctx.draw_text = marker(&log, 0x0000aa);
  d.paint();
  REQUIRE_EQ(log.calls, 1);
  REQUIRE(log.last.text_gradient);
  const auto& g = d.dl.gradients[log.last.text_gradient - 1];
  // The text has unit scale in the window, but its gradient samples the owner's space.
  EXPECT_EQ(g.stops[2].tile[0], 0x1p20f);
  EXPECT_EQ(g.stops[3].tile[1], 0x1p20f);
}

// Moves style_generation(): a style is resolved, released and swept until its memory is freed.
void sweep_a_style() {
  u32 g = style_generation();
  Document doc;
  Element el;
  el.classes = "w-[654.5px] h-[21.25px]";  // a style no other test makes
  doc.root = &el;
  resolve_styles(&doc, {}, nullptr);
  style_release(&el);
  for (u32 i = 0; i < 8 && style_generation() == g; i++) style_sweep();
  EXPECT(style_generation() != g);
}

TEST(ui_hit_test_indexed_overlap_after_style_sweep) {
  Doc d(41, {100, 400});
  Element* root = d.add(nullptr, {0, 0, 100, 400});
  Element* rows[40];
  for (u32 i = 0; i < 40; i++)
    rows[i] = d.add(root, {0, (f32)i * 10, 100, (f32)(i + 1) * 10});
  d.doc.frame = 1;
  d.paint();
  V2 p{5, 105};
  paint_detail::anchor_pointer(&d.doc, p);
  EXPECT(hit_test(&d.doc, p).el == rows[10]);
  // Stage overlapping geometry in this hand-built tree without the offset setter's
  // paint mark: the style sweep alone must expire both the hit and the old child index.
  rows[30]->rect = rows[10]->rect;
  sweep_a_style();
  Element* saved = hit_test(&d.doc, p).el;
  auto walks = iw_test_hit_walks;
  EXPECT(hit_test(&d.doc, p).el == saved);
  EXPECT_EQ(iw_test_hit_walks, walks);
  d.doc.frame = 0;
  Element* ordinary = hit_test(&d.doc, p).el;
  EXPECT(ordinary == rows[30]);  // the rebuilt index includes the later overlapping row
  EXPECTF(saved == ordinary, "hit at (5,105) is %s after the sweep, expected overlapping row 30",
          saved == rows[10] ? "row 10" : "another element");
}

// After a sweep a new style can get a freed one's address: a child index built for its
// container's style is rebuilt when the style generation moved, even when the pointer compares
// equal. Here the container stops being positioned (another style at the same address): its
// absolute child no longer scrolls with it, and a stale index would leave the child out of the
// walk at its new place.
TEST(ui_paint_child_index_after_a_style_sweep) {
  constexpr i32 W = 200, H = 220;
  Doc d(64, {W, H});
  Element* root = d.add(nullptr, {0, 0, W, H}, bg(0xFFFFFF));
  Style cs = positioned(Position::Relative, 0xEEEEEE);
  cs.layout.overflow_x = cs.layout.overflow_y = Overflow::Auto;
  Element* c = d.add(root, {0, 0, 200, 200}, cs);
  c->set_scroll_size({200, 600});
  c->set_scroll({0, 100});
  d.add(c, {20, 0, 60, 20}, positioned(Position::Absolute, 0xFF0000));  // first: in the sorted part
  for (u32 i = 0; i < 40; i++) d.add(c, {0, (f32)i * 15, 200, (f32)i * 15 + 10}, bg(0xCCCCCC));
  Shot inc(W, H), full(W, H);
  d.paint();
  inc.render(d.dl);
  EXPECT(!(inc.at(30, 10) == rgb(0xFF0000)));  // scrolled out of view with its containing block
  d.style(c).layout.position = Position::Static;
  sweep_a_style();
  mark_dirty(c, DirtyPaint);
  d.ctx.now += 1;
  d.paint();
  inc.render(d.dl);
  EXPECT_EQ(inc.at(30, 10), rgb(0xFF0000));  // the root contains it now: it does not scroll
  paint_invalidate(&d.doc);
  d.paint();
  full.render(d.dl);
  u32 diff = 0;
  for (i32 y = 0; y < H; y++)
    for (i32 x = 0; x < W; x++) diff += !(inc.at(x, y) == full.at(x, y));
  EXPECT_EQ(diff, 0);
}

static void check_move_frame(Doc& d, Shot& inc, Color expected) {
  d.paint();
  inc.render(d.dl);
  EXPECT_EQ(inc.at(10, 50), expected);
  d.ctx.defer = false;
  paint_invalidate(&d.doc);
  d.paint();
  Shot full(inc.w, inc.h);
  full.render(d.dl);
  EXPECT_EQ(full.at(10, 50), expected);
  EXPECT_EQ(memcmp(inc.px.data, full.px.data, full.px.len), 0);
}

TEST(ui_paint_deferred_shadow_reaches_view_on_move) {
  Doc d(2, {100, 100});
  Element* root = d.add(nullptr, {0, 0, 100, 100}, bg(0xFFFFFF));
  Element* leaf = d.add(root, {0, 2040, 20, 2060}, bg(0x0000FF));
  Shot inc(100, 100);
  d.paint();
  inc.render(d.dl);
  static const Shadow shadow[] = {{.y = -1000, .color = rgb(0xFF0000)}};
  static const ShadowList list = {shadow, 1};
  d.style(leaf).shadows = &list;
  mark_dirty(leaf, DirtyPaint);
  REQUIRE_EQ(d.paint().deferred, 1u);
  leaf->set_offset({0, -1000});
  mark_dirty(leaf, DirtyPaint);
  check_move_frame(d, inc, rgb(0xFF0000));
}

TEST(ui_paint_deferred_direct_offset_reaches_view_on_move) {
  Doc d(3, {100, 100});
  Element* root = d.add(nullptr, {0, 0, 100, 100}, bg(0xFFFFFF));
  Element* parent = d.add(root, {0, 1040, 100, 1140});
  Element* leaf = d.add(parent, {0, 0, 20, 20}, bg(0xFF0000));
  Shot inc(100, 100);
  d.paint();
  inc.render(d.dl);
  mark_dirty(parent, DirtyPaint);
  REQUIRE_EQ(d.paint().deferred, 1u);
  leaf->set_offset({0, -1000});
  mark_dirty(leaf, DirtyPaint);  // callers may still use the original dirty protocol
  check_move_frame(d, inc, rgb(0xFF0000));
}

TEST(ui_paint_deferred_descendant_shadow_moves_with_parent) {
  Doc d(3, {100, 100});
  Element* root = d.add(nullptr, {0, 0, 100, 100}, bg(0xFFFFFF));
  Element* parent = d.add(root, {0, 2040, 20, 2060});
  Element* child = d.add(parent, {0, 0, 20, 20}, bg(0x0000FF));
  Shot inc(100, 100);
  d.paint();
  inc.render(d.dl);
  static const Shadow shadow[] = {{.y = -1000, .color = rgb(0xFF0000)}};
  static const ShadowList list = {shadow, 1};
  d.style(child).shadows = &list;
  mark_dirty(child, DirtyPaint);
  REQUIRE_EQ(d.paint().deferred, 1u);
  parent->set_offset({0, -1000});
  check_move_frame(d, inc, rgb(0xFF0000));
}

TEST(ui_paint_deferred_offset_only_skips_10000_rows) {
  constexpr u32 rows = 10000;
  Doc d(rows + 2, {100, 100});
  Element* root = d.add(nullptr, {0, 0, 100, 100});
  Element* list = d.add(root, {0, 1000, 100, 1000 + rows * 10});
  for (u32 i = 0; i < rows; ++i)
    d.add(list, {0, (f32)i * 10, 100, (f32)(i + 1) * 10}, bg(0xFF0000));
  d.paint();
  mark_dirty(list, DirtyPaint);
  REQUIRE_EQ(d.paint().deferred, 1u);
  list->set_offset({0, 1});
  PaintStats st = d.paint();
  EXPECT_EQ(st.deferred, 1u);  // the list itself, not its 10,000 rows
  EXPECT_EQ(st.updated, 0u);
}

TEST(ui_paint_deferred_single_row_shadow_skips_clean_siblings) {
  constexpr u32 rows = 10000;
  Doc d(rows + 2, {100, 100});
  Element* root = d.add(nullptr, {0, 0, 100, 100}, bg(0xFFFFFF));
  Element* list = d.add(root, {0, 1000, 100, 1000 + rows * 10});
  for (u32 i = 0; i < rows; ++i)
    d.add(list, {0, (f32)i * 10, 20, (f32)(i + 1) * 10}, bg(0x0000FF));
  Shot inc(100, 100), full(100, 100);
  d.paint();
  inc.render(d.dl);
  mark_dirty(list, DirtyPaint);
  REQUIRE_EQ(d.paint().deferred, 1u);
  static const Shadow shadow[] = {{.x = 1, .color = rgb(0xFF0000)}};
  static const ShadowList shadows = {shadow, 1};
  d.style(list->first).shadows = &shadows;
  mark_dirty(list->first, DirtyPaint);
  auto visits = iw_test_paint_update_visits;
  PaintStats st = d.paint();
  EXPECT_EQ(iw_test_paint_update_visits - visits, 2u);  // list and changed row
  EXPECT_EQ(st.deferred, 1u);  // only the changed row
  EXPECT(st.updated <= 1u);
  list->set_offset({0, -1000});
  d.paint();
  inc.render(d.dl);
  EXPECT_EQ(inc.at(20, 5), rgb(0xFF0000));
  EXPECT_EQ(inc.at(20, 15), rgb(0xFFFFFF));
  d.ctx.defer = false;
  paint_invalidate(&d.doc);
  d.paint();
  full.render(d.dl);
  EXPECT_EQ(memcmp(inc.px.data, full.px.data, full.px.len), 0);
}

TEST(ui_paint_deferred_full_invalidation_refreshes_unmarked_row) {
  Doc d(35, {100, 100});
  Element* root = d.add(nullptr, {0, 0, 100, 100}, bg(0xFFFFFF));
  // The root's child index excludes the list from emission until the reveal.
  for (u32 i = 0; i < 32; ++i) d.add(root, {80, (f32)i * 2, 81, (f32)i * 2 + 1});
  Element* list = d.add(root, {0, 1000, 100, 1100});
  Element* row = d.add(list, {}, bg(0x0000FF));
  Shot inc(100, 100);
  d.paint();
  inc.render(d.dl);
  // Only a forced refresh can replace the empty cached row bounds; damage cannot hit them.
  REQUIRE(row->paint_cache && row->paint_cache->sub.empty());
  row->rect = {0, 40, 20, 60};
  paint_invalidate(&d.doc);
  REQUIRE_EQ(d.paint().deferred, 1u);
  inc.render(d.dl);
  REQUIRE(paint_stale(list));
  mark_dirty(list, DirtyPaint);
  REQUIRE_EQ(d.paint().deferred, 1u);
  REQUIRE(paint_stale(list));
  list->set_offset({0, -1000});
  check_move_frame(d, inc, rgb(0x0000FF));
}

// A theme-like change to every row of a long list: the rows off screen stay out of date until a
// scroll brings them in, then paint like a full repaint does.
TEST(ui_paint_off_screen_changes_wait_until_walked) {
  constexpr i32 W = 100, H = 100;
  constexpr u32 kRows = 200;
  Doc d(2 * kRows + 4, {W, H});
  Element* root = d.add(nullptr, {0, 0, W, H}, bg(0xFFFFFF));
  Style ls = bg(0xFFFFFF);
  ls.layout.overflow_x = ls.layout.overflow_y = Overflow::Auto;
  Element* list = d.add(root, {0, 0, W, H}, ls);
  list->set_scroll_size({W, kRows * 10.0f});
  Array<Element*> rows;
  for (u32 i = 0; i < kRows; i++) {
    Element* r = d.add(list, {0, (f32)i * 10, W, (f32)i * 10 + 10}, bg(0x0000FF));
    d.add(r, {10, 2, 50, 8}, bg(0x00FF00));
    rows.push(r);
  }
  Shot inc(W, H), full(W, H);
  d.paint();
  inc.render(d.dl);
  for (Element* r : rows) {
    d.style(r).background = rgb(0xFF0000);
    d.style(r->first).background = rgb(0xFFFF00);
    mark_dirty(r, DirtyPaint);
    mark_dirty(r->first, DirtyPaint);
  }
  PaintStats st = d.paint();
  inc.render(d.dl);
  EXPECT(st.deferred > kRows / 2);  // past the viewport and the margin
  EXPECT(st.updated < kRows / 2);
  EXPECT_EQ(inc.at(5, 5), rgb(0xFF0000));
  EXPECT_EQ(inc.at(20, 5), rgb(0xFFFF00));
  const f32 scrolls[] = {600, 1000, 1900};
  for (f32 y : scrolls) {
    list->set_scroll({0, y});
    mark_dirty(list, DirtyPaint);
    d.ctx.now += 1;
    st = d.paint();
    inc.render(d.dl);
    EXPECT(st.updated > 2);
    EXPECT_EQ(inc.at(5, 5), rgb(0xFF0000));
    EXPECT_EQ(inc.at(20, 5), rgb(0xFFFF00));
  }
  paint_invalidate(&d.doc);
  d.paint();
  full.render(d.dl);
  u32 diff = 0;
  for (i32 y = 0; y < H; y++)
    for (i32 x = 0; x < W; x++) diff += !(inc.at(x, y) == full.at(x, y));
  EXPECT_EQ(diff, 0);
}
// A large container hidden and shown again keeps covering children outside its own box.
TEST(ui_paint_display_none_and_back) {
  Doc d(64, {100, 400});
  Element* root = d.add(nullptr, {0, 0, 100, 400}, bg(0xFFFFFF));
  Element* box = d.add(root, {0, 0, 100, 0});  // zero height: the children overflow it
  for (u32 i = 0; i < 40; i++) d.add(box, {0, (f32)i * 10, 100, (f32)i * 10 + 8}, bg(0x0000FF));
  d.paint();
  d.style(box).layout.display = Display::None;
  mark_dirty(box, DirtyPaint);
  d.paint();
  EXPECT(find_quad(d.dl, rgb(0x0000FF)) == nullptr);
  d.style(box).layout.display = Display::Block;
  mark_dirty(box, DirtyPaint);
  PaintStats st = d.paint();
  EXPECT(st.damage_rects > 0);
  u32 n = 0;
  for (const gpu::Quad& q : d.dl.quads) n += q.color == rgb(0x0000FF);
  EXPECT_EQ(n, 40);
}
// The child index of a large container follows its children: a late child moved over an early one
// must still paint over it when only the early one changes later.
TEST(ui_paint_child_index_follows_moves) {
  constexpr i32 W = 100, H = 400;
  Doc d(80, {W, H});
  Element* root = d.add(nullptr, {0, 0, W, H}, bg(0xFFFFFF));
  Element* list = d.add(root, {0, 0, W, H});
  Array<Element*> rows;
  for (u32 i = 0; i < 64; i++) rows.push(d.add(list, {0, (f32)i * 6, W, (f32)i * 6 + 6}, bg(0x101010 * (i % 15 + 1))));
  Shot inc(W, H), full(W, H);
  d.paint();
  inc.render(d.dl);
  Element* late = rows[60];
  late->rect = {20, 60, 80, 66};  // over row 10
  mark_dirty(late, DirtyPaint);
  d.paint();
  inc.render(d.dl);
  d.style(rows[10]).background = rgb(0xFF0000);
  mark_dirty(rows[10], DirtyPaint);
  d.paint();
  inc.render(d.dl);
  EXPECT_EQ(inc.at(50, 62), d.styles[1 + 60 + 1].background);  // the late row stays on top
  paint_invalidate(&d.doc);
  d.paint();
  full.render(d.dl);
  for (i32 y = 0; y < H; y += 2) EXPECTF(inc.at(50, y) == full.at(50, y), "row at y %d differs", y);
  HitResult h = hit_test(&d.doc, {50, 62});
  EXPECT(h.el == late);
  // Moving a child far without breaking the order patches the index in place.
  rows[63]->rect = {0, 390, W, 396};
  mark_dirty(rows[63], DirtyPaint);
  d.paint();
  EXPECT(hit_test(&d.doc, {50, 392}).el == rows[63]);
}
// Incremental frames (damage-only redraws on a persistent canvas) must produce the pixels of a full
// repaint, whatever changes: restyles, moves, scrolling, inserts, removals, z-order and position
// changes, in containers large enough to use the child index.
TEST(ui_paint_incremental_matches_full_repaint) {
  constexpr i32 W = 160, H = 120;
  constexpr u32 kCap = 400;
  Doc d(kCap, {W, H});
  Rng rng;
  rng.state = 7;
  auto color = [&]() { return rgba((rng.next() & 0xFFFFFF00u) | (rng.below(3) ? 255u : 96u + rng.below(128))); };
  Element* root = d.add(nullptr, {0, 0, W, H}, bg(0x202020));
  Style list = {};
  list.layout.overflow_x = Overflow::Hidden;
  list.layout.overflow_y = Overflow::Auto;
  Element* s = d.add(root, {4, 4, 84, 116}, list);
  s->set_scroll_size({80, 60 * 6});
  Element* content = d.add(s, {0, 0, 80, 60 * 6});
  Array<Element*> pool;
  for (u32 i = 0; i < 60; i++) {
    Style r = bordered(0, 0, Color{}, rng.below(2) ? 2.0f : 0.0f);
    r.background = color();
    pool.push(d.add(content, {0, (f32)i * 6, 80, (f32)i * 6 + 5}, r));
  }
  Style flex = {};
  flex.layout.display = Display::Flex;
  Element* bar = d.add(root, {90, 4, 156, 40}, flex);
  for (u32 i = 0; i < 40; i++) {
    Style cell = bg(0);
    cell.background = color();
    pool.push(d.add(bar, {(f32)(i % 20) * 3.3f, (f32)(i / 20) * 18, (f32)(i % 20) * 3.3f + 3, (f32)(i / 20) * 18 + 16}, cell));
  }
  static const Shadow sh[] = {{.y = 2, .blur = 4, .color = rgba(0x00000080)}, {.spread = 1, .color = rgb(0x3355FF)}};
  static const ShadowList shl = {sh, 2};
  for (u32 i = 0; i < 6; i++) {
    Style o = bordered(0, 1, color(), 3);
    o.background = color();
    o.layout.position = rng.below(2) ? Position::Absolute : Position::Relative;
    o.z_auto = rng.below(2);
    o.z_index = (i32)rng.below(5) - 2;
    if (i % 2) o.shadows = &shl;
    pool.push(d.add(root, {90 + rng.range(0, 50), 44 + rng.range(0, 60), 0, 0}, o));
    pool.last()->rect.x1 = pool.last()->rect.x0 + 6 + rng.range(0, 20);
    pool.last()->rect.y1 = pool.last()->rect.y0 + 6 + rng.range(0, 20);
  }
  Shot inc(W, H), full(W, H);
  d.paint();
  inc.render(d.dl);
  u32 failures = 0;
  for (u32 step = 0; step < 300 && failures < 3; step++) {
    u32 changes = 1 + rng.below(3);
    for (u32 k = 0; k < changes; k++) {
      Element* el = pool[rng.below(pool.len)];
      switch (rng.below(11)) {
        case 0: d.style(el).background = color(); break;
        case 1:
          el->rect = translate(el->rect, {rng.range(-6, 6), rng.range(-6, 6)});
          break;
        case 2: d.style(el).visibility = d.style(el).visibility == Visibility::Visible ? Visibility::Hidden : Visibility::Visible; break;
        case 3: d.style(el).opacity = rng.below(2) ? 1.0f : 0.5f; break;
        case 4:
          s->set_scroll({s->scroll().x, rng.range(0, 60 * 6 - 112)});
          mark_dirty(s, DirtyPaint);
          continue;
        case 5:
          d.style(el).z_auto = !d.style(el).z_auto;
          d.style(el).z_index = (i32)rng.below(5) - 2;
          break;
        case 6:
          if (el->parent && d.n < kCap) {  // remove, then insert a new element elsewhere in its parent
            Element* parent = el->parent;
            paint_release(&d.doc, el);
            remove_child(el);
            Style n = bg(0);
            n.background = color();
            Element* fresh = d.add(parent, translate(el->rect, {0, rng.range(-3, 3)}), n);
            if (rng.below(2) && parent->first != fresh) {  // somewhere in the middle
              remove_child(fresh);
              Element* before = parent->first;
              for (u32 j = rng.below(parent->child_count); j > 0 && before->next; j--) before = before->next;
              insert_child(parent, fresh, before);
            }
            mark_dirty(fresh, DirtyPaint);
            for (Element*& p : pool)
              if (p == el) p = fresh;
            continue;
          }
          break;
        case 7: d.style(el).shadows = d.style(el).shadows ? nullptr : &shl; break;
        case 8: {  // a rotation, scale or skew (with a translation), or none
          Style& st = d.style(el);
          st.has_transform = !st.has_transform;
          st.transform = {};
          if (st.has_transform) {
            st.transform.rotate = rng.range(-40, 40);
            st.transform.scale_x = st.transform.scale_y = 0.75f + (f32)rng.below(3) * 0.25f;
            if (rng.below(3) == 0) st.transform.skew_x = 10;
            st.transform.translate_x = len_px(rng.range(-3, 3));
          }
          break;
        }
        case 9: d.style(el).border_style = (LineStyle)((u32)LineStyle::Solid + rng.below(4)); break;  // to double
        default:
          d.style(el).layout.position = d.style(el).layout.position == Position::Static ? Position::Relative : Position::Static;
          break;
      }
      mark_dirty(el, DirtyPaint);
    }
    d.ctx.now += 1000;
    d.paint();
    inc.render(d.dl);
    if (step % 10 != 9) continue;
    paint_invalidate(&d.doc);
    d.paint();
    full.render(d.dl);
    u32 diff = 0;
    i32 fx = 0, fy = 0;
    for (i32 y = 0; y < H; y++)
      for (i32 x = 0; x < W; x++)
        if (!(inc.at(x, y) == full.at(x, y)) && diff++ == 0) {
          fx = x;
          fy = y;
        }
    if (diff) {
      failures++;
      test::fail(__FILE__, __LINE__, "step %u: %u pixels differ from a full repaint, first at (%d, %d)", step, diff, fx, fy);
    }
  }
}
TEST(ui_hit_test_fixed_and_negative_z) {
  Doc d(16, {300, 200});
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Style sc = {};
  sc.layout.overflow_x = Overflow::Hidden;
  sc.layout.overflow_y = Overflow::Auto;
  Element* s = d.add(root, {0, 0, 100, 100}, sc);
  s->set_scroll_size({100, 400});
  s->set_scroll({0, 150});
  Element* content = d.add(s, {0, 0, 100, 400});
  // Fixed at the window's (120, 10): its rect is relative to its parent, unscrolled.
  Element* fixed = d.add(content, {120, 10, 160, 40}, positioned(Position::Fixed, 0));
  // A negative z-index context sits under in-flow siblings but above the root's background.
  Element* under = d.add(root, {200, 50, 260, 100}, positioned(Position::Relative, 0, -1, false));
  Element* flow = d.add(root, {230, 50, 290, 100});
  d.paint();
  EXPECT(hit_test(&d.doc, {130, 20}).el == fixed);  // neither scrolled nor clipped by s
  EXPECT(hit_test(&d.doc, {210, 60}).el == under);
  EXPECT(hit_test(&d.doc, {240, 60}).el == flow);
  ElementBox b = element_box(fixed, &d.doc);
  EXPECT_EQ(b.border, (Rect{120, 10, 160, 40}));
}
// A block inside an inline element (a link wrapping a card) paints and is hit: CSS splits the inline
// around it, so the inline's own box goes under it.
TEST(ui_paint_block_inside_inline) {
  Doc d(8, {200, 100});
  Element* root = d.add(nullptr, {0, 0, 200, 100}, bg(0xFFFFFF));
  Style inl = bg(0x00FF00);
  inl.layout.display = Display::Inline;
  Element* span = d.add(root, {10, 10, 110, 60}, inl);
  Element* block = d.add(span, {0, 0, 100, 40}, bg(0xFF0000));
  Style plain = {};
  plain.layout.display = Display::Inline;
  Element* link = d.add(root, {120, 10, 190, 60}, plain);  // no background, like <a>
  Element* card = d.add(link, {0, 0, 70, 50}, bg(0x0000FF));
  inl.layout.position = Position::Relative;  // painted whole from the positioned list
  Element* pos = d.add(root, {10, 70, 60, 95}, inl);
  d.add(pos, {0, 0, 40, 20}, bg(0xFF00FF));
  d.paint();
  i32 r = quad_index(d.dl, rgb(0xFF0000)), g = quad_index(d.dl, rgb(0x00FF00));
  REQUIRE(r >= 0 && g >= 0);
  EXPECT(g < r);
  EXPECT_EQ(quad_rect(d.dl.quads[(u32)r]), (Rect{10, 10, 110, 50}));
  EXPECT(find_quad(d.dl, rgb(0x0000FF)) != nullptr);
  EXPECT(find_quad(d.dl, rgb(0xFF00FF)) != nullptr);
  EXPECT(hit_test(&d.doc, {50, 30}).el == block);
  EXPECT(hit_test(&d.doc, {150, 30}).el == card);
  EXPECT(hit_test(&d.doc, {12, 55}).el == span);  // the inline's area outside its block
}

// An absolutely positioned element at its static position moves with its parent while its
// containing block stays: its old pixels must be damaged too.
TEST(ui_paint_escaping_descendant_moves_with_parent) {
  Doc d(8, {200, 100});
  Element* root = d.add(nullptr, {0, 0, 200, 100}, bg(0xFFFFFF));
  Element* m = d.add(root, {10, 10, 60, 30});
  d.add(m, {0, 25, 40, 45}, positioned(Position::Absolute, 0xFF0000));
  Shot inc(200, 100), full(200, 100);
  d.paint();
  inc.render(d.dl);
  EXPECT_EQ(inc.at(20, 45), rgb(0xFF0000));
  m->rect = translate(m->rect, {100, 0});
  mark_dirty(m, DirtyPaint);
  d.paint();
  inc.render(d.dl);
  EXPECT_EQ(inc.at(20, 45), rgb(0xFFFFFF));
  EXPECT_EQ(inc.at(120, 45), rgb(0xFF0000));
  paint_invalidate(&d.doc);
  d.paint();
  full.render(d.dl);
  u32 diff = 0;
  for (i32 y = 0; y < 100; y++)
    for (i32 x = 0; x < 200; x++) diff += !(inc.at(x, y) == full.at(x, y));
  EXPECT_EQ(diff, 0);
}

// Reordering children in the middle of an indexed container changes their paint order.
TEST(ui_paint_child_index_follows_reorders) {
  Doc d(64, {100, 500});
  Element* root = d.add(nullptr, {0, 0, 100, 500}, bg(0xFFFFFF));
  Style rel = {};
  rel.layout.position = Position::Relative;
  Element* box = d.add(root, {0, 0, 100, 500}, rel);
  Array<Element*> kids;
  for (u32 i = 0; i < 40; i++)
    kids.push(d.add(box, {0, (f32)i * 10, 100, (f32)i * 10 + 15}, positioned(Position::Absolute, 0x010101 * (i + 1))));
  Color c10 = kids[10]->style->background, c11 = kids[11]->style->background;
  d.paint();
  EXPECT(hit_test(&d.doc, {50, 112}).el == kids[11]);  // the later sibling is on top
  // Moved between kids[11] and kids[12], marked like an inserted element: now on top.
  remove_child(kids[10]);
  insert_child(box, kids[10], kids[12]);
  mark_dirty(kids[10], DirtyPaint);
  d.paint();
  EXPECT(hit_test(&d.doc, {50, 112}).el == kids[10]);
  EXPECT(quad_index(d.dl, c10) > quad_index(d.dl, c11) && quad_index(d.dl, c11) >= 0);
  // Moved back without a mark: paint_invalidate rebuilds the index too.
  remove_child(kids[10]);
  insert_child(box, kids[10], kids[11]);
  paint_invalidate(&d.doc);
  d.paint();
  EXPECT(hit_test(&d.doc, {50, 112}).el == kids[11]);
  EXPECT(quad_index(d.dl, c10) < quad_index(d.dl, c11) && quad_index(d.dl, c10) >= 0);
}

// Releasing a child detached first must not leave a dangling pointer in its old parent's index,
// even when a new child takes its place before the next paint (ASan catches the old bug).
TEST(ui_paint_release_detached_child) {
  Doc d(64, {100, 500});
  Element* root = d.add(nullptr, {0, 0, 100, 500}, bg(0xFFFFFF));
  Element* list = d.add(root, {0, 0, 100, 500});
  Array<Element*> rows;
  for (u32 i = 0; i < 40; i++) rows.push(d.add(list, {0, (f32)i * 10, 100, (f32)i * 10 + 10}, bg(0x101010)));
  Style victim_style = bg(0xFF0000);
  Element* victim = heap_new<Element>();
  victim->style = &victim_style;
  victim->rect = rows[20]->rect;
  insert_child(list, victim, rows[20]);
  remove_child(rows[20]);  // the victim takes row 20's place
  d.doc.frame = 1;
  d.paint();
  EXPECT(hit_test(&d.doc, {50, 205}).el == victim);
  remove_child(victim);
  paint_release(&d.doc, victim);
  heap_delete(victim);
  insert_child(list, rows[20], rows[21]);  // same count, first and last
  mark_dirty(rows[20], DirtyPaint);
  EXPECT(hit_test(&d.doc, {50, 205}).el == rows[20]);  // before the next paint
  d.paint();
  EXPECT(hit_test(&d.doc, {50, 205}).el == rows[20]);
}

// The next overlay scrollbar hide is reported by every paint until it happens, not only by frames
// that repaint the scroll container.
TEST(ui_paint_wake_at_survives_other_frames) {
  Doc d(8, {300, 100});
  Element* root = d.add(nullptr, {0, 0, 300, 100}, bg(0xFFFFFF));
  Style sc = {};
  sc.layout.overflow_x = Overflow::Hidden;
  sc.layout.overflow_y = Overflow::Auto;
  Element* s = d.add(root, {0, 0, 100, 50}, sc);
  s->set_scroll_size({100, 200});
  Element* other = d.add(root, {200, 0, 250, 50}, bg(0x00FF00));
  d.paint();
  u64 t = d.ctx.now + kScrollbarHideNs;
  scrollbar_show(s, t);
  EXPECT_EQ(d.paint().wake_at, t);
  d.ctx.now += 100'000'000;
  d.style(other).background = rgb(0x0000FF);
  mark_dirty(other, DirtyPaint);
  PaintStats st = d.paint();
  EXPECT(st.damage_rects > 0);
  EXPECT_EQ(st.wake_at, t);
  st = d.paint();  // idle
  EXPECT_EQ(st.damage_rects, 0);
  EXPECT_EQ(st.wake_at, t);
  d.ctx.now = t;
  st = d.paint();
  EXPECT(st.damage_rects > 0);
  EXPECT_EQ(st.wake_at, 0);
}

// One sticky header or one child with escaping descendants among many children keeps the index:
// they are always walked, the rest is searched.
TEST(ui_paint_child_index_side_children) {
  Doc d(200, {100, 300});
  Element* root = d.add(nullptr, {0, 0, 100, 300}, bg(0xFFFFFF));
  Style sc = {};
  sc.layout.overflow_x = Overflow::Hidden;
  sc.layout.overflow_y = Overflow::Auto;
  Element* s = d.add(root, {0, 0, 100, 300}, sc);
  s->set_scroll_size({100, 20 + 64 * 20});
  Style sticky = positioned(Position::Sticky, 0x00FF00);
  sticky.layout.inset[SideTop] = len_px(0);
  Element* header = d.add(s, {0, 0, 100, 20}, sticky);
  Array<Element*> rows;
  for (u32 i = 0; i < 64; i++) rows.push(d.add(s, {0, 20 + (f32)i * 20, 100, 40 + (f32)i * 20}, bg(0xEEEEEE)));
  Element* esc = d.add(rows[40], {80, 0, 100, 10}, positioned(Position::Absolute, 0xFF0000));  // escapes s
  d.paint();
  s->set_scroll({0, 200});
  mark_dirty(s, DirtyPaint);
  d.paint();
  EXPECT(hit_test(&d.doc, {50, 10}).el == header);   // stuck at the top, over the rows
  EXPECT(hit_test(&d.doc, {50, 30}).el == rows[10]);  // content y 230
  EXPECT(hit_test(&d.doc, {90, 825}).el == esc);      // not scrolled: its containing block is the root
  d.style(rows[12]).background = rgb(0xDDDDDD);
  mark_dirty(rows[12], DirtyPaint);
  PaintStats st = d.paint();
  EXPECT(st.visited < 30);  // the rows near the change, the header, the escaping row
  EXPECT(find_quad(d.dl, rgb(0xDDDDDD)) != nullptr);
}
// ---------------------------------------------------------------------------------------------
// Benchmarks (numbers print with -v)

// 100 rows of 50 cells (bordered, rounded, every 8th with a shadow), each with a text leaf:
// 10101 elements on a 2000 x 2000 window.
struct Grid {
  static constexpr u32 kRows = 100, kCols = 50;
  Doc d{1 + kRows + kRows * kCols * 2, {2000, 2000}};
  Style cell, cell_hover, shadowed, row, text, root;
  Array<Element*> cells;
  u32 drawn = 0;

  Element* add(Element* parent, Rect r, const Style* s) {
    Element* el = d.add(parent, r);
    el->style = s;
    return el;
  }
  Grid() {
    static const Shadow sh[] = {{.y = 1, .blur = 3, .color = rgba(0x0000001A)}};
    static const ShadowList list = {sh, 1};
    root = bg(0xFFFFFF);
    row = {};
    row.layout.display = Display::Flex;
    cell = bordered(0xF4F4F5, 1, rgb(0xE4E4E7), 4);
    cell_hover = bordered(0xE4E4E7, 1, rgb(0xD4D4D8), 4);
    shadowed = cell;
    shadowed.shadows = &list;
    text = {};
    text.layout.display = Display::Inline;
    u32* drawn_ptr = &drawn;
    d.ctx.draw_text = [drawn_ptr](const ContentPaint&) { (*drawn_ptr)++; };
    Element* r0 = add(nullptr, {0, 0, 2000, 2000}, &root);
    for (u32 y = 0; y < kRows; y++) {
      Element* r = add(r0, {0, (f32)y * 20, 2000, (f32)y * 20 + 20}, &row);
      for (u32 x = 0; x < kCols; x++) {
        Element* c = add(r, {(f32)x * 40, 0, (f32)x * 40 + 38, 18}, (x + y) % 8 ? &cell : &shadowed);
        Element* t = add(c, {4, 2, 30, 16}, &text);
        t->tag = Tag::Text;
        cells.push(c);
      }
    }
  }
};

// Best of `rounds` batches of n calls, ns per call: the machine is shared, the fastest batch is the
// least disturbed one.
template<typename F> f64 best_ns(u32 rounds, u32 n, F&& f) {
  f64 best = 1e300;
  for (u32 r = 0; r < rounds; r++) {
    u64 t0 = time_ns();
    for (u32 i = 0; i < n; i++) f(i);
    best = min(best, (f64)(time_ns() - t0) / n);
  }
  return best;
}

TEST(ui_paint_bench_10k) {
  Grid g;
  u64 t0 = time_ns();
  PaintStats first = g.d.paint();
  f64 first_ms = ms_since(t0);
  EXPECT_EQ(g.drawn, Grid::kRows * Grid::kCols);
  EXPECT(first.quads >= Grid::kRows * Grid::kCols);

  // Everything recomputed and emitted (paint_invalidate).
  PaintStats st;
  f64 full_ns = best_ns(5, 4, [&](u32) {
    paint_invalidate(&g.d.doc);
    st = g.d.paint();
  });
  // Everything emitted, paint data kept (resize, expose).
  f64 repaint_ns = best_ns(5, 4, [&](u32 i) {
    g.d.doc.viewport.x = i % 2 ? 2000 : 1999;
    g.d.paint();
  });
  g.d.doc.viewport.x = 2000;
  g.d.paint();

  // One element changes per frame (a hover): damage, then the frame.
  Rng rng;
  f64 update_ns = 0;
  u32 quads = 0, visited = 0, frames = 0;
  f64 incr_ns = best_ns(5, 400, [&](u32) {
    Element* c = g.cells[rng.below(g.cells.len)];
    c->style = c->style == &g.cell_hover ? &g.cell : &g.cell_hover;
    mark_dirty(c, DirtyPaint);
    PaintStats s = g.d.paint();
    update_ns += s.update_ms * 1e6;
    quads += s.quads;
    visited += s.visited;
    frames++;
  });
  EXPECT(quads / frames < 40);
  // Nothing changed.
  f64 idle_ns = best_ns(5, 1000, [&](u32) { g.d.paint(); });
  if (verbose())
    printf("  paint 10k: first %.3f ms, full %.3f ms, repaint %.3f ms, %u quads\n"
           "  paint 10k: one dirty element %.2f us/frame (damage %.2f us, %u visited, %u quads), idle %.0f ns\n",
           first_ms, full_ns * 1e-6, repaint_ns * 1e-6, first.quads, incr_ns * 1e-3, update_ns * 1e-3 / frames,
           visited / frames, quads / frames, idle_ns);
}

// A 10k row list with a sticky header in a scroll container: scrolled 3 px per frame, one row
// restyled per frame, hit tests. The frames touch the visible rows and the header, not 10k rows.
TEST(ui_paint_bench_scroll_10k) {
  constexpr u32 kRows = 10000;
  Doc d(kRows * 2 + 8, {800, 600});
  Style list = {};
  list.layout.overflow_x = Overflow::Hidden;
  list.layout.overflow_y = Overflow::Auto;
  Style row = bordered(0xFFFFFF, 0, Color{});
  row.layout.border[SideBottom] = 1;
  row.border_color[SideBottom] = rgb(0xE4E4E7);
  Style row_hover = row;
  row_hover.background = rgb(0xF4F4F5);
  Style text = {};
  text.layout.display = Display::Inline;
  u32 drawn = 0;
  u32* dp = &drawn;
  d.ctx.draw_text = [dp](const ContentPaint&) { (*dp)++; };
  Element* root = d.add(nullptr, {0, 0, 800, 600}, bg(0xFAFAFA));
  Element* s = d.add(root, {0, 0, 800, 600}, list);
  s->set_scroll_size({800, kRows * 24.0f + 32});
  Element* content = d.add(s, {0, 0, 800, kRows * 24.0f + 32});
  Style sticky = bg(0xFFFFFF);
  sticky.layout.position = Position::Sticky;
  sticky.layout.inset[SideTop] = len_px(0);
  Element* header = d.add(content, {0, 0, 800, 32}, sticky);
  Array<Element*> rows;
  for (u32 i = 0; i < kRows; i++) {
    Element* r = d.add(content, {0, 32 + (f32)i * 24, 800, 32 + (f32)i * 24 + 24});
    r->style = &row;  // shared, like interned styles
    Element* t = d.add(r, {8, 4, 300, 20});
    t->style = &text;
    t->tag = Tag::Text;
    rows.push(r);
  }
  d.paint();
  u32 frames = 0, quads = 0, visited = 0;
  f64 scroll_ns = best_ns(5, 100, [&](u32) {
    s->set_scroll({s->scroll().x, s->scroll().y + 3 > 200000 ? 0 : s->scroll().y + 3});
    mark_dirty(s, DirtyPaint);
    PaintStats st = d.paint();
    frames++;
    quads += st.quads;
    visited += st.visited;
  });
  EXPECT(quads / frames < 80);  // the visible rows, not 10k
  // Restyle one visible row per frame (hover).
  Rng rng;
  u32 rframes = 0, rvisited = 0;
  f64 rupdate = 0;
  f64 restyle_ns = best_ns(5, 200, [&](u32) {
    u32 first = (u32)(s->scroll().y / 24);
    Element* r = rows[min(first + rng.below(20), kRows - 1)];
    r->style = r->style == &row ? &row_hover : &row;
    mark_dirty(r, DirtyPaint);
    PaintStats st = d.paint();
    rframes++;
    rvisited += st.visited;
    rupdate += st.update_ms;
  });
  EXPECT(rvisited / rframes < 40);
  u32 hits = 0;
  f64 hit_ns = best_ns(5, 2000, [&](u32) { hits += hit_test(&d.doc, {rng.range(0, 800), rng.range(0, 600)}).el != nullptr; });
  EXPECT_EQ(hits, 5 * 2000);
  EXPECT(hit_test(&d.doc, {400, 10}).el == header);  // stuck on top of the rows
  if (verbose())
    printf("  scroll 10k rows + sticky header: %.2f us/frame (%u visited, %u quads), one row restyle %.2f us/frame "
           "(%u visited, dirty walk %.2f us), hit test %.3f us\n",
           scroll_ns * 1e-3, visited / frames, quads / frames, restyle_ns * 1e-3, rvisited / rframes, rupdate * 1e3 / rframes, hit_ns * 1e-3);
}
TEST(ui_hit_test_bench_10k) {
  Grid g;
  g.d.paint();
  Rng rng;
  u32 hits = 0;
  f64 ns = best_ns(5, 4000, [&](u32) {
    HitResult h = hit_test(&g.d.doc, {rng.range(0, 2000), rng.range(0, 2000)});
    hits += h.el != nullptr;
  });
  EXPECT_EQ(hits, 5 * 4000);
  HitResult h = hit_test(&g.d.doc, {45, 25});
  EXPECT(h.el == g.cells[Grid::kCols + 1]->first);  // row 1, cell 1, its text
  if (verbose()) printf("  hit test 10k: %.3f us per point\n", ns * 1e-3);
}

}  // namespace iw::ui::test_paint
