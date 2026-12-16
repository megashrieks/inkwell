// Abstraction tax: drawing laid-out text. The abstraction is what the runtime does for every text
// element it paints (ui/runtime.cpp draw_text): TextLayout keeps the shaping and the lines, and
// text_draw caches positioned glyphs for unchanged plain text, re-snapping each visible baseline
// as the rows scroll. The hand-written side knows its strings do not
// change: it caches each string's glyph quads once and copies them each frame, moved to the row.
//   tax_text_draw              48 rows of two strings (a version, 14 px, and a date, 12 px),
//                              scrolled by a whole pixel each frame (the rows move vertically only),
//                              against 96 runs cached independently (each string's quads relative
//                              to its origin; per frame: the run's bounds against the clip, then its
//                              quads moved to its origin); identical draw lists
//   tax_text_draw_scene_copy   the same frames against one copy of the whole scene's quads cached
//                              together (a lower bound: no per-string origin or clip)
#include "tax.h"
#include "text/text_layout.h"

using namespace iw;
using namespace iw::bench;

namespace {

constexpr u32 kRows = 48, kTexts = kRows * 2;
constexpr f32 kRowH = 32, kX = 40, kDaysX = 1120;

V2 text_origin(u32 i, f32 scroll) { return {i & 1 ? kDaysX : kX, 48 + (f32)(i / 2) * kRowH + (i & 1 ? 8 : 6) + scroll}; }

// The 96 strings laid out, and the abstraction's frame: each visible text lays out (a no-op: same
// width) and draws.
struct TextRows {
  text::GlyphAtlas* atlas = nullptr;
  TextLayout* layouts[kTexts];
  Color colors[2] = {rgb(0x171717), rgb(0x737373)};

  TextRows() {
    atlas = heap_new<text::GlyphAtlas>();
    text::atlas_init(atlas);
    text::TextParams sm, xs;
    sm.size = 14;
    sm.line_height = 20;
    xs.size = 12;
    xs.line_height = 16;
    for (u32 i = 0; i < kRows; i++) {
      char buf[48];
      i32 n = snprintf(buf, sizeof buf, "v1.%u.%u-beta.%u", i / 1000, i / 10 % 100, i % 10);
      layouts[i * 2] = text::text_layout_new();
      text::text_layout_set(layouts[i * 2], Str(buf, (usize)n), sm);
      n = snprintf(buf, sizeof buf, "%u days ago", i * 37 + 1);
      layouts[i * 2 + 1] = text::text_layout_new();
      text::text_layout_set(layouts[i * 2 + 1], Str(buf, (usize)n), xs);
    }
  }
  ~TextRows() {
    for (TextLayout* t : layouts) text::text_layout_free(t);
    text::atlas_destroy(atlas);
    heap_delete(atlas);
  }
  void draw_one(gpu::DrawList* dl, u32 i, V2 origin) {
    TextLayout* t = layouts[i];
    text::text_layout(t, -1);
    text::TextDraw d;
    d.color = colors[i & 1];
    d.origin = origin;
    d.clip = dl->clips[dl->clip].rect;
    text::text_draw(t, dl, atlas, atlas->texture, d);
  }
  void draw(gpu::DrawList* dl, f32 scroll) {
    text::atlas_begin_frame(atlas);
    for (u32 i = 0; i < kTexts; i++) draw_one(dl, i, text_origin(i, scroll));
  }
  usize bytes() const {
    usize n = 0;
    for (TextLayout* t : layouts) n += text::text_layout_bytes(t);
    return n;
  }
};

// Each string's glyph quads cached once, relative to its origin, with their bounds.
struct HandRun {
  u32 first = 0, count = 0;  // in HandRuns::quads
  Rect bounds;               // relative to the origin
};
struct HandRuns {
  Array<gpu::Quad> quads;
  HandRun runs[kTexts];
  gpu::Texture texture = 0;

