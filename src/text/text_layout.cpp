#include "text/label_store.h"
#include "text/positioned_glyph_cache.h"
#include "text/label_recycler_internal.h"
#include "base/hash.h"
#include "text/native_shape_internal.h"

#include "text/bidi.h"

namespace iw::ui {
struct TextLayout::BidiData {
  Array<u8> levels;
  Array<text::TextRun> runs;
};
// One block: the ranges after the header, sorted, nonoverlapping, each with a nonzero
// text::detail::run_font (touching ranges with equal fonts merged).
struct TextLayout::FontRuns {
  struct Run {
    u32 from, to, font;
  };
  u32 len, cap;
  Run* data() { return (Run*)(this + 1); }
  const Run* data() const { return (const Run*)(this + 1); }
};
}  // namespace iw::ui

namespace iw::text {

namespace {
namespace tlx {

thread_local TextWork g_work;  // text_work()

// Per-thread buffers: a shaping builds in the first four (their capacity kept) before pack()
// copies the result into the layout's block (or keep_own into an edited layout's buffers);
// text_layout_splice's new glyphs and segments.
struct Scratch {
  Array<TextChar> chars;
  Array<Glyph> glyphs;
  Array<FaceRef> faces;
  Array<TextSegment> segments;
  Array<Glyph> spliced;
  Array<TextSegment> spliced_segments;
  Array<FaceRef> span_faces;  // the face table of a span shaped in a run's font
};
thread_local Scratch g_scratch;
constexpr u32 kKeepScratch = 4096;  // elements a buffer keeps between shapings

constexpr u16 kEllipsisGlyphBytes = 3 * sizeof(Glyph);
static_assert(kEllipsisGlyphBytes % alignof(FaceRef) == 0);
FaceRef* ellipsis_face(const TextLayout* t) {
  return t->ellipsis_bytes > kEllipsisGlyphBytes ? (FaceRef*)(t->ellipsis + 3) : nullptr;
}

template <class T>
void detach(Array<T>& a) {
  a.data = nullptr;
  a.len = a.cap = 0;
}

void forget_run(TextLayout* t) {
  if (t->run_slot < 64) {
    auto& slot = t->label_store->runs[t->run_slot];
    if (slot == t) slot = nullptr;
    t->run_slot = 64;
  }
}

void free_block(TextLayout* t) {
  if (!t->block) return;
  if (t->label_store && !t->label_block_on_heap) {
    t->label_store->pool.release(t->block, t->block_size);
    // The store keeps freed slabs. Don't strand an exact-size slot for each subsequent edit.
    t->label_block_on_heap = true;
  } else heap_free(t->block);
  t->block = nullptr;
  t->block_size = 0;
}

void reserve_block(TextLayout* t, usize n) {
  if (n <= t->block_size) return;
  usize prev = t->block_size;
  free_block(t);
  if (t->label_store) {
    constexpr usize limit = label_internal::LabelStore::kMaxBlock;
    if (n > limit) t->label_block_on_heap = true;
    else if (t->label_block_on_heap) n = max(n, min(limit, prev + prev / 2));
  }
  t->block = (u8*)(t->label_store && !t->label_block_on_heap ? t->label_store->pool.alloc(n) : heap_alloc(n));
  t->block_size = n;
}

// Drops the shaping's arrays: the block (kept for the next shaping with keep_block), or the
// buffers of an edited layout.
void release_shaping(TextLayout* t, bool keep_block = false) {
  forget_run(t);
  if (FaceRef* face = ellipsis_face(t)) *face = {};
  heap_delete(t->bidi);
  t->bidi = nullptr;
  t->uniform_level = t->para_level = 0;
  if (t->block) {
    detach(t->chars);
    detach(t->glyphs);
    detach(t->faces);
    detach(t->segments);
    if (keep_block) return;
    free_block(t);
  } else {
    t->chars.release();
    t->glyphs.release();
    t->faces.release();
    t->segments.release();
  }
}

template <class T>
void trim_scratch(Array<T>& buffer) {
  if (buffer.cap > kKeepScratch) buffer.release();
}

template <class T>
usize block_bytes(const Array<T>& a) {
  return align_up((usize)a.len * sizeof(T), 8);
}

// Copies a (a borrowed scratch buffer) to p, gives the buffer back and points a at the copy.
template <class T>
u8* place(Array<T>& a, Array<T>& buffer, u8* p) {
  u32 n = a.len;
  if (n) memcpy((void*)p, (const void*)a.data, (usize)n * sizeof(T));
  a.clear();
  buffer = move(a);
  trim_scratch(buffer);
  a.data = (T*)p;
  a.len = a.cap = n;
  return p + align_up((usize)n * sizeof(T), 8);
}

// The shaping built in the scratch buffers to one block: exact size, or the previous shaping's
// block when it is large enough (a label whose text changes allocates nothing).
void pack(TextLayout* t) {
  Scratch& sc = g_scratch;
  usize n = block_bytes(t->faces) + block_bytes(t->glyphs) + block_bytes(t->chars) + block_bytes(t->segments);
  reserve_block(t, n);
  u8* p = t->block;
  p = place(t->faces, sc.faces, p);  // pointers first
  p = place(t->glyphs, sc.glyphs, p);
  p = place(t->chars, sc.chars, p);
  place(t->segments, sc.segments, p);
}

template <class T>
void own(Array<T>& a) {
  Array<T> c;
  c.reserve(a.len);
  c.append(a.data, a.len);
  detach(a);
  a = move(c);
}

// Before an edit changes the arrays: buffers of their own instead of the block.
void unpack(TextLayout* t) {
  if (!t->block) return;
  forget_run(t);
  own(t->chars);
  own(t->glyphs);
  own(t->faces);
  own(t->segments);
  free_block(t);
}

// An edited layout's buffers, set aside while a full shaping builds in the scratch buffers.
struct OwnBuffers {
  Array<TextChar> chars;
  Array<Glyph> glyphs;
  Array<FaceRef> faces;
  Array<TextSegment> segments;
};

// Copies a (a borrowed scratch buffer) to own, gives the buffer back and makes own the layout's
// array. Own is dropped first when it holds over kKeepScratch elements and over twice what it
// needs: once a long paste is deleted, the next full shaping does not keep its capacity.
template <class T>
void adopt(Array<T>& a, Array<T>& buffer, Array<T>& own) {
  if (own.cap > kKeepScratch && own.cap / 2 > a.len) own.release();
  own.clear();
  own.append(a.data, a.len);
  a.clear();
  buffer = move(a);
  trim_scratch(buffer);
  a = move(own);
}

// The shaping built in the scratch buffers to an edited layout's own buffers instead of a block:
// its next edit splices them again, so a field cleared to its placeholder (shaped whole) and typed
// in again allocates nothing once they fit.
void keep_own(TextLayout* t, OwnBuffers* own) {
  Scratch& sc = g_scratch;
  adopt(t->faces, sc.faces, own->faces);
  adopt(t->glyphs, sc.glyphs, own->glyphs);
  adopt(t->chars, sc.chars, own->chars);
  adopt(t->segments, sc.segments, own->segments);
}

using ui::WhiteSpace;

using detail::kFitEpsilon;
constexpr u32 kNone = 0xFFFFFFFF;

bool collapses(WhiteSpace w) { return w == WhiteSpace::Normal || w == WhiteSpace::NoWrap || w == WhiteSpace::PreLine; }
bool keeps_newlines(WhiteSpace w) { return w != WhiteSpace::Normal && w != WhiteSpace::NoWrap; }
bool wraps(WhiteSpace w) { return w != WhiteSpace::NoWrap && w != WhiteSpace::Pre; }

bool same_shaping(const TextParams& a, const TextParams& b) {
  return a.family == b.family && a.weight == b.weight && a.italic == b.italic && a.tabular_nums == b.tabular_nums &&
         a.size == b.size && a.letter_spacing == b.letter_spacing && a.transform == b.transform &&
         a.white_space == b.white_space && a.word_break == b.word_break && a.overflow_wrap == b.overflow_wrap &&
         a.direction == b.direction;
}

// The box trim and edge as one number: a Both trim (3) to the cap edge (1) is 3 | 1 << 2 = 7. Both
// fields share TextParams' byte 6, so equal numbers are one masked byte compare (testb $7), where
// the two field compares took a test, a branch, an and and a shift in every text_layout_set.
u32 box_bits(const TextParams& p) { return (u32)p.box_trim | (u32)p.box_edge << 2; }

bool same_lines(const TextParams& a, const TextParams& b) {
  return a.line_height == b.line_height && a.scale == b.scale && a.align == b.align && a.overflow == b.overflow &&
         a.line_clamp == b.line_clamp && box_bits(a) == box_bits(b);
}

FontStyle font_style(const TextParams& p) { return {(Generic)p.family, p.weight, p.italic}; }

using FontRun = TextLayout::FontRuns::Run;

// The font ranges of runs in a text of len bytes: offsets from base, clipped to [0, len).
template <class F>
void each_font_run(Slice<const ColorRun> runs, u32 base, u32 len, F f) {
  usize i = 0;
  u32 from = 0, to = 0;
  while (u32 font = detail::next_run_font(runs, &i, &from, &to)) {
    u32 a = from > base ? from - base : 0, b = to > base ? min(to - base, len) : 0;
    if (a < b) f(FontRun{a, b, font});
  }
}

void free_font_runs(TextLayout* t) {
  heap_free(t->font_runs);
  t->font_runs = nullptr;
}

// Both shape the same font ranges (or neither has any).
bool same_font_runs(const TextLayout* a, const TextLayout* b) {
  const TextLayout::FontRuns *x = a->font_runs, *y = b->font_runs;
  if (!x || !y) return x == y;
  return x->len == y->len && !memcmp(x->data(), y->data(), (usize)x->len * sizeof(FontRun));
}

// Keeps the font ranges of runs (each_font_run); true when they differ from the ones kept.
// Comparing allocates nothing.
bool set_font_runs(TextLayout* t, Slice<const ColorRun> runs, u32 base, u32 len) {
  TextLayout::FontRuns* kept = t->font_runs;
  u32 have = kept ? kept->len : 0, count = 0;
  bool same = true;
  each_font_run(runs, base, len, [&](FontRun r) {
    const FontRun* k = count < have ? kept->data() + count : nullptr;
    same = same && k && k->from == r.from && k->to == r.to && k->font == r.font;
    count++;
  });
  if (same && count == have) return false;
  if (!count) {
    free_font_runs(t);
    return true;
  }
  if (!kept || kept->cap < count) {
    u32 cap = kept ? max(count, kept->cap + kept->cap / 2) : count;
    heap_free(kept);
    kept = t->font_runs = (TextLayout::FontRuns*)heap_alloc(sizeof(TextLayout::FontRuns) + (usize)cap * sizeof(FontRun));
    kept->cap = cap;
  }
  kept->len = 0;
  each_font_run(runs, base, len, [&](FontRun r) { kept->data()[kept->len++] = r; });
  return true;
}

// CSS bolder (ColorRun kRunBolder): 400 below 350, 700 below 550, 900 below 900, else the same.
u32 bolder(u32 w) { return w < 350 ? 400 : w < 550 ? 700 : w < 900 ? 900 : w; }

// A run font (detail::run_font; 0: none) resolved against the element's style, packed the same
// way: the weight, italic, generic family and position a span shapes with. A position past Super
// (txt logs it) stays on the baseline.
u32 span_font(u32 font, const TextParams& p) {
  u32 weight = font & 1023, family = (font >> 11) & 3, position = (font >> 13) & 3;
  weight = weight == kRunBolder ? bolder(p.weight) : weight ? weight : p.weight;
  u32 italic = ((font >> 10) & 1) | (u32)p.italic;
  u32 generic = family ? family - 1 : (u32)p.family;
  if (position > (u32)RunPosition::Super) position = 0;
  return weight | italic << 10 | generic << 11 | position << 13;
}
FontStyle span_style(u32 key) { return {(Generic)((key >> 11) & 3), (u16)(key & 1023), ((key >> 10) & 1) != 0}; }

// The size (a fraction of the element's) and baseline shift (em, down) of a Sub or Super run
// (RunPosition), from the element's face f: its OS/2 subscript or superscript values when they are
// plausible (0.5 to 0.9 em, shifted at most 0.6 em), else 0.7 em lowered 0.15 em or raised 0.35 em.
// Segoe UI: 0.65 em, lowered 0.138 em or raised 0.477 em.
void script_metrics(const Font* f, u32 position, f32* scale, f32* shift) {
  bool sub = position == (u32)RunPosition::Sub;
  *scale = 0.7f;
  *shift = sub ? 0.15f : -0.35f;
  if (!f || !f->upem) return;
  f32 em = (f32)f->upem;
  f32 size = (f32)(sub ? f->subscript_size : f->superscript_size) / em;
  f32 offset = (f32)(sub ? f->subscript_offset : f->superscript_offset) / em;
  if (size >= 0.5f && size <= 0.9f && offset > 0 && offset <= 0.6f) {
    *scale = size;
    *shift = sub ? offset : -offset;
  }
}

// text-transform state: capitalize titlecases the first letter of each word.
struct Transform {
  bool word_start = true;
  GraphemeState source;
  bool any_bidi = false;
};

IW_INLINE bool bidi_char(u32 cp) { return cp >= 0x590 && bidi_class_is_rtl_or_explicit(char_bidi_class(cp)); }

void push(TextLayout* t, u32 cp, u32 src, u8 flags, Transform* tr) {
  u32 out[3] = {cp, 0, 0};
  u32 n = 1;
  switch (t->params.transform) {
    case ui::TextTransform::Uppercase: n = char_to_upper(cp, out); break;
    case ui::TextTransform::Lowercase: n = char_to_lower(cp, out); break;
    case ui::TextTransform::Capitalize: {
      bool letter = char_is_letter(cp);
      if (tr->word_start && letter) n = char_to_title(cp, out);
      // Words continue through letters, digits, marks and apostrophes.
      LineBreak lb = char_line_break(cp);
      tr->word_start = !(letter || lb == LineBreak::NU || lb == LineBreak::CM || cp == '\'' || cp == 0x2019);
      break;
    }
    case ui::TextTransform::None: break;
  }
  bool cluster = t->params.transform != ui::TextTransform::None && grapheme_step(&tr->source, cp);
  for (u32 k = 0; k < n; k++) {
    // The direct printable ASCII and space paths cannot introduce RTL. Check the actual
    // transformed outputs here instead of testing every character in the break loop.
    if (!tr->any_bidi && bidi_char(out[k])) tr->any_bidi = true;
    t->chars.push({out[k], src, (u8)(flags | (!k && cluster ? CharCluster : 0))});
  }
}

bool forced_break(u32 cp) { return cp == 0x85 || cp == 0x2028 || cp == 0x2029; }

u8 break_before(bool first, bool wrap, bool break_spaces, u8 flags, u8 prev_flags, u32 prev_cp, BreakKind k) {
  if (first) return 0;
  if (prev_flags & CharNewline) return CharHardBreak;
  return wrap && (flags & CharCluster) && (k == BreakKind::Allowed || (break_spaces && prev_cp == ' ')) ? CharBreak : 0;
}

// With a transform the cluster starts already came from the source; otherwise mark them on
// the emitted characters. Select once per text, not at every character of ordinary prose.
template<bool SourceClusters>
void mark_breaks(TextLayout* t) {
  const TextParams& p = t->params;
  LineBreaker lb;
  linebreak_init(&lb, (WordBreakMode)p.word_break);
  GraphemeState gs;
  bool wrap = wraps(p.white_space), break_spaces = p.white_space == WhiteSpace::BreakSpaces;
  for (u32 i = 0; i < t->chars.len; i++) {
    TextChar& c = t->chars[i];
    if constexpr (!SourceClusters)
      if (grapheme_step(&gs, c.cp)) c.flags |= CharCluster;
    BreakKind k = linebreak_step(&lb, c.cp);
    if (i) c.flags |= break_before(false, wrap, break_spaces, c.flags, t->chars[i - 1].flags, t->chars[i - 1].cp, k);
    if (c.cp == ' ' || c.cp == 0xA0 || (c.cp >= 0x1100 && char_is_wide(c.cp) && char_line_break(c.cp) == LineBreak::ID))
      c.flags |= CharJustify;
  }
}

// White-space processing (CSS Text 3 phase I) and text-transform: t->text to t->chars.
bool build_chars(TextLayout* t) {
  const TextParams& p = t->params;
  Str s = t->text.str();
  t->chars.clear();
  t->chars.reserve((u32)s.len());
  bool collapse = collapses(p.white_space), newlines = keeps_newlines(p.white_space);
  bool pending = false, line_start = true;
  u32 pending_src = 0;
  Transform tr;
  bool plain = p.transform == ui::TextTransform::None;
  for (usize i = 0; i < s.len();) {
    u8 b = (u8)s.ptr[i];
    if (b - 0x21u < 0x5Eu && plain) {  // printable ASCII other than space: kept as is
      if (pending) {
        t->chars.push({' ', pending_src, CharSpace});
        pending = false;
      }
      t->chars.push({b, (u32)i++, 0});
      line_start = false;
      continue;
    }
    u32 cp, src = (u32)i;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    bool segment_break = cp == '\n' || cp == '\r';
    if (cp == '\r' && i < s.len() && s[i] == '\n') i++;  // CR LF: one break
    if (segment_break) cp = '\n';
    bool forced = forced_break(cp);
    if (collapse) {
      if (cp == ' ' || cp == '\t' || (segment_break && !newlines)) {  // collapsible white space
        if (!pending && !line_start) {
          pending = true;
          pending_src = src;
        }
        continue;
      }
      if (segment_break || forced) {  // pre-line: a forced break, the spaces before it removed
        pending = false;
        push(t, cp, src, CharNewline, &tr);
        line_start = true;
        continue;
      }
      if (pending) {
        push(t, ' ', pending_src, CharSpace, &tr);
        pending = false;
      }
      push(t, cp, src, 0, &tr);
      line_start = false;
    } else {
      u8 flags = 0;
      if (segment_break || forced) flags = CharNewline;
      else if ((cp == ' ' || cp == '\t') && p.white_space == WhiteSpace::PreWrap) flags = CharSpace;  // hangs at a wrap
      push(t, cp, src, flags, &tr);
    }
  }
  if (plain) mark_breaks<false>(t);
  else mark_breaks<true>(t);
  return tr.any_bidi;
}

u32 cluster_glyph_end(const TextLayout* t, u32 g, u32 limit) {
  const Glyph& first = t->glyphs[g];
  u32 end = g + 1;
  if (first.flags & native_shape::kNative)
    while (end < limit && t->glyphs[end].ch == first.ch) end++;
  return end;
}

bool native_tail(const Glyph* glyphs, u32 g) {
  return (glyphs[g].flags & native_shape::kNative) && g && glyphs[g - 1].ch == glyphs[g].ch;
}

bool native_tail(const TextLayout* t, u32 g) {
  return native_tail(t->glyphs.data, g);
}

// Segments of glyphs [g0, g1) passed to emit: g0 starts a segment (the text's start or a break
// opportunity), g1 ends one (the text's end or a break opportunity).
template<class Emit> void segments_of(TextLayout* t, u32 g0, u32 g1, Emit emit) {
  const Glyph* glyphs = t->glyphs.data;
  const TextChar* chars = t->chars.data;
  bool any_tab = false;
  TextSegment seg = {};
  for (u32 g = g0; g < g1; g++) {
    const Glyph& gl = glyphs[g];
    u8 f = chars[gl.ch].flags;
    if (g > g0 && (f & (CharBreak | CharHardBreak)) && !native_tail(glyphs, g)) {
      seg.glyph_end = g;
      seg.hard = (f & CharHardBreak) != 0;
      emit(seg);
      seg = {};
    }
    if (IW_UNLIKELY(gl.flags & GlyphTab)) seg.tab = any_tab = true;
    if (f & (CharSpace | CharNewline)) {
      seg.trailing += gl.advance;
    } else {
      seg.width += seg.trailing + gl.advance;  // spaces followed by content are inner spaces
      seg.trailing = 0;
    }
  }
  if (any_tab) t->has_tabs = true;
  if (g1 > g0) {
    seg.glyph_end = g1;
    seg.hard = g1 < t->glyphs.len && (chars[glyphs[g1].ch].flags & CharHardBreak);
    emit(seg);
  }
}

// Glyphs to segments (content, then hanging spaces) between break opportunities.
void build_segments(TextLayout* t) {
  t->segments.clear();
  t->has_tabs = false;
  const Glyph* glyphs = t->glyphs.data;
  const TextChar* chars = t->chars.data;
  u32 n = t->glyphs.len;
  u32 count = n ? 1 : 0;
  for (u32 g = 1; g < n; g++)
    count += (chars[glyphs[g].ch].flags & (CharBreak | CharHardBreak)) && !native_tail(glyphs, g);
  static_assert(__is_trivially_constructible(TextSegment) && __is_trivially_assignable(TextSegment&, const TextSegment&),
                "nontrivial TextSegment: construct each push_uninit slot with IW_NEW");
  t->segments.reserve(count);  // exact total: avoid geometric growth past pack's scratch retention limit
  TextSegment* out = t->segments.push_uninit(count);
  segments_of(t, 0, n, [&](const TextSegment& seg) { *out++ = seg; });
}

// P1: reset at each preserved paragraph separator. U+2028 breaks a line, not a paragraph.
const u8* resolve_bidi(TextLayout* t, bool any) {
  u32 n = t->chars.len;
  Direction dir = t->params.direction;
  t->para_level = dir == Direction::Rtl ? 1 : 0;
  if (!n || (!any && !t->para_level)) return nullptr;
  g_work.bidi++;
  for (u32 start = 0; start < n;) {
    u32 end = start;
    int strong = -1;
    u32 first_strong = n, after_strong = start;
    while (end < n) {
      const auto& c = t->chars[end];
      if ((c.flags & CharNewline) && c.cp != 0x2028) break;
      if (strong != 2) {
        BidiClass b = char_bidi_class(c.cp);
        if (b != BidiClass::WS) {
          int side = b == BidiClass::L ? 0 : b == BidiClass::R || b == BidiClass::AL ? 1 : 2;
          if (strong < 0) first_strong = end;
          after_strong = end + 1;
          strong = strong < 0 || strong == side ? side : 2;
        }
      }
      ++end;
    }
    u32 next = end < n ? end + 1 : end;
    u8 base = dir == Direction::Rtl || (dir == Direction::Auto && strong == 1);
    // I1/I2 on uniform strong text: R/AL is level 1; L is 0 or 2.
    u8 uniform = strong == 1 ? 1 : 2 * base;
    ArenaScope scope(scratch());
    u8* levels = nullptr;
    if (strong == 2) {
      u32 count = next - start;
      auto* cls = arena_array<BidiClass>(scratch(), count);
      auto* br = arena_array<BidiBracket>(scratch(), count);
      for (u32 i = 0; i < count; ++i) {
        u32 cp = t->chars[start + i].cp;
        cls[i] = char_bidi_class(cp);
        br[i] = cls[i] == BidiClass::ON ? char_bracket(cp) : BidiBracket{};
      }
      levels = arena_array<u8>(scratch(), count);
      base = bidi_resolve(cls, br, count, dir == Direction::Auto ? kBidiAuto : base, levels);
    }
    if (!start) t->para_level = base;
    u8 prev = base;
    for (u32 i = start; i < next; ++i) {
      if (base) t->chars[i].flags |= CharRtlParagraph;
      // N1/N2: in a single strong direction, interior whitespace shares its neighbors'
      // level; leading/trailing whitespace has the embedding direction.
      u8 lv = i == end ? base : levels ? levels[i - start] : i >= first_strong && i < after_strong ? uniform : base;
      if (lv == kBidiRemoved) lv = prev;
      prev = lv;
      if (!i) t->uniform_level = lv;
      if (!t->bidi && lv != t->uniform_level) {
        t->bidi = heap_new<TextLayout::BidiData>();
        t->bidi->levels.resize(n);
        memset(t->bidi->levels.data, t->uniform_level, i);
      }
      if (t->bidi) t->bidi->levels[i] = lv;
    }
    start = next;
  }
  return t->bidi ? t->bidi->levels.data : nullptr;
}

bool hangs(const TextLayout* t, u32 g) { return t->chars[t->glyphs[g].ch].flags & (CharSpace | CharNewline); }

// Half the advance of '0' in the primary face.
f32 half_zero(const TextLayout* t) {
  const Font* f = t->faces.len ? t->faces[0].font : nullptr;
  if (!f) return 0;
  f32 k = t->params.size / (f32)f->upem;
  return (f32)font_advance(*f, font_glyph(*f, '0')) * k * 0.5f;
}

// Tab stops every 8 spaces from the line start (CSS tab-size 8); a stop closer than half a '0'
// is skipped. Advances of glyphs [g0, g1) placed at line position x: returns the content width
// (trailing hanging glyphs excluded) and writes the tab advances when write is set.
f32 place_tabs(TextLayout* t, u32 g0, u32 g1, f32 x, bool write, f32* trailing) {
  f32 stop = 8 * t->space_advance, start = x, content = x, half = -1;
  for (u32 g = g0; g < g1; g++) {
    Glyph& gl = t->glyphs[g];
    f32 a = gl.advance;
    if (gl.flags & GlyphTab) {
      if (stop > 0) {
        a = (floorf(x / stop) + 1) * stop - x;
        if (half < 0) half = half_zero(t);
        if (a < half) a += stop;
      } else {
        a = 0;
      }
      if (write) gl.advance = a;
    }
    x += a;
    if (!hangs(t, g)) content = x;
  }
  if (trailing) *trailing = x - content;
  return content - start;
}

// Greedy line filling at width avail (negative: no wrapping). Appends lines (glyph ranges, widths
// and breaks) to out when it is not null, and returns the line count. With single_width,
// only a single line matters: return 2 as soon as the text needs more than one.
u32 fill_lines(TextLayout* t, f32 avail, Array<TextLine>* out, f32* single_width = nullptr) {
  bool wrap = wraps(t->params.white_space) && avail >= 0;
  bool emergency = t->params.overflow_wrap != ui::OverflowWrap::Normal;
  f32 limit = avail + kFitEpsilon;
  u32 count = 0, line_start = 0, g0 = 0;
  f32 x = 0, pending = 0;
  bool empty = true;
  auto emit = [&](u32 end, f32 width, bool hard) {
    if (single_width) *single_width = width;
    if (out) {
      TextLine l;
      l.glyph_start = line_start;
      l.glyph_end = end;
      l.width = width;
      l.hard_break = hard;
      out->push(l);
    }
    count++;
    line_start = end;
  };
  for (const TextSegment& s : t->segments) {
#ifdef IW_TEST_LINE_SEGMENT_VISIT
    IW_TEST_LINE_SEGMENT_VISIT();
#endif
    f32 trailing = s.trailing;
    f32 w = s.tab ? place_tabs(t, g0, s.glyph_end, x + pending, out != nullptr, &trailing) : s.width;
    if (wrap && !empty && x + pending + w > limit) {
      if (single_width) return 2;
      emit(g0, x, false);
      x = pending = 0;
      empty = true;
      if (s.tab) w = place_tabs(t, g0, s.glyph_end, 0, out != nullptr, &trailing);
    }
    if (wrap && empty && w > limit && emergency) {
      // overflow-wrap: the piece does not fit an empty line, break it between grapheme clusters.
      f32 lw = 0;
      u32 piece = g0;
      for (u32 g = g0; g < s.glyph_end && !hangs(t, g);) {
        u32 end = cluster_glyph_end(t, g, s.glyph_end);
        f32 a = t->glyphs[g].advance;
        for (u32 j = g + 1; j < end; j++) a += t->glyphs[j].advance;
        if (g > piece && (t->chars[t->glyphs[g].ch].flags & CharCluster) && lw + a > limit) {
          if (single_width) return 2;
          emit(g, lw, false);
          piece = g;
          lw = 0;
        }
        lw += a;
        g = end;
      }
      w = lw;
    }
    x += pending + w;
    pending = trailing;
    empty = false;
    if (s.hard) {
      if (single_width) return 2;
      emit(s.glyph_end, x, true);
      x = pending = 0;
      empty = true;
    }
    g0 = s.glyph_end;
  }
  // A text ending in a newline: its last full line ends with a forced break, as a middle one does
  // (line 0 of "a\n" as of "a\nb"), and the empty last line follows.
  const bool newline = t->chars.len && (t->chars.last().flags & CharNewline);
  if (!empty) emit(t->glyphs.len, x, newline);
  if (newline) emit(t->glyphs.len, 0, false);
  return count;
}

// detail::shown_lines when neither counted width is this one: counts without building lines, line
// clamp applied, into the older slot (widths 300, 200 and 300 again fill twice). Out of line (a
// miss calls fill_lines anyway), so shown_lines and text_height stay small enough to inline into
// measure_text and text_block_height_at.
IW_NOINLINE u32 count_lines(TextLayout* t, f32 width) {
  u32 n = fill_lines(t, width, nullptr);
  if (t->params.line_clamp) n = min<u32>(n, t->params.line_clamp);
  u32 slot = t->count_next;
  t->count_next = !slot;
  t->count_width[slot] = width;
  t->count_lines[slot] = n;
  return n;
}

void shape_ellipsis(TextLayout* t) {
  if (t->ellipsis_count) return;
  const TextParams& p = t->params;
  ShapeParams sp = {.fonts = t->fonts, .style = font_style(p), .size = p.size, .letter_spacing = p.letter_spacing};
  Array<Glyph>& g = g_scratch.glyphs;
  g.clear();
  Array<FaceRef>& faces = g_scratch.faces;  // shaping may add a fallback face
  faces.clear();
  faces.append(t->faces.data, t->faces.len);
  ShapeChar ell = {0x2026, 0};
  shape(sp, {&ell, 1}, t->chars.len, &faces, &g);
  if (g.len != 1 || g[0].id == 0) {  // no ellipsis glyph anywhere: three periods
    g.clear();
    ShapeChar dots[3] = {{'.', 0}, {'.', 0}, {'.', 0}};
    shape(sp, {dots, 3}, t->chars.len, &faces, &g);
  }
  // Identical periods always choose the same face, even when shaped into fewer glyphs.
  bool extra = g.len && g[0].face >= t->faces.len;
  u16 bytes = (u16)(kEllipsisGlyphBytes + (extra ? sizeof(FaceRef) : 0));
  if (bytes > t->ellipsis_bytes) {
    t->ellipsis = (Glyph*)heap_realloc(t->ellipsis, bytes);
    t->ellipsis_bytes = bytes;
  }
  FaceRef* stored = ellipsis_face(t);
  if (stored) IW_NEW(stored) FaceRef(g.len ? faces[g[0].face] : FaceRef{});
  faces.clear();
  t->ellipsis_count = (u16)min(g.len, 3u);
  t->ellipsis_width = 0;
  for (u32 i = 0; i < t->ellipsis_count; i++) {
    t->ellipsis[i] = g[i];
    if (stored) t->ellipsis[i].face = 0;
    t->ellipsis_width += g[i].advance;
  }
  g.clear();
}

// Replaces the end of a line by an ellipsis so the line fits avail (whole grapheme clusters are
// kept). A clamped last line keeps all its content when the ellipsis fits after it.
void truncate(TextLayout* t, TextLine& l, f32 avail, bool clamped) {
  shape_ellipsis(t);
  if (clamped && l.width + t->ellipsis_width <= avail + kFitEpsilon) {
    l.ellipsis_at = l.content_end;
    l.width += t->ellipsis_width;
    return;
  }
  f32 room = avail - t->ellipsis_width + kFitEpsilon, x = 0;
  u32 cut = l.glyph_start;
  for (u32 g = l.glyph_start; g < l.content_end;) {
    u32 end = g + 1;  // the cluster: a glyph and the glyphs continuing it (marks)
    f32 w = t->glyphs[g].advance;
    while (end < l.content_end && (!(t->chars[t->glyphs[end].ch].flags & CharCluster) || native_tail(t, end)))
      w += t->glyphs[end++].advance;
    if (x + w > room) break;
    x += w;
    cut = g = end;
  }
  l.ellipsis_at = cut;
  l.width = x + t->ellipsis_width;
}

bool justifies(const TextLayout* t, const TextLine& l, u32 g) {
  return l.justify != 0 && g + 1 < l.content_end && (t->chars[t->glyphs[g].ch].flags & CharJustify);
}

f32 advance(const TextLayout* t, const TextLine& l, u32 g) {
  return t->glyphs[g].advance + (justifies(t, l, g) ? l.justify : 0);
}

f32 line_x(ui::TextAlign align, f32 free, bool rtl) {
  if (free <= 0) return 0;
  if (align == ui::TextAlign::Center) return free * 0.5f;
  if (align == ui::TextAlign::Start || align == ui::TextAlign::Justify) return rtl ? free : 0;
  return align == ui::TextAlign::Right || (align == ui::TextAlign::End && !rtl) ? free : 0;
}

u32 content_end(const TextLayout* t, u32 start, u32 end) {
  while (end > start && hangs(t, end - 1)) --end;
  return end;
}

// Rule L1 from what text layout keeps: the class of a glyph's first character.
IW_INLINE BidiClass glyph_class(const TextLayout* t, u32 g) { return char_bidi_class(t->chars[t->glyphs[g].ch].cp); }
// Whitespace that rule L1 moves to the paragraph level before a separator or the line end
// (whitespace, isolate controls, and the characters rule X9 removed).
IW_INLINE bool l1_space(BidiClass c) { return c == BidiClass::WS || c == BidiClass::BN || c >= BidiClass::LRE; }

// The runs of a line of bidirectional text (rules L1 and L2): its glyphs in runs of one level, in
// visual order, placed from the line's x. The hanging glyphs (trailing spaces, the break) go to the
// end side, so in a right to left paragraph they hang left of x; the ellipsis of a truncated line
// is drawn at the end side too (text_draw). A line all at level 0 gets no runs.
void build_runs(TextLayout* t, TextLine& l) {
  u32 gs = l.glyph_start, ge = l.ellipsis_at != kNone ? l.ellipsis_at : l.glyph_end;
  if (ge <= gs) return;
  if (!t->bidi && (t->uniform_level == l.para_level ||
      (!t->has_tabs && !(t->glyphs[ge - 1].flags & GlyphNewline) && !l1_space(glyph_class(t, ge - 1))))) {
    l.run_level = t->uniform_level;
    l.run_end = l.run_level != 0;
    return;
  }
  ArenaScope scope(scratch());
  Arena& a = scratch();
  u32 n = ge - gs;
  u8 para = l.para_level;
  u8* lv = arena_array<u8>(a, n);
  for (u32 g = gs; g < ge; g++) lv[g - gs] = text_level(t, t->glyphs[g].ch);
  auto trailing = [&](u32 end) {  // whitespace before glyph `end` to the paragraph level
    for (u32 g = end; g > gs && l1_space(glyph_class(t, g - 1)); g--) lv[g - 1 - gs] = para;
  };
  for (u32 g = gs; g < ge; g++) {
    if (!(t->glyphs[g].flags & (GlyphTab | GlyphNewline))) continue;  // segment and paragraph separators
    lv[g - gs] = para;
    trailing(g);
  }
  trailing(ge);
  u32 nr = 0;
  u32* start = arena_array<u32>(a, n + 1);
  u8* rl = arena_array<u8>(a, n);
  for (u32 k = 0; k < n; k++) {
    if (k > 0 && lv[k] == lv[k - 1]) continue;
    start[nr] = k;
    rl[nr++] = lv[k];
  }
  start[nr] = n;
  if (nr == 1) {
    l.run_level = rl[0];
    l.run_end = l.run_level != 0;
    return;
  }
  if (!t->bidi) t->bidi = heap_new<TextLayout::BidiData>();
  l.run_start = 1 + t->bidi->runs.len;
  u32* order = arena_array<u32>(a, nr);
  bidi_reorder_runs(rl, nr, order);
  f32 x = l.x;
  if (para & 1) {
    if (l.ellipsis_at != kNone) x += t->ellipsis_width;
    else
      for (u32 g = l.content_end; g < l.glyph_end; g++) x -= advance(t, l, g);
  }
  for (u32 k = 0; k < nr; k++) {
    u32 r = order[k];
    TextRun run;
    run.glyph_start = gs + start[r];
    run.glyph_end = gs + start[r + 1];
    run.level = rl[r];
    run.x = x;
    for (u32 g = run.glyph_start; g < run.glyph_end; g++) run.width += advance(t, l, g);
    x += run.width;
    t->bidi->runs.push(run);
  }
  l.run_end = 1 + t->bidi->runs.len;
}

// text-box-trim (ui/style.h), logical px. The edges a trim cuts to, from a baseline: text-box-edge
// text, the ascent above and the descent below (only the half-leading goes); cap, the cap height of
// the primary face above (rounded in device px like the ascent; its ascent when the face has none,
// so the box never collapses) and the baseline itself. Fallback and run faces never count: a CJK
// name in a fallback face gets the box of a Latin one.
struct BoxEdges {
  f32 over = 0, under = 0;
};
BoxEdges box_edges(const TextLayout* t) {
  const TextParams& p = t->params;
  BoxEdges e = {t->ascent, t->descent};
  if (p.box_edge == ui::TextBoxEdge::Cap) {
    f32 s = p.scale > 0 ? p.scale : 1;
    const Font* f = t->faces.len ? t->faces[0].font : nullptr;
    if (f && f->cap_height > 0 && f->upem) e.over = roundf((f32)f->cap_height * p.size * s / (f32)f->upem) / s;
    e.under = 0;
  }
  return e;
}

bool trims_start(const TextParams& p) { return p.box_trim == ui::TextBoxTrim::Start || p.box_trim == ui::TextBoxTrim::Both; }
bool trims_end(const TextParams& p) { return p.box_trim == ui::TextBoxTrim::End || p.box_trim == ui::TextBoxTrim::Both; }

// A line's baseline from the top of its line box: the floored half-leading and the primary face's
// ascent, the same for every line.
f32 line_baseline(const TextLayout* t) { return t->half_leading + t->ascent; }

// How far the lines move up under a start trim: the first line's baseline (from the top of its line
// box) less the edge above it. trim_line_starts reads the laid out first line; the paths without
// lines (first_top, detail::trimmed_lines_height) pass line_baseline. For 14px text with
// line-height 20px at scale 1.5 in a face of 23 device px ascent and 15 device px cap height
// (half-leading 1 device px): (1 + 23 - 15) / 1.5 = 6 at the cap edge.
f32 trim_start(const TextLayout* t, f32 first_baseline) {
  return trims_start(t->params) ? first_baseline - box_edges(t).over : 0;
}

// The trimmed box's height from its last shown line's top and baseline (both moved up by the start
// trim): the edge below that baseline under an end trim, else the bottom of its line box. With
// line-clamp-2 on three lines, the second line's. The example above: 6 + 4 trimmed, 10 (15 device px).
f32 trimmed_height(const TextLayout* t, f32 last_top, f32 last_baseline) {
  return trims_end(t->params) ? last_baseline + box_edges(t).under : last_top + t->line_height;
}

// The trims' entry points below (and detail::trimmed_lines_height) are out of line, and their
// callers test params.box_trim against None first (IW_UNLIKELY): untrimmed text, a list's 10,000
// labels for example, builds, measures and paints its lines without their rounding, division and
// primary face read. Their callers keep no value across them either, and where every label passes
// the whole trimmed case is out of line (paint_lines_slow; measure_trimmed in ui/runtime.cpp): a
// value kept across a call that only trimmed text makes still costs every call a saved register
// (Runtime::draw_text saved xmm8 for the line paint_lines kept across first_top).

// The first line box's top from the top of the trimmed box, for the paths without lines: -6 in the
// example above.
IW_NOINLINE f32 first_top(const TextLayout* t) { return -trim_start(t, line_baseline(t)); }

// text_caret_rect's caret top on an empty line: the half-leading, moved up with the line box (by 6
// in the example above).
IW_NOINLINE f32 trimmed_empty_top(const TextLayout* t) { return t->half_leading + first_top(t); }

// text_size's height under a trim: to its last line (0 without lines). The example above with two
// lines: 30, the second line's baseline.
IW_NOINLINE f32 trimmed_bottom(const TextLayout* t) {
  const Array<TextLine>& lines = t->lines;
  return lines.len ? trimmed_height(t, lines.last().top, lines.last().baseline) : 0;
}

// finish_lines' lines under a start trim: each line's top and baseline move up by it. The example
// above: tops 0 and 20 become -6 and 14.
IW_NOINLINE void trim_line_starts(TextLayout* t) {
  if (!t->lines.len || !trims_start(t->params)) return;
  f32 start = trim_start(t, t->lines[0].baseline);
  for (TextLine& l : t->lines) {
    l.top -= start;
    l.baseline -= start;
  }
}

// Line positions: clamp, ellipsis, alignment, justification, vertical metrics, bidi runs.
void finish_lines(TextLayout* t, f32 avail) {
  const TextParams& p = t->params;
  Array<TextLine>& lines = t->lines;
  t->total_lines = lines.len;
  bool clamped = p.line_clamp && lines.len > p.line_clamp;
  if (clamped) lines.len = p.line_clamp;
  f32 widest = 0;
  for (TextLine& l : lines) {
    l.content_end = content_end(t, l.glyph_start, l.glyph_end);
    l.char_start = l.glyph_start < t->glyphs.len ? t->glyphs[l.glyph_start].ch : t->chars.len;
    l.char_end = l.glyph_end < t->glyphs.len ? t->glyphs[l.glyph_end].ch : t->chars.len;
    widest = max(widest, l.width);
  }
  f32 box = avail >= 0 ? avail : widest;
  t->content_width = 0;
  if (t->bidi) t->bidi->runs.clear();
  for (u32 i = 0; i < lines.len; i++) {
    TextLine& l = lines[i];
    if (l.char_start < t->chars.len) l.para_level = !!(t->chars[l.char_start].flags & CharRtlParagraph);
    else if (i && t->chars.last().cp == 0x2028) l.para_level = lines[i - 1].para_level;
    else l.para_level = p.direction == Direction::Rtl;
    bool rtl = l.para_level != 0;
    ui::TextAlign align = p.align;
    if (align == ui::TextAlign::Start) align = rtl ? ui::TextAlign::Right : ui::TextAlign::Left;
    if (align == ui::TextAlign::End) align = rtl ? ui::TextAlign::Left : ui::TextAlign::Right;
    bool last = clamped ? false : i + 1 == lines.len;
    bool overflows = p.overflow == ui::TextOverflow::Ellipsis && avail >= 0 && l.width > avail + kFitEpsilon;
    if ((clamped && i + 1 == lines.len) || overflows)
      truncate(t, l, avail >= 0 ? avail : 1e30f, clamped && i + 1 == lines.len);
    f32 free = box - l.width;
    l.x = 0;
    l.justify = 0;
    if (free > 0) {
      if (align == ui::TextAlign::Center) {
        l.x = free * 0.5f;
      } else if (align == ui::TextAlign::Right) {
        l.x = free;
      } else if (align == ui::TextAlign::Justify && !last && !l.hard_break && l.ellipsis_at == kNone) {
        u32 n = 0;
        for (u32 g = l.glyph_start; g + 1 < l.content_end; g++)
          n += (t->chars[t->glyphs[g].ch].flags & CharJustify) != 0;
        if (n) l.justify = free / (f32)n;
        else if (rtl) l.x = free;
      } else if (align == ui::TextAlign::Justify && rtl) {
        l.x = free;  // lines that do not justify start at the start
      }
    } else if (rtl && free < 0) {
      l.x = free;  // an overflowing line is start aligned: it overflows on the left
    }
    l.top = (f32)i * t->line_height;
    l.baseline = l.top + t->half_leading + t->ascent;
    t->content_width = max(t->content_width, l.width + (l.justify != 0 ? free : 0));
    if (t->bidi || t->uniform_level || rtl) build_runs(t, l);
  }
  // A start trim moves the box's top down to the edge above the first line's baseline: the lines
  // move up by it (the first line box starts above the box). The end trim is text_size's.
  if (IW_UNLIKELY(p.box_trim != ui::TextBoxTrim::None)) trim_line_starts(t);
  if (t->bidi && t->bidi->runs.empty() && t->bidi->levels.empty()) {
    heap_delete(t->bidi);
    t->bidi = nullptr;
  }
}

// A face's ascent, descent and line gap at px, rounded to whole px like Chromium's font metrics.
// On macOS, Times, Helvetica and Courier move down by 15% of their height (Chromium and Safari).
template<MetricsRule rule = kPlatformMetrics>
void face_metrics(const Font& f, f32 px, f32* ascent, f32* descent, f32* gap) {
  FontMetrics m = font_metrics(f, rule);
  f32 k = px / (f32)f.upem;
  *ascent = roundf(m.ascent * k);
  *descent = roundf(m.descent * k);
  *gap = roundf(m.line_gap * k);
#if IW_OS_MACOS || defined(IW_TEST_MAC_ASCENT)
  if constexpr (rule == MetricsRule::Mac) {
    if (f.mac_ascent_adjustment)
      *ascent += floorf((*ascent + *descent) * 0.15f + 0.5f);
  }
#endif
}

// Line box metrics of the primary face. Chromium rounds them in device px (the font at its device
// size, the half-leading floored there); they are kept in logical px.
void line_metrics(TextLayout* t) {
  const TextParams& p = t->params;
  f32 s = p.scale > 0 ? p.scale : 1, a = 0, d = 0, g = 0;
  if (const Font* f = t->faces.len ? t->faces[0].font : nullptr) face_metrics(*f, p.size * s, &a, &d, &g);
  f32 lh = p.line_height > 0 ? p.line_height * s : a + d + g;
  t->ascent = a / s;
  t->descent = d / s;
  t->line_gap = g / s;
  t->line_height = lh / s;
  t->half_leading = floorf((lh - (a + d)) * 0.5f) / s;
}

// Intrinsic widths from the segments, and fresh line caches.
void finish_segments(TextLayout* t) {
  const TextParams& p = t->params;
  f32 maxc = 0, minc = 0, line = 0, pending = 0;
  u32 g0 = 0;
  for (const TextSegment& s : t->segments) {
    f32 trailing = s.trailing;
    f32 w = s.tab ? place_tabs(t, g0, s.glyph_end, line + pending, false, &trailing) : s.width;
    line += pending + w;
    pending = trailing;
    maxc = max(maxc, line);
    minc = max(minc, w);
    if (s.hard) line = pending = 0;
    g0 = s.glyph_end;
  }
  if (p.overflow_wrap == ui::OverflowWrap::Anywhere) {  // any cluster boundary may break
    minc = 0;
    f32 cluster = 0;
    for (u32 g = 0; g < t->glyphs.len; g++) {
      if ((t->chars[t->glyphs[g].ch].flags & CharCluster) && !native_tail(t, g)) cluster = 0;
      if (!hangs(t, g)) cluster += t->glyphs[g].advance;
      minc = max(minc, cluster);
    }
  }
  t->max_content = maxc;
  t->min_content = wraps(p.white_space) ? min(minc, maxc) : maxc;
  t->compact_content_end = kNone;
  t->lines_valid = false;
  t->count_width[0] = t->count_width[1] = -2;
}

// Segments between break opportunities, intrinsic widths and fresh line caches, from the glyphs.
void finish_shaping(TextLayout* t) {
  build_segments(t);
  finish_segments(t);
}

// The segment holding glyph g (the last one past the end).
u32 segment_at(const TextLayout* t, u32 g) {
  u32 lo = 0, hi = t->segments.len;  // first segment ending after g
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (t->segments[mid].glyph_end <= g) lo = mid + 1;
    else hi = mid;
  }
  return lo < t->segments.len ? lo : (t->segments.len ? t->segments.len - 1 : 0);
}

ShapeParams shape_params(const TextLayout* t) {
  const TextParams& p = t->params;
  ShapeParams sp = {.fonts = t->fonts, .style = font_style(p), .size = p.size, .letter_spacing = p.letter_spacing};
  if (p.tabular_nums) sp.features |= FeatureTnum;
  return sp;
}

template<class T>
void copy_view(Array<T>& dst, const Array<T>& src, u8* block, const u8* from) {
  dst.data = (T*)(block + ((const u8*)src.data - from));
  dst.len = dst.cap = src.len;
}

// Each label still owns its mutable glyphs (tab advances, ellipsis and edits). A cache hit
// copies the compact shaping, not the source's width-dependent lines or count cache.
void copy_run(TextLayout* t, const TextLayout* from) {
  usize n = block_bytes(from->faces) + block_bytes(from->glyphs) + block_bytes(from->chars) + block_bytes(from->segments);
  reserve_block(t, n);
  if (n) {
    memcpy(t->block, from->block, n);
    copy_view(t->faces, from->faces, t->block, from->block);
    copy_view(t->glyphs, from->glyphs, t->block, from->block);
    copy_view(t->chars, from->chars, t->block, from->block);
    copy_view(t->segments, from->segments, t->block, from->block);
  } else {
    detach(t->faces);
    detach(t->glyphs);
    detach(t->chars);
    detach(t->segments);
  }
  t->space_advance = from->space_advance;
  t->has_tabs = false;
  t->min_content = from->min_content;
  t->max_content = from->max_content;
  line_metrics(t);
  t->lines_valid = false;
  t->count_width[0] = t->count_width[1] = -2;
  t->ellipsis_count = 0;
}

// Characters [c0, c1) in span font key (span_font): the element's shape into the layout's face
// table; any other into a table of its own whose faces then join the layout's. A Sub or Super span
// shapes at its script size, its glyphs shifted off the baseline and its faces marked with the
// position, so they draw at that size.
void shape_span(TextLayout* t, ShapeParams sp, const ShapeChar* sc, u32 c0, u32 c1, u32 key, u32 element) {
  Slice<const ShapeChar> chars = {sc + c0, c1 - c0};
  if (sp.levels) sp.levels += c0;
  if (key == element) {
    shape(sp, chars, c0, &t->faces, &t->glyphs);
    return;
  }
  g_work.font_spans++;
  sp.style = span_style(key);
  u32 position = (key >> 13) & 3;
  f32 shift = 0;
  if (position) {
    f32 scale;
    script_metrics(t->faces[0].font, position, &scale, &shift);
    shift *= sp.size;
    sp.size *= scale;
  }
  Array<FaceRef>& faces = g_scratch.span_faces;
  faces.clear();
  u32 g0 = t->glyphs.len;
  shape(sp, chars, c0, &faces, &t->glyphs);
  u8 map[256];
  for (u32 k = 0; k < faces.len; k++) {
    faces[k].position = (u8)position;
    u32 at = 0;
    while (at < t->faces.len && t->faces[at] != faces[k]) at++;
    if (at == t->faces.len) {
      if (at < 255) t->faces.push(faces[k]);
      else at = 255;  // no room
    }
    map[k] = (u8)at;
  }
  for (u32 g = g0; g < t->glyphs.len; g++) {
    Glyph& gl = t->glyphs[g];
    gl.face = map[gl.face];
    if (gl.face == 255) {  // the element's face, as shape() does past 255 faces
      gl.face = 0;
      if (!(gl.flags & GlyphInvisible) && t->faces[0].font) gl.id = font_glyph(*t->faces[0].font, t->chars[gl.ch].cp);
    }
    glyph_offset_add(gl, 0, shift);
  }
}

// Text with font runs, span by span: maximal ranges of characters with one span font, a grapheme
// cluster taking the font of its first character. Each span shapes on its own (no ligature or
// kerning across its edges) after the script of the text before it, so scripts, levels and break
// opportunities stay those of the whole text. The element's face stays faces[0]: line metrics,
// tab stops and the ellipsis use it.
void shape_spans(TextLayout* t, const ShapeParams& sp, const ShapeChar* sc) {
  const TextParams& p = t->params;
  const FontRun* runs = t->font_runs->data();
  u32 count = t->font_runs->len, r = 0, n = t->chars.len;
  u32 element = span_font(0, p);
  auto key_at = [&](u32 src) {
    while (r < count && runs[r].to <= src) r++;
    return r < count && runs[r].from <= src ? span_font(runs[r].font, p) : element;
  };
  t->faces.push(fonts_match(t->fonts, sp.style));
  ShapeParams span = sp;
  u32 key = n ? key_at(t->chars[0].src) : element;
  for (u32 c0 = 0; c0 < n;) {
    u32 c1 = c0 + 1, next = key;
    for (; c1 < n; c1++)
      if ((t->chars[c1].flags & CharCluster) && (next = key_at(t->chars[c1].src)) != key) break;
    shape_span(t, span, sc, c0, c1, key, element);
    if (c1 < n) {  // the script the next span starts after, as shape() carries it (Latin first)
      u32 s = span.script ? span.script : shape_char_script('a');
      for (u32 i = c0; i < c1; i++)
        if (u32 k = native_shape::item_script(t->chars[i].cp, s)) s = k;
      span.script = s;
    }
    c0 = c1;
    key = next;
  }
}

// Shaping and everything else that does not depend on the width.
void ensure_shaped(TextLayout* t) {
  if (t->shaped) return;
  IW_ZONE("text shape");
  t->shaped = true;
  const TextParams& p = t->params;
  // Built in the scratch buffers, packed into one block at the end (an edited layout's buffers
  // of its own are set aside and keep the result instead).
  OwnBuffers own;
  if (!t->block && t->faces.cap) {
    own.chars = move(t->chars);
    own.glyphs = move(t->glyphs);
    own.faces = move(t->faces);
    own.segments = move(t->segments);
  }
  release_shaping(t, true);
  u8 slot = 64;
  if (auto* store = t->label_store; store && t->text.len() <= 128) {
    u64 revision = label_internal::font_revision(t->fonts);
    if (store->font_revision != revision) {
      memset(store->runs, 0, sizeof store->runs);
      store->font_revision = revision;
    }
    u32 size_bits;
    memcpy(&size_bits, &p.size, sizeof size_bits);
    Str s = t->text.str();
    u64 seed = ((u64)size_bits << 32) | ((u64)p.weight << 16) | ((u64)p.family << 8) | p.italic;
    if (const TextLayout::FontRuns* f = t->font_runs) seed = hash_bytes(f->data(), (usize)f->len * sizeof(FontRun), seed);
    slot = (u8)(hash_bytes(s.ptr, s.len(), seed) & 63);
    TextLayout* run = store->runs[slot];
    if (run && run->fonts == t->fonts && same_shaping(run->params, p) && run->text.str() == t->text.str() &&
        same_font_runs(run, t)) {
      copy_run(t, run);
      return;
    }
  }
  t->shapes++;
  g_work.shapes++;
  Scratch& bufs = g_scratch;
  t->chars = move(bufs.chars);
  t->glyphs = move(bufs.glyphs);
  t->faces = move(bufs.faces);
  t->segments = move(bufs.segments);
  bool any_bidi = build_chars(t);
  t->glyphs.clear();
  t->faces.clear();
  ShapeParams sp = shape_params(t);
  ArenaScope scope(scratch());
  sp.levels = resolve_bidi(t, any_bidi);
  sp.uniform_level = t->uniform_level;
  ShapeChar* sc = arena_array<ShapeChar>(scratch(), max(t->chars.len, 1u));
  for (u32 i = 0; i < t->chars.len; i++) sc[i] = {t->chars[i].cp, t->chars[i].src};
  t->glyphs.reserve(t->chars.len);  // usually one glyph per character, and one face
  t->faces.reserve(1);
  if (t->font_runs) shape_spans(t, sp, sc);
  else shape(sp, {sc, t->chars.len}, 0, &t->faces, &t->glyphs);
  if (t->faces.empty()) t->faces.push(fonts_match(t->fonts, sp.style));

  line_metrics(t);
  t->space_advance = 0;
  if (const Font* f = t->faces[0].font) {
    f32 k = p.size / (f32)f->upem;
    t->space_advance = (f32)font_advance(*f, font_glyph(*f, ' ')) * k + p.letter_spacing;
  }
  build_segments(t);
  if (own.faces.data) keep_own(t, &own);
  else pack(t);
  finish_segments(t);
  t->ellipsis_count = 0;
  if (slot < 64 && t->block && !t->has_tabs && !t->bidi && !t->para_level && !t->uniform_level) {
    t->label_store->runs[slot] = t;
    t->run_slot = slot;
  }
}

// First character whose source offset is at or after index (chars.len past the end).
u32 char_from(const TextLayout* t, u32 index) {
  u32 lo = 0, hi = t->chars.len;
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (t->chars[mid].src < index) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

// First glyph whose cluster starts at or after character ch.
u32 glyph_from(const TextLayout* t, u32 ch) {
  u32 lo = 0, hi = t->glyphs.len;
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (t->glyphs[mid].ch < ch) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

constexpr u32 kSpliceReach = 256;  // characters searched for a space on each side of an edit

// Moves the elements from at on by d places (growing or shrinking the array), adjusting each one in
// the same pass: one trip through a long tail instead of a move and a fixup.
template <class T, class F>
void shift_tail(Array<T>& a, u32 at, i32 d, F adjust) {
  u32 n = a.len;
  T* p = a.data;
  if (d > 0) {
    a.resize(n + (u32)d);
    p = a.data;
    for (u32 i = n; i-- > at;) {
      T v = p[i];
      adjust(v);
      p[i + (u32)d] = v;
    }
  } else {
    for (u32 i = at; i < n; i++) {
      T v = p[i];
      adjust(v);
      p[(u32)((i32)i + d)] = v;
    }
    if (d < 0) a.resize((u32)((i32)n + d));
  }
}

// The script shaping gives the text before character c (ShapeParams::script): the script of the
// nearest character before c that determines it, 0 when none does (the start of the text).
// Fall back when the bounded scan cannot establish that script independently of earlier text.
bool script_before(const TextLayout* t, u32 c, u32* out) {
  for (u32 k = 0; k < kSpliceReach; k++) {
    if (c == 0) {
      *out = 0;
      return true;
    }
    if (u32 s = native_shape::item_script(t->chars[--c].cp, native_shape::kUnknownScript)) {
      if (s == native_shape::kUnknownScript) return false;  // ambiguous mark: use full shaping
      *out = s;
      return true;
    }
  }
  return false;
}

// text_layout_splice's incremental path; false when the edit needs a full shaping.
bool splice_shaping(TextLayout* t, u32 from, u32 to, Str text) {
  const TextParams& p = t->params;
  u32 old_len = (u32)t->text.len();
  i64 delta = (i64)text.len() - (i64)old_len;
  Array<TextChar>& ch = t->chars;
  u32 n = ch.len;
  u32 cf = char_from(t, from), ct = char_from(t, to);
  // The region: from just after the space before the edit to the space after it.
  u32 c0 = cf, c1 = ct;
  while (c0 > 0 && ch[c0 - 1].cp != ' ') {
    if (cf - c0 >= kSpliceReach) return false;
    c0--;
  }
  while (c1 < n && ch[c1].cp != ' ') {
    if (c1 - ct >= kSpliceReach) return false;
    c1++;
  }
  u32 s0 = c0 < n ? min(ch[c0].src, from) : from;
  u32 s1 = c1 < n ? ch[c1].src : old_len;
  u32 ns1 = (u32)((i64)s1 + delta);
  if (s0 > from || s1 < to || ns1 > text.len() || ns1 < s0) return false;
  // Scripts flow forward: the region is shaped after the script before it. When
  // it hands a different script on, the characters after it that take that script, up to the next
  // one with a script of its own, and that one's word, are shaped again with it.
  u32 lead = 0, old_end = 0, new_end = 0, latn = shape_char_script('a');
  if (c0 > 0 && !script_before(t, c0 - 1, &lead)) return false;
  if (!script_before(t, c1, &old_end)) return false;
  new_end = lead;
  for (u32 i = s0; i < ns1;) {
    u32 cp;
    i += utf8_decode(text.ptr + i, text.len() - i, &cp);
    if (u32 s = native_shape::item_script(cp, new_end)) new_end = s;
  }
  if ((old_end ? old_end : latn) != (new_end ? new_end : latn)) {
    u32 j = c1;
    while (j < n && j - c1 <= kSpliceReach) {
      u32 s = native_shape::item_script(ch[j].cp, native_shape::kUnknownScript);
      if (s == native_shape::kUnknownScript) return false;
      if (s) break;
      j++;
    }
    while (j < n && ch[j].cp != ' ' && j - c1 <= kSpliceReach) j++;
    if (j - c1 > kSpliceReach) return false;
    c1 = j;
    s1 = c1 < n ? ch[c1].src : old_len;
    ns1 = (u32)((i64)s1 + delta);
  }
  ArenaScope scope(scratch());
  // Its characters again, with the state machines started after the space before it: a space
  // ends every grapheme cluster and Chromium breaks after every space run, so they agree with a run
  // from the start of the text.
  TextChar* nc = arena_array<TextChar>(scratch(), ns1 - s0 + 1);
  u32 nn = 0;
  GraphemeState gs;
  LineBreaker lb;
  linebreak_init(&lb, (WordBreakMode)p.word_break);
  if (c0 > 0) {
    grapheme_step(&gs, ' ');
    linebreak_step(&lb, ' ');
  }
  bool wrap = wraps(p.white_space), break_spaces = p.white_space == WhiteSpace::BreakSpaces;
  u8 prev_flags = c0 > 0 ? ch[c0 - 1].flags : 0;
  u32 prev_cp = c0 > 0 ? ch[c0 - 1].cp : 0;
  for (u32 i = s0; i < ns1;) {
    u32 cp, src = i;
    i += utf8_decode(text.ptr + i, text.len() - i, &cp);
    bool segment_break = cp == '\n' || cp == '\r';
    if (cp == '\r' && i < text.len() && text[i] == '\n') i++;
    if (segment_break) cp = '\n';
    u8 flags = 0;
    if (segment_break || forced_break(cp)) flags = CharNewline;
    else if ((cp == ' ' || cp == '\t') && p.white_space == WhiteSpace::PreWrap) flags = CharSpace;
    if (grapheme_step(&gs, cp)) flags |= CharCluster;
    BreakKind k = linebreak_step(&lb, cp);
    bool first = c0 + nn == 0;
    flags |= break_before(first, wrap, break_spaces, flags, prev_flags, prev_cp, k);
    if (cp == ' ' || cp == 0xA0 || (cp >= 0x1100 && char_is_wide(cp) && char_line_break(cp) == LineBreak::ID))
      flags |= CharJustify;
    nc[nn++] = {cp, src, flags};
    prev_flags = flags;
    prev_cp = cp;
    if (bidi_char(cp)) return false;  // the text becomes bidirectional: shaped whole
  }
  // The space after: its flags as the run continues into it. Its break opportunity (break-spaces:
  // after a space) and a forced break before it follow the region; anything else changing (a
  // cluster joined to a prepend character) shapes it all again.
  u8 after_flags = 0;
  if (c1 < n) {
    after_flags = ch[c1].flags & (u8)~(CharCluster | CharBreak | CharHardBreak);
    if (grapheme_step(&gs, ' ')) after_flags |= CharCluster;
    BreakKind k = linebreak_step(&lb, ' ');
    bool first = c0 + nn == 0;
    after_flags |= break_before(first, wrap, break_spaces, after_flags, prev_flags, prev_cp, k);
    if ((after_flags ^ ch[c1].flags) & CharCluster) return false;
  }
  // Shapes the space before, the region and the space after (kerning against both spaces), keeping
  // the old glyph of the space after: its advance also kerns against what follows it.
  u32 base = c0 > 0 ? c0 - 1 : 0;
  ShapeChar* sc = arena_array<ShapeChar>(scratch(), nn + 2);
  u32 k = 0;
  if (c0 > 0) sc[k++] = {' ', ch[c0 - 1].src};
  for (u32 j = 0; j < nn; j++) sc[k++] = {nc[j].cp, nc[j].src};
  if (c1 < n) sc[k++] = {' ', ns1};
  unpack(t);
  Array<Glyph>& ng = g_scratch.spliced;
  ng.clear();
  ShapeParams sp = shape_params(t);
  sp.script = lead;
  shape(sp, {sc, k}, base, &t->faces, &ng);
  u32 keep = 0;
  while (keep < ng.len && ng[keep].ch < c0 + nn) keep++;
  // Glyphs: the old ones of [space before, space after) give way to the new ones.
  u32 g0 = glyph_from(t, base), g1 = glyph_from(t, c1);
  i32 dg = (i32)keep - (i32)(g1 - g0), dc = (i32)nn - (i32)(c1 - c0);
  // The segments from the one holding the space before to the one holding the space after are
  // built again (kerning against the region may change those spaces' advances).
  bool segs = t->segments.len > 0;
  u32 sa = segs ? segment_at(t, g0) : 0, sb = segs ? segment_at(t, g1) : 0;
  u32 seg_from = sa ? t->segments[sa - 1].glyph_end : 0;
  u32 seg_to = segs ? (u32)((i32)t->segments[sb].glyph_end + dg) : 0;
  shift_tail(t->glyphs, g1, dg, [dc](Glyph& g) { g.ch = (u32)((i32)g.ch + dc); });
  if (keep) memcpy((void*)(t->glyphs.data + g0), (void*)ng.data, (usize)keep * sizeof(Glyph));
  // Characters: the region's new ones, the source offsets after it shifted.
  shift_tail(ch, c1, dc, [delta](TextChar& c) { c.src = (u32)((i64)c.src + delta); });
  if (nn) memcpy((void*)(ch.data + c0), (void*)nc, (usize)nn * sizeof(TextChar));
  if (c0 + nn < ch.len) ch[c0 + nn].flags = after_flags;
  t->text.clear();
  t->text.append(text);
  if (!segs) {
    finish_shaping(t);
  } else {
    // Segments: the rebuilt ones replace [sa, sb], the ones after shift by the glyph count change.
    Array<TextSegment>& sg = t->segments;
    Array<TextSegment>& fresh = g_scratch.spliced_segments;
    fresh.clear();
    segments_of(t, seg_from, seg_to, [&](TextSegment seg) { fresh.push(seg); });
    u32 made = fresh.len, old_count = sb - sa + 1;
    i32 ds = (i32)made - (i32)old_count;
    shift_tail(sg, sb + 1, ds, [dg](TextSegment& s) { s.glyph_end = (u32)((i32)s.glyph_end + dg); });
    if (made) memcpy((void*)(sg.data + sa), (void*)fresh.data, (usize)made * sizeof(TextSegment));
    finish_segments(t);
  }
  trim_scratch(g_scratch.spliced);
  trim_scratch(g_scratch.spliced_segments);
  t->splices++;
  g_work.shapes++;  // shaping work too (around the edit)
  return true;
}

u32 src_of(const TextLayout* t, u32 ch) { return ch < t->chars.len ? t->chars[ch].src : (u32)t->text.len(); }

// The character at a source offset: the cluster start at or before it (chars.len at the end).
u32 char_at(const TextLayout* t, u32 index) {
  if (index >= t->text.len()) return t->chars.len;
  u32 lo = 0, hi = t->chars.len;  // first char with src > index
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (t->chars[mid].src <= index) lo = mid + 1;
    else hi = mid;
  }
  if (lo == 0) return 0;
  u32 c = lo - 1;
  while (c > 0 && (t->chars[c].src == t->chars[c - 1].src || !(t->chars[c].flags & CharCluster))) c--;
  return c;
}

// Visits the caret stops of a line in order as (character index, x). Grapheme clusters inside one
// glyph (ligatures) split its advance evenly. The last stop is the line end: after the trailing
// spaces, before a forced break, or at the ellipsis.
template<typename F> void line_stops(const TextLayout* t, const TextLine& l, F&& visit) {
  f32 x = l.x;
  for (u32 g = l.glyph_start; g < l.glyph_end; g++) {
    const Glyph& gl = t->glyphs[g];
    if ((gl.flags & GlyphNewline) || g >= l.ellipsis_at) {
      visit(gl.ch, x);
      return;
    }
    u32 end = cluster_glyph_end(t, g, l.glyph_end);
    u32 c0 = gl.ch, c1 = end < t->glyphs.len ? t->glyphs[end].ch : t->chars.len;
    f32 a = advance(t, l, g);
    for (u32 j = g + 1; j < end; j++) a += advance(t, l, j);
    g = end - 1;
    u32 k = 0;
    for (u32 c = c0; c < c1; c++) k += (t->chars[c].flags & CharCluster) != 0;
    for (u32 c = c0, j = 0; c < c1; c++)
      if (t->chars[c].flags & CharCluster) visit(c, x + a * (f32)j++ / (f32)k);
    x += a;
  }
  visit(l.char_end, x);
}

f32 stop_x(const TextLayout* t, const TextLine& l, u32 ch) {
  f32 best = l.x;
  bool found = false;
  line_stops(t, l, [&](u32 c, f32 x) {
    if (!found && c <= ch) best = x;
    if (c >= ch) found = true;
  });
  return best;
}

// The line showing character ch (with the affinity at soft wraps).
u32 line_of(const TextLayout* t, u32 ch, bool upstream) {
  const Array<TextLine>& lines = t->lines;
  u32 lo = 0, hi = lines.len;  // last line starting at or before ch
  while (hi - lo > 1) {
    u32 mid = (lo + hi) / 2;
    if (lines[mid].char_start <= ch) lo = mid;
    else hi = mid;
  }
  if (upstream && lo > 0 && lines[lo].char_start == ch && !lines[lo - 1].hard_break) return lo - 1;
  return lo;
}

f32 empty_caret_x(const TextLayout* t) {
  f32 box = t->width >= 0 ? t->width : 0;
  bool rtl = t->para_level & 1;
  switch (t->params.align) {
    case ui::TextAlign::Center: return box * 0.5f;
    case ui::TextAlign::Right: return box;
    case ui::TextAlign::End: return rtl ? 0 : box;
    case ui::TextAlign::Left: return 0;
    default: return rtl ? box : 0;  // start, justify
  }
}

// A grapheme cluster on a line with runs: characters [c0, c1), its box [x0, x1] and direction.
struct VisCluster {
  u32 c0, c1;
  f32 x0, x1;
  bool rtl;
};

enum class VisOrder { CaretStops, Intervals };

// The grapheme clusters of a line with runs, left to right, in scratch memory (the caller's scope).
// A glyph holding several clusters (a ligature) splits its advance evenly in its direction; glyphs
// continuing a cluster (marks) widen it.
u32 vis_clusters(const TextLayout* t, const TextLine& l, VisCluster** out, VisOrder order = VisOrder::CaretStops) {
  u32 ge = min(l.glyph_end, l.ellipsis_at);
  u32 end = ge < t->glyphs.len ? t->glyphs[ge].ch : t->chars.len;
  u32 cap = end - l.char_start;
  auto* group = arena_array<u32>(scratch(), cap);
  auto* starts = arena_array<u32>(scratch(), cap + 1);
  u32 groups = 0;
  for (u32 c = l.char_start; c < end; ++c) {
    if (!groups || (t->chars[c].flags & CharCluster)) starts[groups++] = c;
    group[c - l.char_start] = groups - 1;
  }
  starts[groups] = end;
  // Navigation visits a source grapheme once. Paint and hit testing need its actual
  // intervals: another glyph may lie between parts of the same grapheme after L2.
  auto* slots = order == VisOrder::CaretStops ? arena_array<u32>(scratch(), groups) : nullptr;
  if (slots) memset(slots, 0xFF, groups * sizeof(u32));
  VisCluster* v = arena_array<VisCluster>(scratch(), slots ? groups : cap + (ge - l.glyph_start));
  u32 n = 0;
  for (u32 r = l.run_start; r < l.run_end; r++) {
    TextRun run = text_visual_run(t, l, r);
    bool rtl = run.level & 1;
    f32 pen = run.x;
    for (u32 k = 0; k < run.glyph_end - run.glyph_start; ++k) {
      u32 g = rtl ? run.glyph_end - 1 - k : run.glyph_start + k;
      f32 a = advance(t, l, g);
      u32 c0 = t->glyphs[g].ch, c1 = g + 1 < t->glyphs.len ? t->glyphs[g + 1].ch : t->chars.len;
      u32 lo = group[c0 - l.char_start], hi = group[max(c0 + 1, c1) - 1 - l.char_start];
      u32 parts = hi + 1 - lo;
      for (u32 j = 0; j < parts; ++j) {
        u32 id = rtl ? hi - j : lo + j;
        f32 x0 = pen + a * (f32)j / (f32)parts, x1 = pen + a * (f32)(j + 1) / (f32)parts;
        u32 slot = slots ? slots[id] : n && v[n - 1].c0 == starts[id] && v[n - 1].rtl == rtl ? n - 1 : kNone;
        if (slot == kNone) {
          slot = n++;
          if (slots) slots[id] = slot;
          v[slot] = {starts[id], starts[id + 1], x0, x1, rtl};
        } else {
          // A mark, a case expansion, or a grapheme crossing a level boundary.
          v[slot].x0 = min(v[slot].x0, x0);
          v[slot].x1 = max(v[slot].x1, x1);
          if (c0 == starts[id]) v[slot].rtl = rtl;
        }
      }
      pen += a;
    }
  }
  *out = v;
  return n;
}

// The cluster a caret at character ch sticks to: the one starting at ch (downstream) or ending at
// ch (upstream), else the one on the other side; -1 when the line has neither. *right: the caret
// is on its right edge (the leading edge of a right to left cluster, the trailing edge of a left
// to right one).
i32 vis_find(const VisCluster* v, u32 n, u32 ch, bool upstream, bool* right) {
  for (u32 pass = 0; pass < 2; pass++) {
    bool up = pass == 0 ? upstream : !upstream;
    for (u32 k = 0; k < n; k++) {
      if (up ? v[k].c1 != ch : v[k].c0 != ch) continue;
      *right = up != v[k].rtl;
      return (i32)k;
    }
  }
  return -1;
}

// x of a caret at character ch on a line with runs.
f32 vis_caret_x(const TextLayout* t, const TextLine& l, u32 ch, bool upstream) {
  ArenaScope scope(scratch());
  VisCluster* v;
  u32 n = vis_clusters(t, l, &v);
  bool right = false;
  i32 k = vis_find(v, n, ch, upstream, &right);
  if (k < 0) return l.para_level ? l.x : l.x + l.width;
  return right ? v[k].x1 : v[k].x0;
}

f32 caret_x(const TextLayout* t, const TextLine& l, u32 ch, bool upstream) {
  if (l.run_end > l.run_start) return vis_caret_x(t, l, ch, upstream);
  if (l.para_level && l.ellipsis_at == l.glyph_start) return ch <= l.char_start ? l.x + l.width : l.x;
  return stop_x(t, l, ch);
}

// The caret at character ch shown on line li: upstream only where that differs from downstream on
// screen (another line, another x).
Caret vis_caret(const TextLayout* t, u32 li, u32 ch, bool up) {
  if (up && line_of(t, ch, false) == li) {
    const TextLine& l = t->lines[li];
    if (fabsf(caret_x(t, l, ch, true) - caret_x(t, l, ch, false)) < 0.01f) up = false;
  }
  return {src_of(t, ch), up};
}

// The caret nearest to x on line li, a line with runs.
Caret vis_hit(const TextLayout* t, u32 li, f32 px) {
  const TextLine& l = t->lines[li];
  ArenaScope scope(scratch());
  VisCluster* v;
  u32 n = vis_clusters(t, l, &v, VisOrder::Intervals);
  if (!n) return {src_of(t, l.char_start), false};
  u32 best = 0;
  f32 best_d = 1e30f;
  for (u32 k = 0; k < n; k++) {
    f32 d = px < v[k].x0 ? v[k].x0 - px : px > v[k].x1 ? px - v[k].x1 : 0;
    bool wider = v[k].x1 > v[k].x0 && v[best].x1 == v[best].x0;  // a tie goes to a visible cluster
    if (d < best_d || (d == best_d && wider)) {
      best_d = d;
      best = k;
    }
  }
  const VisCluster& c = v[best];
  if (t->chars[c.c0].flags & CharNewline) return {src_of(t, c.c0), false};  // before the break
  bool left = px < (c.x0 + c.x1) * 0.5f;
  bool up = left == c.rtl;  // the left half of a right to left cluster is after it
  return vis_caret(t, li, up ? c.c1 : c.c0, up);
}

// Selection rects of characters [a, b) on a line with runs: adjacent clusters merge.
void vis_selection(const TextLayout* t, const TextLine& l, u32 a, u32 b, Array<Rect>* out) {
  ArenaScope scope(scratch());
  VisCluster* v;
  u32 n = vis_clusters(t, l, &v, VisOrder::Intervals);
  bool open = false;
  Rect cur = {};
  for (u32 k = 0; k < n; k++) {
    const VisCluster& c = v[k];
    if (c.c0 >= b || c.c1 <= a) {
      if (open) out->push(cur);
      open = false;
      continue;
    }
    f32 x0 = c.x0, x1 = c.x1;
    if (t->chars[c.c0].flags & CharNewline) {  // the selected break: a space wide, at the end side
      if (l.para_level) x0 -= t->space_advance;
      else x1 += t->space_advance;
    }
    if (open && fabsf(x0 - cur.x1) < 0.01f) {
      cur.x1 = max(cur.x1, x1);
      continue;
    }
    if (open) out->push(cur);
    cur = {x0, l.top, x1, l.top + t->line_height};
    open = true;
  }
  if (open) out->push(cur);
}

}  // namespace tlx
}  // namespace

u8 text_level(const TextLayout* t, u32 ch) {
  return t->bidi && !t->bidi->levels.empty() ? t->bidi->levels[ch] : t->uniform_level;
}

TextRun text_visual_run(const TextLayout* t, const TextLine& l, u32 i) {
  if (i) return t->bidi->runs[i - 1];
  TextRun run;
  run.glyph_start = l.glyph_start;
  run.glyph_end = min(l.glyph_end, l.ellipsis_at);
  run.x = l.x;
  run.level = l.run_level;
  run.width = l.width;
  if (l.ellipsis_at != tlx::kNone) {
    run.width -= t->ellipsis_width;
    if (l.para_level) run.x += t->ellipsis_width;
  } else {
    for (u32 g = l.content_end; g < run.glyph_end; ++g) {
      f32 a = t->glyphs[g].advance;
      run.width += a;
      if (l.para_level) run.x -= a;
    }
    if (l.justify)
      for (u32 g = l.glyph_start; g < l.content_end; ++g)
        if (tlx::justifies(t, l, g)) run.width += l.justify;
  }
  return run;
}

// The trim and edge of a trimmed text, out of line: untrimmed text then pays 3 instructions for them
// in each of the 40,004 prepare_text calls of a layout_full_list_10k frame, where an inline branch
// took 5 (a load, a shift and a branch for the trim, and a copy of the edge's style byte, shared
// with italic and tabular_nums) and packing both into byte 6 took 8.
static IW_NOINLINE void trimmed_params(TextParams* p, const ui::Style& s) {
  p->box_trim = s.text_box_trim;
  p->box_edge = s.text.text_box_edge;
}

TextParams text_params(const ui::Style& s, f32 scale) {
  const ui::TextStyle& ts = s.text;
  TextParams p;
  p.family = ts.family;
  p.weight = ts.weight;
  p.italic = ts.italic;
  p.tabular_nums = ts.tabular_nums;
  p.size = ts.size;
  p.line_height = ts.line_height;
  p.letter_spacing = ts.letter_spacing;
  p.align = ts.align;
  p.transform = ts.transform;
  p.white_space = ts.white_space;
  p.word_break = ts.word_break;
  p.overflow_wrap = ts.overflow_wrap;
  p.overflow = s.text_overflow;
  p.line_clamp = s.line_clamp;
  p.direction = ts.direction;
  p.scale = scale;
  // Defaults (0) unless trimmed, as the edge only moves a trimmed box. Last, so the branch leaves the
  // 8 bytes from align to direction one vector store.
  if (IW_UNLIKELY(s.text_box_trim != ui::TextBoxTrim::None)) trimmed_params(&p, s);
  return p;
}

void text_draw_style(const ui::Style& s, TextDraw* d) {
  const ui::TextStyle& ts = s.text;
  d->color = ts.color;
  d->decorations = ts.decoration_lines;
  d->decoration_color = ts.decoration_color;
  d->decoration_thickness = ts.decoration_thickness;
  d->underline_offset = ts.underline_offset;
}

TextMetrics text_metrics(FontCollection* fonts, const TextParams& p) {
  TextMetrics m;
  FaceRef f = fonts_match(fonts ? fonts : fonts_system(), tlx::font_style(p));
  if (!f.font) return m;
  f32 s = p.scale > 0 ? p.scale : 1, a = 0, d = 0, g = 0;
  tlx::face_metrics(*f.font, p.size * s, &a, &d, &g);
  m.ascent = a / s;
  m.descent = d / s;
  m.line_gap = g / s;
  return m;
}

TextLayout* text_layout_new(FontCollection* fonts) {
  TextLayout* t = heap_new<TextLayout>();
  t->fonts = fonts ? fonts : fonts_system();
  return t;
}

void text_layout_free(TextLayout* t) {
  if (t && t->label_store) {
    auto* store = t->label_store;
    t->~TextLayout();
    store->pool.release(t, sizeof(TextLayout));
    if (store->detached && !store->pool.in_use) heap_delete(store);
  } else heap_delete(t);
}

namespace internal {
constexpr usize kSpareLabelBytes = 8 * 1024;
struct LabelRecycler::Spare {
  Spare* next;
  u64 key;
  usize bytes;
  u8* heap_block = nullptr;
  u32 block_size = 0;  // bounded by kSpareLabelBytes
  u16 ellipsis_bytes = 0;
  Glyph* ellipsis = nullptr;
  Array<char> source;
  Array<TextLine> lines;
};

void LabelRecycler::detach_buffers(TextLayout* t) {
  // The layout and slab blocks return to their store. Only ordinary heap buffers cross a close.
  const usize n = t->text.buf.cap + (usize)t->lines.cap * sizeof(TextLine) + t->ellipsis_bytes;
  if (n && n + (empty ? 0 : sizeof(Spare)) <= kSpareLabelBytes - bytes) {
    Spare* p = empty;
    if (p) empty = p->next;
    else {
      p = heap_new<Spare>();
      bytes += sizeof(Spare);
    }
    p->key = hash_of(t->text.str());
    p->bytes = n;
    if (t->block && t->label_block_on_heap && t->block_size <= kSpareLabelBytes - bytes - n) {
      tlx::release_shaping(t, true);  // remove the weak run and detach all views before moving its block
      p->heap_block = t->block;
      p->block_size = (u32)t->block_size;
      p->bytes += p->block_size;
      t->block = nullptr;
      t->block_size = 0;
    }
    p->source = move(t->text.buf);
    p->lines = move(t->lines);
    p->source.clear();
    p->lines.clear();
    p->ellipsis = t->ellipsis;
    p->ellipsis_bytes = t->ellipsis_bytes;
    if (FaceRef* face = tlx::ellipsis_face(t)) *face = {};
    t->ellipsis = nullptr;
    t->ellipsis_bytes = 0;
    p->next = first;
    first = p;
    bytes += p->bytes;
  }
}

void LabelRecycler::restore_buffers(TextLayout* t, Str text) {
  if (!first || text.len() >= kSpareLabelBytes) return;
  // Match capacities to the previous label even when siblings remount in a different
  // order. A hash collision only chooses different storage; shaping always starts fresh.
  const u64 key = hash_of(text);
  Spare** link = &first;
  while (*link && (*link)->key != key) link = &(*link)->next;
  if (!*link) link = &first;
  Spare* p = *link;
  *link = p->next;
  bytes -= p->bytes;
  if (p->heap_block) {
    if (p->key == key) {
      t->block = p->heap_block;
      t->block_size = p->block_size;
      t->label_block_on_heap = true;
    } else heap_free(p->heap_block);  // a different short label starts in the ordinary slab
    p->heap_block = nullptr;
    p->block_size = 0;
  }
  t->ellipsis = p->ellipsis;
  t->ellipsis_bytes = p->ellipsis_bytes;
  p->ellipsis = nullptr;
  t->text.buf = move(p->source);
  t->lines = move(p->lines);
  p->next = empty;
  empty = p;
}

void LabelRecycler::clear() {
  while (first) {
    Spare* p = first;
    first = p->next;
    heap_free(p->heap_block);
    heap_free(p->ellipsis);
    heap_delete(p);
  }
  while (empty) {
    Spare* p = empty;
    empty = p->next;
    heap_delete(p);
  }
  bytes = 0;
}
LabelRecycler::~LabelRecycler() { clear(); }

struct RowRecycler::Record {
  Record *newer = nullptr, *older = nullptr;  // all records (a shell: the next shell in newer)
  Record *key_newer = nullptr, *key_older = nullptr;  // the records of the same text
  u64 key = 0;
  usize bytes = 0;  // storage
  u8* heap_block = nullptr;
  u32 block_size = 0;
  u16 ellipsis_bytes = 0;
  Glyph* ellipsis = nullptr;
  Array<char> source;
  Array<TextLine> lines;
  ui::PositionedGlyphCache* glyphs = nullptr;

