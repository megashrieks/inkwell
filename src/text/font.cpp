#include "text/font.h"
#include "text/internal/color_tables.h"

namespace iw::text {

namespace {

constexpr u32 tag(char a, char b, char c, char d) {
  return (u32)(u8)a << 24 | (u32)(u8)b << 16 | (u32)(u8)c << 8 | (u32)(u8)d;
}

// Limits for untrusted composite glyphs: nesting depth, glyph records visited and points per
// outline. Real fonts stay far below them (a few components, two levels, a few hundred points).
constexpr u32 kMaxDepth = 8;
constexpr u32 kMaxVisits = 4096;
constexpr u32 kMaxPoints = 1u << 18;

// Big-endian view with bounds-checked reads: out of range reads return 0.
// Offsets stay below 2^32 because font files are limited to 2 GB.
struct Span {
  const u8* p = nullptr;
  u32 n = 0;

  bool has(u32 o, u32 len) const { return o <= n && len <= n - o; }
  u8 u8_at(u32 o) const { return o < n ? p[o] : 0; }
  u16 u16_at(u32 o) const {
#ifdef IW_TEST_FONT_READ
    IW_TEST_FONT_READ();
#endif
    return has(o, 2) ? (u16)(p[o] << 8 | p[o + 1]) : 0;
  }
  i16 i16_at(u32 o) const { return (i16)u16_at(o); }
  u32 u32_at(u32 o) const {
#ifdef IW_TEST_FONT_READ
    IW_TEST_FONT_READ();
#endif
    return has(o, 4) ? (u32)p[o] << 24 | (u32)p[o + 1] << 16 | (u32)p[o + 2] << 8 | (u32)p[o + 3] : 0;
  }
  Span sub(u32 o, u32 len) const { return has(o, len) ? Span{p + o, len} : Span{}; }
};

struct Table {
  u32 off = 0, len = 0;
  bool found = false;
};

// Table lengths past the end of the file are clamped (some fonts count the final padding).
Table find_table(Span file, u32 dir, u32 t) {
  u32 count = file.u16_at(dir + 4);
  for (u32 i = 0; i < count; i++) {
    u32 rec = dir + 12 + 16 * i;
    if (!file.has(rec, 16)) break;
    if (file.u32_at(rec) != t) continue;
    u32 off = file.u32_at(rec + 8), len = file.u32_at(rec + 12);
    if (off > file.n) return {};
    return {off, min(len, file.n - off), true};
  }
  return {};
}

bool fail(String* err, const char* msg) {
  if (err) err->appendf("font: %s", msg);
  return false;
}

// cmap format 4: segments of 16-bit code ranges (BMP only).
u32 cmap4(Span s, u32 cp) {
  if (cp > 0xFFFF) return 0;
  u32 segx2 = s.u16_at(6) & ~1u;
  u32 segs = segx2 / 2;
  u32 lo = 0, hi = segs;  // first segment whose endCode >= cp
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (s.u16_at(14 + 2 * mid) < cp) lo = mid + 1;
    else hi = mid;
  }
  if (lo == segs) return 0;
  u32 start = s.u16_at(16 + segx2 + 2 * lo);
  if (cp < start) return 0;
  u32 delta = s.u16_at(16 + 2 * segx2 + 2 * lo);
  u32 range_pos = 16 + 3 * segx2 + 2 * lo;
  u32 range = s.u16_at(range_pos);
  if (range == 0) return (cp + delta) & 0xFFFF;
  u32 g = s.u16_at(range_pos + range + 2 * (cp - start));
  return g ? (g + delta) & 0xFFFF : 0;
}

// cmap format 12: sorted groups of 32-bit code ranges.
u32 cmap12(Span s, u32 cp) {
  u32 groups = min(s.u32_at(12), s.n >= 16 ? (s.n - 16) / 12 : 0u);
  u32 lo = 0, hi = groups;  // first group whose endCharCode >= cp
  while (lo < hi) {
    u32 mid = lo + (hi - lo) / 2;
    if (s.u32_at(16 + 12 * mid + 4) < cp) lo = mid + 1;
    else hi = mid;
  }
  if (lo == groups) return 0;
  u32 g = 16 + 12 * lo;
  u32 start = s.u32_at(g);
  if (cp < start) return 0;
  u32 id = s.u32_at(g + 8);
  return id + (cp - start) < id ? 0 : id + (cp - start);
}

u16 lookup(const Font& f, u32 cp) {
  Span s{f.data + f.cmap_sub, f.cmap_sub_len};
  u32 g = f.cmap_format == 12 ? cmap12(s, cp) : cmap4(s, cp);
  if (!g && f.cmap_symbol && cp >= 0x20 && cp <= 0xFF) g = cmap4(s, 0xF000 | cp);
  return g < f.num_glyphs ? (u16)g : 0;
}

// Best Unicode subtable: full repertoire (format 12) over BMP (format 4) over Windows symbol.
bool pick_cmap(Font* f, Span file, Table cmap) {
  Span c = file.sub(cmap.off, cmap.len);
  u32 count = c.u16_at(2);
  i32 best = 0;
  for (u32 i = 0; i < count; i++) {
    u32 rec = 4 + 8 * i;
    if (!c.has(rec, 8)) break;
    u32 platform = c.u16_at(rec), encoding = c.u16_at(rec + 2), off = c.u32_at(rec + 4);
    if (!c.has(off, 16)) continue;
    u32 format = c.u16_at(off);
    bool unicode = platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
    bool symbol = platform == 3 && encoding == 0;
    i32 score = 0;
    if (format == 12 && unicode) score = 3;
    else if (format == 4 && unicode) score = 2;
    else if (format == 4 && symbol) score = 1;
    if (score <= best) continue;
    best = score;
    f->cmap_format = (u16)format;
    f->cmap_symbol = symbol;
    f->cmap_sub = cmap.off + off;
    f->cmap_sub_len = cmap.len - off;
  }
  return best > 0;
}

constexpr bool valid_glyf_range(u32 begin, u32 end, u32 length) {
  return begin <= end && end <= length;
}
static_assert(valid_glyf_range(4, 4, 4) && !valid_glyf_range(5, 5, 4) &&
              !valid_glyf_range(2, 1, 4) && !valid_glyf_range(2, 5, 4));

bool glyph_data(const Font& f, u16 g, Span& out) {
  const u32 width = f.long_loca ? 4u : 2u;
  if (g >= f.num_glyphs || (g + 2u) * width > f.loca_len) return false;
  Span loca{f.data + f.loca, f.loca_len};
  u32 a, b;
  if (f.long_loca) {
    a = loca.u32_at(4u * g);
    b = loca.u32_at(4u * g + 4);
  } else {
    a = 2u * loca.u16_at(2u * g);
    b = 2u * loca.u16_at(2u * g + 2);
  }
  if (!valid_glyf_range(a, b, f.glyf_len)) return false;
  out = {f.data + f.glyf + a, b - a};
  return true;
}

// TrueType points of an outline being assembled, in font units after component transforms.
// Arrays grow in the scratch arena (old blocks are dropped with the scope).
struct Raw {
  Arena* arena = nullptr;
  V2* pts = nullptr;
  u8* on = nullptr;     // on-curve flag per point
  u32* ends = nullptr;  // exclusive end index of each contour
  u32 npts = 0, cap_pts = 0;
  u32 nends = 0, cap_ends = 0;
  u32 visits = 0;
};

bool reserve(Raw& r, u32 pts, u32 ends) {
  if (pts > kMaxPoints - r.npts || ends > kMaxPoints - r.nends) return false;
  if (r.npts + pts > r.cap_pts) {
    u32 cap = max(max(r.npts + pts, r.cap_pts * 2), 256u);
    V2* np = arena_array<V2>(*r.arena, cap);
    u8* no = arena_array<u8>(*r.arena, cap);
    if (r.npts) {
      memcpy(np, r.pts, r.npts * sizeof(V2));
      memcpy(no, r.on, r.npts);
    }
    r.pts = np;
    r.on = no;
    r.cap_pts = cap;
  }
  if (r.nends + ends > r.cap_ends) {
    u32 cap = max(max(r.nends + ends, r.cap_ends * 2), 32u);
    u32* ne = arena_array<u32>(*r.arena, cap);
    if (r.nends) memcpy(ne, r.ends, r.nends * sizeof(u32));
    r.ends = ne;
    r.cap_ends = cap;
  }
  return true;
}

enum : u8 { kOnCurve = 0x01, kXShort = 0x02, kYShort = 0x04, kRepeat = 0x08, kXSame = 0x10, kYSame = 0x20 };

bool decode_simple(Span g, u32 ncont, const gfx::Xform& m, Raw& r) {
  if (ncont == 0) return true;
  u32 o = 10;
  if (!g.has(o, 2 * ncont + 2)) return false;
  u32 last = 0;
  for (u32 i = 0; i < ncont; i++) {
    u32 e = g.u16_at(o + 2 * i);
    if (i > 0 && e < last) return false;
    last = e;
  }
  u32 n = last + 1;
  if (!reserve(r, n, ncont)) return false;
  u32 base = r.npts;
  u32 p = o + 2 * ncont + 2 + g.u16_at(o + 2 * ncont);  // skip instructions
  if (p > g.n) return false;

  u8* fl = r.on + base;  // full flags first, reduced to the on-curve bit at the end
  for (u32 i = 0; i < n;) {
    if (p >= g.n) return false;
    u8 f = g.p[p++];
    fl[i++] = f;
    if (f & kRepeat) {
      if (p >= g.n) return false;
      u32 rep = g.p[p++];
      if (rep > n - i) return false;
      memset(fl + i, f, rep);
      i += rep;
    }
  }
  V2* pt = r.pts + base;
  i32 v = 0;
  for (u32 i = 0; i < n; i++) {
    u8 f = fl[i];
    if (f & kXShort) {
      if (p >= g.n) return false;
      i32 d = g.p[p++];
      v += (f & kXSame) ? d : -d;
    } else if (!(f & kXSame)) {
      if (!g.has(p, 2)) return false;
      v += g.i16_at(p);
      p += 2;
    }
    pt[i].x = (f32)v;
  }
  v = 0;
  for (u32 i = 0; i < n; i++) {
    u8 f = fl[i];
    if (f & kYShort) {
      if (p >= g.n) return false;
      i32 d = g.p[p++];
      v += (f & kYSame) ? d : -d;
    } else if (!(f & kYSame)) {
      if (!g.has(p, 2)) return false;
      v += g.i16_at(p);
      p += 2;
    }
    pt[i].y = (f32)v;
  }
  for (u32 i = 0; i < n; i++) {
    pt[i] = gfx::apply(m, pt[i]);
    fl[i] &= kOnCurve;
  }
  for (u32 i = 0; i < ncont; i++) r.ends[r.nends + i] = base + g.u16_at(o + 2 * i) + 1;
  r.nends += ncont;
  r.npts += n;
  return true;
}

enum : u16 {
  kArgWords = 0x0001,
  kArgsXY = 0x0002,
  kScale = 0x0008,
  kMore = 0x0020,
  kXYScale = 0x0040,
  kTwoByTwo = 0x0080,
  kScaledOffset = 0x0800,
  kUnscaledOffset = 0x1000,
};

struct Component {
  u16 flags = 0, glyph = 0;
  i32 arg1 = 0, arg2 = 0;
  f32 a = 1, b = 0, c = 0, d = 1;  // 2x2 transform (x' = a x + c y, y' = b x + d y)
};

f32 f2dot14(Span g, u32 o) { return (f32)g.i16_at(o) * (1.0f / 16384.0f); }

bool read_component(Span g, u32* off, Component* out) {
  u32 o = *off;
  if (!g.has(o, 4)) return false;
  Component c;
  c.flags = g.u16_at(o);
  c.glyph = g.u16_at(o + 2);
  o += 4;
  bool xy = c.flags & kArgsXY;
  if (c.flags & kArgWords) {
    if (!g.has(o, 4)) return false;
    c.arg1 = xy ? (i32)g.i16_at(o) : (i32)g.u16_at(o);
    c.arg2 = xy ? (i32)g.i16_at(o + 2) : (i32)g.u16_at(o + 2);
    o += 4;
  } else {
    if (!g.has(o, 2)) return false;
    c.arg1 = xy ? (i32)(i8)g.u8_at(o) : (i32)g.u8_at(o);
    c.arg2 = xy ? (i32)(i8)g.u8_at(o + 1) : (i32)g.u8_at(o + 1);
    o += 2;
  }
  if (c.flags & kScale) {
    if (!g.has(o, 2)) return false;
    c.a = c.d = f2dot14(g, o);
    o += 2;
  } else if (c.flags & kXYScale) {
    if (!g.has(o, 4)) return false;
    c.a = f2dot14(g, o);
    c.d = f2dot14(g, o + 2);
    o += 4;
  } else if (c.flags & kTwoByTwo) {
    if (!g.has(o, 8)) return false;
    c.a = f2dot14(g, o);
    c.b = f2dot14(g, o + 2);
    c.c = f2dot14(g, o + 4);
    c.d = f2dot14(g, o + 6);
    o += 8;
  }
  *off = o;
  *out = c;
  return true;
}

// Appends the points of glyph (transformed by m) to r.
bool collect(const Font& f, u16 glyph, const gfx::Xform& m, u32 depth, Raw& r) {
  if (++r.visits > kMaxVisits || depth > kMaxDepth) return false;
  Span g;
  if (!glyph_data(f, glyph, g)) return false;
  if (g.n == 0) return true;
  if (g.n < 10) return false;
  i32 ncont = g.i16_at(0);
  if (ncont >= 0) return decode_simple(g, (u32)ncont, m, r);

  u32 start = r.npts;
  for (u32 off = 10;;) {
    Component c;
    if (!read_component(g, &off, &c)) return false;
    gfx::Xform lin = {c.a, c.b, c.c, c.d, 0, 0};
    u32 base = r.npts;
    if (c.flags & kArgsXY) {
      V2 t = {(f32)c.arg1, (f32)c.arg2};
      // Offsets are unscaled unless the font asks otherwise (OpenType default on all platforms).
      if ((c.flags & kScaledOffset) && !(c.flags & kUnscaledOffset)) t = gfx::apply(lin, t);
      gfx::Xform cm = {c.a, c.b, c.c, c.d, t.x, t.y};
      if (!collect(f, c.glyph, gfx::compose(m, cm), depth + 1, r)) return false;
    } else {
      // Anchor points: move the component so its point arg2 lands on point arg1 of the glyph so
      // far. Both points are already in the outer space, so the offset is computed there.
      if (!collect(f, c.glyph, gfx::compose(m, lin), depth + 1, r)) return false;
      u32 parent = start + (u32)c.arg1, child = base + (u32)c.arg2;
      if (parent >= base || child >= r.npts) return false;
      V2 d = r.pts[parent] - r.pts[child];
      for (u32 i = base; i < r.npts; i++) r.pts[i] += d;
    }
    if (!(c.flags & kMore)) return true;
  }
}

// One closed contour of quadratic B-spline points: consecutive off-curve points imply an
// on-curve point halfway between them.
void emit_contour(const V2* p, const u8* on, u32 n, gfx::Path* out) {
  V2 start;
  u32 i = 0, end = n;
  if (on[0]) {
    start = p[0];
    i = 1;
  } else if (on[n - 1]) {
    start = p[n - 1];
    end = n - 1;
  } else {
    start = (p[0] + p[n - 1]) * 0.5f;
  }
  out->move_to(start);
  bool pending = false;
  V2 ctrl;
  for (; i < end; i++) {
    if (on[i]) {
      if (pending) out->quad_to(ctrl, p[i]);
      else out->line_to(p[i]);
      pending = false;
    } else {
      if (pending) out->quad_to(ctrl, (ctrl + p[i]) * 0.5f);
      ctrl = p[i];
      pending = true;
    }
  }
  if (pending) out->quad_to(ctrl, start);
  out->close();
}

// ------------------------------------------------------------------------------------------
// CFF (Type 2 charstrings). Offsets inside the CFF table; the Span is the table.

// Limits for untrusted charstrings: subroutine nesting (the format allows 10), operators run per
// glyph, argument stack (the format allows 48).
constexpr u32 kCffMaxDepth = 10;
constexpr u32 kCffMaxOps = 1u << 16;
constexpr u32 kCffStack = 48;

struct CffIndex {
  u32 off = 0;  // the count field
  u32 count = 0;
  u32 off_size = 0;
  u32 base = 0;  // offsets are 1-based from here
};

u32 cff_offset(Span s, u32 o, u32 size) {
  u32 v = 0;
  for (u32 i = 0; i < size; i++) v = v << 8 | s.u8_at(o + i);
  return v;
}

// Parses the INDEX at off; *end receives the offset just past it.
bool cff_index(Span s, u32 off, CffIndex* out, u32* end) {
  if (!s.has(off, 2)) return false;
  u32 count = s.u16_at(off);
  if (count == 0) {
    *out = {off, 0, 0, 0};
    *end = off + 2;
    return true;
  }
  u32 os = s.u8_at(off + 2);
  if (os < 1 || os > 4 || !s.has(off + 3, (count + 1) * os)) return false;
  u32 base = off + 3 + (count + 1) * os - 1;
  u64 last = cff_offset(s, off + 3 + count * os, os);
  if (last < 1 || base + last > s.n) return false;
  *out = {off, count, os, base};
  *end = (u32)(base + last);
  return true;
}

Span cff_item(Span s, const CffIndex& x, u32 i) {
  if (i >= x.count) return {};
  u32 a = cff_offset(s, x.off + 3 + i * x.off_size, x.off_size);
  u32 b = cff_offset(s, x.off + 3 + (i + 1) * x.off_size, x.off_size);
  if (a < 1 || b < a || (u64)x.base + b > s.n) return {};
  return Span{s.p + x.base + a, b - a};
}

// Finds operator op (two-byte operators as 1200 + second byte) in a DICT and copies up to max of
// its operands. Returns the operand count, -1 when absent.
i32 cff_dict(Span d, u32 op, f64* args, u32 max) {
  f64 stack[48];
  u32 n = 0;
  for (u32 i = 0; i < d.n;) {
    u32 b = d.p[i++];
    if (b <= 21) {
      u32 o = b;
      if (b == 12) o = 1200 + d.u8_at(i++);
      if (o == op) {
        u32 c = min(n, max);
        for (u32 k = 0; k < c; k++) args[k] = stack[k];
        return (i32)c;
      }
      n = 0;
      continue;
    }
    f64 v = 0;
    if (b >= 32 && b <= 246) {
      v = (f64)((i32)b - 139);
    } else if (b >= 247 && b <= 250) {
      v = (f64)(((i32)b - 247) * 256 + d.u8_at(i) + 108);
      i += 1;
    } else if (b >= 251 && b <= 254) {
      v = (f64)(-((i32)b - 251) * 256 - d.u8_at(i) - 108);
      i += 1;
    } else if (b == 28) {
      v = (f64)d.i16_at(i);
      i += 2;
    } else if (b == 29) {
      v = (f64)(i32)d.u32_at(i);
      i += 4;
    } else if (b == 30) {  // real: nibbles up to an 0xf nibble (the value itself is never needed)
      while (i < d.n) {
        u32 nb = d.p[i++];
        if ((nb & 0xF) == 0xF || (nb >> 4) == 0xF) break;
      }
    } else {
      return -1;  // reserved
    }
    if (n < IW_COUNT(stack)) stack[n++] = v;
  }
  return -1;
}

// Local subroutines of the Private DICT at [off, off + size) of the CFF table (0: none).
u32 cff_private_subrs(Span cff, u32 size, u32 off) {
  Span priv = cff.sub(off, size);
  f64 a[1];
  if (cff_dict(priv, 19, a, 1) != 1 || a[0] <= 0 || a[0] >= cff.n) return 0;
  u64 subrs = (u64)off + (u64)a[0];
  return subrs < cff.n ? (u32)subrs : 0;
}

// Font DICT of a glyph in a CID-keyed font (FDSelect formats 0 and 3), -1 when invalid.
i32 cff_fd(Span cff, u32 fdselect, u16 glyph) {
  u32 fmt = cff.u8_at(fdselect);
  if (fmt == 0) return cff.has(fdselect + 1 + glyph, 1) ? cff.u8_at(fdselect + 1 + glyph) : -1;
  if (fmt != 3) return -1;
  u32 n = cff.u16_at(fdselect + 1);
  if (n == 0 || !cff.has(fdselect + 3, 3 * n + 2)) return -1;
  u32 lo = 0, hi = n;  // last range whose first glyph <= glyph
  while (hi - lo > 1) {
    u32 mid = (lo + hi) / 2;
    if (cff.u16_at(fdselect + 3 + 3 * mid) <= glyph) lo = mid;
    else hi = mid;
  }
  u32 first = cff.u16_at(fdselect + 3 + 3 * lo);
  u32 next = lo + 1 < n ? cff.u16_at(fdselect + 3 + 3 * (lo + 1)) : cff.u16_at(fdselect + 3 + 3 * n);
  if (glyph < first || glyph >= next) return -1;
  return cff.u8_at(fdselect + 3 + 3 * lo + 2);
}

u32 cff_bias(u32 count) { return count < 1240 ? 107 : count < 33900 ? 1131 : 32768; }

// Operand to integer: arithmetic operators can produce huge values or NaN in corrupt charstrings,
// and converting those directly is undefined behavior.
i32 cff_int(f32 v) { return v == v ? (i32)clamp(v, -1e6f, 1e6f) : 0; }

struct CffRun {
  Span cff;
  CffIndex gsubrs, subrs;
  gfx::Path* out = nullptr;
  f32 stack[kCffStack];
  u32 sp = 0;
  f32 transient[32] = {};
  V2 pen;
  bool open = false;
  bool done = false;
  u32 stems = 0;
  u32 ops = 0;
};

void cff_close(CffRun& r) {
  if (r.open) r.out->close();
  r.open = false;
}

void cff_move(CffRun& r, f32 dx, f32 dy) {
  cff_close(r);
  r.pen = r.pen + V2{dx, dy};
  r.out->move_to(r.pen);
  r.open = true;
}

void cff_line(CffRun& r, f32 dx, f32 dy) {
  if (!r.open) cff_move(r, 0, 0);
  r.pen = r.pen + V2{dx, dy};
  r.out->line_to(r.pen);
}

void cff_curve(CffRun& r, f32 dx1, f32 dy1, f32 dx2, f32 dy2, f32 dx3, f32 dy3) {
  if (!r.open) cff_move(r, 0, 0);
  V2 a = r.pen + V2{dx1, dy1};
  V2 b = a + V2{dx2, dy2};
  r.pen = b + V2{dx3, dy3};
  r.out->cubic_to(a, b, r.pen);
}

bool cff_exec(CffRun& r, Span code, u32 depth) {
  if (depth > kCffMaxDepth) return false;
  f32* s = r.stack;
  for (u32 i = 0; i < code.n && !r.done;) {
    if (++r.ops > kCffMaxOps) return false;
    u32 b = code.p[i++];
    if (b >= 32 || b == 28) {
      f32 v;
      if (b == 28) {
        v = (f32)code.i16_at(i);
        i += 2;
      } else if (b <= 246) {
        v = (f32)((i32)b - 139);
      } else if (b <= 250) {
        v = (f32)(((i32)b - 247) * 256 + code.u8_at(i) + 108);
        i += 1;
      } else if (b <= 254) {
        v = (f32)(-((i32)b - 251) * 256 - code.u8_at(i) - 108);
        i += 1;
      } else {
        v = (f32)(i32)code.u32_at(i) * (1.0f / 65536.0f);
        i += 4;
      }
      if (i > code.n || r.sp >= kCffStack) return false;
      s[r.sp++] = v;
      continue;
    }
    u32 sp = r.sp, k = 0;
    switch (b) {
      case 1:  // hstem
      case 3:  // vstem
      case 18:  // hstemhm
      case 23:  // vstemhm
        r.stems += sp / 2;  // an odd count has the advance width first
        break;
      case 19:  // hintmask
      case 20:  // cntrmask: operands before the first mask are implicit vstems
        r.stems += sp / 2;
        i += (r.stems + 7) / 8;
        break;
      case 21:  // rmoveto (the advance width may come first: use the last operands)
        if (sp < 2) return false;
        cff_move(r, s[sp - 2], s[sp - 1]);
        break;
      case 22:  // hmoveto
        if (sp < 1) return false;
        cff_move(r, s[sp - 1], 0);
        break;
      case 4:  // vmoveto
        if (sp < 1) return false;
        cff_move(r, 0, s[sp - 1]);
        break;
      case 5:  // rlineto
        if (sp < 2) return false;
        for (; k + 1 < sp; k += 2) cff_line(r, s[k], s[k + 1]);
        break;
      case 6:  // hlineto: alternating horizontal and vertical lines
      case 7:  // vlineto
        if (sp < 1) return false;
        for (bool h = b == 6; k < sp; k++, h = !h) {
          if (h) cff_line(r, s[k], 0);
          else cff_line(r, 0, s[k]);
        }
        break;
      case 8:  // rrcurveto
        if (sp < 6) return false;
        for (; k + 5 < sp; k += 6) cff_curve(r, s[k], s[k + 1], s[k + 2], s[k + 3], s[k + 4], s[k + 5]);
        break;
      case 24:  // rcurveline
        if (sp < 8) return false;
        for (; k + 5 < sp - 2; k += 6) cff_curve(r, s[k], s[k + 1], s[k + 2], s[k + 3], s[k + 4], s[k + 5]);
        cff_line(r, s[k], s[k + 1]);
        break;
      case 25:  // rlinecurve
        if (sp < 8) return false;
        for (; k + 1 < sp - 6; k += 2) cff_line(r, s[k], s[k + 1]);
        cff_curve(r, s[k], s[k + 1], s[k + 2], s[k + 3], s[k + 4], s[k + 5]);
        break;
      case 26:  // vvcurveto
      case 27: {  // hhcurveto
        if (sp < 4) return false;
        f32 f = 0;
        if (sp & 1) f = s[k++];
        for (; k + 3 < sp; k += 4, f = 0) {
          if (b == 27) cff_curve(r, s[k], f, s[k + 1], s[k + 2], s[k + 3], 0);
          else cff_curve(r, f, s[k], s[k + 1], s[k + 2], 0, s[k + 3]);
        }
        break;
      }
      case 30:  // vhcurveto: alternating, a fifth operand of the last curve ends it off-axis
      case 31: {  // hvcurveto
        if (sp < 4) return false;
        for (bool h = b == 31; k + 3 < sp; k += 4, h = !h) {
          f32 last = sp - k == 5 ? s[k + 4] : 0;
          if (h) cff_curve(r, s[k], 0, s[k + 1], s[k + 2], last, s[k + 3]);
          else cff_curve(r, 0, s[k], s[k + 1], s[k + 2], s[k + 3], last);
        }
        break;
      }
      case 10:  // callsubr
      case 29: {  // callgsubr
        if (sp < 1) return false;
        const CffIndex& x = b == 10 ? r.subrs : r.gsubrs;
        i32 n = cff_int(s[--r.sp]) + (i32)cff_bias(x.count);
        if (n < 0) return false;
        Span sub = cff_item(r.cff, x, (u32)n);
        if (!sub.n || !cff_exec(r, sub, depth + 1)) return false;
        continue;  // the subroutine leaves its operands on the stack
      }
      case 11:  // return
        return true;
      case 14:  // endchar (four extra operands: the deprecated seac accent composition, ignored)
        cff_close(r);
        r.done = true;
        break;
      case 12: {
        u32 e = code.u8_at(i++);
        switch (e) {
          case 35:  // flex
            if (sp < 13) return false;
            cff_curve(r, s[0], s[1], s[2], s[3], s[4], s[5]);
            cff_curve(r, s[6], s[7], s[8], s[9], s[10], s[11]);
            break;
          case 34:  // hflex
            if (sp < 7) return false;
            cff_curve(r, s[0], 0, s[1], s[2], s[3], 0);
            cff_curve(r, s[4], 0, s[5], -s[2], s[6], 0);
            break;
          case 36:  // hflex1
            if (sp < 9) return false;
            cff_curve(r, s[0], s[1], s[2], s[3], s[4], 0);
            cff_curve(r, s[5], 0, s[6], s[7], s[8], -(s[1] + s[3] + s[7]));
            break;
          case 37: {  // flex1
            if (sp < 11) return false;
            f32 dx = s[0] + s[2] + s[4] + s[6] + s[8], dy = s[1] + s[3] + s[5] + s[7] + s[9];
            f32 x6 = s[10], y6 = s[10];
            if (fabsf(dx) > fabsf(dy)) y6 = -dy;
            else x6 = -dx;
            cff_curve(r, s[0], s[1], s[2], s[3], s[4], s[5]);
            cff_curve(r, s[6], s[7], s[8], s[9], x6, y6);
            break;
          }
          // Arithmetic and storage operators: results stay on the stack.
          case 3:  // and
          case 4:  // or
          case 10:  // add
          case 11:  // sub
          case 12:  // div
          case 15:  // eq
          case 24: {  // mul
            if (sp < 2) return false;
            f32 x = s[sp - 2], y = s[sp - 1], v = 0;
            if (e == 3) v = (x != 0 && y != 0) ? 1.0f : 0.0f;
            else if (e == 4) v = (x != 0 || y != 0) ? 1.0f : 0.0f;
            else if (e == 10) v = x + y;
            else if (e == 11) v = x - y;
            else if (e == 12) v = y != 0 ? x / y : 0;
            else if (e == 15) v = x == y ? 1.0f : 0.0f;
            else v = x * y;
            s[sp - 2] = v;
            r.sp = sp - 1;
            continue;
          }
          case 5:  // not
          case 9:  // abs
          case 14:  // neg
          case 26:  // sqrt
            if (sp < 1) return false;
            if (e == 5) s[sp - 1] = s[sp - 1] == 0 ? 1.0f : 0.0f;
            else if (e == 9) s[sp - 1] = fabsf(s[sp - 1]);
            else if (e == 14) s[sp - 1] = -s[sp - 1];
            else s[sp - 1] = sqrtf(max(s[sp - 1], 0.0f));
            continue;
          case 18:  // drop
            if (sp < 1) return false;
            r.sp--;
            continue;
          case 27:  // dup
            if (sp < 1 || sp >= kCffStack) return false;
            s[sp] = s[sp - 1];
            r.sp++;
            continue;
          case 28:  // exch
            if (sp < 2) return false;
            swap(s[sp - 2], s[sp - 1]);
            continue;
          case 29: {  // index
            if (sp < 1) return false;
            i32 n = cff_int(s[sp - 1]);
            if (n < 0) n = 0;
            if ((u32)n + 1 >= sp) return false;
            s[sp - 1] = s[sp - 2 - (u32)n];
            continue;
          }
          case 30: {  // roll
            if (sp < 2) return false;
            i32 n = cff_int(s[sp - 2]), j = cff_int(s[sp - 1]);
            r.sp = sp - 2;
            if (n == 0) continue;
            if (n < 0 || (u32)n > r.sp) return false;
            f32* base = s + r.sp - n;
            j = ((j % n) + n) % n;
            for (i32 t = 0; t < j; t++) {
              f32 last = base[n - 1];
              memmove(base + 1, base, (usize)(n - 1) * sizeof(f32));
              base[0] = last;
            }
            continue;
          }
          case 20: {  // put
            if (sp < 2) return false;
            i32 n = cff_int(s[sp - 1]);
            if (n >= 0 && n < 32) r.transient[n] = s[sp - 2];
            r.sp = sp - 2;
            continue;
          }
          case 21: {  // get
            if (sp < 1) return false;
            i32 n = cff_int(s[sp - 1]);
            s[sp - 1] = n >= 0 && n < 32 ? r.transient[n] : 0;
            continue;
          }
          case 22: {  // ifelse
            if (sp < 4) return false;
            f32 v = s[sp - 2] <= s[sp - 1] ? s[sp - 4] : s[sp - 3];
            s[sp - 4] = v;
            r.sp = sp - 3;
            continue;
          }
          case 23:  // random
            if (sp >= kCffStack) return false;
            s[r.sp++] = 0.5f;
            continue;
          default:
            return false;
        }
        break;
      }
      default:
        return false;  // reserved operator
    }
    r.sp = 0;  // path, hint and subroutine-free operators clear the stack
  }
  return true;
}

bool cff_outline(const Font& f, u16 glyph, gfx::Path* out) {
  Span cff{f.data + f.cff_off, f.cff_len};
  CffIndex charstrings, gsubrs, subrs;
  u32 end;
  if (!cff_index(cff, f.cff_charstrings, &charstrings, &end) || !cff_index(cff, f.cff_gsubrs, &gsubrs, &end))
    return false;
  u32 local = f.cff_subrs;
  if (f.cff_fdarray) {
    CffIndex fds;
    i32 fd = cff_fd(cff, f.cff_fdselect, glyph);
    if (fd < 0 || !cff_index(cff, f.cff_fdarray, &fds, &end)) return false;
    f64 a[2];
    bool priv = cff_dict(cff_item(cff, fds, (u32)fd), 18, a, 2) == 2;
    priv = priv && a[0] >= 0 && a[1] >= 0 && a[0] < cff.n && a[1] < cff.n;
    local = priv ? cff_private_subrs(cff, (u32)a[0], (u32)a[1]) : 0;
  }
  subrs = {};
  if (local && !cff_index(cff, local, &subrs, &end)) subrs = {};
  Span code = cff_item(cff, charstrings, glyph);
  if (!code.n) return true;  // empty glyph
  CffRun r;
  r.cff = cff;
  r.gsubrs = gsubrs;
  r.subrs = subrs;
  r.out = out;
  bool ok = cff_exec(r, code, 0);
  cff_close(r);
  if (!ok) out->clear();
  return ok;
}

// Reads the CFF table directory: Top DICT, CharStrings, subroutines, CID structures.
bool cff_init(Font* f, Span file, Table t) {
  Span cff = file.sub(t.off, t.len);
  if (cff.u8_at(0) != 1) return false;  // CFF version 1 (CFF2 is the variable font format)
  u32 pos = cff.u8_at(2), end;
  CffIndex names, top, strings, gsubrs;
  if (!cff_index(cff, pos, &names, &end) || !cff_index(cff, end, &top, &end)) return false;
  if (!cff_index(cff, end, &strings, &end) || !cff_index(cff, end, &gsubrs, &pos)) return false;
  Span dict = cff_item(cff, top, 0);
  f64 a[4];
  if (cff_dict(dict, 1206, a, 1) == 1 && a[0] != 2) return false;  // CharstringType
  if (cff_dict(dict, 17, a, 1) != 1 || a[0] <= 0 || a[0] >= cff.n) return false;
  CffIndex charstrings;
  if (!cff_index(cff, (u32)a[0], &charstrings, &end)) return false;
  f->cff_charstrings = (u32)a[0];
  f->cff_gsubrs = gsubrs.off;
  if (cff_dict(dict, 1236, a, 1) == 1 && a[0] > 0 && a[0] < cff.n) {  // FDArray: CID-keyed
    f64 sel[1];
    if (cff_dict(dict, 1237, sel, 1) != 1 || sel[0] <= 0 || sel[0] >= cff.n) return false;
    f->cff_fdarray = (u32)a[0];
    f->cff_fdselect = (u32)sel[0];
  } else if (cff_dict(dict, 18, a, 2) == 2 && a[0] >= 0 && a[1] >= 0 && a[0] < cff.n && a[1] < cff.n) {
    f->cff_subrs = cff_private_subrs(cff, (u32)a[0], (u32)a[1]);
  }
  f->cff = true;
  f->cff_off = t.off;
  f->cff_len = t.len;
  return charstrings.count >= f->num_glyphs;
}

// ------------------------------------------------------------------------------------------
// OpenType layout (GSUB, GPOS). Offsets inside the table; the Span is the table.

// Index of g in a Coverage table, -1 when not covered.
i32 ot_coverage(Span t, u32 off, u16 g) {
  u32 fmt = t.u16_at(off), n = t.u16_at(off + 2);
  if (fmt == 1) {
    u32 lo = 0, hi = n;
    while (lo < hi) {
      u32 mid = (lo + hi) / 2;
      u16 v = t.u16_at(off + 4 + 2 * mid);
      if (v == g) return t.has(off + 4 + 2 * mid, 2) ? (i32)mid : -1;
      if (v < g) lo = mid + 1;
      else hi = mid;
    }
  } else if (fmt == 2) {
    u32 lo = 0, hi = n;
    while (lo < hi) {
      u32 mid = (lo + hi) / 2;
      u32 rec = off + 4 + 6 * mid;
      if (t.u16_at(rec + 2) < g) {
        lo = mid + 1;
      } else if (t.u16_at(rec) > g) {
        hi = mid;
      } else {
        return t.has(rec, 6) ? (i32)(t.u16_at(rec + 4) + (g - t.u16_at(rec))) : -1;
      }
    }
  }
  return -1;
}

// Class of g in a ClassDef table (0 when not listed).
u32 ot_class(Span t, u32 off, u16 g) {
  u32 fmt = t.u16_at(off);
  if (fmt == 1) {
    u32 start = t.u16_at(off + 2), n = t.u16_at(off + 4);
    return g >= start && g - start < n ? t.u16_at(off + 6 + 2 * (g - start)) : 0;
  }
  if (fmt == 2) {
    u32 lo = 0, hi = t.u16_at(off + 2);
    while (lo < hi) {
      u32 mid = (lo + hi) / 2;
      u32 rec = off + 4 + 6 * mid;
      if (t.u16_at(rec + 2) < g) lo = mid + 1;
      else if (t.u16_at(rec) > g) hi = mid;
      else return t.u16_at(rec + 4);
    }
  }
  return 0;
}

Span layout_table(const Font& f, bool gpos) {
  u32 off = gpos ? f.gpos : f.gsub, len = gpos ? f.gpos_len : f.gsub_len;
  Span t{f.data + off, len};
  return len >= 10 && t.u16_at(0) == 1 ? t : Span{};
}

// The subtables of a lookup, with extension subtables resolved to the real ones.
struct Lookup {
  u32 off = 0;
  u16 type = 0, count = 0;
};

bool ot_lookup(Span t, u16 index, Lookup* out) {
  u32 list = t.u16_at(8);
  if (!list || !t.has(list, 2) || index >= t.u16_at(list) || !t.has(list + 2 + 2u * index, 2)) return false;
  u32 rel = t.u16_at(list + 2 + 2u * index);
  if (!rel) return false;
  u32 off = list + rel;
  if (!t.has(off, 6)) return false;
  u16 count = (u16)min<u32>(t.u16_at(off + 4), (t.n - (off + 6)) / 2);
  *out = {off, t.u16_at(off), count};
  return true;
}

// Offset of subtable j of l, and its type after following an extension (ext_type: 7 for GSUB, 9
// for GPOS). 0 when invalid.
u32 ot_subtable(Span t, const Lookup& l, u32 j, u16 ext_type, u16* type) {
  if (!t.has(l.off + 6 + 2 * j, 2)) return 0;
  u32 rel = t.u16_at(l.off + 6 + 2 * j);
  if (!rel || !t.has(l.off + rel, 2)) return 0;
  u32 st = l.off + rel;
  *type = l.type;
  if (l.type != ext_type) return st;
  if (!t.has(st, 8) || t.u16_at(st) != 1) return 0;
  *type = t.u16_at(st + 2);
  u32 ext_rel = t.u32_at(st + 4);
  if (!ext_rel) return 0;
  u64 real = (u64)st + ext_rel;
  return real < t.n && t.has((u32)real, 2) && *type != ext_type ? (u32)real : 0;
}

u32 value_size(u32 format) { return 2u * (u32)__builtin_popcount(format & 0xFF); }

// Reads the placement and advance fields of a ValueRecord (device tables are ignored).
void read_value(Span t, u32 off, u32 format, i16* x_place, i16* y_place, i16* x_adv) {
  u32 o = off;
  if (format & 1) {
    *x_place = (i16)(*x_place + t.i16_at(o));
    o += 2;
  }
  if (format & 2) {
    *y_place = (i16)(*y_place + t.i16_at(o));
    o += 2;
  }
  if (format & 4) *x_adv = (i16)(*x_adv + t.i16_at(o));
}

// ------------------------------------------------------------------------------------------
// Names

// Appends UTF-16BE text as UTF-8.
void append_utf16be(String* out, Span s) {
  for (u32 i = 0; i + 1 < s.n; i += 2) {
    u32 c = s.u16_at(i);
    if (c >= 0xD800 && c < 0xDC00 && i + 3 < s.n) {
      u32 lo = s.u16_at(i + 2);
      if (lo >= 0xDC00 && lo < 0xE000) {
        c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
        i += 2;
      }
    }
    char buf[4];
    out->append(Str(buf, utf8_encode(c, buf)));
  }
}

u16 g_next_id = 0;

// Top of a glyph's bounds in font units (x-height and cap height of fonts without OS/2 v2).
i16 glyph_top(const Font& f, u16 g) {
  if (!g) return 0;
  if (!f.cff) {
    Span d;
    return glyph_data(f, g, d) && d.n >= 10 ? d.i16_at(8) : (i16)0;
  }
  gfx::Path p;
  if (!font_outline(f, g, &p) || p.points.len == 0) return 0;
  f32 y = gfx::bounds(p, {}).y1;
  if (!(y >= -32768.0f && y <= 32767.0f)) return 0;
  return (i16)y;
}

}  // namespace

