// bench_text_wrap_paragraph: line breaking of a shaped paragraph (text_layout at a new width): what
// a resize costs per paragraph. The width alternates, so every iteration builds the lines again.
#include "harness.h"
#include "text/fonts.h"
#include "text/text_layout.h"

using namespace iw;
using namespace iw::bench;
using iw::ui::TextLayout;

BENCH(text_wrap_paragraph) {
  text::FontCollection* fonts = text::fonts_system();
  String para;
  static const char* const kWords[] = {"the", "editor", "renders", "every", "block", "with", "its", "own", "layout",
                                       "and", "text", "flows", "around", "images", "while", "typing", "feels", "instant"};
  Rng rng;
  for (u32 w = 0; w < 120; w++) {
    if (w) para.append(' ');
    para.append(cstr(kWords[rng.below(IW_COUNT(kWords))]));
  }
  text::TextParams p;
  p.size = 16;
  p.line_height = 28;
  TextLayout* t = text::text_layout_new(fonts);
  text::text_layout_set(t, para.str(), p);
  bool wide = false;
  b.metric("chars", (f64)para.len());
  b.run([&] {
    wide = !wide;
    text::text_layout(t, wide ? 720.0f : 560.0f);
    keep((u64)text::text_size(t).y);
    b.count("lines", (f64)t->lines.len);
  });
  text::text_layout_free(t);
}