  template<class F> void each_buffer(F&& f) {
    f(source.data, (usize)source.cap);
    f(lines.data, (usize)lines.cap * sizeof(TextLine));
    f(ellipsis, (usize)ellipsis_bytes);
    f(heap_block, (usize)block_size);
    if (glyphs) glyphs->each_buffer(f);
  }
};

static void row_unlink(RowRecycler& rr, RowRecycler::Record* r) {
  (r->newer ? r->newer->older : rr.newest) = r->older;
  (r->older ? r->older->newer : rr.oldest) = r->newer;
  if (r->key_newer) r->key_newer->key_older = r->key_older;
  else if (r->key_older) *rr.by_key.find(r->key) = r->key_older;
  else rr.by_key.remove(r->key);
  if (r->key_older) r->key_older->key_newer = r->key_newer;
  r->newer = r->older = r->key_newer = r->key_older = nullptr;
  rr.count--;
  rr.bytes -= r->bytes;
  r->bytes = 0;
  r->each_buffer(spare_unpoison);
}

void RowRecycler::detach(TextLayout* t, u32 cap) {
  usize n = t->text.buf.cap + (usize)t->lines.cap * sizeof(TextLine) + t->ellipsis_bytes;
  if (count >= cap || n > kSpareLabelBytes) return;
  bool block = t->block && t->label_block_on_heap && t->block_size <= kSpareLabelBytes - n;
  if (block) n += t->block_size;
  ui::PositionedGlyphCache* cache = ui::positioned_cache(t);
  if (cache && cache->bytes() > kSpareLabelBytes - n) cache = nullptr;
  if (cache) n += cache->bytes();
  if (!n) return;
  Record* r = shells;
  if (r) {
    shells = r->newer;
    idle--;
  } else {
    r = heap_new<Record>();
    bytes += sizeof(Record);
  }
  r->key = hash_of(t->text.str());
  r->bytes = n;
  if (block) {
    tlx::release_shaping(t, true);  // nothing views the block once it moves
    r->heap_block = t->block;
    r->block_size = (u32)t->block_size;
    t->block = nullptr;
    t->block_size = 0;
  }
  r->source = move(t->text.buf);
  r->lines = move(t->lines);
  r->source.clear();
  r->lines.clear();
  if (FaceRef* face = tlx::ellipsis_face(t)) *face = {};
  r->ellipsis = t->ellipsis;
  r->ellipsis_bytes = t->ellipsis_bytes;
  t->ellipsis = nullptr;
  t->ellipsis_bytes = 0;
  if (cache) {
    cache->park();
    t->positioned = 0;
    r->glyphs = cache;
  }
  r->each_buffer(spare_poison);
  r->newer = nullptr;
  r->older = newest;
  (newest ? newest->newer : oldest) = r;
  newest = r;
  Record*& head = by_key.get_or_add(r->key);
  r->key_older = head;
  if (head) head->key_newer = r;
  head = r;
  count++;
  bytes += n;
}

void RowRecycler::restore(TextLayout* t, Str text) {
  if (!count) return;
  const u64 key = hash_of(text);
  Record** same = by_key.find(key);
  Record* r = same ? *same : oldest;
  row_unlink(*this, r);
  if (r->heap_block) {
    if (r->key == key) {
      t->block = r->heap_block;
      t->block_size = r->block_size;
      t->label_block_on_heap = true;
    } else heap_free(r->heap_block);  // another text starts in the ordinary slab, like a new label
    r->heap_block = nullptr;
    r->block_size = 0;
  }
  t->ellipsis = r->ellipsis;
  t->ellipsis_bytes = r->ellipsis_bytes;
  if (FaceRef* face = tlx::ellipsis_face(t)) *face = {};
  r->ellipsis = nullptr;
  r->ellipsis_bytes = 0;
  t->text.buf = move(r->source);
  t->lines = move(r->lines);
  if (r->glyphs) {
    t->positioned = (u64)(usize)r->glyphs;
    r->glyphs = nullptr;
  }
  r->newer = shells;
  shells = r;
  idle++;
}

void RowRecycler::trim(u32 cap) {
  while (count > cap) {
    Record* r = oldest;
    row_unlink(*this, r);
    heap_free(r->heap_block);
    heap_free(r->ellipsis);
    heap_delete(r->glyphs);
    heap_delete(r);
    bytes -= sizeof(Record);
  }
  while (shells && count + idle > cap) {
    Record* r = shells;
    shells = r->newer;
    idle--;
    heap_delete(r);
    bytes -= sizeof(Record);
  }
}

void RowRecycler::clear() {
  trim(0);
  by_key.release();
}

usize RowRecycler::held() const { return bytes + (usize)by_key.cap * (sizeof(u64) + sizeof(u32) + sizeof(Record*)); }

RowRecycler::~RowRecycler() { clear(); }
}  // namespace internal

TextWork text_work() { return tlx::g_work; }

bool label_internal::single_label_ink(TextLayout* t, f32 width, Rect* bounds) {
  // Tabs need their advances placed in the glyphs by the full line builder.
  // A remounted menu label can have spare capacity without any materialized geometry.
  if (t->lines.len || !t->shaped || t->has_tabs || t->bidi ||
      width + tlx::kFitEpsilon < t->max_content) return false;
  if (t->compact_content_end == tlx::kNone || t->width != width) {
    f32 w;
    if (tlx::fill_lines(t, width, nullptr, &w) != 1 || w > width + tlx::kFitEpsilon) return false;
    // A trailing L1 reset may split a uniform level into two runs.
    if (t->uniform_level != t->para_level && t->glyphs.len &&
        tlx::l1_space(tlx::glyph_class(t, t->glyphs.len - 1))) return false;
    // A compact line can move inside its box without changing the draw origin.
    ui::invalidate_positioned(t);
    t->compact_content_end = tlx::content_end(t, 0, t->glyphs.len);
    t->width = width;
    t->content_width = w;
  }
  f32 w = t->content_width;
  f32 x = tlx::line_x(t->params.align, width - w, text_rtl(t));
  *bounds = {x, 0, x + w, t->line_height};
  if (IW_UNLIKELY(t->params.box_trim != ui::TextBoxTrim::None)) {
    bounds->y0 = tlx::first_top(t);
    bounds->y1 = bounds->y0 + t->line_height;
  }
  return true;
}

// paint_lines' one line: the compact line single_label_ink proved fits, at the top of the box.
static IW_INLINE void compact_line(const TextLayout* t, f32 width, TextLine* single) {
  single->glyph_end = t->glyphs.len;
  single->content_end = t->compact_content_end;
  single->char_start = t->glyphs.len ? t->glyphs[0].ch : t->chars.len;
  single->char_end = t->chars.len;
  single->width = t->content_width;
  single->x = tlx::line_x(t->params.align, width - single->width, text_rtl(t));
  single->para_level = t->para_level;
  single->run_level = t->uniform_level;
  single->run_end = t->uniform_level && t->glyphs.len ? 1 : 0;
  single->baseline = t->half_leading + t->ascent;
}

// The rest of paint_lines, out of line: the built lines, or a trimmed compact line, still without a
// line array and moved up by the start trim (top -6 in tlx::trim_start's example).
static IW_NOINLINE Slice<const TextLine> paint_lines_slow(TextLayout* t, f32 width, TextLine* single) {
  if (t->compact_content_end == tlx::kNone || t->width != width) {
    text_layout(t, width);
    return t->lines.slice();
  }
  compact_line(t, width, single);
  single->top = tlx::first_top(t);
  single->baseline += single->top;
  return {single, 1};
}

// Runtime::draw_text inlines this at its call, so the untrimmed compact line makes no call there.
Slice<const TextLine> label_internal::paint_lines(TextLayout* t, f32 width, TextLine* single) {
  // Ink already proved this is one fitting line. A paint-only reveal needs no retained array.
  if (IW_LIKELY(t->compact_content_end != tlx::kNone && t->width == width && t->params.box_trim == ui::TextBoxTrim::None)) {
    compact_line(t, width, single);
    return {single, 1};
  }
  return paint_lines_slow(t, width, single);
}

usize text_scratch_bytes() {
  const tlx::Scratch& s = tlx::g_scratch;
  return (usize)s.chars.cap * sizeof(TextChar) + (usize)s.glyphs.cap * sizeof(Glyph) + (usize)s.faces.cap * sizeof(FaceRef) +
         (usize)s.segments.cap * sizeof(TextSegment) + (usize)s.spliced.cap * sizeof(Glyph) +
         (usize)s.spliced_segments.cap * sizeof(TextSegment) + (usize)s.span_faces.cap * sizeof(FaceRef);
}

// text_layout_set; fonts: the font runs changed.
static bool set_text(TextLayout* t, Str text, const TextParams& p, bool fonts) {
  bool same_text = t->text.str() == text;
  bool shaping = !fonts && tlx::same_shaping(t->params, p), lines = tlx::same_lines(t->params, p);
  if (same_text && shaping && lines && t->shaped) return false;
  t->compact_content_end = tlx::kNone;
  ui::invalidate_positioned(t);
  if (!same_text) {
    t->text.clear();
    t->text.append(text);
  }
  TextParams old = t->params;
  t->params = p;
  if (!same_text || !shaping || !t->shaped) {
    tlx::forget_run(t);
    t->shaped = false;
  } else {  // line level only: new line box metrics, same glyphs
    if (old.line_height != p.line_height || old.scale != p.scale) tlx::line_metrics(t);
    t->lines_valid = false;
    t->count_width[0] = t->count_width[1] = -2;
  }
  return true;
}

bool text_layout_set(TextLayout* t, Str text, const TextParams& p) {
  bool fonts = t->font_runs;
  if (fonts) tlx::free_font_runs(t);
  return set_text(t, text, p, fonts);
}

bool text_layout_set(TextLayout* t, Str text, const TextParams& p, Slice<const ColorRun> runs, u32 run_base) {
  return set_text(t, text, p, tlx::set_font_runs(t, runs, run_base, (u32)text.len()));
}

bool text_layout_splice(TextLayout* t, u32 from, u32 to, Str text, const TextParams& p) {
  using namespace tlx;
  u32 old_len = (u32)t->text.len();
  bool fast = t->shaped && same_shaping(t->params, p) && same_lines(t->params, p) && !collapses(p.white_space) &&
              p.transform == ui::TextTransform::None && from <= to && to <= old_len && text.len() + (to - from) >= old_len &&
              !t->bidi && !t->uniform_level && !t->para_level &&  // bidi text: levels can change anywhere
              !t->font_runs;                                      // the region shapes in the element's font
  if (fast && splice_shaping(t, from, to, text)) {
    ui::invalidate_positioned(t);
    return true;
  }
  return set_text(t, text, p, false);  // font runs stay at their offsets
}

f32 text_min_content(TextLayout* t) {
  tlx::ensure_shaped(t);
  return t->min_content;
}

f32 text_max_content(TextLayout* t) {
  tlx::ensure_shaped(t);
  return t->max_content;
}

u32 detail::shown_lines(TextLayout* t, f32 width) {
  tlx::ensure_shaped(t);
  if (width < 0) width = -1;  // unwrapped (any negative width)
  // Unlikely, so the counts fall through: layout asks for labels never painted, which have no lines,
  // as for the rows below the first screen of layout_full_list_10k (10,000 rows of 2 labels). Only
  // lines_valid is hinted: with the hint on the whole test, measure_text still jumped (je) to the counts.
  if (IW_UNLIKELY(t->lines_valid) && t->width == width) return t->lines.len;
  if (t->count_width[0] == width) return t->count_lines[0];
  if (t->count_width[1] == width) return t->count_lines[1];
  return tlx::count_lines(t, width);
}

f32 text_height(TextLayout* t, f32 width) { return detail::lines_height(t, detail::shown_lines(t, width)); }

IW_NOINLINE f32 detail::trimmed_lines_height(const TextLayout* t, u32 lines) {
  if (!lines) return 0;
  f32 start = tlx::trim_start(t, tlx::line_baseline(t));
  f32 top = (f32)(lines - 1) * t->line_height;
  return tlx::trimmed_height(t, top - start, top + t->half_leading + t->ascent - start);
}

void text_layout(TextLayout* t, f32 width) {
  tlx::ensure_shaped(t);
  if (t->lines_valid && t->width == width) return;
  t->compact_content_end = tlx::kNone;
  IW_ZONE("text lines");
  tlx::g_work.lines++;
  ui::invalidate_positioned(t);
  t->lines.clear();
  if (!t->lines.cap) {  // the line count when text_height counted it, else one (most texts)
    u32 n = 1;
    for (u32 i = 0; i < 2; i++)
      if (t->count_width[i] == width) n = max(n, t->count_lines[i]);
    t->lines.reserve(n);
  }
  tlx::fill_lines(t, width, &t->lines);
  t->width = width;
  tlx::finish_lines(t, width);
  t->lines_valid = true;
  t->layouts++;
}

V2 text_size(const TextLayout* t) {
  if (IW_UNLIKELY(t->params.box_trim != ui::TextBoxTrim::None)) {
    f32 h = tlx::trimmed_bottom(t);  // before the width is read: no value kept across the call
    return {t->content_width, h};
  }
  return {t->content_width, (f32)t->lines.len * t->line_height};
}

f32 text_first_baseline(const TextLayout* t) {
  // Every first line has this baseline: no line array to read, even a stale one.
  if (IW_UNLIKELY(t->params.box_trim != ui::TextBoxTrim::None)) {
    f32 top = tlx::first_top(t);  // before the baseline is read: no value kept across the call
    return tlx::line_baseline(t) + top;
  }
  return tlx::line_baseline(t);
}

f32 text_last_baseline(const TextLayout* t) { return t->lines.len ? t->lines.last().baseline : text_first_baseline(t); }

void detail::clipped_line(const TextLayout* t, u32 line, f32 left, f32 right, bool separator, Array<SourceSpan>* out) {
  auto add = [&](u32 a, u32 b) {
    if (out->len && a <= out->last().to) out->last().to = max(out->last().to, b);
    else out->push({a, b});
  };
  auto shows = [&](f32 x0, f32 x1) { return x1 > x0 && x1 > left && x0 < right; };
  f32 break_width = t->space_advance > 0 ? t->space_advance : t->line_height * 0.25f;
  if (t->lines.len && t->lines[line].run_end > t->lines[line].run_start) {
    // Runs: the clusters in visual order. What shows can be several logical runs (a clipped
    // right to left word inside left to right text), marked per character, then read in order.
    const TextLine& l = t->lines[line];
    ArenaScope scope(scratch());
    tlx::VisCluster* v;
    u32 n = tlx::vis_clusters(t, l, &v, tlx::VisOrder::Intervals);
    u32 base = l.char_start, count = l.char_end - base;
    enum : u8 { Seen = 1, Wide = 2, Shown = 4 };
    u8* mark = arena_array<u8>(scratch(), count);
    memset(mark, 0, count);
    for (u32 k = 0; k < n; ++k) {
      f32 x0 = v[k].x0, x1 = v[k].x1;
      if (t->chars[v[k].c0].flags & CharNewline) {  // a space wide, at the end side
        if (l.para_level) x0 -= break_width;
        else x1 += break_width;
      }
      u8 m = Seen | (x1 > x0 ? Wide : 0) | (shows(x0, x1) ? Shown : 0);
      for (u32 c = v[k].c0; c < min(v[k].c1, l.char_end); ++c) mark[c - base] |= m;
    }
    // A zero width cluster (a control) joins the visible characters around it.
    auto joins = [&](u8 m) { return (m & Shown) || m == Seen; };
    for (u32 c = 0; c < count;) {
      if (!(mark[c] & Shown)) {
        ++c;
        continue;
      }
      u32 end = c + 1, d = end;
      for (; d < count && joins(mark[d]); ++d)
        if (mark[d] & Shown) end = d + 1;
      add(tlx::src_of(t, base + c), tlx::src_of(t, base + end));
      c = d;
    }
    if (separator) {
      f32 x = text_caret_rect(t, {(u32)t->text.len(), false}).x0;
      u32 start = (u32)t->text.len();
      if (shows(x, x + break_width)) add(start, start + 1);
    }
    return;
  }
  bool found = false;
  u32 from = 0, to = 0;
  f32 x = tlx::empty_caret_x(t);
  auto visit = [&](u32 start, u32 end, f32 next) {
    if (end > start && shows(x, next)) {
      if (!found) from = start;
      to = end;
      found = true;
    }
    x = next;
  };
  if (t->lines.len) {
    const TextLine& l = t->lines[line];
    x = l.x;
    u32 prev = l.char_start;
    tlx::line_stops(t, l, [&](u32 ch, f32 pos) {
      u32 end = ch;
      // A stop inside a case expansion still covers the entire original source character.
      if (ch > prev)
        while (end < t->chars.len && t->chars[end].src == t->chars[ch - 1].src) ++end;
      visit(tlx::src_of(t, prev), tlx::src_of(t, end), pos);
      prev = ch;
    });
    if (l.hard_break) visit(tlx::src_of(t, prev), tlx::src_of(t, l.char_end), x + break_width);
  }
  // Unlike an in-layout hard break, the LF between paragraphs lives outside this layout.
  if (separator) {
    u32 start = (u32)t->text.len();
    visit(start, start + 1, x + break_width);
  }
  if (found) add(from, to);
}
Caret text_hit(const TextLayout* t, V2 p) {
  if (!t->lines.len) return {};
  u32 li = 0;
  if (t->line_height > 0) {
    f32 y = (p.y - t->lines[0].top) / t->line_height;
    u32 last = t->lines.len - 1;
    if (y >= (f32)last) li = last;
    else if (y > 0) li = (u32)y;
  }
  const TextLine& l = t->lines[li];
  if (l.run_end > l.run_start) return tlx::vis_hit(t, li, p.x);
  u32 best = l.char_start;
  f32 best_d = 1e30f;
  tlx::line_stops(t, l, [&](u32 c, f32 x) {
    f32 d = fabsf(x - p.x);
    if (d < best_d) {
      best_d = d;
      best = c;
    }
  });
  bool upstream = best == l.char_end && !l.hard_break && li + 1 < t->lines.len;
  return {tlx::src_of(t, best), upstream};
}

Rect text_caret_rect(const TextLayout* t, Caret c) {
  if (!t->lines.len) {
    f32 top = IW_UNLIKELY(t->params.box_trim != ui::TextBoxTrim::None) ? tlx::trimmed_empty_top(t) : t->half_leading;
    f32 x = tlx::empty_caret_x(t);
    return {x, top, x, top + t->ascent + t->descent};
  }
  u32 ch = tlx::char_at(t, c.index);
  const TextLine& l = t->lines[tlx::line_of(t, ch, c.upstream)];
  f32 x = tlx::caret_x(t, l, ch, c.upstream);
  return {x, l.baseline - t->ascent, x, l.baseline + t->descent};
}

void text_selection_rects(const TextLayout* t, u32 from, u32 to, Array<Rect>* out) {
  if (to <= from || !t->lines.len) return;
  u32 a = tlx::char_at(t, from), b = to >= t->text.len() ? t->chars.len : tlx::char_at(t, to);
  if (b <= a) return;
  for (u32 li = tlx::line_of(t, a, false); li < t->lines.len; li++) {
    const TextLine& l = t->lines[li];
    u32 end = l.hard_break ? l.char_end - 1 : l.char_end;  // the forced break character
    if (l.char_end <= a && &l != &t->lines.last()) continue;
    if (l.char_start >= b) break;
    if (l.run_end > l.run_start) {
      tlx::vis_selection(t, l, a, b, out);
      continue;
    }
    u32 s0 = max(a, l.char_start);
    if (l.ellipsis_at != tlx::kNone) {
      u32 cut = l.ellipsis_at < l.glyph_end ? t->glyphs[l.ellipsis_at].ch : l.char_end;
      if (s0 >= cut) continue;
    }
    f32 x0 = tlx::stop_x(t, l, s0), x1 = tlx::stop_x(t, l, min(b, end));
    if (b > end && l.hard_break && l.ellipsis_at == tlx::kNone) x1 += t->space_advance;  // the selected line break
    out->push({x0, l.top, max(x0, x1), l.top + t->line_height});
  }
}

u32 text_prev_caret(const TextLayout* t, u32 index) {
  u32 lo = 0, hi = t->chars.len;  // first char with src >= index
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (t->chars[mid].src < index) lo = mid + 1;
    else hi = mid;
  }
  for (u32 c = lo; c-- > 0;)
    if (t->chars[c].flags & CharCluster) return t->chars[c].src;
  return 0;
}