u32 font_count(const u8* data, usize size) {
  if (size < 12) return 0;
  Span file{data, (u32)min<usize>(size, 0x7FFFFFFFu)};
  u32 version = file.u32_at(0);
  if (version == tag('t', 't', 'c', 'f')) return min(file.u32_at(8), (file.n - 12) / 4);
  bool sfnt = version == 0x00010000 || version == tag('t', 'r', 'u', 'e') || version == tag('O', 'T', 'T', 'O');
  return sfnt ? 1 : 0;
}

namespace {
bool face_directory(Span file, u32 index, u32& dir, bool& otto, String* err) {
  u32 version = file.u32_at(0);
  if (version == tag('t', 't', 'c', 'f')) {
    u64 rec = 12 + 4ull * index;
    if (index >= file.u32_at(8) || rec + 4 > file.n) return fail(err, "font index out of range");
    dir = file.u32_at((u32)rec);
    version = file.u32_at(dir);
  } else if (index != 0) {
    return fail(err, "font index out of range");
  }
  otto = version == tag('O', 'T', 'T', 'O');
  if (!otto && version != 0x00010000 && version != tag('t', 'r', 'u', 'e')) return fail(err, "not an OpenType font");
  if (!file.has(dir, 12)) return fail(err, "truncated table directory");
  return true;
}

// Locates and validates supported color tables (matching colr_v0_private.h, internal/sbix.h,
// internal/cbdt.h); also records whether any COLR v0 layer takes the foreground text color.
void color_init(Font* f, Span file, u32 dir, Table sbix, Table cbdt, Table cblc, bool has_sbix, bool has_cbdt) {
  Table colr = find_table(file, dir, tag('C', 'O', 'L', 'R'));
  Table cpal = find_table(file, dir, tag('C', 'P', 'A', 'L'));
  if (detail::valid_colr_v0({file.p + colr.off, colr.len}, {file.p + cpal.off, cpal.len})) {
    f->colr = colr.off;
    f->colr_len = colr.len;
    f->cpal = cpal.off;
    f->cpal_len = cpal.len;
    f->color |= ColorLayers;
    Span c = file.sub(colr.off, colr.len);
    u32 at = c.u32_at(8), count = c.u16_at(12);
    for (u32 i = 0; i < count; i++)
      if (c.u16_at(at + 4 * i + 2) == 0xFFFF) {
        f->color |= ColorForeground;
        break;
      }
  }
  if (has_sbix) {
    f->sbix = sbix.off;
    f->sbix_len = sbix.len;
    f->color |= ColorSbix;
  }
  if (has_cbdt) {
    f->cbdt = cbdt.off;
    f->cbdt_len = cbdt.len;
    f->cblc = cblc.off;
    f->cblc_len = cblc.len;
    f->color |= ColorCbdt;
  }
}
}  // namespace

