#include "text/shape.h"
#include "text/internal/color_tables.h"
#include "text/native_shape_internal.h"
#include "text/unicode_tables.h"

#include "text/bidi.h"

namespace iw::text {

namespace {
namespace shx {

constexpr u32 kLatn = ot_tag('l', 'a', 't', 'n'), kGrek = ot_tag('g', 'r', 'e', 'k');
constexpr u32 kCyrl = ot_tag('c', 'y', 'r', 'l');
constexpr u32 kDflt = ot_tag('D', 'F', 'L', 'T');
#include "text/native_script_data.inc"
const ScriptRange* script_range(u32 cp) {
  u32 lo = 0, hi = IW_COUNT(kScriptRanges);
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    const auto& r = kScriptRanges[mid];
    if (cp < r.first) hi = mid;
    else if (cp > r.last) lo = mid + 1;
    else return &r;
  }
  return nullptr;
}
u32 native_mask(u32 tag) {
  for (u32 i = 1; i < IW_COUNT(kScriptTags); i++)
    if (tag == kScriptTags[i]) return 1u << (i - 1);
  return 0;
}
constexpr u32 kKern = ot_tag('k', 'e', 'r', 'n'), kLiga = ot_tag('l', 'i', 'g', 'a');
constexpr u32 kTnum = ot_tag('t', 'n', 'u', 'm');
constexpr u32 kMaxPairCache = 1u << 16;
constexpr u32 kKernSlotBits = 10;  // Font::kern_slots: 1024 pairs, 8 KB per font that kerns

constexpr bool emoji_presentation_bounds_ok() {
  for (const ucd::CodeRange& range : ucd::kEmojiPresentation) {
    bool in_low = range.first >= 0x231A && range.last <= 0x2B55;
    bool in_high = range.first >= 0x1F004 && range.last <= 0x1FAF8;
    if (!in_low && !in_high) return false;
  }
  return true;
}
static_assert(emoji_presentation_bounds_ok());

// Emoji_Presentation: drawn in color when a fallback color face covers it, even if a monochrome
// primary face also carries an outline glyph.
bool emoji_presentation(u32 cp) {
  if (cp < 0x231A || (cp > 0x2B55 && cp < 0x1F004) || cp > 0x1FAF8) return false;
  const ucd::CodeRange* r = ucd::kEmojiPresentation;
  u32 lo = 0, hi = IW_COUNT(ucd::kEmojiPresentation);
  while (lo < hi) {
    u32 mid = lo + (hi - lo) / 2;
    if (r[mid].last < cp) lo = mid + 1;
    else hi = mid;
  }
  return lo < IW_COUNT(ucd::kEmojiPresentation) && r[lo].first <= cp;
}

// OpenType script tag for feature lookup; 0 for characters of no particular script (spaces,
// punctuation, digits, marks), which take the script of the run they are in.
u32 script_of(u32 cp, u32 previous) {
  if (cp < 0x80) return ((cp | 0x20) >= 'a' && (cp | 0x20) <= 'z') ? kLatn : 0;
  if (const auto* r = script_range(cp)) {
    if (r->primary) {
      u32 primary = kScriptTags[r->primary];
      if (previous != primary && (r->mask & ~(1u << (r->primary - 1)))) {
        GraphemeBreak g = char_grapheme_break(cp);
        if ((g == GraphemeBreak::Extend || g == GraphemeBreak::SpacingMark) &&
            (previous == native_shape::kUnknownScript || (r->mask & native_mask(previous))))
          return previous;
      }
      return primary;
    }
    if (r->mask) return 0;  // common/inherited: membership depends on the preceding script
  }
  if (!char_is_letter(cp)) return 0;
  if (cp < 0x250 || (cp >= 0x1E00 && cp < 0x1F00) || (cp >= 0x2C60 && cp < 0x2C80) || (cp >= 0xA720 && cp < 0xA800) ||
      (cp >= 0xFF21 && cp < 0xFF5B))
    return kLatn;
  if ((cp >= 0x370 && cp < 0x400) || (cp >= 0x1F00 && cp < 0x2000)) return kGrek;
  if ((cp >= 0x400 && cp < 0x530) || (cp >= 0x1C80 && cp < 0x1C90) || (cp >= 0x2DE0 && cp < 0x2E00) ||
      (cp >= 0xA640 && cp < 0xA6A0))
    return kCyrl;
  return kDflt;
}

const FeatureLookups& feature_lookups(const Font& f, bool gpos, u32 script, u32 feature) {
  for (u32 i = 0; i < f.lookup_cache_len; i++) {
    const FeatureLookups& e = f.lookup_cache[i];
    if (e.script == script && e.feature == feature) return e;
  }
  u32 slot = f.lookup_cache_len < IW_COUNT(f.lookup_cache) ? f.lookup_cache_len++
                                                           : (u32)(feature % IW_COUNT(f.lookup_cache));
  FeatureLookups& e = f.lookup_cache[slot];
  e.script = script;
  e.feature = feature;
  e.count = (u8)font_feature_lookups(f, gpos, script, feature, e.lookups, IW_COUNT(e.lookups));
  e.cover.clear();
  if (!gpos && e.count) {
    e.cover.resize(((u32)f.num_glyphs + 63) / 64);
    for (u32 i = 0; i < e.count; i++) font_lookup_coverage(f, e.lookups[i], e.cover.data);
  }
  return e;
}

// Kerning of a glyph pair (GPOS kern lookups, else the legacy kern table), cached in the font.
PairAdjust pair_kern(const Font& f, const FeatureLookups& kern, u16 left, u16 right) {
  u32 key = (u32)left << 16 | right;
  if (const PairAdjust* hit = f.pair_cache.find(key)) return *hit;
  PairAdjust sum;
  if (kern.count) {
    for (u32 i = 0; i < kern.count; i++) {
      PairAdjust a;
      if (!font_pair_adjust(f, kern.lookups[i], left, right, &a)) continue;
      sum.x_place1 = (i16)(sum.x_place1 + a.x_place1);
      sum.y_place1 = (i16)(sum.y_place1 + a.y_place1);
      sum.x_advance1 = (i16)(sum.x_advance1 + a.x_advance1);
      sum.x_place2 = (i16)(sum.x_place2 + a.x_place2);
      sum.y_place2 = (i16)(sum.y_place2 + a.y_place2);
      sum.x_advance2 = (i16)(sum.x_advance2 + a.x_advance2);
      sum.second_consumed = sum.second_consumed || a.second_consumed;
    }
  } else if (f.kern_len) {
    sum.x_advance1 = (i16)clamp(font_kern_pair(f, left, right), -32768, 32767);
  }
  if (f.pair_cache.len >= kMaxPairCache) f.pair_cache.clear();
  f.pair_cache.set(key, sum);
  return sum;
}

bool is_newline(u32 cp) {
  return cp == '\n' || cp == '\r' || cp == 0x0B || cp == 0x0C || cp == 0x85 || cp == 0x2028 || cp == 0x2029;
}

IW_NOINLINE void missing_face_run(Array<Glyph>* out, u32 char_base, u32 n) {
  Glyph* run = out->push_uninit(n);
  for (u32 i = 0; i < n; i++) IW_NEW(run + i) Glyph{.flags = GlyphInvisible, .ch = char_base + i};
}

// Applies the GSUB lookups of a feature to glyphs [g0, len): single substitutions replace ids,
// ligatures replace their first component and drop the others (whose characters join its
// cluster). ids mirrors the glyph ids with 0xFFFF for invisible glyphs, which never match. Glyphs
// outside the feature's coverage are skipped without reading the font.
void apply_gsub(const Font& f, const FeatureLookups& fl, Array<Glyph>* out, u32 g0, u16* ids) {
  const u64* cover = fl.cover.data;
  for (u32 k = 0; k < fl.count; k++) {
    u32 len = out->len, w = g0;
    for (u32 r = g0; r < len;) {
      Glyph g = (*out)[r];
      u16 id = ids[r - g0], sub = 0;
      bool covered = id < f.num_glyphs && (cover[id >> 6] >> (id & 63) & 1);
      u32 used = covered ? font_substitute(f, fl.lookups[k], ids + (r - g0), min(len - r, 8u), &sub) : 0;
      if (used) g.id = sub;
      ids[w - g0] = used ? sub : id;
      (*out)[w++] = g;
      r += used ? used : 1;
    }
    out->len = w;
  }
}

}  // namespace shx
}  // namespace