u32 text_next_caret(const TextLayout* t, u32 index) {
  u32 lo = 0, hi = t->chars.len;  // first char with src > index
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (t->chars[mid].src <= index) lo = mid + 1;
    else hi = mid;
  }
  for (u32 c = lo; c < t->chars.len; c++)
    if (t->chars[c].flags & CharCluster) return t->chars[c].src;
  return (u32)t->text.len();
}

u32 text_line_at(const TextLayout* t, Caret c) {
  if (!t->lines.len) return 0;
  return tlx::line_of(t, tlx::char_at(t, c.index), c.upstream);
}

Caret text_line_edge(const TextLayout* t, u32 line, bool right) {
  if (line >= t->lines.len) return {right != text_rtl(t) ? (u32)t->text.len() : 0, false};
  const TextLine& l = t->lines[line];
  ArenaScope scope(scratch());
  tlx::VisCluster* v = nullptr;
  u32 n = l.run_end > l.run_start ? tlx::vis_clusters(t, l, &v) : 0;
  if (!n) return right != !!l.para_level ? text_line_end(t, line) : text_line_start(t, line);
  // The outermost cluster on that side, a line break aside, and its outer edge.
  i32 k = right ? (i32)n - 1 : 0, step = right ? -1 : 1;
  while (k >= 0 && k < (i32)n && (t->chars[v[k].c0].flags & CharNewline)) k += step;
  if (k < 0 || k >= (i32)n) k = right ? (i32)n - 1 : 0;
  bool up = right != v[k].rtl;
  return tlx::vis_caret(t, line, up ? v[k].c1 : v[k].c0, up);
}