#if IW_OS_LINUX
namespace bitmap_discovery {
bool covers(const u8* data, usize size, u32 index, u32 cp) {
  if (size < 12 || size > 0x7fffffffu) return false;
  Span file{data, (u32)size};
  u32 dir = 0;
  bool otto;
  if (!face_directory(file, index, dir, otto, nullptr) || !file.has(dir + 12, 16u * file.u16_at(dir + 4)))
    return false;
  auto has = [&](u32 t) { return find_table(file, dir, t).len != 0; };
  if (!has(tag('s', 'b', 'i', 'x')) && !(has(tag('C', 'B', 'D', 'T')) && has(tag('C', 'B', 'L', 'C'))))
    return false;
  if (has(tag('g', 'l', 'y', 'f')) || has(tag('C', 'F', 'F', ' ')) || has(tag('C', 'F', 'F', '2'))) return false;
  Table maxp = find_table(file, dir, tag('m', 'a', 'x', 'p'));
  Font metadata;
  metadata.data = data;
  metadata.num_glyphs = file.sub(maxp.off, maxp.len).u16_at(4);
  return pick_cmap(&metadata, file, find_table(file, dir, tag('c', 'm', 'a', 'p'))) && lookup(metadata, cp);
}
}  // namespace bitmap_discovery
#endif

