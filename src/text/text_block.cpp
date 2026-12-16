// Text block: paragraphs laid out as one (see text_block.h).
#include "text/text_block.h"
#include "text/positioned_glyph_cache.h"

namespace iw::text {

namespace {
namespace tbk {

constexpr u32 kSpareLayouts = 16;

// Donors are owned by the departing paragraphs until needed. Scan only the two outgoing tails;
// transfer on demand so empty rows or uncached draws never acquire buffers they cannot use.
struct MovingWindow {
  TextBlock* block;
  u32 cursor, old_end, first, end;

  MovingWindow(TextBlock* b, u32 from, u32 to, u64 frame)
      : block(b), cursor(b->painted_first), old_end(b->painted_end), first(from), end(to) {
    if (first < end && first >= cursor && end <= old_end && (first != cursor || end != old_end) &&
        ui::transient_positioned_damage(b->partial_frame, frame)) {
      cursor = old_end;  // keep every donor for this repaint
      return;
    }
    b->partial_frame = 0;
    b->painted_first = first;
    b->painted_end = end;
  }
  TextLayout* next() {
    if (cursor >= first && cursor < end) cursor = end;
    return cursor < old_end ? block->paras[cursor++].layout : nullptr;
  }
  void reuse(TextLayout* t) {
    while (TextLayout* donor = next()) {
      ui::PositionedGlyphCache* c = ui::positioned_cache(donor);
      if (!c) continue;
      t->positioned = donor->positioned;
      donor->positioned = 0;
      c->probe_frame = 0;
      c->invalidate();  // only capacity survives; the new owner fills every key
      return;
    }
  }
  ~MovingWindow() {
    while (TextLayout* donor = next()) discard_positioned(donor);
  }
};

void clear_painted(TextBlock* b) {
  MovingWindow cleared(b, 0, 0, 0);
}

bool same_params(const TextParams& a, const TextParams& b) {
  return a.family == b.family && a.weight == b.weight && a.italic == b.italic && a.tabular_nums == b.tabular_nums &&
         a.size == b.size && a.line_height == b.line_height && a.letter_spacing == b.letter_spacing &&
         a.align == b.align && a.transform == b.transform && a.white_space == b.white_space &&
         a.word_break == b.word_break && a.overflow_wrap == b.overflow_wrap && a.overflow == b.overflow &&
         a.line_clamp == b.line_clamp && a.scale == b.scale && a.direction == b.direction &&
         a.box_trim == b.box_trim && a.box_edge == b.box_edge;
}

TextLayout* take_layout(TextBlock* b) {
  if (!b->spare.len) return text_layout_new(b->fonts);
  TextLayout* t = b->spare.last();
  b->spare.pop();
  return t;
}

void give_layout(TextBlock* b, TextLayout* t) {
  if (b->spare.len < kSpareLayouts) b->spare.push(t);
  else text_layout_free(t);
}

// A paragraph's height at the block's width (shapes it if needed): its line boxes, one for an empty one.
f32 para_height(TextBlock* b, TextLayout* t) {
  u32 shapes = t->shapes;
  f32 h = text_height(t, b->width);
  b->shapes += t->shapes - shapes;
  b->line_height = t->line_height;
  return h > 0 ? h : t->line_height;
}

f32 height_at(TextLayout* t, f32 width) {
  f32 h = text_height(t, width);
  return h > 0 ? h : t->line_height;
}

void restack(TextBlock* b, u32 from) {
  BlockPara* p = b->paras.data;
  f32 y = from ? p[from - 1].top + p[from - 1].height : 0;
  for (u32 i = from; i < b->paras.len; i++) {
    p[i].top = y;
    y += p[i].height;
  }
  b->height = y;
}

// End of the paragraph starting at s in text, not past end.
IW_INLINE u32 para_end(Str text, u32 s, u32 end) {
  const void* nl = s < end ? memchr(text.ptr + s, '\n', end - s) : nullptr;
  return nl ? (u32)((const char*)nl - text.ptr) : end;
}

u32 count_paras(Str text, u32 from, u32 to) {
  u32 n = 1;
  for (u32 s = from; s < to;) {
    u32 e = para_end(text, s, to);
    if (e >= to) break;
    n++;
    s = e + 1;
  }
  return n;
}

// e is the LF offset (or end of text). A paired CR belongs to the separator, not
// to either layout. Block offsets still count both bytes.
u32 para_len(Str text, u32 s, u32 e) {
  return e - s - (s < e && e < text.len() && text[e] == '\n' && text[e - 1] == '\r');
}

// Inserts k paragraphs (with layouts) before index at.
void insert_paras(TextBlock* b, u32 at, u32 k) {
  u32 n = b->paras.len;
  b->paras.resize(n + k);
  BlockPara* p = b->paras.data;
  memmove((void*)(p + at + k), (void*)(p + at), (usize)(n - at) * sizeof(BlockPara));
  for (u32 i = at; i < at + k; i++) {
    p[i] = BlockPara{};
    p[i].layout = take_layout(b);
  }
}

// The first of the runs (sorted, nonoverlapping) that ends after offset at.
usize first_run(Slice<const ColorRun> runs, u32 at) {
  usize lo = 0, hi = runs.len;
  while (lo < hi) {
    usize mid = lo + (hi - lo) / 2;
    if (runs[mid].to <= at) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

// The runs over bytes [s, e), looking from runs[*i] on; *i moves to the first that ends after s,
// where the paragraph after this one starts looking.
Slice<const ColorRun> runs_over(Slice<const ColorRun> runs, usize* i, u32 s, u32 e) {
  while (*i < runs.len && runs[*i].to <= s) ++*i;
  usize j = *i;
  while (j < runs.len && runs[j].from < e) j++;
  return {runs.data + *i, j - *i};
}

bool any_font(Slice<const ColorRun> runs) {
  for (const ColorRun& r : runs)
    if (detail::run_font(r)) return true;
  return false;
}

}  // namespace tbk
}  // namespace

void text_block_init(TextBlock* b, FontCollection* fonts) { b->fonts = fonts ? fonts : fonts_system(); }

void text_block_free(TextBlock* b) {
  for (BlockPara& p : b->paras) text_layout_free(p.layout);
  for (TextLayout* t : b->spare) text_layout_free(t);
  b->paras.release();
  b->spare.release();
  b->size = 0;
  b->height = 0;
  b->painted_first = b->painted_end = 0;
  b->partial_frame = 0;
}

bool text_block_set(TextBlock* b, Str text, const TextParams& p, Slice<const ColorRun> runs) {
  if (!b->fonts) text_block_init(b);
  u32 len = (u32)text.len();
  u32 n = tbk::count_paras(text, 0, len);
  bool changed = !tbk::same_params(b->params, p) || b->size != len || b->paras.len != n;
  b->params = p;
  if (n != b->paras.len) tbk::clear_painted(b);
  while (b->paras.len > n) {
    tbk::give_layout(b, b->paras.last().layout);
    b->paras.pop();
  }
  if (b->paras.len < n) tbk::insert_paras(b, b->paras.len, n - b->paras.len);
  u32 s = 0;
  usize r = 0;
  for (u32 i = 0; i < n; i++) {
    u32 e = i + 1 < n ? tbk::para_end(text, s, len) : len;
    BlockPara& q = b->paras[i];
    u32 content = tbk::para_len(text, s, e);
    if (q.start != s) changed = true;
    if (text_layout_set(q.layout, sub(text, s, content), p, tbk::runs_over(runs, &r, s, s + content), s)) changed = true;
    q.start = s;
    q.len = content;
    q.height = tbk::para_height(b, q.layout);
    s = e + 1;
  }
  b->size = len;
  tbk::restack(b, 0);
  if (changed) b->max_content = b->min_content = -1;
  return changed;
}

BlockChange text_block_replace(TextBlock* b, u32 from, u32 to, Str text, u32 inserted, Slice<const ColorRun> runs) {
  IW_ASSERT(b->paras.len && from <= to && to <= b->size);
  IW_ASSERT(text.len() == (usize)b->size - (to - from) + inserted);
  u32 a = text_block_para(b, from), z = text_block_para(b, to);
  i64 delta = (i64)inserted - (i64)(to - from);
  u32 start = b->paras[a].start;
  u32 old_end = z + 1 < b->paras.len ? b->paras[z + 1].start - 1 : b->size;
  u32 new_end = (u32)((i64)old_end + delta);
  u32 count = tbk::count_paras(text, start, new_end);
  BlockChange ch;
  ch.first = a;
  ch.count = count;
  ch.old_count = z - a + 1;
  ch.top = b->paras[a].top;
  ch.old_bottom = b->paras[z].top + b->paras[z].height;
  // Intrinsic widths stay known when the replaced paragraphs did not hold the extremes.
  f32 old_max = 0, old_min = 0;
  bool keep = b->max_content >= 0 && b->min_content >= 0;
  if (keep) {
    for (u32 i = a; i <= z; i++) {
      old_max = max(old_max, text_max_content(b->paras[i].layout));
      old_min = max(old_min, text_min_content(b->paras[i].layout));
    }
    keep = old_max < b->max_content && old_min < b->min_content;
  }
  if (count != ch.old_count) tbk::clear_painted(b);
  if (count < ch.old_count) {
    for (u32 i = a + count; i <= z; i++) tbk::give_layout(b, b->paras[i].layout);
    b->paras.remove_range(a + count, z + 1);
  } else if (count > ch.old_count) {
    tbk::insert_paras(b, z + 1, count - ch.old_count);
  }
  // An edit inside one paragraph splices its shaping; its lines, when built, tell which ones the
  // edit changed: from the line above the edit (a shorter word may move up) to the first line that
  // starts where it started before, shifted by the edit (wrapping from there on is the same).
  bool in_place = a == z && count == 1;
  ArenaScope scope(scratch());
  u32* old_starts = nullptr;
  u32 nold = 0, first_line = 0;
  if (in_place) {
    TextLayout* t = b->paras[a].layout;
    if (t->lines_valid && t->width == b->width && t->lines.len) {
      u32 l = text_line_at(t, {from - start, false});
      first_line = l > 0 ? l - 1 : 0;
      nold = t->lines.len;
      old_starts = arena_array<u32>(scratch(), nold);
      for (u32 i = 0; i < nold; i++) old_starts[i] = text_line_start(t, i).index;
    }
  }
  f32 new_max = 0, new_min = 0;
  u32 s = start;
  usize r = tbk::first_run(runs, start);
  for (u32 k = 0; k < count; k++) {
    u32 e = k + 1 < count ? tbk::para_end(text, s, new_end) : new_end;
    BlockPara& q = b->paras[a + k];
    u32 shapes = q.layout->shapes;
    u32 content = tbk::para_len(text, s, e);
    Str part = sub(text, s, content);
    Slice<const ColorRun> over = tbk::runs_over(runs, &r, s, s + content);
    if (in_place && !q.layout->font_runs && !tbk::any_font(over) && to - start <= q.len && (i64)q.len + delta == content)
      text_layout_splice(q.layout, from - start, to - start, part, b->params);
    else text_layout_set(q.layout, part, b->params, over, s);
    // Lines that were built are built again now (drawing needs them): the height counts them.
    if (old_starts) {
      text_layout(q.layout, b->width);
      b->shapes += q.layout->shapes - shapes;
    }
    q.start = s;
    q.len = content;
    q.height = tbk::para_height(b, q.layout);
    if (q.layout->shapes == shapes && in_place) b->splices++;
    if (keep) {
      new_max = max(new_max, text_max_content(q.layout));
      new_min = max(new_min, text_min_content(q.layout));
    }
    s = e + 1;
  }
  BlockPara* p = b->paras.data;
  for (u32 i = a + count; i < b->paras.len; i++) p[i].start = (u32)((i64)p[i].start + delta);
  b->size = (u32)text.len();
  tbk::restack(b, a);
  ch.new_bottom = p[a + count - 1].top + p[a + count - 1].height;
  if (keep) {
    b->max_content = max(b->max_content, new_max);
    b->min_content = max(b->min_content, new_min);
  } else {
    b->max_content = b->min_content = -1;
  }
  // What changed on screen: down to the bottom when the paragraphs below moved.
  ch.y0 = ch.top;
  ch.y1 = ch.new_bottom != ch.old_bottom ? 1e30f : max(ch.old_bottom, ch.new_bottom);
  if (old_starts && ch.new_bottom == ch.old_bottom) {
    TextLayout* t = text_block_lines(b, a);  // built now: drawing needs them anyway
    u32 local_to = to - start, k = first_line + 1;
    for (; k < t->lines.len && k < nold; k++)
      if (old_starts[k] >= local_to && text_line_start(t, k).index == (u32)((i64)old_starts[k] + delta)) break;
    ch.y0 = p[a].top + (f32)first_line * t->line_height;
    ch.y1 = min(ch.y1, p[a].top + (f32)k * t->line_height);
  }
  return ch;
}

void text_block_width(TextBlock* b, f32 width) {
  if (width < 0) width = -1;
  if (width == b->width) return;
  b->width = width;
  for (BlockPara& q : b->paras) q.height = tbk::para_height(b, q.layout);
  tbk::restack(b, 0);
}

f32 text_block_height_at(TextBlock* b, f32 width) {
  if (width < 0) width = -1;
  if (width == b->width) return b->height;
  f32 h = 0;
  for (BlockPara& q : b->paras) h += tbk::height_at(q.layout, width);
  return h;
}

f32 text_block_max_content(TextBlock* b) {
  if (b->max_content < 0) {
    f32 w = 0;
    for (BlockPara& q : b->paras) w = max(w, text_max_content(q.layout));
    b->max_content = w;
  }
  return b->max_content;
}

f32 text_block_min_content(TextBlock* b) {
  if (b->min_content < 0) {
    f32 w = 0;
    for (BlockPara& q : b->paras) w = max(w, text_min_content(q.layout));
    b->min_content = w;
  }
  return b->min_content;
}

u32 text_block_para(const TextBlock* b, u32 index) {
  u32 lo = 0, hi = b->paras.len;  // first paragraph starting after index
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (b->paras[mid].start <= index) lo = mid + 1;
    else hi = mid;
  }
  return lo ? lo - 1 : 0;
}

u32 text_block_para_at_y(const TextBlock* b, f32 y) {
  u32 lo = 0, hi = b->paras.len;  // first paragraph below y
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (b->paras[mid].top <= y) lo = mid + 1;
    else hi = mid;
  }
  return lo ? lo - 1 : 0;
}

TextLayout* text_block_lines(TextBlock* b, u32 para) {
  TextLayout* t = b->paras[para].layout;
  u32 shapes = t->shapes;
  text_layout(t, b->width);
  b->shapes += t->shapes - shapes;
  return t;
}

Caret text_block_hit(TextBlock* b, V2 p) {
  if (!b->paras.len) return {};
  u32 i = text_block_para_at_y(b, p.y);
  TextLayout* t = text_block_lines(b, i);
  const BlockPara& q = b->paras[i];
  if (!t->lines.len) return {q.start, false};
  Caret c = text_hit(t, {p.x, p.y - q.top});
  return {q.start + c.index, c.upstream};
}

Rect text_block_caret(TextBlock* b, Caret c) {
  if (!b->paras.len) return {};
  u32 i = text_block_para(b, c.index);
  TextLayout* t = text_block_lines(b, i);
  const BlockPara& q = b->paras[i];
  u32 local = min(c.index - q.start, q.len);
  return translate(text_caret_rect(t, {local, c.upstream}), {0, q.top});
}

void text_block_selection(TextBlock* b, u32 from, u32 to, f32 y0, f32 y1, Array<Rect>* out) {
  if (to <= from || !b->paras.len || !(y0 < y1)) return;
  // From the first paragraph both in the range and in the band (binary searches).
  u32 first = max(text_block_para(b, from), text_block_para_at_y(b, max(0.0f, y0)));
  for (u32 i = first; i < b->paras.len; i++) {
    const BlockPara& q = b->paras[i];
    if (q.start >= to || !(q.top < y1)) break;
    if (!(q.top + q.height > y0)) continue;
    TextLayout* t = text_block_lines(b, i);
    f32 lh = t->line_height;
    u32 lf = max(from, q.start) - q.start, lt = min(to, q.start + q.len) - q.start;
    u32 last = t->lines.len ? t->lines.len - 1 : 0;
    if (t->lines.len && lh > 0) {
      // Only the lines inside the band (select all in a long paragraph draws a screenful).
      f32 fy = (y0 - q.top) / lh, ey = ceilf((y1 - q.top) / lh) - 1, flast = (f32)last;
      u32 f = fy >= flast ? last : fy > 0 ? (u32)fy : 0;
      u32 e = ey >= flast ? last : ey > 0 ? (u32)ey : 0;
      lf = max(lf, text_line_start(t, f).index);
      if (e < last) lt = min(lt, text_line_start(t, e + 1).index);
    }
    u32 n0 = out->len;
    if (lt > lf) text_selection_rects(t, lf, lt, out);
    for (u32 k = n0; k < out->len; k++) (*out)[k] = translate((*out)[k], {0, q.top});
    if (to <= q.start + q.len) continue;
    // The line feed after the paragraph is selected: a space wide at the end of its last line (its
    // left end in a right to left paragraph).
    f32 top = q.top + (f32)last * lh;
    if (!(top < y1 && top + lh > y0)) continue;
    Rect c = translate(text_caret_rect(t, {q.len, false}), {0, q.top});
    f32 w = t->space_advance > 0 ? t->space_advance : lh * 0.25f;
    if (text_rtl(t)) {
      u32 k = n0;
      while (k < out->len && !((*out)[k].y0 == top && fabsf((*out)[k].x0 - c.x0) < 0.01f)) k++;
      if (k < out->len) (*out)[k].x0 -= w;
      else out->push({c.x0 - w, top, c.x0, top + lh});
    } else if (out->len > n0 && out->last().y0 == top) {
      out->last().x1 = max(out->last().x1, c.x0) + w;
    } else {
      out->push({c.x0, top, c.x0 + w, top + lh});
    }
  }
}

Caret text_block_line_start(TextBlock* b, Caret c) {
  if (!b->paras.len) return {};
  u32 i = text_block_para(b, c.index);
  TextLayout* t = text_block_lines(b, i);
  const BlockPara& q = b->paras[i];
  if (!t->lines.len) return {q.start, false};
  Caret s = text_line_start(t, text_line_at(t, {c.index - q.start, c.upstream}));
  return {q.start + s.index, s.upstream};
}

Caret text_block_line_end(TextBlock* b, Caret c) {
  if (!b->paras.len) return {};
  u32 i = text_block_para(b, c.index);
  TextLayout* t = text_block_lines(b, i);
  const BlockPara& q = b->paras[i];
  if (!t->lines.len) return {q.start + q.len, false};
  Caret e = text_line_end(t, text_line_at(t, {c.index - q.start, c.upstream}));
  return {q.start + e.index, e.upstream};
}

Caret text_block_vertical(TextBlock* b, Caret c, f32 x, f32 dy) {
  Rect r = text_block_caret(b, c);
  f32 y = (r.y0 + r.y1) * 0.5f + dy;
  if (y < 0) return {0, false};
  if (y >= b->height) return {b->size, false};
  return text_block_hit(b, {x, y});
}

bool text_block_rtl(TextBlock* b, u32 index) {
  if (!b->paras.len) return false;
  return text_rtl(text_block_lines(b, text_block_para(b, index)));
}

bool text_block_draw(TextBlock* b, gpu::DrawList* dl, GlyphAtlas* atlas, gpu::Texture texture, const TextDraw& d) {
  if (!b->paras.len) return !atlas->redraw;
  f32 y0 = d.clip.y0 - d.origin.y, y1 = d.clip.y1 - d.origin.y;
  u32 first = 0, end = 0;
  if (y0 < y1 && d.clip.x0 < d.clip.x1 && __builtin_isfinite(d.origin.x) && __builtin_isfinite(d.origin.y)) {
    first = text_block_para_at_y(b, max(0.0f, y0));
    end = text_block_para_at_y(b, y1);
    if (b->paras[end].top < y1) end++;
    if (first < end && b->paras[first].top + b->paras[first].height <= y0) first++;
    end = max(first, end);
  }
  tbk::MovingWindow window(b, first, end, atlas->paint_frame);
  bool ok = true;
  TextSpan local[4];
  for (u32 i = first; i < end; i++) {
    const BlockPara& q = b->paras[i];
    if (q.top + q.height <= y0 || !q.len) continue;
    TextLayout* t = text_block_lines(b, i);
    TextDraw pd = d;
    pd.run_base += q.start;
    if (pd.color_runs.len) {
      usize lo = tbk::first_run(pd.color_runs, pd.run_base);
      if (lo == pd.color_runs.len || pd.color_runs[lo].from >= pd.run_base + q.len) pd.color_runs = {};
      else pd.color_runs = {pd.color_runs.data + lo, pd.color_runs.len - lo};
    }
    pd.origin.y += q.top;
    u32 n = 0;
    for (const TextSpan& sp : d.spans) {
      u32 f = max(sp.from, q.start), e = min(sp.to, q.start + q.len);
      if (e > f && n < IW_COUNT(local)) local[n++] = {f - q.start, e - q.start, sp.color};
    }
    pd.spans = {local, n};
    if (!ui::positioned_cache(t) && !n && !pd.color_runs.len && !atlas->redraw && t->line_height > 0) window.reuse(t);
    ok &= text_draw(t, dl, atlas, texture, pd);
  }
  return ok;
}

usize text_block_bytes(const TextBlock* b) {
  usize n = sizeof(TextBlock) + (usize)b->paras.cap * sizeof(BlockPara) + (usize)b->spare.cap * sizeof(TextLayout*);
  for (const BlockPara& q : b->paras) n += text_layout_bytes(q.layout);
  for (const TextLayout* t : b->spare) n += text_layout_bytes(t);
  return n;
}

}  // namespace iw::text