bool text_move_visual(const TextLayout* t, Caret c, i32 dir, Caret* out) {
  if (!t->lines.len || dir == 0) return false;
  u32 ch = tlx::char_at(t, c.index);
  u32 li = tlx::line_of(t, ch, c.upstream);
  const TextLine& l = t->lines[li];
  bool rtl = l.para_level != 0;
  if (l.run_end == l.run_start) {
    // A line all at level 0: the previous or next cluster (the caret stays at a boundary of the
    // source text), at the near edge of a bidi line it lands on.
    bool back = (dir < 0) != rtl;
    if (back ? c.index == 0 : c.index >= t->text.len()) return false;
    Caret r = {back ? text_prev_caret(t, c.index) : text_next_caret(t, c.index), false};
    u32 nl = text_line_at(t, r);
    if (nl != li && t->lines[nl].run_end > t->lines[nl].run_start) r = text_line_edge(t, nl, dir < 0);
    *out = r;
    return true;
  }
  ArenaScope scope(scratch());
  tlx::VisCluster* v;
  u32 n = tlx::vis_clusters(t, l, &v);
  bool right = false;
  i32 k = tlx::vis_find(v, n, ch, c.upstream, &right);
  i32 next = k < 0 ? -1 : dir < 0 ? (right ? k : k - 1) : (right ? k + 1 : k);
  if (next < 0 || next >= (i32)n) {
    // Past the line's edge: the line before or after in this direction's logical order, entered
    // from the side the caret moves towards.
    bool back = (dir < 0) != rtl;
    if (back ? li == 0 : li + 1 >= t->lines.len) return false;
    *out = text_line_edge(t, back ? li - 1 : li + 1, dir < 0);
    return true;
  }
  // Across that cluster: the caret on its far edge.
  const tlx::VisCluster& x = v[next];
  bool up = (dir > 0) != x.rtl;
  *out = tlx::vis_caret(t, li, up ? x.c1 : x.c0, up);
  return true;
}