bool font_init(Font* f, const u8* data, usize size, u32 index, String* err) {
  IW_ASSERT(!f->data);
  if (size < 12 || size > 0x7FFFFFFFu) return fail(err, "not a font file");
  Span file{data, (u32)size};
  u32 dir = 0;
  bool otto;
  if (!face_directory(file, index, dir, otto, err)) return false;

  Table head = find_table(file, dir, tag('h', 'e', 'a', 'd'));
  Table hhea = find_table(file, dir, tag('h', 'h', 'e', 'a'));
  Table maxp = find_table(file, dir, tag('m', 'a', 'x', 'p'));
  Table cmap = find_table(file, dir, tag('c', 'm', 'a', 'p'));
  Table hmtx = find_table(file, dir, tag('h', 'm', 't', 'x'));
  Table loca = find_table(file, dir, tag('l', 'o', 'c', 'a'));
  Table glyf = find_table(file, dir, tag('g', 'l', 'y', 'f'));
  Table cff = find_table(file, dir, tag('C', 'F', 'F', ' '));
  Table sbix = find_table(file, dir, tag('s', 'b', 'i', 'x'));
  Table cbdt = find_table(file, dir, tag('C', 'B', 'D', 'T'));
  Table cblc = find_table(file, dir, tag('C', 'B', 'L', 'C'));
  bool truetype = loca.found && glyf.found;
  if (head.len < 54 || hhea.len < 36 || maxp.len < 6 || !cmap.found || !hmtx.found)
    return fail(err, "missing required tables");
  bool has_sbix = sbix.found && detail::valid_sbix({file.p + sbix.off, sbix.len});
  bool has_cbdt = cbdt.found && cblc.found && detail::valid_cbdt({file.p + cblc.off, cblc.len}, {file.p + cbdt.off, cbdt.len});
  if (!truetype && !cff.found && !has_sbix && !has_cbdt)
    return fail(err, otto ? "no CFF table" : "no glyph outlines (glyf, CFF) or bitmaps (sbix, CBDT)");

  Span hd = file.sub(head.off, head.len);
  u16 upem = hd.u16_at(18);
  i16 loca_format = hd.i16_at(50);
  if (upem < 16 || upem > 16384) return fail(err, "invalid unitsPerEm");
  if (truetype && loca_format != 0 && loca_format != 1) return fail(err, "invalid indexToLocFormat");
  Span hh = file.sub(hhea.off, hhea.len);
  u16 num_glyphs = file.sub(maxp.off, maxp.len).u16_at(4);
  u16 num_hmetrics = hh.u16_at(34);
  if (num_glyphs && !num_hmetrics) return fail(err, "no horizontal metrics");
  if (!pick_cmap(f, file, cmap)) return fail(err, "no Unicode cmap");

  f->data = data;
  f->size = (u32)size;
  f->collection_index = index;
  f->upem = upem;
  f->ascender = hh.i16_at(4);
  f->descender = hh.i16_at(6);
  f->line_gap = hh.i16_at(8);
  f->num_glyphs = num_glyphs;
  f->num_hmetrics = num_hmetrics;
  f->hmtx = hmtx.off;
  f->hmtx_len = hmtx.len;
  if (truetype) {
    f->long_loca = loca_format == 1;
    f->loca = loca.off;
    f->loca_len = loca.len;
    f->glyf = glyf.off;
    f->glyf_len = glyf.len;
  } else if (cff.found && !cff_init(f, file, cff)) {
    f->~Font();
    IW_NEW(f) Font();
    return fail(err, "invalid CFF table");
  }
  color_init(f, file, dir, sbix, cbdt, cblc, has_sbix, has_cbdt);

  Table os2 = find_table(file, dir, tag('O', 'S', '/', '2'));
  Table post = find_table(file, dir, tag('p', 'o', 's', 't'));
  f->italic = hd.u16_at(44) & 2;
  if (os2.len >= 78) {
    Span o = file.sub(os2.off, os2.len);
    u16 fs = o.u16_at(62);
    f->weight = (u16)clamp<u32>(o.u16_at(4), 1, 1000);
    f->width = (u16)clamp<u32>(o.u16_at(6), 1, 9);
    f->italic = f->italic || (fs & 0x201);  // ITALIC or OBLIQUE
    f->use_typo_metrics = fs & 0x80;
    f->subscript_size = o.i16_at(12);
    f->subscript_offset = o.i16_at(16);
    f->superscript_size = o.i16_at(20);
    f->superscript_offset = o.i16_at(24);
    f->strikeout_size = o.i16_at(26);
    f->strikeout_position = o.i16_at(28);
    f->typo_ascender = o.i16_at(68);
    f->typo_descender = o.i16_at(70);
    f->typo_line_gap = o.i16_at(72);
    f->win_ascent = o.u16_at(74);
    f->win_descent = o.u16_at(76);
    if (o.u16_at(0) >= 2 && os2.len >= 90) {
      f->x_height = o.i16_at(86);
      f->cap_height = o.i16_at(88);
    }
  } else if (hd.u16_at(44) & 1) {
    f->weight = 700;
  }
  if (post.len >= 16) {
    Span p = file.sub(post.off, post.len);
    f->italic_angle = (i16)((i32)p.u32_at(4) >> 16);
    f->underline_position = p.i16_at(8);
    f->underline_thickness = p.i16_at(10);
    f->fixed_pitch = p.u32_at(12) != 0;
  }
  Table name = find_table(file, dir, tag('n', 'a', 'm', 'e'));
  Table gsub = find_table(file, dir, tag('G', 'S', 'U', 'B'));
  Table gpos = find_table(file, dir, tag('G', 'P', 'O', 'S'));
  Table kern = find_table(file, dir, tag('k', 'e', 'r', 'n'));
  f->name = name.off;
  f->name_len = name.len;
#if IW_OS_MACOS || defined(IW_TEST_MAC_ASCENT)
  String family;
  Str family_name = font_family_name(*f, &family) ? family.str() : Str();
  f->mac_ascent_adjustment = family_name == "Times" || family_name == "Helvetica" || family_name == "Courier";
#endif
  f->gsub = gsub.off;
  f->gsub_len = gsub.len;
  f->gpos = gpos.off;
  f->gpos_len = gpos.len;
  f->kern = kern.off;
  f->kern_len = kern.len;

  if (++g_next_id == 0) g_next_id = 1;
  f->id = g_next_id;
  for (u32 cp = 0; cp < 128; cp++) f->ascii[cp] = lookup(*f, cp);
  if (!f->x_height) f->x_height = glyph_top(*f, f->ascii['x']);
  if (!f->cap_height) f->cap_height = glyph_top(*f, f->ascii['H']);
  return true;
}