u32 shape_char_script(u32 cp) { return shx::script_of(cp, 0); }
u32 native_shape::item_script(u32 cp, u32 previous) { return shx::script_of(cp, previous); }

#if IW_OS_WINDOWS
u16 native_shape::probe_letter(u32 script) {
  for (u32 i = 1; i < IW_COUNT(shx::kScriptTags); i++)
    if (shx::kScriptTags[i] == script) return shx::kProbeLetters[i];
  return 0;
}
#endif

bool shape_invisible(u32 cp) {
  if (cp < 0x20) return true;
  if (cp < 0x7F) return false;
  if (cp < 0xA0) return true;
  if (cp < 0xAD) return false;
  return cp == 0xAD || cp == 0x34F || cp == 0x61C || (cp >= 0x115F && cp <= 0x1160) || (cp >= 0x17B4 && cp <= 0x17B5) ||
         (cp >= 0x180B && cp <= 0x180F) || (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202E) ||
         (cp >= 0x2060 && cp <= 0x206F) || cp == 0x3164 || (cp >= 0xFE00 && cp <= 0xFE0F) || cp == 0xFEFF ||
         cp == 0xFFA0 || (cp >= 0xFFF0 && cp <= 0xFFF8) || (cp >= 0x1BCA0 && cp <= 0x1BCA3) ||
         (cp >= 0x1D173 && cp <= 0x1D17A) || (cp >= 0xE0000 && cp <= 0xE0FFF) || cp == 0x2028 || cp == 0x2029;
}

