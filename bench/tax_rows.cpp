// Abstraction tax: the list scene (bench/scenes.h ListScene, 10k rows, rows 8 px apart from the
// header) through components, elements, the class cascade, layout and paint, against the same
// frames written by hand against the text and icon layers and the draw list: palette constants
// per theme, row geometry from arithmetic, a small cache of text layouts for the visible rows.
// Both sides emit the same draw lists (quads, clips, batches, damage, clear color) for:
//   tax_rows_first_frame   build the scene and paint its first frame (fresh atlas each)
//   tax_rows_theme         a theme switch (#155: the cascade restyles all 10k rows)
//   tax_rows_hover         the pointer moves between two rows (two rows repaint)
//   tax_rows_scroll        one wheel notch (100 px) down or up
#include "tax.h"

using namespace iw;
using namespace iw::bench;

namespace {

struct HandPalette {
  Color clear, border, foreground, muted, accent, accent_foreground;
};
// The theme's tokens (src/ui/theme.cpp), as a hand-written app keeps them.
const HandPalette kHandLight = {rgb(0xFAFAFA), rgb(0xE4E4E7), rgb(0x09090B), rgb(0x71717A), rgb(0xF4F4F5), rgb(0x18181B)};
const HandPalette kHandDark = {rgb(0x09090B), rgb(0x27272A), rgb(0xFAFAFA), rgb(0xA1A1AA), rgb(0x27272A), rgb(0xFAFAFA)};

constexpr f32 kHeaderH = 48, kRowH = 32, kPad = 8;
constexpr u32 kHandSlots = 64;  // text layouts kept for rows: more than a window shows

struct HandRowText {
  u32 row = ~0u;
  TextLayout* version = nullptr;
  TextLayout* days = nullptr;
  f32 days_width = 0;
};

// The list written by hand. Draws at scale 1 (the scene's).
struct HandList {
  text::FontCollection* fonts = nullptr;
  text::GlyphAtlas* atlas = nullptr;
  bool own_atlas = false;
  gpu::DrawList dl;
  V2 size;
  u32 rows = 0;
  bool dark = false;
  f32 scroll = 0;
  V2 mouse = {-1, -1};
  i32 hovered = -1;
  bool scrolled = false;  // the overlay scrollbar shows for a while after a scroll (the scene's clock stands still)
  bool full = true;       // the next frame repaints everything
  i32 damaged[2] = {-1, -1};
  TextLayout* title = nullptr;
  TextLayout* ticker = nullptr;
  f32 ticker_width = 0;
  HandRowText slots[kHandSlots];
  text::TextParams sm, xs;

  HandList(text::FontCollection* f, text::GlyphAtlas* shared, V2 sz, u32 n) : fonts(f), atlas(shared), size(sz), rows(n) {
    if (!atlas) {
      atlas = heap_new<text::GlyphAtlas>();
      text::atlas_init(atlas);
      own_atlas = true;
    }
    sm.size = 14;
    sm.line_height = 20;
    xs.size = 12;
    xs.line_height = 16;
    title = text::text_layout_new(fonts);
    text::TextParams medium = sm;
    medium.weight = 500;
    text::text_layout_set(title, "Releases", medium);
    text::text_layout(title, -1);
    ticker = text::text_layout_new(fonts);
    text::TextParams tab = sm;
    tab.tabular_nums = true;
    text::text_layout_set(ticker, "Updated 0 times", tab);
    text::text_layout(ticker, -1);
    ticker_width = text::text_max_content(ticker);
    for (HandRowText& s : slots) {
      s.version = text::text_layout_new(fonts);
      s.days = text::text_layout_new(fonts);
    }
  }
  ~HandList() {
    text::text_layout_free(title);
    text::text_layout_free(ticker);
    for (HandRowText& s : slots) {
      text::text_layout_free(s.version);
      text::text_layout_free(s.days);
    }
    if (own_atlas) {
      text::atlas_destroy(atlas);
      heap_delete(atlas);
    }
  }

  const HandPalette& pal() const { return dark ? kHandDark : kHandLight; }
  f32 list_y0() const { return kHeaderH; }
  f32 content_h() const { return (f32)rows * kRowH + 2 * kPad; }
  f32 max_scroll() const { return max(0.0f, content_h() - (size.y - kHeaderH)); }
  f32 row_top(u32 i) const { return kHeaderH + kPad + (f32)i * kRowH - scroll; }
  i32 row_at(V2 p) const {
    if (p.x < kPad || p.x >= size.x - kPad || p.y < kHeaderH || p.y >= size.y) return -1;
    f32 y = p.y - kHeaderH - kPad + scroll;
    if (y < 0) return -1;
    u32 i = (u32)(y / kRowH);
    return i < rows ? (i32)i : -1;
  }