bool font_load(Font* f, Str path, u32 index, String* err) {
  FileMap m;
  if (!file_map(path, &m)) {
    if (err) err->appendf("font: cannot open %.*s", (int)path.len(), path.ptr);
    return false;
  }
  if (!font_init(f, m.data, m.size, index, err)) {
    file_unmap(&m);
    f->~Font();
    IW_NEW(f) Font();
    return false;
  }
  f->file = m;
  return true;
}

void font_unload(Font* f) {
  if (f->file.data) file_unmap(&f->file);
  f->~Font();
  IW_NEW(f) Font();
}

u16 font_glyph(const Font& f, u32 codepoint) {
  if (codepoint < 128) return f.ascii[codepoint];
  return lookup(f, codepoint);
}

i32 font_advance(const Font& f, u16 glyph) {
  if (!f.num_hmetrics || glyph >= f.num_glyphs) return 0;
  u32 i = glyph < f.num_hmetrics ? glyph : f.num_hmetrics - 1u;
  return Span{f.data + f.hmtx, f.hmtx_len}.u16_at(4 * i);
}

bool font_outline(const Font& f, u16 glyph, gfx::Path* out) {
  out->clear();
  if (f.cff) return glyph < f.num_glyphs && cff_outline(f, glyph, out);
  Arena& a = scratch();
  ArenaScope scope(a);
  Raw r;
  r.arena = &a;
  if (!collect(f, glyph, gfx::Xform{}, 0, r)) return false;
  for (u32 c = 0, s = 0; c < r.nends; c++) {
    u32 e = r.ends[c];
    if (e - s >= 2) emit_contour(r.pts + s, r.on + s, e - s, out);  // 1-point contours are anchors
    s = e;
  }
  return true;
}