Caret text_line_start(const TextLayout* t, u32 line) {
  if (line >= t->lines.len) return {};
  return {tlx::src_of(t, t->lines[line].char_start), false};
}

Caret text_line_end(const TextLayout* t, u32 line) {
  if (line >= t->lines.len) return {(u32)t->text.len(), false};
  const TextLine& l = t->lines[line];
  if (l.hard_break) return {tlx::src_of(t, l.char_end - 1), false};  // before the break character
  if (line + 1 < t->lines.len) return {tlx::src_of(t, l.char_end), true};
  return {(u32)t->text.len(), false};
}

usize text_layout_bytes(const TextLayout* t) {
  usize shaping = t->block ? t->block_size
                           : t->chars.cap * sizeof(TextChar) + t->glyphs.cap * sizeof(Glyph) + t->faces.cap * sizeof(FaceRef) +
                                 t->segments.cap * sizeof(TextSegment);
  usize bidi = t->bidi ? sizeof(*t->bidi) + t->bidi->levels.cap + t->bidi->runs.cap * sizeof(TextRun) : 0;
  usize fonts = t->font_runs ? sizeof(*t->font_runs) + t->font_runs->cap * sizeof(tlx::FontRun) : 0;
  const ui::PositionedGlyphCache* cache = ui::positioned_cache(t);
  usize positioned = cache ? cache->bytes() : 0;
  return sizeof(TextLayout) + positioned + t->text.buf.cap + shaping + t->lines.cap * sizeof(TextLine) + bidi + fonts +
         t->ellipsis_bytes;
}