  HandRowText& text_for(u32 i) {
    HandRowText& s = slots[i % kHandSlots];
    if (s.row != i) {
      char buf[48];
      i32 n = snprintf(buf, sizeof buf, "v1.%u.%u-beta.%u", i / 1000, i / 10 % 100, i % 10);
      text::text_layout_set(s.version, Str(buf, (usize)n), sm);
      text::text_layout(s.version, -1);
      n = snprintf(buf, sizeof buf, "%u days ago", i + 1);
      text::text_layout_set(s.days, Str(buf, (usize)n), xs);
      text::text_layout(s.days, -1);
      s.days_width = text::text_max_content(s.days);
      s.row = i;
    }
    return s;
  }

  // Input.
  void set_dark(bool d) {
    if (d != dark) full = true;
    dark = d;
  }
  bool in_list(V2 p) const { return p.x >= 0 && p.x < size.x && p.y >= kHeaderH && p.y < size.y; }
  bool bar() const { return scrolled || in_list(mouse); }
  void move(V2 p) {
    if (in_list(p) != in_list(mouse) && !scrolled) full = true;  // the overlay scrollbar shows while hovered
    mouse = p;
    i32 h = row_at(p);
    if (h == hovered) return;
    damaged[0] = hovered;
    damaged[1] = h;
    hovered = h;
  }
  void wheel(V2 p, f32 notches) {
    f32 s = clamp(scroll - notches * 100, 0.0f, max_scroll());
    if (s != scroll) {
      scroll = s;
      scrolled = true;
      full = true;
    }
    move(p);
  }

  // Drawing.
  void text(const TextLayout* t, V2 origin, Color c, Rect clip) {
    text::TextDraw d;
    d.origin = origin;
    d.color = c;
    d.clip = clip;
    text::text_draw(t, &dl, atlas, atlas->texture, d);
  }
  static bool overlaps(f32 y0, f32 y1, Rect clip) { return y0 < clip.y1 && y1 > clip.y0; }
  // Backgrounds paint before the content of every row (the CSS painting order of blocks).
  void background(u32 i, Rect clip) {
    f32 top = row_top(i);
    if ((i32)i == hovered && overlaps(top, top + kRowH, clip)) dl.rounded({kPad, top, size.x - kPad, top + kRowH}, pal().accent, 6);
  }
  void row(u32 i, Rect clip) {
    const HandPalette& p = pal();
    f32 top = row_top(i);
    if (overlaps(top + 8, top + 24, clip)) icon_draw(&dl, atlas, atlas->texture, icons::GitBranch, {16, top + 8, 32, top + 24}, p.muted);
    HandRowText& t = text_for(i);
    if (overlaps(top + 6, top + 26, clip)) text(t.version, {40, top + 6}, (i32)i == hovered ? p.accent_foreground : p.foreground, clip);
    if (overlaps(top + 8, top + 24, clip)) text(t.days, {size.x - 16 - t.days_width, top + 8}, p.muted, clip);
  }
  void frame() {
    text::atlas_begin_frame(atlas);
    dl.reset();
    const HandPalette& p = pal();
    dl.clear = p.clear;
    Rect list = {0, kHeaderH, size.x, size.y};
    if (full) {
      RectI dmg = {0, 0, (i32)size.x, (i32)size.y};
      dl.damage.push(dmg);
      dl.rect({0, kHeaderH - 1, size.x, kHeaderH}, p.border);
      Rect none = {-1e30f, -1e30f, 1e30f, 1e30f};
      icon_draw(&dl, atlas, atlas->texture, icons::GitBranch, {16, 16, 32, 32}, p.foreground);
      text(title, {40, 14}, p.foreground, none);
      text(ticker, {size.x - 16 - ticker_width, 14}, p.muted, none);
      dl.clip = dl.add_clip(list);
      u32 first = (u32)(max(0.0f, scroll - kPad) / kRowH), end = first;
      while (end < rows && row_top(end) < size.y) end++;
      if (hovered >= (i32)first && hovered < (i32)end) background((u32)hovered, list);
      for (u32 i = first; i < end; i++) row(i, list);
      if (bar()) scrollbar(dmg);
    } else {
      i32 a = min(damaged[0], damaged[1]), b = max(damaged[0], damaged[1]);
      if (a < 0) a = b;
      if (b >= 0) {
        RectI dmg = {(i32)kPad - 1, (i32)row_top((u32)a) - 1, (i32)(size.x - kPad) + 1, (i32)(row_top((u32)b) + kRowH) + 1};
        dl.damage.push(dmg);
        dl.clip = dl.add_clip(list);
        background((u32)a, list);
        if (b != a) background((u32)b, list);
        row((u32)a, list);
        if (b != a) row((u32)b, list);
        if (bar()) scrollbar(dmg);
      }
    }
    full = false;
    damaged[0] = damaged[1] = -1;
  }
  void scrollbar(RectI dmg) {
    // ui/paint.cpp scrollbar_geometry: a 10 px track at the right edge, the thumb inset 1 px at the
    // outer edge and the ends, 2 px on the content side, at least 18 px long.
    f32 len = (size.y - kHeaderH) - 2;
    f32 view = size.y - kHeaderH, mx = max_scroll();
    f32 thumb = min(len, max(18.0f, len * view / (view + mx)));
    f32 y0 = kHeaderH + 1 + (len - thumb) * clamp(scroll / mx, 0.0f, 1.0f);
    Rect t = {floorf(size.x - 8 + 0.5f), floorf(y0 + 0.5f), floorf(size.x - 1 + 0.5f), floorf(y0 + thumb + 0.5f)};
    // Painter::scrollbar culls the thumb against the damage rect with a 1 px margin.
    if (t.x0 - 1 >= (f32)dmg.x1 || (f32)dmg.x0 >= t.x1 + 1 || t.y0 - 1 >= (f32)dmg.y1 || (f32)dmg.y0 >= t.y1 + 1) return;
    dl.clip = 0;
    dl.rounded(t, rgba(0x8080808C), min(t.w(), t.h()) * 0.5f);
  }
};

Scene* list_scene() {
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  return s;
}

// Runs step on both sides `steps` times, comparing the draw lists after each.
template<typename A, typename H> bool same_frames(Scene* s, HandList* h, u32 steps, A&& abs, H&& hand) {
  bool ok = true;
  for (u32 i = 0; i < steps && ok; i++) {
    abs();
    hand();
    ok = same_draw_list(s->rt.dl, h->dl);
    if (!ok) printf("    step %u differs\n", i);
  }
  return ok;
}

}  // namespace