bool font_name(const Font& f, u16 name_id, String* out) {
  out->clear();
  Span t{f.data + f.name, f.name_len};
  u32 count = t.u16_at(2), strings = t.u16_at(4);
  i32 best = 0;
  u32 best_off = 0, best_len = 0;
  bool utf16 = true;
  for (u32 i = 0; i < count; i++) {
    u32 rec = 6 + 12 * i;
    if (!t.has(rec, 12)) break;
    if (t.u16_at(rec + 6) != name_id) continue;
    u32 platform = t.u16_at(rec), encoding = t.u16_at(rec + 2), language = t.u16_at(rec + 4);
    i32 score = 0;
    if (platform == 3 && (encoding == 1 || encoding == 10)) score = language == 0x409 ? 5 : 4;
    else if (platform == 0) score = 3;
    else if (platform == 1 && encoding == 0) score = language == 0 ? 2 : 1;
    if (score <= best) continue;
    best = score;
    best_len = t.u16_at(rec + 8);
    best_off = strings + t.u16_at(rec + 10);
    utf16 = platform != 1;
  }
  Span s = t.sub(best_off, best_len);
  if (!best || !s.n) return false;
  if (utf16) {
    append_utf16be(out, s);
  } else {
    for (u32 i = 0; i < s.n; i++) out->append(s.p[i] < 0x80 ? (char)s.p[i] : '?');  // Mac Roman: ASCII only
  }
  return true;
}