static IW_INLINE void visible_lines(const TextLayout* t, Slice<const TextLine> lines, const TextDraw& d,
                                    u32* first_out, u32* last_out) {
  u32 first = 0, last = (u32)lines.len;
  if (IW_UNLIKELY(!(d.clip.y0 < d.clip.y1) || !(d.clip.x0 < d.clip.x1) || !__builtin_isfinite(d.origin.x) ||
                  !__builtin_isfinite(d.origin.y))) {
    last = 0;
  } else if (t->line_height > 0) {
    if (last == 1) {
      f32 top = d.origin.y + lines[0].top;
      if (top + t->line_height <= d.clip.y0 || top >= d.clip.y1) first = 1;
    } else if (last > 1) {
      // Line i spans [top + i * line_height, ...) from the origin, top the first line's: 0, or -6
      // under the start trim of tlx::trim_start's example. A clip from 100 to 200 px shows lines 5
      // to 9 of 40 lines of 20 px, and line 10 too under that trim (it spans 194 to 214 px). No
      // branch on the trim: one here, inlined twice, moved the TextDraw from rbp to r13 in
      // draw_lines and so slowed its one line path too (all 96 labels of a tax_text_draw frame).
      f32 y0 = (d.clip.y0 - d.origin.y - lines[0].top) / t->line_height;
      f32 y1 = (d.clip.y1 - d.origin.y - lines[0].top) / t->line_height;
      f32 n = (f32)last;
      first = y0 >= n ? last : y0 > 0 ? (u32)y0 : 0;
      last = y1 >= n ? last : y1 > 0 ? (u32)ceilf(y1) : 0;
      while (first < last && d.origin.y + lines[first].top + t->line_height <= d.clip.y0) first++;
      while (first < last && d.origin.y + lines[last - 1].top >= d.clip.y1) last--;
    }
  }
  *first_out = first;
  *last_out = last;
}