void shape(const ShapeParams& p, Slice<const ShapeChar> chars, u32 char_base, Array<FaceRef>* faces,
           Array<Glyph>* out) {
  using namespace shx;
#ifdef IW_TEST_SHAPE_LEVELS
  IW_TEST_SHAPE_LEVELS(p, chars.len);
#endif
  if (faces->empty()) faces->push(fonts_match(p.fonts, p.style));
  FaceRef primary = (*faces)[0];
  u32 n = (u32)chars.len;
  if (!primary.font) {  // no font at all: invisible glyphs keep the character mapping
    missing_face_run(out, char_base, n);
    return;
  }
  out->grow_for(out->len + n);  // sufficient for nominal shaping; native substitutions can expand
  ArenaScope scope(scratch());
  Arena& a = scratch();

  // Faces: the style's face where it has the glyph, else the fallback chain. Marks stay with their
  // base when its face has them; controls and ignorables join the current run. Glyph ids and
  // flags are found on the way.
  u8* face_of = arena_array<u8>(a, n);
  u16* gid = arena_array<u16>(a, n);
  u8* gflags = arena_array<u8>(a, n);
  const u8* lv = p.levels;
  const u8 uniform = p.uniform_level;
  u8 cur = 0;
  auto ascii_face = [&](u32 i, u32 cp) {
    if (cp < 0x20 || cp >= 0x7F) return false;
    u16 id = primary.font->ascii[cp];
    if (!id) return false;
    face_of[i] = cur = 0;
    gid[i] = id;
    gflags[i] = cp == ' ' ? GlyphSpace : 0;
    return true;
  };
  for (u32 i = 0; i < n; i++) {
#ifdef IW_TEST_FACE_DIRECTION_CHECK
    IW_TEST_FACE_DIRECTION_CHECK();
#endif
    u32 cp;
    if (!lv && !(uniform & 1)) {
      // No glyph can be mirrored. Consume the ordinary primary-face span without branching
      // on a level for each character; resume this path after an accent or a fallback.
      while (i < n && ascii_face(i, chars[i].cp)) ++i;
      if (i == n) break;
      cp = chars[i].cp;
    } else {
      cp = chars[i].cp;
      if ((lv ? lv[i] : uniform) & 1)
        if (u32 m = char_mirror(cp)) cp = m;  // rule L4
      if (ascii_face(i, cp)) continue;
    }
    u8 fl = cp == ' ' || cp == 0xA0 ? (u8)GlyphSpace : (u8)0;
    gflags[i] = fl;
    gid[i] = 0;
    if (is_newline(cp) || cp == '\t' || shape_invisible(cp)) {
      face_of[i] = cur;
      gflags[i] = (u8)(fl | GlyphInvisible | (is_newline(cp) ? GlyphNewline : cp == '\t' ? GlyphTab : 0));
      continue;
    }
    GraphemeBreak gb = char_grapheme_break(cp);
    bool extend = i > 0 && (gb == GraphemeBreak::Extend || gb == GraphemeBreak::SpacingMark);
    if (extend && (gid[i] = font_glyph(*(*faces)[cur].font, cp)) != 0) {
      face_of[i] = cur;
      continue;
    }
    u16 primary_gid = font_glyph(*primary.font, cp);
    if (primary_gid != 0 && (!p.fonts || !shx::emoji_presentation(cp))) {
      gid[i] = primary_gid;
      face_of[i] = cur = 0;
      continue;
    }
    u16 color_ppem = (u16)clamp(p.size + 0.5f, 1.0f, 65535.0f);
    if (primary_gid != 0 && primary.font->color && detail::font_has_color_glyph(*primary.font, primary_gid, color_ppem)) {
      gid[i] = primary_gid;
      face_of[i] = cur = 0;
      continue;
    }
    FaceRef fb = p.fonts ? fonts_fallback(p.fonts, p.style, primary, cp) : primary;
    u16 fb_gid = fb.font ? font_glyph(*fb.font, cp) : 0;
    if (primary_gid != 0 &&
        (!fb.font || !fb.font->color || !fb_gid || !detail::font_has_color_glyph(*fb.font, fb_gid, color_ppem))) {
      gid[i] = primary_gid;
      face_of[i] = cur = 0;
      continue;
    }
    u32 fi = 0;
    while (fi < faces->len && (*faces)[fi] != fb) fi++;
    if (fi == faces->len) {
      if (fi < 255) faces->push(fb);
      else fi = 0;
    }
    face_of[i] = cur = (u8)fi;
    gid[i] = font_glyph(*(*faces)[fi].font, cp);  // 0 (.notdef) when no font has it
  }

  // Graphemes, for letter spacing.
  bool* cluster_end = nullptr;
  if (p.letter_spacing != 0) {
    cluster_end = arena_array<bool>(a, n);
    GraphemeState gs;
    for (u32 i = 0; i < n; i++) {
      bool brk = grapheme_step(&gs, chars[i].cp);
      if (i > 0) cluster_end[i - 1] = brk;
    }
    if (n) cluster_end[n - 1] = true;
  }
  bool liga = (p.features & FeatureLiga) && p.letter_spacing == 0;
  u16* ids = arena_array<u16>(a, n);

  // Scripts: a character's own, else the one before it (Latin at the start of the text).
  u32* script_of_char = arena_array<u32>(a, n);
  u32 prev = p.script ? p.script : kLatn;
  for (u32 i = 0; i < n; i++) {
    if (u32 s = script_of(chars[i].cp, prev)) prev = s;
    script_of_char[i] = prev;
  }

  // Only the caller-supplied primary face can be outside p.fonts: all fallback
  // faces come from the collection. Keep its native backing for this batch.
  struct BatchFace : native_shape::FaceHandle {
    ~BatchFace() { if (release) release(object); }
  } temporary;
  for (u32 rs = 0; rs < n;) {
    u32 re = rs + 1;
    u32 script = script_of_char[rs];
    bool rtl = (lv ? lv[rs] : uniform) & 1;
    // A run keeps one face, script and bidi level.
    auto same_style = [&](u32 i) {
      return face_of[i] == face_of[rs] && script_of_char[i] == script && (!lv || lv[i] == lv[rs]);
    };
    const Font& f = *(*faces)[face_of[rs]].font;
    f32 scale = p.size / (f32)f.upem;

    u32 g0 = out->len;
    if (u32 mask = script == kLatn ? 0 : native_mask(script)) {
      // Common punctuation inherits the script, but spaces, tabs and controls retain their
      // existing layout behavior. Join controls belong to the syllable passed to the OS.
      auto member = [&](u32 cp) {
        if (cp == 0x200c || cp == 0x200d) return true;
        const auto* r = script_range(cp);
        return r && (r->mask & mask);
      };
      bool native = member(chars[rs].cp);
      while (re < n && same_style(re) && member(chars[re].cp) == native && (!native || re - rs <= 8192)) re++;
      if (native) {
        ArenaScope run_scope(a);
        u32 count = re - rs;
        // DirectWrite cluster indices are 16-bit. Bound native working sets on all platforms
        // and keep virama-linked syllables together even where a caret may stop.
        if (count > 8192) {
          GraphemeState gs;
          bool linker = false;
          auto safe_cut = [&](u32 cp) {
            bool boundary = grapheme_step(&gs, cp) && !linker;
            if (cp == 0x200c) linker = false;  // ZWNJ is Extend for carets but prevents joining.
            else if (syllable_linker(cp)) linker = true;
            else if (gs.prev != GraphemeBreak::Extend && gs.prev != GraphemeBreak::SpacingMark &&
                     gs.prev != GraphemeBreak::ZWJ) linker = false;
            return boundary;
          };
          u32 cut = 0;
          for (u32 j = 0; j <= 8192; j++) if (safe_cut(chars[rs+j].cp)) cut = j;
          if (cut) { count = cut; re = rs + cut; }
          else {
            // A pathological syllable longer than the platform limit: nominal glyphs through
            // its end, then resume native shaping rather than degrading the rest of the text.
            while (re < n && same_style(re) && member(chars[re].cp) && !safe_cut(chars[re].cp)) re++;
          }
        }
        native_shape::FaceHandle* h = nullptr;
        if (count <= 8192)
          h = temporary.font == &f ? &temporary : native_shape::lookup(p.fonts, f, &temporary);
        // Some native APIs interpret zero as their default point size. Shape for glyph
        // selection at a real size, then discard geometry (not clusters or letter spacing).
        ShapeParams native_params = p;
        if (p.size == 0) native_params.size = 16;
        bool ok = h && native_shape::run(*h, chars.data + rs, count, script, rtl, native_params, a, out);
        if (ok && out->len > g0) {
          u32* cluster = arena_array<u32>(a, count);
          GraphemeState gs;
          for (u32 j = 0, start = 0; j < count; j++) {
            if (grapheme_step(&gs, chars[rs+j].cp)) start = j;
            cluster[j] = start;
          }
          // Keep the OS's drawing order. Reordered marks map to the start of their cluster.
          u32 next = count;
          for (u32 j = out->len; j-- > g0;) {
            Glyph& g = (*out)[j];
            u32 ch = j == g0 ? 0 : min(next, cluster[min(g.ch, count - 1)]);
            g.ch = char_base + rs + ch;
            g.face = face_of[rs];
            if (p.size == 0) { g.advance = 0; g.dx = g.dy = 0; }
            g.flags |= native_shape::kNative;
            if (cluster_end)
              for (u32 k = ch; k < next; k++) if (cluster_end[rs+k]) g.advance += p.letter_spacing;
            next = ch;
          }
          rs = re;
          continue;
        }
        out->len = g0;  // optional platform service unavailable: use nominal shaping
      }
    } else if (lv) {
      while (re < n && same_style(re)) re++;
    } else {
      while (re < n && face_of[re] == face_of[rs] && script_of_char[re] == script) re++;
    }
    Glyph* run = out->push_uninit(re - rs);
    for (u32 i = rs; i < re; i++) {
      Glyph g;
      g.id = gid[i];
      g.face = face_of[rs];
      g.flags = gflags[i];
      g.ch = char_base + i;
      ids[i - rs] = (g.flags & GlyphInvisible) ? (u16)0xFFFF : g.id;
      run[i - rs] = g;
    }
    if (p.features & FeatureTnum) apply_gsub(f, feature_lookups(f, false, script, kTnum), out, g0, ids);
    if (liga) apply_gsub(f, feature_lookups(f, false, script, kLiga), out, g0, ids);
    for (u32 j = g0; j < out->len; j++) {
      Glyph& g = (*out)[j];
      if (!(g.flags & GlyphInvisible)) g.advance = (f32)font_advance(f, g.id) * scale;
    }
    if (p.features & FeatureKern) {
      const FeatureLookups& kern = feature_lookups(f, true, script, kKern);
      if (kern.count || f.kern_len) {
        if (!f.kern_slots.len) f.kern_slots.resize(1u << kKernSlotBits);
        // Walk visual neighbors; choose the direction once, not twice per kerned pair.
        Glyph* first = out->data + g0;
        Glyph* last = out->data + out->len - 1;
        Glyph* at = rtl ? last : first;
        Glyph* end = rtl ? first : last;
        i32 step = rtl ? -1 : 1;
        while (at != end) {
          Glyph& l = *at;
          at += step;
          Glyph& r = *at;
          if ((l.flags | r.flags) & GlyphInvisible) continue;
          u32 key = (u32)l.id << 16 | r.id;
          u64& slot = f.kern_slots[(key * 0x9E3779B1u) >> (32 - kKernSlotBits)];
          if ((u32)(slot >> 32) == key && (slot & 1)) {
            l.advance += (f32)(i16)(u16)(slot >> 16) * scale;
            continue;
          }
          PairAdjust k = pair_kern(f, kern, l.id, r.id);
          if (!k.x_place1 && !k.y_place1 && !k.x_place2 && !k.y_place2 && !k.x_advance2 && !k.second_consumed)
            slot = (u64)key << 32 | (u64)(u16)k.x_advance1 << 16 | 1;
          l.advance += (f32)k.x_advance1 * scale;
          glyph_offset_add(l, (f32)k.x_place1 * scale, -(f32)k.y_place1 * scale);
          r.advance += (f32)k.x_advance2 * scale;
          glyph_offset_add(r, (f32)k.x_place2 * scale, -(f32)k.y_place2 * scale);
          if (k.second_consumed && at != end) at += step;
        }
      }
    }
    if (cluster_end) {
      for (u32 j = g0; j < out->len; j++) {
        Glyph& g = (*out)[j];
        u32 last = (j + 1 < out->len ? (*out)[j + 1].ch : char_base + re) - 1 - char_base;
        if (cluster_end[last] && !(g.flags & GlyphNewline)) g.advance += p.letter_spacing;
      }
    }
    rs = re;
  }
}

}  // namespace iw::text