bool font_family_name(const Font& f, String* out) { return font_name(f, 16, out) || font_name(f, 1, out); }

FontMetrics font_metrics(const Font& f, MetricsRule rule) {
  FontMetrics m = {(f32)f.ascender, -(f32)f.descender, (f32)f.line_gap};
  bool typo = f.use_typo_metrics && (f.typo_ascender || f.typo_descender);
  switch (rule) {
    case MetricsRule::Windows:
      if (typo) {
        m = {(f32)f.typo_ascender, -(f32)f.typo_descender, (f32)f.typo_line_gap};
      } else if (f.win_ascent || f.win_descent) {
        f32 hhea_spacing = m.ascent + m.descent + m.line_gap;
        m.ascent = (f32)f.win_ascent;
        m.descent = (f32)f.win_descent;
        m.line_gap = hhea_spacing - m.ascent - m.descent;
      }
      break;
    case MetricsRule::Mac:
      break;
    case MetricsRule::Linux:
      if (typo) m = {(f32)f.typo_ascender, -(f32)f.typo_descender, (f32)f.typo_line_gap};
      else if (!f.ascender && !f.descender) m = {(f32)f.typo_ascender, -(f32)f.typo_descender, (f32)f.typo_line_gap};
      break;
  }
  m.line_gap = max(m.line_gap, 0.0f);
  return m;
}

u32 font_feature_lookups(const Font& f, bool gpos, u32 script, u32 feature, u16* out, u32 max) {
  Span t = layout_table(f, gpos);
  if (!t.n || !max) return 0;
  u32 scripts = t.u16_at(4), features = t.u16_at(6);
  if (!scripts || !features || !t.has(scripts, 2) || !t.has(features, 2)) return 0;
  u32 nscripts = min<u32>(t.u16_at(scripts), (t.n - (scripts + 2)) / 6), sc = 0;
  const u32 tags[] = {script, tag('D', 'F', 'L', 'T'), tag('l', 'a', 't', 'n')};
  for (u32 want : tags) {
    for (u32 i = 0; i < nscripts && !sc; i++) {
      u32 rec = scripts + 2 + 6 * i;
      if (t.u32_at(rec) == want) {
        u32 sc_rel = t.u16_at(rec + 4);
        if (sc_rel && t.has(scripts + sc_rel, 4)) sc = scripts + sc_rel;
      }
    }
    if (sc) break;
  }
  if (!sc) return 0;
  u32 ls_rel = t.u16_at(sc);
  if (!ls_rel && t.u16_at(sc + 2) && t.has(sc + 8, 2)) ls_rel = t.u16_at(sc + 8);  // no default: the first language system
  if (!ls_rel || !t.has(sc + ls_rel, 6)) return 0;
  u32 ls = sc + ls_rel;
  u32 n = 0;
  u32 nfeat = min<u32>(t.u16_at(ls + 4), (t.n - (ls + 6)) / 2);
  u32 nfeatures = min<u32>(t.u16_at(features), (t.n - (features + 2)) / 6);
  u32 budget = min<u32>(max, 1024u) * 16 + 4096;  // caps aliased features and duplicate lookup indices
  // Check the required feature first so a huge feature list cannot starve it.
  for (u32 i = 0; i <= nfeat && budget; i++) {
    budget--;
    u32 fi = i == 0 ? t.u16_at(ls + 2) : t.u16_at(ls + 6 + 2 * (i - 1));
    if (fi >= nfeatures) continue;
    u32 rec = features + 2 + 6 * fi;
    if (t.u32_at(rec) != feature) continue;
    u32 ft_rel = t.u16_at(rec + 4);
    if (!ft_rel || !t.has(features + ft_rel, 4)) continue;
    u32 ft = features + ft_rel;
    u32 nl = min<u32>(t.u16_at(ft + 2), (t.n - (ft + 4)) / 2);
    for (u32 j = 0; j < nl && budget; j++) {
      budget--;
      u16 l = t.u16_at(ft + 4 + 2 * j);
      u32 lo = 0, hi = n;
      while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (out[mid] < l) lo = mid + 1;
        else hi = mid;
      }
      if (lo < n && out[lo] == l) continue;
      if (n == max) return n;
      memmove(out + lo + 1, out + lo, (n - lo) * sizeof(u16));
      out[lo] = l;
      n++;
    }
  }
  return n;
}