// True when any shaped face or active ellipsis fallback is a color font. Checked once per
// uncached draw so shaping and layout pay zero color-font overhead and never carry stale flags.
static IW_NOINLINE bool layout_has_color_face_slow(const TextLayout* t) {
  for (const FaceRef& f : t->faces)
    if (f.font && f.font->color) return true;
  if (t->ellipsis_count)
    if (const FaceRef* ef = tlx::ellipsis_face(t))
      if (ef->font && ef->font->color) return true;
  return false;
}

static IW_INLINE bool layout_has_color_face(const TextLayout* t) {
  if (IW_LIKELY(t->faces.len == 1 && !t->ellipsis_count)) {
    const Font* f = t->faces[0].font;
    return f && f->color != 0;
  }
  return layout_has_color_face_slow(t);
}

#if IW_DEBUG
static void assert_no_color_face(const TextLayout* t) {
  for (const FaceRef& f : t->faces) IW_ASSERT(!f.font || !f.font->color);
  if (t->ellipsis_count)
    if (const FaceRef* ef = tlx::ellipsis_face(t)) IW_ASSERT(!ef->font || !ef->font->color);
}
#endif

// Uncached monochrome text without spans, color runs or decorations (e.g. cold scroll rows before
// admission): skips recording, color-glyph checks and per-glyph batch checks.
static IW_NOINLINE bool emit_plain_mono(const TextLayout* t, Slice<const TextLine> lines, gpu::DrawList* dl,
                                        GlyphAtlas* atlas, gpu::Texture texture, const TextDraw& d) {
#if IW_DEBUG
  assert_no_color_face(t);
  for (const FaceRef& f : t->faces) IW_ASSERT(!f.position);
#endif
  f32 s = d.scale, px = t->params.size * s;
  f32 clip_x0 = d.clip.x0 * s, clip_x1 = d.clip.x1 * s;
  Color c = d.color;
  u32 lum = text_luminance_bucket(c) << 4;
  u16 clip = dl->clip;
  u32 start = dl->quads.len;
  bool bound = false;
  const FaceRef* text_faces = t->faces.data;
  for (const TextLine& l : lines) {
    f32 by = roundf((d.origin.y + l.baseline) * s);
    f32 x = d.origin.x + l.x;
    u32 end = min(l.content_end, l.ellipsis_at);
    auto draw = [&](const Glyph& gl, const FaceRef* faces) {
      if (gl.flags & GlyphInvisible) return;
      FaceRef face = faces[gl.face];
      if (!face.font) return;
      u32 sub;
      i32 ix = pen_snap((x + gl.offset_x()) * s, &sub);
      GlyphBitmap b;
      atlas_glyph(atlas, *face.font, gl.id, px, sub, &b, face.synth | lum);
      if (!b.w) return;
      f32 y = gl.dy == 0 ? by : by + roundf(gl.offset_y() * s);
      Rect r = glyph_rect(b, (f32)ix, y);
      if (IW_UNLIKELY(!bound)) {
        dl->use_gray(texture);
        bound = true;
      }
      *dl->quads.push_uninit(1) = {
          .x0 = r.x0, .y0 = r.y0, .x1 = r.x1, .y1 = r.y1,
          .u0 = b.x, .v0 = b.y, .u1 = (u16)(b.x + b.w), .v1 = (u16)(b.y + b.h),
          .color = c, .clip = clip, .kind = gpu::QuadGlyph};
    };
    const FaceRef* ellipsis_faces = text_faces;
    if (l.ellipsis_at != tlx::kNone)
      if (const FaceRef* face = tlx::ellipsis_face(t)) ellipsis_faces = face;
    if (l.run_end > l.run_start) {
      if (l.ellipsis_at != tlx::kNone) {
        f32 ex = l.para_level ? d.origin.x + l.x : d.origin.x + l.x + l.width - t->ellipsis_width;
        f32 save = x;
        x = ex;
        for (u32 i = 0; i < t->ellipsis_count; i++) {
          draw(t->ellipsis[i], ellipsis_faces);
          x += t->ellipsis[i].advance;
        }
        x = save;
      }
      for (u32 r = l.run_start; r < l.run_end; r++) {
        TextRun run = text_visual_run(t, l, r);
        x = d.origin.x + run.x;
        if (x * s > clip_x1) break;
        if ((x + run.width) * s + px < clip_x0) continue;
        bool rev = run.level & 1;
        for (u32 k = run.glyph_start; k < run.glyph_end; k++) {
          u32 g = rev ? run.glyph_end - 1 - (k - run.glyph_start) : k;
          f32 a = tlx::advance(t, l, g);
          if (g < end && (x + a) * s + px >= clip_x0 && x * s <= clip_x1) draw(t->glyphs[g], text_faces);
          x += a;
        }
      }
    } else {
      for (u32 g = l.glyph_start; g < end; g++) {
        if (x * s > clip_x1) break;
        f32 a = tlx::advance(t, l, g);
        if ((x + a) * s + px >= clip_x0) draw(t->glyphs[g], text_faces);
        x += a;
      }
      if (l.ellipsis_at != tlx::kNone) {
        for (u32 i = 0; i < t->ellipsis_count; i++) {
          const Glyph& gl = t->ellipsis[i];
          draw(gl, ellipsis_faces);
          x += gl.advance;
        }
      }
    }
  }
  u32 frame = (u32)atlas->paint_frame & ui::kProbeFrameMask;
  ui::set_positioned_probe(t, d.origin.x, dl->quads.len != start ? frame : 0);
  return !atlas->redraw;
}