BENCH(tax_rows_theme) {
  Scene* s = list_scene();
  HandList* h = heap_new<HandList>(s->rt.fonts, &s->rt.atlas, s->viewport, g_scene_list_rows);
  h->frame();
  auto abs = [&] { s->theme(); };
  auto hand = [&] {
    h->set_dark(!h->dark);
    h->frame();
  };
  b.pair(abs, hand, [&] {
    bool ok = same_draw_list(s->rt.dl, h->dl);
    if (!ok) printf("    first frame differs\n");
    return ok && same_frames(s, h, 4, abs, hand);
  });
  heap_delete(h);
  heap_delete(s);
}

BENCH(tax_rows_hover) {
  Scene* s = list_scene();
  HandList* h = heap_new<HandList>(s->rt.fonts, &s->rt.atlas, s->viewport, g_scene_list_rows);
  h->frame();
  V2 on = s->center(s->by_id("row-a")), off = s->center(s->by_id("row-b"));
  bool in = false;
  auto abs = [&] { s->hover(); };
  auto hand = [&] {
    in = !in;
    h->move(in ? on : off);
    h->frame();
  };
  b.pair(abs, hand, [&] { return same_frames(s, h, 4, abs, hand); });
  heap_delete(h);
  heap_delete(s);
}

BENCH(tax_rows_scroll) {
  Scene* s = list_scene();
  HandList* h = heap_new<HandList>(s->rt.fonts, &s->rt.atlas, s->viewport, g_scene_list_rows);
  h->frame();
  V2 at = s->center(s->by_id("list"));
  bool down = false;
  auto abs = [&] { s->scroll(); };
  auto hand = [&] {
    down = !down;
    h->wheel(at, down ? -1.0f : 1.0f);
    h->frame();
  };
  b.pair(abs, hand, [&] { return same_frames(s, h, 4, abs, hand); });
  heap_delete(h);
  heap_delete(s);
}
// Timed: building the list and painting its first frame, each side with a fresh atlas (so the glyphs
// land in the same texels). Freeing the previous instance runs before each, untimed.
BENCH(tax_rows_first_frame) {
  auto make_abs = [] {
    Scene* s = heap_new<Scene>(SceneKind::List);
    s->frame();
    return s;
  };
  auto make_hand = [] {
    HandList* h = heap_new<HandList>(nullptr, nullptr, V2{1280, 800}, g_scene_list_rows);
    h->frame();
    return h;
  };
  // Memory each side holds for the list after its first frame: our heap's live bytes and our arenas'
  // committed bytes, both from the same baseline (the identity pass below has run both sides once,
  // so the shared fonts and their caches are loaded before it).
  auto held = [] { return heap_use().live + arena_committed_bytes(); };
  auto same = [&] {
    Scene* s = make_abs();
    HandList* h = make_hand();
    bool ok = same_draw_list(s->rt.dl, h->dl);
    heap_delete(h);
    heap_delete(s);
    return ok;
  };
  if (!b.smoke) {
    (void)same();
    u64 m0 = held();
    Scene* s = make_abs();
    u64 ma = held();
    heap_delete(s);
    u64 m1 = held();
    HandList* h = make_hand();
    u64 mh = held();
    heap_delete(h);
    u64 m2 = held();
    if (m1 != m0 || m2 != m0)
      printf("    note: %lld and %lld bytes held after freeing each side\n", (long long)(m1 - m0), (long long)(m2 - m0));
    report_bytes(b, (f64)(ma > m0 ? ma - m0 : 0), (f64)(mh > m0 ? mh - m0 : 0));
  }
  Scene* s = nullptr;
  HandList* h = nullptr;
  b.pair(steps([&] { heap_delete(s); }, [&] { s = make_abs(); }), steps([&] { heap_delete(h); }, [&] { h = make_hand(); }), same);
  heap_delete(h);
  heap_delete(s);
}
#include "unity_ui.inc"
#include "unity_gpu.inc"