  explicit HandRuns(TextRows* ts) {
    texture = ts->atlas->texture;
    gpu::DrawList tmp;
    for (u32 i = 0; i < kTexts; i++) {
      tmp.reset();
      ts->draw_one(&tmp, i, {0, 0});
      HandRun& r = runs[i];
      r.first = quads.len;
      r.count = tmp.quads.len;
      r.bounds = {1e30f, 1e30f, -1e30f, -1e30f};
      for (const gpu::Quad& q : tmp.quads)
        r.bounds = {min(r.bounds.x0, q.x0), min(r.bounds.y0, q.y0), max(r.bounds.x1, q.x1), max(r.bounds.y1, q.y1)};
      quads.append(tmp.quads.data, tmp.quads.len);
    }
  }
  // A run wholly outside the clip is skipped; the others copy all their quads (the clip index cuts
  // the glyphs a clip edge crosses, as the abstraction's clip does).
  void draw(gpu::DrawList* dl, f32 scroll) const {
    dl->use_gray(texture);
    u16 clip = dl->clip;
    Rect c = dl->clips[clip].rect;
    for (u32 i = 0; i < kTexts; i++) {
      const HandRun& r = runs[i];
      V2 o = text_origin(i, scroll);
      Rect at = {r.bounds.x0 + o.x, r.bounds.y0 + o.y, r.bounds.x1 + o.x, r.bounds.y1 + o.y};
      if (at.x0 >= c.x1 || at.x1 <= c.x0 || at.y0 >= c.y1 || at.y1 <= c.y0) continue;
      gpu::Quad* out = dl->quads.push_uninit(r.count);
      for (const gpu::Quad *q = quads.data + r.first, *e = q + r.count; q != e; q++, out++) {
        *out = *q;
        out->x0 += o.x;
        out->x1 += o.x;
        out->y0 += o.y;
        out->y1 += o.y;
        out->clip = clip;
      }
    }
  }
  usize bytes() const { return quads.cap * sizeof(gpu::Quad); }
};

// The whole scene's quads at scroll 0, cached together: a scroll moves them all down.
struct HandScene {
  Array<gpu::Quad> quads;
  gpu::Texture texture = 0;

  explicit HandScene(TextRows* ts) {
    texture = ts->atlas->texture;
    gpu::DrawList tmp;
    tmp.reset();
    ts->draw(&tmp, 0);
    quads.append(tmp.quads.data, tmp.quads.len);
  }
  void draw(gpu::DrawList* dl, f32 scroll) const {
    dl->use_gray(texture);
    gpu::Quad* out = dl->quads.push_uninit(quads.len);
    u16 clip = dl->clip;
    for (const gpu::Quad *q = quads.data, *e = quads.data + quads.len; q != e; q++, out++) {
      *out = *q;
      out->y0 += scroll;
      out->y1 += scroll;
      out->clip = clip;
    }
  }
  usize bytes() const { return quads.cap * sizeof(gpu::Quad); }
};

// Times the abstraction's frames against hand's, after comparing their draw lists at a few scrolls.
template<typename H> void text_pair(Bench& b, TextRows* ts, const H& hand) {
  gpu::DrawList da, dh;
  f32 sa = 0, sh = 0;
  b.pair(
      [&] {
        sa = sa >= 12 ? 0 : sa + 1;
        da.reset();
        ts->draw(&da, sa);
      },
      [&] {
        sh = sh >= 12 ? 0 : sh + 1;
        dh.reset();
        opaque(&hand)->draw(&dh, sh);
      },
      [&] {
        bool ok = true;
        for (u32 i = 0; i < 4 && ok; i++) {
          da.reset();
          ts->draw(&da, (f32)(i * 7 % 13));
          dh.reset();
          hand.draw(&dh, (f32)(i * 7 % 13));
          ok = same_draw_list(da, dh);
        }
        return ok;
      });
  report_bytes(b, (f64)ts->bytes(), (f64)hand.bytes());  // include admitted runs, not just cold layouts
}

}  // namespace

BENCH(tax_text_draw) {
  TextRows* ts = heap_new<TextRows>();
  HandRuns* hand = heap_new<HandRuns>(ts);
  text_pair(b, ts, *hand);
  heap_delete(hand);
  heap_delete(ts);
}

BENCH(tax_text_draw_scene_copy) {
  TextRows* ts = heap_new<TextRows>();
  HandScene* hand = heap_new<HandScene>(ts);
  text_pair(b, ts, *hand);
  heap_delete(hand);
  heap_delete(ts);
}

#include "unity_ui.inc"