template<bool Colored>
static IW_NOINLINE bool emit_text(const TextLayout* t, Slice<const TextLine> lines, gpu::DrawList* dl,
                                  GlyphAtlas* atlas, gpu::Texture texture, const TextDraw& d, bool run_lines) {
  f32 s = d.scale, px = t->params.size * s;
  f32 clip_x0 = d.clip.x0 * s, clip_x1 = d.clip.x1 * s;
  u32 lum = text_luminance_bucket(d.color) << 4;  // coverage correction for the text color
  // Decorations as Chromium draws them (TextDecorationInfo, TextDecorationOffset, DrawLineForText),
  // in device px relative to the baseline: a thickness T (auto: the font size / 10; a length:
  // rounded to whole px; at least 1) drawn max(1, (int)T) rows tall at a rounded position. The
  // underline's top is the baseline plus max(1, ceil(T / 2)) (auto offset) or the offset; the
  // overline ends on the top of the ascent; the line-through starts 2/3 of the ascent below it,
  // less T / 2. Matches Edge's rows exactly (browser_decorations). Run underlines and strikes
  // take the same rows.
  f32 rows = 0, under = 0, over = 0, through = 0;
  const Font* primary = t->faces.len ? t->faces[0].font : nullptr;
  if ((d.decorations || (Colored && run_lines)) && primary) {
    f32 k = px / (f32)primary->upem, a, unused;
    if (s == t->params.scale) a = roundf(t->ascent * s);  // the layout's device ascent
    else tlx::face_metrics(*primary, px, &a, &unused, &unused);
    f32 th = px / 10;  // auto
    if (d.decoration_thickness > 0) th = floorf(d.decoration_thickness * s + 0.5f);
    else if (d.decoration_thickness == kFromFont && primary->underline_thickness > 0)
      th = primary->underline_thickness * k;
    th = max(th, 1.0f);
    rows = floorf(th);
    if (d.underline_offset == kFromFont && primary->underline_position != 0)
      under = floorf(-(f32)primary->underline_position * k + 0.5f);
    else if (d.underline_offset != 0 && d.underline_offset != kFromFont)
      under = floorf(d.underline_offset * s + 0.5f);
    else
      under = max(1.0f, ceilf(th * 0.5f));
    over = -a - floorf(th);
    through = floorf(-a + 2 * a / 3 - th * 0.5f + 0.5f);
  }
  Color decoration = d.decoration_color.a ? d.decoration_color : d.color;
  // Faces of Sub and Super runs (FaceRef::position) draw at their script size, sized[position];
  // text without them (or run lines) keeps an instantiation of its own.
  f32 sized[3] = {px, px, px};
  bool scripts = false;
  if (t->font_runs)
    for (const FaceRef& f : t->faces) scripts |= f.position != 0;
  if (scripts) {
    f32 scale, shift;
    tlx::script_metrics(primary, (u32)RunPosition::Sub, &scale, &shift);
    sized[1] = px * scale;
    tlx::script_metrics(primary, (u32)RunPosition::Super, &scale, &shift);
    sized[2] = px * scale;
  }
  u32 run = 0;
  u32 last_src = 0;
  // The color and coverage bucket of the run last resolved (glyphs of one run reuse them).
  u32 resolved = UINT32_MAX, run_bucket = lum;
  Color run_color = d.color;
  // Run underlines and strikes, unless no run sets one (TextRuns::lines): the lines of the run
  // last resolved (bit 0 underline, bit 1 strike) and their color, its own or the decoration color.
  bool lined = Colored && run_lines && rows > 0;
  u32 run_strokes = 0;
  Color line_color = decoration;
  // The lines under way on a line: glyphs touching one in its color extend it (the pen across
  // runs, spaces and fonts, so a link underline runs on into a code span); others draw it.
  struct LineSegment {
    f32 x0, x1;  // logical px
    Color color;
  };
  LineSegment segment[2] = {};
  u32 open = 0;  // bit k: segment[k] is under way
  bool rich = scripts || lined;
  // Lines have the same height: the visible ones follow from the clip directly.
  u32 first = 0, last = (u32)lines.len;
  visible_lines(t, lines, d, &first, &last);
  // Color and selection use caller-owned data. Observe an existing run without admitting one.
  // A bypass pass must not retire geometry the plain pass actually used in the same frame.
  ui::PositionedGlyphCache* const owned = ui::positioned_cache(t);
  ui::PositionedGlyphCache* missed = nullptr;
  if ((Colored || d.spans.len) && !atlas->redraw && owned &&
      !(owned->atlas == atlas->identity && owned->used_frame == atlas->paint_frame))
    missed = owned;
  if (first >= last) {
    if constexpr (!Colored) if (!d.spans.len && !atlas->redraw) {
      ui::set_positioned_probe(t, 0, 0);
      missed = owned;
    }
    if (missed) missed->observe_miss(*atlas, 0);
    return !atlas->redraw;
  }
  ui::PositionedGlyphCache* cache = nullptr;
  bool probing = false, no_growth = false;
  u32 start = missed ? dl->quads.len : 0;
  // Zero is not a candidate. At 31-bit wrap, the next draw can start a fresh probe.
  u32 frame = (u32)atlas->paint_frame & ui::kProbeFrameMask;
  bool replay = false, alternate = false;
  if constexpr (!Colored) if (!d.spans.len && !atlas->redraw && t->line_height > 0) {
    cache = owned;
    if (cache && cache->atlas && (cache->atlas != atlas->identity || cache->epoch != atlas->epoch)) {
      cache->invalidate();
      cache->probe_frame = 0;
    }
    // Admit a new cache on consecutive paints: an edge row seen once per scroll cycle is cold.
    // Existing storage still confirms a new origin on any distinct frame, including an atlas reset.
    if (!cache || !cache->atlas || cache->x != d.origin.x) {
      // A cold probe 2^31 + 1 frames old can look consecutive and allocate early; replay is unaffected.
      ui::PositionedProbe probe = ui::positioned_probe(t);
      bool repeat = cache ? probe.frame != frame : probe.frame == ((frame - 1) & ui::kProbeFrameMask);
      if (probe.frame && repeat && probe.x == d.origin.x) {
        if (!cache) {
#ifdef IW_TEST_POSITIONED_ADMISSION
          IW_TEST_POSITIONED_ADMISSION();
#endif
          cache = heap_new<ui::PositionedGlyphCache>();
          t->positioned = (u64)(usize)cache;
        }
        cache->probe_frame = 0;
      } else {
        start = dl->quads.len;
        probing = true;
        if (cache && !cache->atlas) no_growth = true;
        else { missed = cache; cache = nullptr; }
      }
    } else if (cache->probe_frame && cache->probe_frame != frame) cache->probe_frame = 0;
  }
  auto abandon = [&] {
    cache->invalidate();  // the partial run must never replay; keep its storage
    cache = nullptr;
  };
  if (cache) {
    no_growth = no_growth || (cache->borrowed && cache->used_frame == atlas->paint_frame);
    if (no_growth) {
      probing = true;
      start = dl->quads.len;
    }
    // Keep x exact: adding each proportional advance to a different origin can change the pen
    // phase even after a whole-pixel translation. Vertical motion only re-snaps each baseline.
    bool same = cache->atlas && cache->x == d.origin.x && cache->scale == s;
    u32 old_last = cache->first + cache->ends.len + 1;
    if (same && cache->first == first && last == old_last && cache->left == clip_x0 && cache->right == clip_x1) {
      cache->partial_frame = 0;
      alternate = lum != cache->tint;
      replay = !alternate || (cache->alt && lum == cache->alt->tint);
      if (replay) {
        const auto& plots = alternate ? cache->alt->plots : cache->plots;
        if (cache->color) plots.touch<true>(atlas);
        else plots.touch<false>(atlas);
      } else if (no_growth) cache = nullptr;  // another tint in the unconfirmed owner's frame
      else if (cache->alt && cache->alt->recent) {
        // The two active buckets may both differ from the original one. Keep the more recent
        // texels, even when they live in the auxiliary array rather than the geometry entries.
        alternate = false;
        cache->begin_primary(lum);
      } else {
        if (!cache->alt) cache->alt = heap_new<ui::PositionedGlyphCache::Alternate>();
        cache->alt->tint = lum;
        cache->alt->texels.clear();
        cache->alt->texels.reserve(cache->entries.len);
        cache->alt->plots.clear();
      }
      if (cache && cache->alt) cache->alt->recent = alternate;
    } else if (same && first >= cache->first && last <= old_last && clip_x0 >= cache->left &&
               clip_x1 <= cache->right && ui::transient_positioned_damage(cache->partial_frame, atlas->paint_frame)) {
      cache = nullptr;
    } else {
      cache->epoch = atlas->epoch;
      cache->atlas = atlas->identity;
      cache->x = d.origin.x;
      cache->scale = s;
      cache->begin_primary(lum);
      if (cache->alt) {
        cache->alt->tint = UINT32_MAX;
        cache->alt->recent = false;
        cache->alt->texels.clear();
        cache->alt->plots.clear();
      }
      cache->partial_frame = 0;
      cache->left = clip_x0;
      cache->right = clip_x1;
      cache->first = first;
      if (no_growth && last - first - 1 > cache->ends.cap) abandon();
      else {
        cache->ends.reserve(last - first - 1);
        if (!no_growth && !cache->entries.cap) {
          // One allocation at admission: the line's glyphs bound the drawn ones. A bound well above
          // the drawn count (clipped or mostly blank) falls to the oversized reclaim like any slack.
          u32 bound = 0;
          for (u32 li = first; li < last && bound < 256; li++) {
            const TextLine& l = lines[li];
            u32 end = min(l.content_end, l.ellipsis_at);
            bound += (end > l.glyph_start ? end - l.glyph_start : 0) + (l.ellipsis_at != tlx::kNone ? t->ellipsis_count : 0);
          }
          cache->entries.reserve(min(bound, 256u));
        }
      }
    }
  }
  // Recording, rich text (script sizes or run lines), and color-font paths are separate
  // instantiations so monochrome plain text avoids per-glyph color, line and cache branches.
  auto emit_line = [&]<bool Record, bool Rich, bool HasColor>(const TextLine& l, f32 by) {
    f32 x = d.origin.x + l.x;
    u32 end = min(l.content_end, l.ellipsis_at);
    // Whole device px columns, as the element's decorations.
    auto flush = [&](u32 k) {
      open &= ~(1u << k);
      f32 x0 = floorf(segment[k].x0 * s + 0.5f), x1 = floorf(segment[k].x1 * s + 0.5f);
      if (x1 <= x0) return;
      f32 y = by + (k ? through : under);
      dl->rect({x0, y, x1, y + rows}, segment[k].color);
      if (probing || missed) start++;
    };
    // The glyph at x, advance a, carries the lines in on (bit 0 underline, bit 1 strike).
    auto track = [&](u32 on, f32 a) {
      for (u32 k = 0; k < 2; k++) {
        u32 bit = 1u << k;
        LineSegment& sg = segment[k];
        if (open & bit) {
          if ((on & bit) && sg.color == line_color && fabsf(x - sg.x1) <= 0.5f) {
            sg.x1 = x + a;
            continue;
          }
          flush(k);
        }
        if (on & bit) {
          sg = {x, x + a, line_color};
          open |= bit;
        }
      }
    };
    auto draw = [&](const Glyph& gl, Slice<const FaceRef> faces, f32 a) {
      // Run lines go on under invisible glyphs (spaces, tabs): with them the run comes first.
      constexpr bool kLines = Colored && Rich;
      if constexpr (!kLines) if (gl.flags & GlyphInvisible) return;
      Color c = d.color;
      u32 cl = lum;
      bool slant = false;
      u32 on = 0;
      if constexpr (Colored) if (gl.ch < t->chars.len) {
        u32 src = d.run_base + t->chars[gl.ch].src;
        // Usually the next glyph stays in the same run. Reordered glyphs can go backwards.
        if (src < last_src) {
          u32 lo = 0, hi = (u32)d.color_runs.len;
          while (lo < hi) {
            u32 mid = lo + (hi-lo)/2;
            if (d.color_runs[mid].to <= src) lo = mid+1; else hi = mid;
          }
          run = lo;
        } else while (run < d.color_runs.len && d.color_runs[run].to <= src) run++;
        last_src = src;
        if (run < d.color_runs.len && d.color_runs[run].from <= src) {
          const ColorRun& r = d.color_runs[run];
          if (run != resolved) {
            resolved = run;
            run_color = d.dark_runs && r.dark.a ? r.dark : r.light;
            bool own = run_color.a != 0;
            if (own) {
              run_color.a = (u8)(run_color.a * d.run_opacity + 0.5f);
              run_bucket = text_luminance_bucket(run_color) << 4;
            } else {
              run_color = d.color;  // no color of its own: the element's, already faded
              run_bucket = lum;
            }
            if constexpr (kLines) {
              run_strokes = lined ? (u32)r.underline | (u32)r.strike << 1 : 0;
              line_color = own ? run_color : decoration;
            }
          }
          c = run_color;
          cl = run_bucket;
          slant = r.oblique;
          if constexpr (kLines) on = run_strokes;
        }
      }
      if constexpr (kLines) {
        if (on | open) track(on, a);
        if (gl.flags & GlyphInvisible) return;
      }
      FaceRef face = faces[gl.face];
      if (!face.font) return;
      if (slant) face.synth |= SynthOblique;
      if (d.spans.len && gl.ch < t->chars.len) {
        u32 src = t->chars[gl.ch].src;
        for (const TextSpan& sp : d.spans) {
          if (src < sp.from || src >= sp.to) continue;
          c = sp.color;
          cl = text_luminance_bucket(c) << 4;
          break;
        }
      }
      u32 sub;
      i32 ix = pen_snap((x + gl.offset_x()) * s, &sub);
      GlyphBitmap b;
      f32 size = px;
      if constexpr (Rich) size = sized[face.position];
      if constexpr (HasColor) {
#ifdef IW_TEST_COLOR_GLYPH_CHECK
        IW_TEST_COLOR_GLYPH_CHECK();
#endif
        // Color glyphs (emoji) draw their own texels as images; monochrome layouts skip this path.
        bool color = face.font->color && atlas_color_glyph(atlas, *face.font, gl.id, size, sub, face.synth, c, &b);
        if (!color) atlas_glyph(atlas, *face.font, gl.id, size, sub, &b, face.synth | cl);
        if (!b.w) return;
        f32 dy = gl.dy == 0 ? 0 : roundf(gl.offset_y() * s);
        Rect r = glyph_rect(b, (f32)ix, gl.dy == 0 ? by : by + dy);
        const auto& q = color ? dl->image(r, glyph_texels(b), atlas->color->atlas.texture, (f32)c.a / 255)
                              : dl->glyph(r, glyph_texels(b), c, texture);
        if constexpr (Record) if (cache) {
          const GlyphAtlas* pa = color ? &atlas->color->atlas : atlas;
          u32 plot = (b.y >> pa->plot_shift) * pa->grid + (b.x >> pa->plot_shift);
          u16 height = b.dh;
          if (color) {
            plot |= ui::PositionedGlyphCache::kColorPlot;
            height |= ui::PositionedGlyphCache::kColorEntry;
          }
          // Foreground layers bake the exact text color, which replays do not check.
          if (b.dh & ui::PositionedGlyphCache::kColorEntry || (color && (face.font->color & ColorForeground))) abandon();
          else if (alternate) {
            cache->alt->texels.push({q.u0, q.v0});
            cache->alt->plots.add(plot);
          } else if ((!no_growth || cache->entries.len < cache->entries.cap) && cache->plots.add(plot, !no_growth)) {
            cache->append(cache->entries, {q.x0, q.x1, dy, b.oy, height, q.u0, q.v0, q.u1, q.v1});
            cache->color |= color;
          } else abandon();
        }
      } else {
        atlas_glyph(atlas, *face.font, gl.id, size, sub, &b, face.synth | cl);
        if (!b.w) return;
        f32 dy = gl.dy == 0 ? 0 : roundf(gl.offset_y() * s);
        Rect r = glyph_rect(b, (f32)ix, gl.dy == 0 ? by : by + dy);
        const auto& q = dl->glyph(r, glyph_texels(b), c, texture);
        if constexpr (Record) if (cache) {
          u32 plot = (b.y >> atlas->plot_shift) * atlas->grid + (b.x >> atlas->plot_shift);
          if (alternate) {
            cache->alt->texels.push({q.u0, q.v0});
            cache->alt->plots.add(plot);
          } else if ((!no_growth || cache->entries.len < cache->entries.cap) && cache->plots.add(plot, !no_growth)) {
            cache->append(cache->entries, {q.x0, q.x1, dy, b.oy, b.dh, q.u0, q.v0, q.u1, q.v1});
          } else abandon();
        }
      }
    };
    Slice<const FaceRef> ellipsis_faces = t->faces.slice();
    if (l.ellipsis_at != tlx::kNone)
      if (const FaceRef* face = tlx::ellipsis_face(t)) ellipsis_faces = {face, 1};
    if (l.run_end > l.run_start) {
      // Bidi: the runs left to right, right to left ones from their last glyph; the ellipsis at
      // the paragraph's end side.
      if (l.ellipsis_at != tlx::kNone) {
        f32 ex = l.para_level ? d.origin.x + l.x : d.origin.x + l.x + l.width - t->ellipsis_width;
        f32 save = x;
        x = ex;
        for (u32 i = 0; i < t->ellipsis_count; i++) {
          draw(t->ellipsis[i], ellipsis_faces, t->ellipsis[i].advance);
          x += t->ellipsis[i].advance;
        }
        x = save;
      }
      for (u32 r = l.run_start; r < l.run_end; r++) {
        TextRun run = text_visual_run(t, l, r);
        x = d.origin.x + run.x;
        if (x * s > clip_x1) break;
        if ((x + run.width) * s + px < clip_x0) continue;
        bool rev = run.level & 1;
        for (u32 k = run.glyph_start; k < run.glyph_end; k++) {
          u32 g = rev ? run.glyph_end - 1 - (k - run.glyph_start) : k;
          f32 a = tlx::advance(t, l, g);
          if (g < end && (x + a) * s + px >= clip_x0 && x * s <= clip_x1) draw(t->glyphs[g], t->faces.slice(), a);
          x += a;
        }
      }
    } else {
      for (u32 g = l.glyph_start; g < end; g++) {
        if (x * s > clip_x1) break;
        f32 a = tlx::advance(t, l, g);
        if ((x + a) * s + px >= clip_x0) draw(t->glyphs[g], t->faces.slice(), a);  // skips glyphs scrolled out on the left
        x += a;
      }
      if (l.ellipsis_at != tlx::kNone) {
        for (u32 i = 0; i < t->ellipsis_count; i++) {
          const Glyph& gl = t->ellipsis[i];
          draw(gl, ellipsis_faces, gl.advance);
          x += gl.advance;
        }
      }
    }
    if constexpr (Colored && Rich)
      for (u32 k = 0; k < 2; k++)
        if (open >> k & 1) flush(k);
  };
  const bool has_color = !replay && layout_has_color_face(t);
#if IW_DEBUG
  if (!replay && !has_color) assert_no_color_face(t);
#endif
  u32 from = 0;
  for (u32 li = first; li < last; li++) {
    const TextLine& l = lines[li];
    if (t->line_height <= 0) {
      f32 top = d.origin.y + l.top;
      if (top >= d.clip.y1 || top + t->line_height <= d.clip.y0) continue;
    }
    f32 by = roundf((d.origin.y + l.baseline) * s);
    if (replay) {
      u32 to = li + 1 == last ? cache->entries.len : cache->ends[li - first];
      if (from != to) {
        dl->use_gray(texture);
        if (cache->color) dl->use_image(atlas->color->atlas.texture);
        gpu::Quad* out = dl->quads.push_uninit(to - from);
        if (cache->color) {
          if (alternate) cache->copy<true, true>(out, from, to, by, d.color, dl->clip);
          else cache->copy<false, true>(out, from, to, by, d.color, dl->clip);
        } else if (alternate) cache->copy<true>(out, from, to, by, d.color, dl->clip);
        else cache->copy<false>(out, from, to, by, d.color, dl->clip);
        from = to;
      }
    } else {
      auto line = [&]<bool Record>() {
        if (IW_UNLIKELY(has_color)) {
          if (IW_UNLIKELY(rich)) emit_line.template operator()<Record, true, true>(l, by);
          else emit_line.template operator()<Record, false, true>(l, by);
        } else {
          if (IW_UNLIKELY(rich)) emit_line.template operator()<Record, true, false>(l, by);
          else emit_line.template operator()<Record, false, false>(l, by);
        }
      };
      if constexpr (!Colored) {
        if (cache) line.template operator()<true>();
        else line.template operator()<false>();
      } else line.template operator()<false>();
      if (cache && !alternate && li + 1 < last) cache->ends.push(cache->entries.len);
    }
    if (!rows || !d.decorations) continue;
    // Whole device pixel columns too (a non-antialiased fill covers the pixels whose centers are in).
    f32 x0 = floorf((d.origin.x + l.x) * s + 0.5f), x1 = floorf((d.origin.x + l.x + l.width) * s + 0.5f);
    if (x1 <= x0) continue;
    u32 before_decoration = dl->quads.len;
    if (d.decorations & ui::DecorationUnderline) dl->rect({x0, by + under, x1, by + under + rows}, decoration);
    if (d.decorations & ui::DecorationOverline) dl->rect({x0, by + over, x1, by + over + rows}, decoration);
    if (d.decorations & ui::DecorationLineThrough) dl->rect({x0, by + through, x1, by + through + rows}, decoration);
    if (probing || missed) start += dl->quads.len - before_decoration;
  }
  if (cache) {
    cache->used_frame = atlas->paint_frame;
    cache->borrowed = no_growth;
    if (!replay || cache->obsolete) cache->observe(*atlas, !replay);
  }
  if (probing) ui::set_positioned_probe(t, d.origin.x, dl->quads.len != start ? frame : 0);
  if (missed) missed->observe_miss(*atlas, dl->quads.len - start);
  return !atlas->redraw;
}

bool label_internal::draw_lines(const TextLayout* t, Slice<const TextLine> lines, gpu::DrawList* dl, GlyphAtlas* atlas,
                                gpu::Texture texture, const TextDraw& d, bool run_lines) {
  if (IW_LIKELY(!d.color_runs.len && !d.spans.len && !d.decorations && !atlas->redraw && t->line_height > 0)) {
    ui::PositionedGlyphCache* const owned = ui::positioned_cache(t);
    u32 frame = (u32)atlas->paint_frame & ui::kProbeFrameMask;
    if (owned) {
      f32 s = d.scale;
      f32 clip_x0 = d.clip.x0 * s, clip_x1 = d.clip.x1 * s;
      // Warm monochrome replay: check cache eligibility before computing visible lines so color
      // caches and misses fall through to emit_text without computing the visible range twice.
      if (IW_LIKELY(!owned->color && owned->atlas == atlas->identity && owned->epoch == atlas->epoch &&
                    owned->x == d.origin.x && owned->scale == s && owned->left == clip_x0 && owned->right == clip_x1 &&
                    !(owned->borrowed && owned->used_frame == atlas->paint_frame))) {
        u32 lum = text_luminance_bucket(d.color) << 4;
        bool alt = lum != owned->tint;
        if (IW_LIKELY(!alt || (owned->alt && lum == owned->alt->tint))) {
          u32 first = 0, last = (u32)lines.len;
          visible_lines(t, lines, d, &first, &last);
          if (first >= last) {
            ui::set_positioned_probe(t, 0, 0);
            owned->observe_miss(*atlas, 0);
            return true;
          }
          if (IW_LIKELY(owned->first == first && last == owned->first + owned->ends.len + 1)) {
            if (owned->probe_frame && owned->probe_frame != frame) owned->probe_frame = 0;
            owned->partial_frame = 0;
            if (owned->alt) owned->alt->recent = alt;
            (alt ? owned->alt->plots : owned->plots).touch<false>(atlas);
            if (last - first == 1) {
              u32 to = owned->entries.len;
              if (to) {
                f32 by = roundf((d.origin.y + lines[first].baseline) * s);
                dl->use_gray(texture);
                gpu::Quad* out = dl->quads.push_uninit(to);
                if (alt) owned->copy<true, false>(out, 0, to, by, d.color, dl->clip);
                else owned->copy<false, false>(out, 0, to, by, d.color, dl->clip);
              }
            } else {
              u32 from = 0;
              for (u32 li = first; li < last; li++) {
                u32 to = li + 1 == last ? owned->entries.len : owned->ends[li - first];
                if (from != to) {
                  f32 by = roundf((d.origin.y + lines[li].baseline) * s);
                  dl->use_gray(texture);
                  gpu::Quad* out = dl->quads.push_uninit(to - from);
                  if (alt) owned->copy<true, false>(out, from, to, by, d.color, dl->clip);
                  else owned->copy<false, false>(out, from, to, by, d.color, dl->clip);
                  from = to;
                }
              }
            }
            owned->used_frame = atlas->paint_frame;
            owned->borrowed = false;
            if (IW_UNLIKELY(owned->obsolete)) owned->observe(*atlas, false);
            return true;
          }
        }
      }
    } else if (IW_LIKELY(!t->font_runs && !layout_has_color_face(t))) {
      ui::PositionedProbe probe = ui::positioned_probe(t);
      if (!(probe.frame && probe.frame == ((frame - 1) & ui::kProbeFrameMask) && probe.x == d.origin.x)) {
        u32 first = 0, last = (u32)lines.len;
        visible_lines(t, lines, d, &first, &last);
        if (first >= last) {
          ui::set_positioned_probe(t, 0, 0);
          return true;
        }
        return emit_plain_mono(t, {lines.data + first, last - first}, dl, atlas, texture, d);
      }
    }
  }
  return d.color_runs.len ? emit_text<true>(t, lines, dl, atlas, texture, d, run_lines)
                          : emit_text<false>(t, lines, dl, atlas, texture, d, false);
}

bool text_draw(const TextLayout* t, gpu::DrawList* dl, GlyphAtlas* atlas, gpu::Texture texture, const TextDraw& d) {
  if (!t->lines_valid) return !atlas->redraw;
  return label_internal::draw_lines(t, t->lines.slice(), dl, atlas, texture, d);
}

}  // namespace iw::text

namespace iw::ui {

TextLayout::~TextLayout() {
  heap_delete(ui::positioned_cache(this));
  text::tlx::release_shaping(this);
  text::tlx::free_font_runs(this);
  heap_free(ellipsis);
}

}  // namespace iw::ui