namespace {

// Equal scalar counts, word boundaries and punctuation. The mixed copy replaces four Latin
// words with Hebrew; the last digit changes every call so neither path reuses its shaping.
// With runs, the Latin text sets those four words bold in three runs and the time in the code
// font: what four font spans add to shaping and wrapping the plain paragraph.
void paragraph_direction(Bench& b, bool mixed, bool runs = false) {
  String input[2];
  for (u32 i = 0; i < 2; ++i) {
    String& s = input[i];
    s.append("Review the café report (42). Open the ");
    s.append(mixed ? Str("קובץ") : Str("file"));
    s.append(" and check the ");
    s.append(mixed ? Str("עמוד כותרת") : Str("page title"));
    s.append(" against the index. Save the ");
    s.append(mixed ? Str("טיוטה") : Str("draft"));
    s.append(", then send a copy to the editor before 16:30. Revision ");
    s.append((char)('1' + i));
  }
  text::TextParams p;
  p.size = 16;
  p.line_height = 24;
  // "file", "page title" and "draft" one weight step bolder, "16:30" in the code font.
  text::ColorRun spans[4] = {};
  if (runs) {
    const Str styled[] = {"file", "page title", "draft", "16:30"};
    for (u32 k = 0; k < IW_COUNT(spans); ++k) {
      u32 at = (u32)find(input[0].str(), styled[k]);
      spans[k] = {.from = at, .to = at + (u32)styled[k].len()};
      if (k < 3) spans[k].weight = text::kRunBolder;
      else spans[k].family = text::RunFamily::Mono;
    }
  }
  TextLayout* t = text::text_layout_new();
  u32 next = 0;
  auto layout = [&] {
    if (runs) text::text_layout_set(t, input[next].str(), p, {spans, IW_COUNT(spans)});
    else text::text_layout_set(t, input[next].str(), p);
    text::text_layout(t, 320);
    next ^= 1;
  };
  u32 hashes[2] = {};
  for (u32 pass = 0; pass < 4; ++pass) {
    u32 variant = next;
    u64 spans_before = text::text_work().font_spans;
    layout();
    b.require_work(t->shapes == pass + 1 && t->layouts == pass + 1 && t->lines.len > 1 &&
                   t->glyphs.len && t->lines.last().glyph_end == t->glyphs.len,
                   "expected a full shape and wrap of each changed paragraph");
    b.require_work(text::text_work().font_spans - spans_before == (runs ? IW_COUNT(spans) : 0),
                   "expected each font run shaped as a span of its own");
    // Hash fields rather than padded structs. Include both caret edges: the same glyph IDs
    // and advances in logical storage do not guarantee the same visual placement.
    u32 hash = 2166136261u;
    auto add = [&](u32 v) { hash = (hash ^ v) * 16777619u; };
    auto px = [&](f32 v) { add(__builtin_bit_cast(u32, v)); };
    u32 hebrew = 0;
    for (u32 i = 0; i < t->chars.len; ++i) {
      const auto& c = t->chars[i];
      u32 end = i + 1 < t->chars.len ? t->chars[i + 1].src : (u32)t->text.len();
      Rect before = text::text_caret_rect(t, {c.src, false});
      Rect after = text::text_caret_rect(t, {end, true});
      if (c.cp >= 0x05D0 && c.cp <= 0x05EA) {
        ++hebrew;
        b.require_work(before.y0 == after.y0 && before.x0 > after.x0, "Hebrew caret did not move left");
      } else if (c.cp >= 'a' && c.cp <= 'z') {
        b.require_work(before.y0 == after.y0 && before.x0 < after.x0, "Latin caret did not move right");
      }
      add(c.cp); add(c.src); add(c.flags);
      px(before.x0); px(before.y0); px(after.x0); px(after.y0);
    }
    b.require_work(hebrew == (mixed ? 18u : 0u), "wrong number of Hebrew letters");
    for (const auto& g : t->glyphs) {
      b.require_work(g.id && g.advance > 0, "fixture font must cover the paragraph");
      u32 src = t->chars[g.ch].src;
      for (const auto& r : spans)  // all empty without runs
        if (src >= r.from && src < r.to) b.require_work(g.face != 0, "a font run's glyph in the element's face");
      add(g.id); add(g.face); add(g.flags); add(g.ch); add((u16)g.dx); add((u16)g.dy); px(g.advance);
    }
    for (const auto& l : t->lines) {
      add(l.glyph_start); add(l.glyph_end); add(l.content_end); add(l.char_start); add(l.char_end);
      px(l.x); px(l.width); px(l.top); px(l.baseline);
    }
    if (pass < 2) hashes[variant] = hash;
    else b.require_work(hash == hashes[variant], "layout changed for the same paragraph");
  }
  b.require_work(hashes[0] != hashes[1], "the changed digit did not reach the output");
  // Two 16-bit halves each: benchmark JSON prints six significant digits.
  b.metric("hash0_hi", hashes[0] >> 16); b.metric("hash0_lo", hashes[0] & 65535);
  b.metric("hash1_hi", hashes[1] >> 16); b.metric("hash1_lo", hashes[1] & 65535);
  b.metric("utf8_bytes", (f64)input[0].len());
  b.metric("scalars", t->chars.len);
  b.metric("glyphs", t->glyphs.len);
  b.metric("lines", t->lines.len);
  b.metric("retained_bytes", (f64)text::text_layout_bytes(t));
  if (runs) b.metric("faces", t->faces.len);
  b.run([&] {
    u32 shapes = t->shapes, layouts = t->layouts;
    layout();
    keep(t->total_lines);
    b.count("shapes", t->shapes - shapes);
    b.count("layouts", t->layouts - layouts);
  });
  text::text_layout_free(t);
}

}  // namespace

BENCH(text_layout_paragraph_latin) { paragraph_direction(b, false); }
BENCH(text_layout_paragraph_mixed) { paragraph_direction(b, true); }
BENCH(text_layout_paragraph_font_runs) { paragraph_direction(b, false, true); }

// Implementation files last (unity build).
#include "gfx/raster.cpp"
#include "text/font.cpp"
#include "text/fonts.cpp"
#include "codec/inflate.cpp"
#include "codec/png.cpp"
#include "codec/jpeg.cpp"
#include "codec/image.cpp"
#include "text/glyph_atlas.cpp"
#include "text/linebreak.cpp"
#include "text/bidi.cpp"
#include "text/shape.cpp"
#include "text/text_layout.cpp"
#include "gpu/gpu.cpp"
#include "unity_base.inc"
#include "text/native_shape.cpp"