u32 font_substitute(const Font& f, u16 lookup_index, const u16* glyphs, u32 n, u16* out) {
  Span t = layout_table(f, false);
  Lookup l;
  if (!n || !t.n || !ot_lookup(t, lookup_index, &l)) return 0;
  u16 g = glyphs[0];
  u32 budget = 4096;  // caps aliased subtables and ligatures in a corrupt GSUB table
  for (u32 j = 0; j < l.count && budget; j++) {
    budget--;
    u16 type;
    u32 st = ot_subtable(t, l, j, 7, &type);
    if (!st || !t.has(st, 6)) continue;
    u32 fmt = t.u16_at(st);
    u32 cov_rel = t.u16_at(st + 2);
    if (!cov_rel) continue;
    i32 cov = ot_coverage(t, st + cov_rel, g);
    if (cov < 0) continue;
    if (type == 1) {
      if (fmt == 1) {
        *out = (u16)(g + t.u16_at(st + 4));
        return 1;
      }
      if (fmt == 2 && (u32)cov < t.u16_at(st + 4) && t.has(st + 6 + 2 * (u32)cov, 2)) {
        *out = t.u16_at(st + 6 + 2 * (u32)cov);
        return 1;
      }
    } else if (type == 4 && fmt == 1 && (u32)cov < t.u16_at(st + 4) && t.has(st + 6 + 2 * (u32)cov, 2)) {
      u32 set_rel = t.u16_at(st + 6 + 2 * (u32)cov);
      if (!set_rel || !t.has(st + set_rel, 2)) continue;
      u32 set = st + set_rel;
      u32 nligs = min<u32>(t.u16_at(set), (t.n - (set + 2)) / 2);
      for (u32 k = 0; k < nligs && budget; k++) {
        budget--;
        u32 lig_rel = t.u16_at(set + 2 + 2 * k);
        if (!lig_rel || !t.has(set + lig_rel, 4)) continue;
        u32 lig = set + lig_rel;
        u32 comps = t.u16_at(lig + 2);
        if (comps < 1 || comps > n || !t.has(lig + 4, 2 * (comps - 1))) continue;
        u32 c = 1;
        while (c < comps && budget && t.u16_at(lig + 4 + 2 * (c - 1)) == glyphs[c]) {
          c++;
          budget--;
        }
        if (c < comps) continue;
        *out = t.u16_at(lig);
        return comps;
      }
    }
  }
  return 0;
}

void font_lookup_coverage(const Font& f, u16 lookup_index, u64* bits) {
  if (!f.num_glyphs || !bits) return;
  Span t = layout_table(f, false);
  Lookup l;
  if (!t.n || !ot_lookup(t, lookup_index, &l)) return;
  u32 budget = 4u * f.num_glyphs + 1024;  // overlapping ranges of a corrupt table: cover everything
  auto mark = [&](u32 first, u32 last) {
    if (first <= last && first < f.num_glyphs) {
      bits[first >> 6] |= 1ull << (first & 63);
      for (u32 g = first + 1; g <= last && g < f.num_glyphs && budget; g++, budget--) bits[g >> 6] |= 1ull << (g & 63);
    }
  };
  for (u32 j = 0; j < l.count && budget; j++) {
    budget--;
    u16 type;
    u32 st = ot_subtable(t, l, j, 7, &type);
    if (!st || (type != 1 && type != 4) || !t.has(st, 4)) continue;
    u32 cov_rel = t.u16_at(st + 2);
    if (!cov_rel || !t.has(st + cov_rel, 4)) continue;
    u32 cov = st + cov_rel, fmt = t.u16_at(cov), n = t.u16_at(cov + 2);
    for (u32 i = 0; i < n && budget; i++) {
      budget--;
      if (fmt == 1 && t.has(cov + 4 + 2 * i, 2)) mark(t.u16_at(cov + 4 + 2 * i), t.u16_at(cov + 4 + 2 * i));
      else if (fmt == 2 && t.has(cov + 4 + 6 * i, 6)) mark(t.u16_at(cov + 4 + 6 * i), t.u16_at(cov + 6 + 6 * i));
      else break;
    }
  }
  if (!budget) memset(bits, 0xFF, ((usize)f.num_glyphs + 63) / 64 * sizeof(u64));
}

bool font_pair_adjust(const Font& f, u16 lookup_index, u16 left, u16 right, PairAdjust* out) {
  Span t = layout_table(f, true);
  Lookup l;
  if (!t.n || !ot_lookup(t, lookup_index, &l)) return false;
  for (u32 j = 0; j < l.count; j++) {
    u16 type;
    u32 st = ot_subtable(t, l, j, 9, &type);
    if (!st || type != 2) continue;
    i32 cov = ot_coverage(t, st + t.u16_at(st + 2), left);
    if (cov < 0) continue;
    u32 fmt = t.u16_at(st), vf1 = t.u16_at(st + 4), vf2 = t.u16_at(st + 6);
    u32 s1 = value_size(vf1), s2 = value_size(vf2);
    u32 rec = 0;
    if (fmt == 1) {
      if ((u32)cov >= t.u16_at(st + 8)) continue;
      u32 set = st + t.u16_at(st + 10 + 2 * (u32)cov);
      u32 size = 2 + s1 + s2, lo = 0, hi = t.u16_at(set);
      while (lo < hi) {  // records sorted by the second glyph
        u32 mid = (lo + hi) / 2;
        u16 g = t.u16_at(set + 2 + size * mid);
        if (g == right) {
          rec = set + 2 + size * mid + 2;
          break;
        }
        if (g < right) lo = mid + 1;
        else hi = mid;
      }
      if (!rec) continue;  // format 1 applies only to listed pairs
    } else if (fmt == 2) {
      u32 c1 = ot_class(t, st + t.u16_at(st + 8), left), c2 = ot_class(t, st + t.u16_at(st + 10), right);
      u32 n1 = t.u16_at(st + 12), n2 = t.u16_at(st + 14);
      if (c1 >= n1 || c2 >= n2) continue;
      rec = st + 16 + (c1 * n2 + c2) * (s1 + s2);
    } else {
      continue;
    }
    if (!t.has(rec, s1 + s2)) continue;
    PairAdjust a;
    read_value(t, rec, vf1, &a.x_place1, &a.y_place1, &a.x_advance1);
    read_value(t, rec + s1, vf2, &a.x_place2, &a.y_place2, &a.x_advance2);
    a.second_consumed = vf2 != 0;
    *out = a;
    return true;  // the first subtable covering the pair applies
  }
  return false;
}

i32 font_kern_pair(const Font& f, u16 left, u16 right) {
  Span k{f.data + f.kern, f.kern_len};
  if (k.n < 8) return 0;
  bool apple = k.u32_at(0) == 0x00010000;
  u32 n = apple ? k.u32_at(4) : k.u16_at(2), off = apple ? 8 : 4;
  u32 key = (u32)left << 16 | right;
  i32 sum = 0;
  for (u32 i = 0; i < n && i < 64 && k.has(off, apple ? 8 : 6); i++) {
    u32 len = apple ? k.u32_at(off) : k.u16_at(off + 2);
    u32 cov = apple ? k.u16_at(off + 4) : k.u16_at(off + 4);
    u32 format = apple ? cov & 0xFF : cov >> 8;
    bool horizontal = apple ? !(cov & 0x8000) : (cov & 1);
    bool cross = apple ? (cov & 0x4000) : (cov & 4);
    bool minimum = !apple && (cov & 2);
    u32 body = off + (apple ? 8 : 6);
    if (format == 0 && horizontal && !cross && !minimum) {
      u32 pairs = k.u16_at(body), lo = 0, hi = pairs;
      while (lo < hi) {  // pairs sorted by (left, right)
        u32 mid = (lo + hi) / 2;
        u32 rec = body + 8 + 6 * mid;
        if (!k.has(rec, 6)) {
          hi = mid;
          continue;
        }
        u32 v = k.u32_at(rec);
        if (v == key) {
          i32 value = k.i16_at(rec + 4);
          sum = !apple && (cov & 8) ? value : sum + value;  // override bit
          break;
        }
        if (v < key) lo = mid + 1;
        else hi = mid;
      }
    }
    // The 16-bit length of Windows subtables overflows for large pair lists: use the pair count.
    u32 size = format == 0 ? (apple ? 8u : 6u) + 8 + 6 * k.u16_at(body) : len;
    if (size == 0 || n == 1) break;
    off += size;
  }
  return sum;
}

}  // namespace iw::text
