// OS-independent parts of the platform backends (platform_util.h). Included by each backend.
#pragma once
#include "platform/platform_util.h"

#include <stdio.h>

namespace iw::platform::util {

static IW_INLINE u16 rd16(const u8* p) { return (u16)(p[0] | (p[1] << 8)); }
static IW_INLINE u32 rd32(const u8* p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static IW_INLINE void wr16(u8* p, u32 v) {
  p[0] = (u8)v;
  p[1] = (u8)(v >> 8);
}
static IW_INLINE void wr32(u8* p, u32 v) {
  p[0] = (u8)v;
  p[1] = (u8)(v >> 8);
  p[2] = (u8)(v >> 16);
  p[3] = (u8)(v >> 24);
}
static IW_INLINE void wr32be(u8* p, u32 v) {
  p[0] = (u8)(v >> 24);
  p[1] = (u8)(v >> 16);
  p[2] = (u8)(v >> 8);
  p[3] = (u8)v;
}
static IW_INLINE char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static IW_INLINE bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

static Str trim(Str s) {
  while (s.len() && is_space(s[0])) s = sub(s, 1);
  while (s.len() && is_space(s[s.len() - 1])) s = {s.ptr, s.len() - 1};
  return s;
}

static bool equal_nocase(Str a, Str b) {
  if (a.len() != b.len()) return false;
  for (usize i = 0; i < a.len(); i++)
    if (lower(a[i]) != lower(b[i])) return false;
  return true;
}

// Temporary memory for a conversion whose result is allocated from out: scratch, released when
// done, unless out is scratch itself (the temporaries then stay below the result).
struct Temp {
  Arena& arena;
  usize mark;
  bool release;
  explicit Temp(Arena& out)
      : arena(&out == &scratch() ? out : scratch()), mark(arena.pos), release(&out != &scratch()) {}
  ~Temp() {
    if (release) arena_reset(arena, mark);
  }
  Temp(const Temp&) = delete;
  Temp& operator=(const Temp&) = delete;
};

static Str copy_str(Arena& a, Str s) {
  if (!s.len()) return {};
  char* p = arena_array<char>(a, s.len() + 1);
  memcpy(p, s.ptr, s.len());
  p[s.len()] = 0;
  return Str(p, s.len());
}

char* cstr_dup(Arena& a, Str s) {
  char* p = arena_array<char>(a, s.len() + 1);
  if (s.len()) memcpy(p, s.ptr, s.len());
  p[s.len()] = 0;
  return p;
}

// Decodes the code point at s[i] (n units), advancing i. Unpaired surrogates are U+FFFD.
static u32 utf16_next(const u16* s, usize n, usize& i) {
  u32 c = s[i++];
  if (c >= 0xD800 && c <= 0xDBFF && i < n && s[i] >= 0xDC00 && s[i] <= 0xDFFF) return 0x10000 + ((c - 0xD800) << 10) + (s[i++] - 0xDC00u);
  if (c >= 0xD800 && c <= 0xDFFF) return 0xFFFD;
  return c;
}

static u32 utf8_len(u32 cp) { return cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4; }

// ---------------------------------------------------------------------------------------------
// Text

u16* utf8_to_utf16(Arena& a, Str s, usize* len) {
  usize units = 0;
  for (usize i = 0; i < s.len();) {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    units += cp >= 0x10000 ? 2 : 1;
  }
  u16* out = arena_array<u16>(a, units + 1);
  usize o = 0;
  for (usize i = 0; i < s.len();) {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    if (cp >= 0x10000) {
      out[o++] = (u16)(0xD800 + ((cp - 0x10000) >> 10));
      out[o++] = (u16)(0xDC00 + ((cp - 0x10000) & 0x3FF));
    } else {
      out[o++] = (u16)cp;
    }
  }
  out[o] = 0;
  if (len) *len = o;
  return out;
}

Str latin1_to_utf8(Arena& a, Str s) {
  usize bytes = 0;
  for (char c : s) bytes += (u8)c < 0x80 ? 1 : 2;
  char* out = arena_array<char>(a, bytes + 1);
  usize o = 0;
  for (char c : s) o += utf8_encode((u8)c, out + o);
  out[o] = 0;
  return Str(out, o);
}

Str sanitize_utf8(Arena& a, Str s) {
  while (s.len() && s[s.len() - 1] == 0) s = {s.ptr, s.len() - 1};
  usize bytes = 0;
  bool valid = true;
  for (usize i = 0; i < s.len();) {
    u32 cp;
    u32 n = utf8_decode(s.ptr + i, s.len() - i, &cp);
    if (cp == 0xFFFD && n == 1) {
      valid = false;
      bytes += 3;
    } else {
      bytes += n;
    }
    i += n;
  }
  if (valid) return s;
  char* out = arena_array<char>(a, bytes + 1);
  usize o = 0;
  for (usize i = 0; i < s.len();) {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    o += utf8_encode(cp, out + o);
  }
  out[o] = 0;
  return Str(out, o);
}

Str normalize_newlines(Arena& a, Str s) {
  if (find(s, '\r') < 0) return s;
  char* out = arena_array<char>(a, s.len() + 1);
  usize o = 0;
  for (usize i = 0; i < s.len(); i++) {
    if (s[i] != '\r') {
      out[o++] = s[i];
      continue;
    }
    out[o++] = '\n';
    if (i + 1 < s.len() && s[i + 1] == '\n') i++;
  }
  out[o] = 0;
  return Str(out, o);
}

Str lf_to_crlf(Arena& a, Str s) {
  usize extra = 0;
  for (usize i = 0; i < s.len(); i++)
    if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) extra++;
  if (!extra) return s;
  char* out = arena_array<char>(a, s.len() + extra + 1);
  usize o = 0;
  for (usize i = 0; i < s.len(); i++) {
    if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) out[o++] = '\r';
    out[o++] = s[i];
  }
  out[o] = 0;
  return Str(out, o);
}

// UTF-16 bytes in the given byte order as UTF-8.
static Str utf16_bytes_to_utf8(Arena& a, const u8* p, usize bytes, bool big_endian) {
  usize n = bytes / 2;
  Temp t(a);
  u16* units = arena_array<u16>(t.arena, n + 1);
  for (usize i = 0; i < n; i++) units[i] = big_endian ? (u16)((p[2 * i] << 8) | p[2 * i + 1]) : rd16(p + 2 * i);
  units[n] = 0;
  return utf16_to_utf8(a, units, n);
}

Str html_to_utf8(Arena& a, Slice<const u8> b) {
  if (b.len >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) return sanitize_utf8(a, Str((const char*)b.data + 3, b.len - 3));
  if (b.len >= 2 && b[0] == 0xFF && b[1] == 0xFE) return utf16_bytes_to_utf8(a, b.data + 2, b.len - 2, false);
  if (b.len >= 2 && b[0] == 0xFE && b[1] == 0xFF) return utf16_bytes_to_utf8(a, b.data + 2, b.len - 2, true);
  if (b.len >= 2 && b[0] && !b[1]) return utf16_bytes_to_utf8(a, b.data, b.len, false);
  if (b.len >= 2 && !b[0] && b[1]) return utf16_bytes_to_utf8(a, b.data, b.len, true);
  return sanitize_utf8(a, Str((const char*)b.data, b.len));
}

Str strip_meta_charset(Str html) {
  Str s = html;
  while (s.len() && is_space(s[0])) s = sub(s, 1);
  if (s.len() < 14 || !equal_nocase(sub(s, 0, 14), "<meta charset=")) return html;
  isize end = find(s, '>');
  return end < 0 ? html : sub(s, (usize)end + 1);
}

bool has_url_scheme(Str url) {
  usize i = 0;
  auto alpha = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
  while (i < url.len() && (alpha(url[i]) || (i && ((url[i] >= '0' && url[i] <= '9') || url[i] == '+' || url[i] == '-' || url[i] == '.'))))
    i++;
  return i >= 2 && i < url.len() && url[i] == ':';
}

u32 utf8_offset_of_utf16(const u16* s, usize n, usize off) {
  off = min(off, n);
  u32 bytes = 0;
  for (usize i = 0; i < off;) {
    u32 cp = utf16_next(s, n, i);
    if (i > off) break;  // off splits a surrogate pair: stop before it
    bytes += utf8_len(cp);
  }
  return bytes;
}

usize utf16_offset_of_utf8(Str s, usize off) {
  off = min(off, s.len());
  usize units = 0;
  for (usize i = 0; i < off;) {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    units += cp >= 0x10000 ? 2 : 1;
  }
  return units;
}

// ---------------------------------------------------------------------------------------------
// CF_HTML

static const char kCfPre[] = "<html>\r\n<body>\r\n<!--StartFragment-->";
static const char kCfPost[] = "<!--EndFragment-->\r\n</body>\r\n</html>";

Str cf_html_encode(Arena& a, Str fragment, Str source_url) {
  // Drop SourceURL when it contains a line break or NUL so it cannot forge CF_HTML headers or
  // truncate the payload before the HTML document.
  for (usize i = 0; i < source_url.len(); i++) {
    char c = source_url[i];
    if (c == '\r' || c == '\n' || c == '\0') {
      source_url = {};
      break;
    }
  }
  // Version:0.9 and four 10-digit offsets: 105 bytes, then the optional SourceURL line.
  usize header = 105 + (source_url.len() ? 12 + source_url.len() : 0);
  usize start_frag = header + sizeof kCfPre - 1;
  usize end_frag = start_frag + fragment.len();
  usize end_html = end_frag + sizeof kCfPost - 1;
  char* out = arena_array<char>(a, end_html + 1);
  int n = snprintf(out, 106,
                   "Version:0.9\r\nStartHTML:%010llu\r\nEndHTML:%010llu\r\nStartFragment:%010llu\r\nEndFragment:%010llu\r\n",
                   (unsigned long long)header, (unsigned long long)end_html, (unsigned long long)start_frag,
                   (unsigned long long)end_frag);
  IW_CHECK(n == 105);
  usize o = 105;
  if (source_url.len()) {
    memcpy(out + o, "SourceURL:", 10);
    memcpy(out + o + 10, source_url.ptr, source_url.len());
    memcpy(out + o + 10 + source_url.len(), "\r\n", 2);
    o += 12 + source_url.len();
  }
  memcpy(out + o, kCfPre, sizeof kCfPre - 1);
  o += sizeof kCfPre - 1;
  if (fragment.len()) memcpy(out + o, fragment.ptr, fragment.len());
  o += fragment.len();
  memcpy(out + o, kCfPost, sizeof kCfPost - 1);
  o += sizeof kCfPost - 1;
  IW_ASSERT(o == end_html);
  out[o] = 0;
  return Str(out, o);
}

// The integer of a header value, -1 when it is not one.
static i64 parse_offset(Str v) {
  v = trim(v);
  if (!v.len()) return -1;
  bool neg = v[0] == '-';
  if (neg) v = sub(v, 1);
  if (!v.len()) return -1;
  i64 r = 0;
  for (char c : v) {
    if (c < '0' || c > '9' || r > (i64)1 << 40) return -1;
    r = r * 10 + (c - '0');
  }
  return neg ? -1 : r;
}

// Finds a <!--name--> comment (any case, whitespace allowed around the name) at or after from:
// *begin is where the comment starts, *end where it ends.
static bool find_marker(Str s, Str name, usize from, usize* begin, usize* end) {
  for (isize at = find(s, Str("<!--"), from); at >= 0; at = find(s, Str("<!--"), (usize)at + 1)) {
    usize i = (usize)at + 4;
    while (i < s.len() && is_space(s[i])) i++;
    if (i + name.len() > s.len() || !equal_nocase(Str(s.ptr + i, name.len()), name)) continue;
    i += name.len();
    while (i < s.len() && is_space(s[i])) i++;
    if (i + 3 > s.len() || memcmp(s.ptr + i, "-->", 3) != 0) continue;
    *begin = (usize)at;
    *end = i + 3;
    return true;
  }
  return false;
}

bool cf_html_decode(Str data, CfHtml* out) {
  *out = {};
  isize nul = find(data, '\0');
  if (nul >= 0) data = {data.ptr, (usize)nul};
  i64 start_html = -1, end_html = -1, start_frag = -1, end_frag = -1;
  bool version = false;
  usize pos = 0;
  // Header lines "Name:value" until the HTML starts.
  while (pos < data.len() && data[pos] != '<') {
    usize eol = pos;
    while (eol < data.len() && data[eol] != '\r' && data[eol] != '\n') eol++;
    Str line = Str(data.ptr + pos, eol - pos);
    isize colon = find(line, ':');
    if (colon <= 0 && trim(line).len()) break;  // not a header line: the HTML starts here
    pos = eol;
    if (pos < data.len() && data[pos] == '\r') pos++;
    if (pos < data.len() && data[pos] == '\n') pos++;
    if (colon <= 0) continue;
    Str name = trim(sub(line, 0, (usize)colon)), value = sub(line, (usize)colon + 1);
    if (equal_nocase(name, "Version")) version = true;
    else if (equal_nocase(name, "StartHTML")) start_html = parse_offset(value);
    else if (equal_nocase(name, "EndHTML")) end_html = parse_offset(value);
    else if (equal_nocase(name, "StartFragment")) start_frag = parse_offset(value);
    else if (equal_nocase(name, "EndFragment")) end_frag = parse_offset(value);
    else if (equal_nocase(name, "SourceURL")) out->source_url = trim(value);
  }
  if (!version && start_frag < 0 && start_html < 0) return false;
  usize body = pos;  // first byte after the header
  i64 len = (i64)data.len();

  bool html_ok = start_html >= (i64)0 && end_html >= start_html && end_html <= len;
  out->html = html_ok ? Str(data.ptr + start_html, (usize)(end_html - start_html)) : sub(data, body);

  usize mb = 0, me = 0, eb = 0, ee = 0;
  bool markers = find_marker(data, "StartFragment", body, &mb, &me) && find_marker(data, "EndFragment", me, &eb, &ee);
  bool frag_ok = start_frag >= 0 && end_frag >= start_frag && end_frag <= len && start_frag >= (i64)body;
  if (frag_ok && (!markers || (start_frag == (i64)me && end_frag == (i64)eb))) {
    out->fragment = Str(data.ptr + start_frag, (usize)(end_frag - start_frag));
  } else if (markers) {
    out->fragment = Str(data.ptr + me, eb - me);
  } else if (frag_ok) {
    out->fragment = Str(data.ptr + start_frag, (usize)(end_frag - start_frag));
  } else {
    out->fragment = out->html;
  }
  return true;
}

// DROPFILES: DWORD pFiles; POINT pt; BOOL fNC; BOOL fWide; then the file list.
Slice<const Str> hdrop_paths(Arena& a, Slice<const u8> d) {
  if (d.len < 20) return {};
  u32 off = rd32(d.data);
  bool wide = rd32(d.data + 16) != 0;
  if (off < 20 || off >= d.len) return {};
  Array<Str> paths;
  usize i = off;
  while (i < d.len) {
    if (wide) {
      usize n = 0;
      while (i + 2 * n + 1 < d.len && rd16(d.data + i + 2 * n)) n++;
      if (!n) break;
      Temp t(a);
      u16* units = arena_array<u16>(t.arena, n);
      for (usize k = 0; k < n; k++) units[k] = rd16(d.data + i + 2 * k);
      paths.push(utf16_to_utf8(a, units, n));
      i += 2 * (n + 1);
    } else {
      usize n = 0;
      while (i + n < d.len && d[i + n]) n++;
      if (!n) break;
      paths.push(latin1_to_utf8(a, Str((const char*)d.data + i, n)));
      i += n + 1;
    }
  }
  Str* out = arena_array<Str>(a, paths.len);
  for (u32 k = 0; k < paths.len; k++) out[k] = paths[k];
  return {out, paths.len};
}

Slice<const u8> hdrop_encode(Arena& a, Slice<const Str> paths) {
  usize units = 1;
  for (Str p : paths) units += utf16_offset_of_utf8(p, p.len()) + 1;
  usize size = 20 + units * 2;
  u8* out = arena_array<u8>(a, size);
  memset(out, 0, size);
  wr32(out, 20);
  wr32(out + 16, 1);
  usize o = 20;
  for (Str p : paths) {
    ArenaScope scope(scratch());
    usize n = 0;
    u16* w = utf8_to_utf16(scratch(), p, &n);
    for (usize k = 0; k < n; k++, o += 2) wr16(out + o, w[k]);
    o += 2;  // the path's NUL
  }
  return {out, size};
}

// DROPEFFECT_COPY 1, DROPEFFECT_MOVE 2, DROPEFFECT_LINK 4.
DropEffect preferred_effect_parse(Slice<const u8> d) {
  if (d.len < 4) return DropCopy;
  u32 v = rd32(d.data);
  if (v & 1) return DropCopy;
  if (v & 2) return DropMove;
  if (v & 4) return DropLink;
  return DropCopy;
}

u32 preferred_effect_encode(DropEffect e) { return e == DropMove ? 2u : e == DropLink ? 4u : 1u | 4u; }

// ---------------------------------------------------------------------------------------------
// Images

struct CrcTable {
  u32 t[256];
  constexpr CrcTable() : t() {
    for (u32 n = 0; n < 256; n++) {
      u32 c = n;
      for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      t[n] = c;
    }
  }
};
static constexpr CrcTable kCrc;

u32 crc32(const u8* p, usize n, u32 crc) {
  crc = ~crc;
  for (usize i = 0; i < n; i++) crc = kCrc.t[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

u32 adler32(const u8* p, usize n, u32 adler) {
  u32 s1 = adler & 0xFFFF, s2 = adler >> 16;
  while (n) {
    usize k = min<usize>(n, 5552);  // the largest run whose sums cannot overflow 32 bits
    n -= k;
    for (usize i = 0; i < k; i++) {
      s1 += p[i];
      s2 += s1;
    }
    p += k;
    s1 %= 65521;
    s2 %= 65521;
  }
  return (s2 << 16) | s1;
}

static u8* png_chunk_begin(u8* o, u32 len, const char* type) {
  wr32be(o, len);
  memcpy(o + 4, type, 4);
  return o + 8;
}
static u8* png_chunk_end(u8* begin_of_type, u8* end) {
  wr32be(end, crc32(begin_of_type, (usize)(end - begin_of_type)));
  return end + 4;
}

Slice<const u8> png_encode_rgba(Arena& a, const u8* rgba, u32 w, u32 h, usize stride) {
  usize row = 1 + (usize)w * 4;
  usize raw = row * h;
  usize blocks = raw ? (raw + 65534) / 65535 : 1;
  usize zlen = 2 + raw + blocks * 5 + 4;
  if (zlen > 0x7FFFFFFF) return {};
  usize total = 8 + 25 + 12 + zlen + 12;
  u8* out = arena_array<u8>(a, total);
  static const u8 kSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  memcpy(out, kSig, 8);
  u8* o = png_chunk_begin(out + 8, 13, "IHDR");
  wr32be(o, w);
  wr32be(o + 4, h);
  o[8] = 8;   // bit depth
  o[9] = 6;   // RGBA
  o[10] = 0;  // deflate
  o[11] = 0;  // adaptive filtering (every row uses filter 0)
  o[12] = 0;  // no interlace
  o = png_chunk_end(out + 12, o + 13);

  u8* idat_type = o + 4;
  u8* z = png_chunk_begin(o, (u32)zlen, "IDAT");
  z[0] = 0x78;  // deflate, 32K window
  z[1] = 0x01;  // no preset dictionary, check bits
  z += 2;
  u32 adler = 1;
  usize pos = 0;  // position in the filtered image stream: a 0 filter byte, then each row
  for (usize b = 0; b < blocks; b++) {
    usize n = min<usize>(raw - pos, 65535);
    z[0] = b + 1 == blocks ? 1 : 0;
    wr16(z + 1, (u32)n);
    wr16(z + 3, (u32)(~n & 0xFFFF));
    u8* d = z + 5;
    for (usize left = n; left;) {
      usize y = pos / row, x = pos % row;
      usize k;
      if (x == 0) {
        *d = 0;
        k = 1;
      } else {
        k = min(left, row - x);
        memcpy(d, rgba + y * stride + (x - 1), k);
      }
      d += k;
      pos += k;
      left -= k;
    }
    adler = adler32(z + 5, n, adler);
    z = d;
  }
  wr32be(z, adler);
  z += 4;
  o = png_chunk_end(idat_type, z);
  o = png_chunk_begin(o, 0, "IEND");
  o = png_chunk_end(o - 4, o);
  IW_ASSERT((usize)(o - out) == total);
  return {out, total};
}

// Non-zero BI_BITFIELDS masks must be a single contiguous run of set bits so shifting by ctz
// yields a value in [0, (1 << bits) - 1] without overflowing v * 255.
static bool valid_channel_mask(u32 mask) {
  if (!mask) return true;
  u32 shift = (u32)__builtin_ctz(mask);
  u32 bits = (u32)__builtin_popcount(mask);
  return bits == 32 || (mask >> shift) == ((1u << bits) - 1);
}

// The value of a channel under mask, scaled to 8 bits.
static u8 mask_channel(u32 px, u32 mask) {
  if (!mask) return 0;
  IW_ASSERT(valid_channel_mask(mask));
  u32 shift = (u32)__builtin_ctz(mask);
  u32 bits = (u32)__builtin_popcount(mask);
  u32 v = (px & mask) >> shift;
  if (bits >= 8) return (u8)(v >> (bits - 8));
  return (u8)(v * 255 / ((1u << bits) - 1));
}

// pixel_off: where the pixels start, counted from the info header (BMP files say so); 0: right
// after the header, masks and palette.
static Slice<const u8> dib_convert(Arena& a, Slice<const u8> d, usize pixel_off) {
  if (d.len < 12) return {};
  u32 hsize = rd32(d.data);
  i64 w, h;
  u32 bpp, comp = 0, clr_used = 0;
  u32 masks[4] = {};  // red, green, blue, alpha
  bool core = hsize == 12;
  if (core) {
    w = rd16(d.data + 4);
    h = rd16(d.data + 6);
    bpp = rd16(d.data + 10);
  } else {
    if (hsize < 40 || hsize > d.len) return {};
    w = (i32)rd32(d.data + 4);
    h = (i32)rd32(d.data + 8);
    bpp = rd16(d.data + 14);
    comp = rd32(d.data + 16);
    clr_used = rd32(d.data + 32);
    if (hsize >= 52) {
      masks[0] = rd32(d.data + 40);
      masks[1] = rd32(d.data + 44);
      masks[2] = rd32(d.data + 48);
    }
    if (hsize >= 56) masks[3] = rd32(d.data + 52);
  }
  enum : u32 { kRgb = 0, kBitfields = 3, kJpeg = 4, kPng = 5, kAlphaBitfields = 6 };
  usize off = hsize;
  if (comp == kPng) {
    u32 size = rd32(d.data + 20);
    usize at = pixel_off ? pixel_off : off;
    if (at >= d.len) return {};
    usize n = size && size <= d.len - at ? size : d.len - at;
    return {d.data + at, n};
  }
  if (comp != kRgb && comp != kBitfields && comp != kAlphaBitfields) return {};  // RLE, JPEG
  if (w <= 0 || h == 0 || w > 65535 || h > 65535 || h < -65535) return {};
  bool top_down = h < 0;
  if (top_down) h = -h;
  usize stride = (((usize)w * bpp + 31) / 32) * 4;
  usize pixels = stride * (usize)h;
  if (comp == kBitfields || comp == kAlphaBitfields) {
    if (bpp != 16 && bpp != 32) return {};
    u32 n = comp == kAlphaBitfields ? 4 : 3;
    if (hsize == 40) {
      if (off + n * 4 > d.len) return {};
      for (u32 i = 0; i < n; i++) masks[i] = rd32(d.data + off + 4 * i);
      off += n * 4;
    } else if (!pixel_off && d.len - off >= pixels + 12 && rd32(d.data + off) == masks[0] &&
               rd32(d.data + off + 4) == masks[1] && rd32(d.data + off + 8) == masks[2]) {
      off += 12;  // masks repeated after a V4/V5 header, as some writers do
    }
    for (u32 m : masks)
      if (!valid_channel_mask(m)) return {};
  } else if (bpp == 16) {
    masks[0] = 0x7C00, masks[1] = 0x03E0, masks[2] = 0x001F, masks[3] = 0;
  } else if (bpp == 24 || bpp == 32) {
    masks[0] = 0xFF0000, masks[1] = 0xFF00, masks[2] = 0xFF, masks[3] = bpp == 32 ? 0xFF000000u : 0;
  } else if (bpp != 1 && bpp != 4 && bpp != 8) {
    return {};
  }
  u8 palette[256][4] = {};
  if (bpp <= 8) {
    u32 entries = clr_used && clr_used <= 256 ? clr_used : 1u << bpp;
    u32 esize = core ? 3 : 4;
    if (off + (usize)entries * esize > d.len) return {};
    for (u32 i = 0; i < entries; i++) {
      const u8* p = d.data + off + i * esize;
      palette[i][0] = p[2];
      palette[i][1] = p[1];
      palette[i][2] = p[0];
      palette[i][3] = 255;
    }
    off += (usize)entries * esize;
  }
  if (pixel_off) off = pixel_off;
  if (off > d.len || d.len - off < pixels) return {};
  const u8* src = d.data + off;

  Temp t(a);
  usize out_stride = (usize)w * 4;
  u8* rgba = arena_array<u8>(t.arena, out_stride * (usize)h);
  bool any_alpha = false;
  for (i64 y = 0; y < h; y++) {
    const u8* s = src + (top_down ? y : h - 1 - y) * stride;
    u8* o = rgba + (usize)y * out_stride;
    for (i64 x = 0; x < w; x++, o += 4) {
      if (bpp <= 8) {
        u32 bit = (u32)x * bpp;
        u32 idx = (s[bit >> 3] >> (8 - bpp - (bit & 7))) & ((1u << bpp) - 1);
        memcpy(o, palette[idx], 4);
        continue;
      }
      u32 px = bpp == 16 ? rd16(s + x * 2) : bpp == 24 ? (u32)s[x * 3] | ((u32)s[x * 3 + 1] << 8) | ((u32)s[x * 3 + 2] << 16) : rd32(s + x * 4);
      o[0] = mask_channel(px, masks[0]);
      o[1] = mask_channel(px, masks[1]);
      o[2] = mask_channel(px, masks[2]);
      o[3] = masks[3] ? mask_channel(px, masks[3]) : 255;
      any_alpha |= o[3] != 0;
    }
  }
  if (masks[3] && !any_alpha)  // alpha present in the layout but unused (most 32-bit DIBs): opaque
    for (usize i = 3; i < out_stride * (usize)h; i += 4) rgba[i] = 255;
  return png_encode_rgba(a, rgba, (u32)w, (u32)h, out_stride);
}

Slice<const u8> dib_to_png(Arena& a, Slice<const u8> dib) { return dib_convert(a, dib, 0); }

Slice<const u8> bmp_to_png(Arena& a, Slice<const u8> bmp) {
  if (bmp.len < 14 + 12 || bmp[0] != 'B' || bmp[1] != 'M') return {};
  u32 bits = rd32(bmp.data + 10);
  if (bits < 14 + 12 || bits >= bmp.len) return {};
  return dib_convert(a, {bmp.data + 14, bmp.len - 14}, bits - 14);
}

// ---------------------------------------------------------------------------------------------
// URIs

static int hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  c = lower(c);
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

Str percent_decode(Arena& a, Str s) {
  if (find(s, '%') < 0) return copy_str(a, s);
  char* out = arena_array<char>(a, s.len() + 1);
  usize o = 0;
  for (usize i = 0; i < s.len(); i++) {
    int hi, lo;
    if (s[i] == '%' && i + 2 < s.len() && (hi = hex_value(s[i + 1])) >= 0 && (lo = hex_value(s[i + 2])) >= 0) {
      out[o++] = (char)(hi * 16 + lo);
      i += 2;
    } else {
      out[o++] = s[i];
    }
  }
  out[o] = 0;
  return Str(out, o);
}

static bool uri_plain(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' ||
         c == '~' || c == '/' || c == ':';
}

Str file_uri(Arena& a, Str path) {
  usize n = 7 + 1;  // "file://" and a '/' before a drive letter
  for (char c : path) n += uri_plain(c) || c == '\\' ? 1 : 3;
  char* out = arena_array<char>(a, n + 1);
  memcpy(out, "file://", 7);
  usize o = 7;
  if (!path.len() || (path[0] != '/' && path[0] != '\\')) out[o++] = '/';
  static const char kHex[] = "0123456789ABCDEF";
  for (char c : path) {
    if (c == '\\') {
      out[o++] = '/';
    } else if (uri_plain(c)) {
      out[o++] = c;
    } else {
      out[o++] = '%';
      out[o++] = kHex[(u8)c >> 4];
      out[o++] = kHex[(u8)c & 15];
    }
  }
  out[o] = 0;
  return Str(out, o);
}

Str file_uri_path(Arena& a, Str uri) {
  uri = trim(uri);
  if (uri.len() < 5 || !equal_nocase(sub(uri, 0, 5), "file:")) return {};
  Str rest = sub(uri, 5);
  if (starts_with(rest, "//")) {
    rest = sub(rest, 2);
    isize slash = find(rest, '/');
    if (slash < 0) return {};
    Str host = sub(rest, 0, (usize)slash);
    if (host.len() && !equal_nocase(host, "localhost")) return {};
    rest = sub(rest, (usize)slash);
  }
  if (!starts_with(rest, "/")) return {};
  isize cut = find(rest, '#');
  if (cut >= 0) rest = {rest.ptr, (usize)cut};
  cut = find(rest, '?');
  if (cut >= 0) rest = {rest.ptr, (usize)cut};
  for (usize i = 0; i < rest.len(); i++) {
    if (rest[i] == '\0') return {};
    if (rest[i] == '%' && i + 2 < rest.len() && rest[i + 1] == '0' && rest[i + 2] == '0') return {};
  }
  Str path = percent_decode(a, rest);
  IW_ASSERT(find(path, '\0') < 0);
  // file:///C:/x (and file:///C:) is the Windows path C:/x (or C:).
  if (path.len() >= 3 && path[0] == '/' && ((lower(path[1]) >= 'a' && lower(path[1]) <= 'z')) && path[2] == ':' &&
      (path.len() == 3 || path[3] == '/'))
    path = sub(path, 1);
  return path;
}

Slice<const Str> uri_list_paths(Arena& a, Str list) {
  Array<Str> paths;
  usize start = 0;
  for (usize i = 0; i <= list.len(); i++) {
    if (i < list.len() && list[i] != '\n' && list[i] != '\r') continue;
    Str line = trim(Str(list.ptr + start, i - start));
    start = i + 1;
    if (!line.len() || line[0] == '#') continue;
    Str p = file_uri_path(a, line);
    if (p.len()) paths.push(p);
  }
  Str* out = arena_array<Str>(a, paths.len);
  for (u32 k = 0; k < paths.len; k++) out[k] = paths[k];
  return {out, paths.len};
}

Str uri_list_encode(Arena& a, Slice<const Str> paths) {
  String s;
  for (Str p : paths) {
    ArenaScope scope(scratch());
    s.append(file_uri(scratch(), p));
    s.append("\r\n");
  }
  return copy_str(a, s.str());
}

Str gnome_copied_files_encode(Arena& a, Slice<const Str> paths, DropEffect e) {
  String s;
  s.append(e == DropMove ? Str("cut") : Str("copy"));
  for (Str p : paths) {
    ArenaScope scope(scratch());
    s.append('\n');
    s.append(file_uri(scratch(), p));
  }
  return copy_str(a, s.str());
}

Slice<const Str> gnome_copied_files_parse(Arena& a, Str data, DropEffect* effect) {
  while (data.len() && !data[data.len() - 1]) data = {data.ptr, data.len() - 1};
  isize nl = find(data, '\n');
  Str first = trim(nl >= 0 ? sub(data, 0, (usize)nl) : data);
  *effect = first == "cut" ? DropMove : DropCopy;
  return nl >= 0 ? uri_list_paths(a, sub(data, (usize)nl + 1)) : Slice<const Str>();
}

bool kde_cut_selection(Slice<const u8> data) { return data.len && data[0] == '1'; }

// ---------------------------------------------------------------------------------------------
// Composition

ImeText ime_text(Arena& a, const u32* cps, const ImeStyle* styles, usize n, usize caret) {
  ImeText r;
  usize bytes = 0, segs = 0;
  for (usize i = 0; i < n; i++) {
    bytes += utf8_len(cps[i] > 0x10FFFF || (cps[i] >= 0xD800 && cps[i] <= 0xDFFF) ? 0xFFFD : cps[i]);
    if (i == 0 || (styles && styles[i] != styles[i - 1])) segs++;
  }
  char* text = arena_array<char>(a, bytes + 1);
  ImeSegment* seg = arena_array<ImeSegment>(a, max<usize>(segs, 1));
  usize o = 0, k = 0;
  caret = min(caret, n);
  for (usize i = 0; i < n; i++) {
    if (i == caret) r.caret = (u32)o;
    ImeStyle st = styles ? styles[i] : ImeStyle::Input;
    if (i == 0 || (styles && styles[i] != styles[i - 1])) {
      if (k) seg[k - 1].end = (u32)o;
      seg[k++] = {.start = (u32)o, .end = (u32)o, .style = st};
    }
    o += utf8_encode(cps[i], text + o);
  }
  if (caret == n) r.caret = (u32)o;
  if (k) seg[k - 1].end = (u32)o;
  text[o] = 0;
  r.text = Str(text, o);
  r.segments = {seg, k};
  return r;
}

ImeText ime_text_utf16(Arena& a, const u16* s, const ImeStyle* styles, usize n, usize caret) {
  Temp t(a);
  u32* cps = arena_array<u32>(t.arena, n + 1);
  ImeStyle* st = styles ? arena_array<ImeStyle>(t.arena, n + 1) : nullptr;
  usize count = 0, caret_cp = 0;
  bool caret_set = false;
  for (usize i = 0; i < n;) {
    if (!caret_set && i >= caret) {
      caret_cp = count;
      caret_set = true;
    }
    if (st) st[count] = styles[i];
    cps[count++] = utf16_next(s, n, i);
  }
  if (!caret_set) caret_cp = count;
  return ime_text(a, cps, st, count, caret_cp);
}

Str ime_committed(Arena& a, Str s) {
  // Control characters are single bytes: the decoder never takes them into a longer sequence.
  usize first = 0;
  while (first < s.len() && (u8)s[first] >= 32 && (u8)s[first] != 127) first++;
  if (first == s.len()) return s;
  char* out = arena_array<char>(a, s.len() * 3 + 1);  // an invalid byte becomes U+FFFD (3 bytes)
  usize o = 0;
  for (usize i = 0; i < s.len();) {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    if (cp >= 32 && cp != 127) o += utf8_encode(cp, out + o);
  }
  out[o] = 0;
  return Str(out, o);
}

ImeStyle ime_style_of_imm_attr(u8 attr) {
  switch (attr) {
    case 1:  // ATTR_TARGET_CONVERTED
    case 3:  // ATTR_TARGET_NOTCONVERTED
      return ImeStyle::Target;
    case 2:  // ATTR_CONVERTED
    case 5:  // ATTR_FIXEDCONVERTED
      return ImeStyle::Converted;
    default:  // ATTR_INPUT, ATTR_INPUT_ERROR
      return ImeStyle::Input;
  }
}

ImeStyle ime_style_of_xim_feedback(unsigned long f) {
  constexpr unsigned long kReverse = 1, kHighlight = 1 << 2, kPrimary = 1 << 5, kSecondary = 1 << 6, kTertiary = 1 << 7;
  if (f & (kReverse | kHighlight | kPrimary)) return ImeStyle::Target;
  if (f & (kSecondary | kTertiary)) return ImeStyle::Converted;
  return ImeStyle::Input;
}

void XimPreedit::draw(i32 new_caret, i32 chg_first, i32 chg_length, const u32* cps, const unsigned long* fb, u32 n) {
  u32 len = chars.len;
  u32 first = (u32)clamp<i32>(chg_first, 0, (i32)len);
  if (!cps && fb) {  // highlight change only
    for (u32 i = 0; i < n && first + i < len; i++) feedback[first + i] = fb[i];
  } else {
    u32 del = (u32)clamp<i32>(chg_length, 0, (i32)(len - first));
    if (del) {
      chars.remove_range(first, first + del);
      feedback.remove_range(first, first + del);
    }
    for (u32 i = 0; i < n; i++) {
      chars.insert(first + i, cps[i]);
      feedback.insert(first + i, fb ? fb[i] : 0);
    }
  }
  caret = (u32)clamp<i32>(new_caret, 0, (i32)chars.len);
}

i32 XimPreedit::move_caret(i32 position, i32 direction) {
  i32 len = (i32)chars.len, c = (i32)caret;
  switch (direction) {
    case 0: c++; break;          // XIMForwardChar
    case 1: c--; break;          // XIMBackwardChar
    case 2:                      // XIMForwardWord
    case 9: c = len; break;      // XIMLineEnd
    case 3:                      // XIMBackwardWord
    case 8: c = 0; break;        // XIMLineStart
    case 10: c = position; break;  // XIMAbsolutePosition
    default: break;              // XIMDontChange, line moves (one line)
  }
  caret = (u32)clamp(c, 0, len);
  return (i32)caret;
}

void XimPreedit::clear() {
  chars.clear();
  feedback.clear();
  caret = 0;
}

ImeText XimPreedit::text(Arena& a) const {
  ImeStyle* st = arena_array<ImeStyle>(a, chars.len + 1);
  for (u32 i = 0; i < chars.len; i++) st[i] = ime_style_of_xim_feedback(feedback[i]);
  return ime_text(a, chars.data, st, chars.len, caret);
}

// ---------------------------------------------------------------------------------------------
// XDND

XdndEnter xdnd_parse_enter(const long* l) {
  XdndEnter e;
  e.source = (unsigned long)l[0];
  e.version = (u32)(((unsigned long)l[1] >> 24) & 0xFF);
  e.more_types = (l[1] & 1) != 0;
  for (int i = 0; i < 3; i++) e.types[i] = (unsigned long)l[2 + i];
  return e;
}

XdndPosition xdnd_parse_position(const long* l) {
  XdndPosition p;
  p.source = (unsigned long)l[0];
  p.x = (i32)(((unsigned long)l[2] >> 16) & 0xFFFF);
  p.y = (i32)((unsigned long)l[2] & 0xFFFF);
  p.time = (unsigned long)l[3];
  p.action = (unsigned long)l[4];
  return p;
}

void xdnd_status(long* l, unsigned long target, bool accept, unsigned long action) {
  l[0] = (long)target;
  l[1] = accept ? 3 : 2;  // bit 0: accept; bit 1: send a position for every move (no "silent" rect)
  l[2] = 0;
  l[3] = 0;
  l[4] = accept ? (long)action : 0;
}

void xdnd_finished(long* l, unsigned long target, bool accepted, unsigned long action) {
  l[0] = (long)target;
  l[1] = accepted ? 1 : 0;
  l[2] = accepted ? (long)action : 0;
  l[3] = 0;
  l[4] = 0;
}

void xdnd_pack_enter(long* l, unsigned long source, u32 version, const unsigned long* types, u32 count) {
  l[0] = (long)source;
  l[1] = (long)(((unsigned long)version << 24) | (count > 3 ? 1u : 0u));
  for (u32 i = 0; i < 3; i++) l[2 + i] = i < count ? (long)types[i] : 0;
}

void xdnd_pack_position(long* l, unsigned long source, i32 x, i32 y, unsigned long time, unsigned long action) {
  l[0] = (long)source;
  l[1] = 0;
  l[2] = (long)((((unsigned long)x & 0xFFFF) << 16) | ((unsigned long)y & 0xFFFF));
  l[3] = (long)time;
  l[4] = (long)action;
}

void xdnd_pack_leave(long* l, unsigned long source) {
  l[0] = (long)source;
  l[1] = l[2] = l[3] = l[4] = 0;
}

void xdnd_pack_drop(long* l, unsigned long source, unsigned long time) {
  l[0] = (long)source;
  l[1] = 0;
  l[2] = (long)time;
  l[3] = l[4] = 0;
}

XdndReply xdnd_parse_status(const long* l) {
  XdndReply r;
  r.target = (unsigned long)l[0];
  r.accept = (l[1] & 1) != 0;
  r.action = r.accept ? (unsigned long)l[4] : 0;
  return r;
}

XdndReply xdnd_parse_finished(const long* l, u32 version, XdndReply last_status) {
  if (version < 5) {
    last_status.target = (unsigned long)l[0];
    return last_status;
  }
  XdndReply r;
  r.target = (unsigned long)l[0];
  r.accept = (l[1] & 1) != 0;
  r.action = r.accept ? (unsigned long)l[2] : 0;
  return r;
}

DropEffect xdnd_source_effect(u8 mods, u8 allowed) {
  bool shift = (mods & ModShift) != 0, ctrl = (mods & ModCtrl) != 0;
  DropEffect want = shift && ctrl ? DropLink : shift ? DropMove : DropCopy;
  if (allowed & want) return want;
  return allowed & DropCopy ? DropCopy : allowed & DropMove ? DropMove : allowed & DropLink ? DropLink : DropNone;
}

// ---------------------------------------------------------------------------------------------
// File dialogs on Linux

Slice<const Str> filter_patterns(Arena& a, Str patterns) {
  Array<Str> out;
  usize start = 0;
  for (usize i = 0; i <= patterns.len(); i++) {
    if (i < patterns.len() && patterns[i] != ';' && patterns[i] != ' ' && patterns[i] != ',') continue;
    Str p = trim(Str(patterns.ptr + start, i - start));
    start = i + 1;
    if (p.len()) out.push(copy_str(a, p));
  }
  Str* r = arena_array<Str>(a, out.len);
  for (u32 k = 0; k < out.len; k++) r[k] = out[k];
  return {r, out.len};
}

struct ArgList {
  Arena& a;
  Array<const char*> args;
  void add(Str s) { args.push(cstr_dup(a, s)); }
  void addf(const char* fmt, ...) IW_PRINTF(2, 3) {
    String s;
    va_list ap;
    va_start(ap, fmt);
    s.vappendf(fmt, ap);
    va_end(ap);
    add(s.str());
  }
  const char* const* finish() {
    const char** out = arena_array<const char*>(a, args.len + 1);
    for (u32 i = 0; i < args.len; i++) out[i] = args[i];
    out[args.len] = nullptr;
    return out;
  }
};

// folder + "/" + name (either may be empty).
static Str join_path(Arena& a, Str folder, Str name) {
  String s;
  s.append(folder);
  if (folder.len() && name.len() && folder[folder.len() - 1] != '/') s.append('/');
  s.append(name);
  return copy_str(a, s.str());
}

// The patterns of f joined by sep ("*.md *.markdown").
static void append_patterns(Arena& a, String& s, const FileFilter& f, char sep) {
  Slice<const Str> pats = filter_patterns(a, f.patterns);
  for (u32 i = 0; i < pats.len; i++) {
    if (i) s.append(sep);
    s.append(pats[i]);
  }
}

const char* const* zenity_argv(Arena& a, const FileDialogDesc& d) {
  ArgList l{a, {}};
  l.add("zenity");
  l.add("--file-selection");
  if (d.kind == FileDialogKind::Save) {
    l.add("--save");
    l.add("--confirm-overwrite");
  } else if (d.kind == FileDialogKind::Folder) {
    l.add("--directory");
  } else if (d.multiple) {
    l.add("--multiple");
    l.add("--separator=\n");
  }
  if (d.title.len()) l.addf("--title=%.*s", (int)d.title.len(), d.title.ptr);
  Str start = d.kind == FileDialogKind::Save ? join_path(a, d.folder, d.name) : d.folder;
  if (start.len()) {
    // A trailing slash makes zenity open the folder instead of selecting it.
    bool dir = d.kind != FileDialogKind::Save || !d.name.len();
    l.addf("--filename=%.*s%s", (int)start.len(), start.ptr, dir && start[start.len() - 1] != '/' ? "/" : "");
  }
  if (d.kind != FileDialogKind::Folder) {
    for (const FileFilter& f : d.filters) {
      String s;  // "--file-filter=Markdown | *.md *.markdown"
      s.append("--file-filter=");
      s.append(f.name);
      s.append(" | ");
      append_patterns(a, s, f, ' ');
      l.add(s.str());
    }
  }
  return l.finish();
}

const char* const* kdialog_argv(Arena& a, const FileDialogDesc& d, unsigned long parent_xid) {
  ArgList l{a, {}};
  l.add("kdialog");
  if (d.title.len()) {
    l.add("--title");
    l.add(d.title);
  }
  if (parent_xid) {
    l.add("--attach");
    l.addf("0x%lx", parent_xid);
  }
  Str start = d.kind == FileDialogKind::Save ? join_path(a, d.folder, d.name) : d.folder;
  if (!start.len()) start = ".";
  switch (d.kind) {
    case FileDialogKind::Open: l.add("--getopenfilename"); break;
    case FileDialogKind::Save: l.add("--getsavefilename"); break;
    case FileDialogKind::Folder: l.add("--getexistingdirectory"); break;
  }
  l.add(start);
  if (d.kind != FileDialogKind::Folder && d.filters.len) {
    String s;  // "*.md *.markdown|Markdown" lines
    for (const FileFilter& f : d.filters) {
      if (s.len()) s.append('\n');
      append_patterns(a, s, f, ' ');
      s.append('|');
      s.append(f.name);
    }
    l.add(s.str());
  }
  if (d.kind == FileDialogKind::Open && d.multiple) {
    l.add("--multiple");
    l.add("--separate-output");
  }
  return l.finish();
}

Slice<const Str> dialog_output_paths(Arena& a, Str out) {
  Array<Str> paths;
  usize start = 0;
  for (usize i = 0; i <= out.len(); i++) {
    if (i < out.len() && out[i] != '\n') continue;
    Str line = Str(out.ptr + start, i - start);
    start = i + 1;
    if (line.len() && line[line.len() - 1] == '\r') line = {line.ptr, line.len() - 1};
    if (line.len()) paths.push(copy_str(a, line));
  }
  Str* r = arena_array<Str>(a, paths.len);
  for (u32 k = 0; k < paths.len; k++) r[k] = paths[k];
  return {r, paths.len};
}

Str xdg_user_dir(Arena& a, Str file, Str key, Str home) {
  usize start = 0;
  for (usize i = 0; i <= file.len(); i++) {
    if (i < file.len() && file[i] != '\n') continue;
    Str line = trim(Str(file.ptr + start, i - start));
    start = i + 1;
    if (!line.len() || line[0] == '#' || !starts_with(line, key)) continue;
    Str rest = trim(sub(line, key.len()));
    if (!rest.len() || rest[0] != '=') continue;
    Str v = trim(sub(rest, 1));
    if (v.len() >= 2 && v[0] == '"' && v[v.len() - 1] == '"') v = sub(v, 1, v.len() - 2);
    String s;
    if (starts_with(v, "$HOME")) {
      s.append(home);
      v = sub(v, 5);
    } else if (!starts_with(v, "/")) {
      continue;  // only absolute paths and $HOME-relative ones are valid
    }
    for (usize k = 0; k < v.len(); k++) {
      if (v[k] == '\\' && k + 1 < v.len()) k++;  // shell escapes
      s.append(v[k]);
    }
    Str r = s.str();
    while (r.len() > 1 && r[r.len() - 1] == '/') r = {r.ptr, r.len() - 1};
    return copy_str(a, r);
  }
  return {};
}

// ---------------------------------------------------------------------------------------------
// System theme

Color color_from_abgr(u32 v) { return {(u8)v, (u8)(v >> 8), (u8)(v >> 16), 255}; }
Color color_from_argb(u32 v) { return {(u8)(v >> 16), (u8)(v >> 8), (u8)v, 255}; }

static bool desktop_contains_nocase(Str s, Str needle) {
  for (usize i = 0; i + needle.len() <= s.len(); i++)
    if (equal_nocase(Str(s.ptr + i, needle.len()), needle)) return true;
  return false;
}

// The value of key in [section] of an ini file (GTK's settings.ini, kdeglobals), trimmed; empty
// when absent.
static Str desktop_ini_value(Str ini, Str section, Str key) {
  bool in = false;
  usize start = 0;
  for (usize i = 0; i <= ini.len(); i++) {
    if (i < ini.len() && ini[i] != '\n') continue;
    Str line = trim(Str(ini.ptr + start, i - start));
    start = i + 1;
    if (!line.len() || line[0] == '#' || line[0] == ';') continue;
    if (line[0] == '[') {
      in = line.len() >= 2 && line[line.len() - 1] == ']' && sub(line, 1, line.len() - 2) == section;
      continue;
    }
    isize eq = find(line, '=');
    if (in && eq > 0 && trim(sub(line, 0, (usize)eq)) == key) return trim(sub(line, (usize)eq + 1));
  }
  return {};
}

// A boolean as GTK's settings.ini writes it: 1 for "1" or "true", 0 for "0" or "false", else -1.
static i32 desktop_ini_bool(Str v) {
  if (v == "1" || equal_nocase(v, "true")) return 1;
  if (v == "0" || equal_nocase(v, "false")) return 0;
  return -1;
}

// "r,g,b" (0..255 each, as KDE writes colors; an alpha after them is ignored).
static bool desktop_rgb_list(Str s, Color* out) {
  u32 c[3] = {};
  for (u32 k = 0; k < 3; k++) {
    s = trim(s);
    usize n = 0;
    while (n < s.len() && s[n] >= '0' && s[n] <= '9' && c[k] <= 255) c[k] = c[k] * 10 + (u32)(s[n++] - '0');
    if (!n || c[k] > 255) return false;
    s = trim(sub(s, n));
    if (k < 2) {
      if (!s.len() || s[0] != ',') return false;
      s = sub(s, 1);
    }
  }
  *out = {(u8)c[0], (u8)c[1], (u8)c[2], 255};
  return true;
}

i32 gtk_theme_dark(Str name) {
  name = trim(name);
  if (name.len() >= 2 && name[0] == '"' && name[name.len() - 1] == '"') name = sub(name, 1, name.len() - 2);
  if (!name.len()) return -1;
  return desktop_contains_nocase(name, "dark") ? 1 : 0;  // "Adwaita-dark", "Yaru:dark", "Breeze-Dark"
}

void gtk_settings_ini(Str ini, DesktopSettings* s) {
  if (s->dark < 0) {
    i32 prefer = desktop_ini_bool(desktop_ini_value(ini, "Settings", "gtk-application-prefer-dark-theme"));
    i32 theme = gtk_theme_dark(desktop_ini_value(ini, "Settings", "gtk-theme-name"));
    // Not preferring dark keeps the theme's own variant: a dark theme stays dark.
    s->dark = prefer == 1 || theme == 1 ? 1 : prefer == 0 || theme == 0 ? 0 : -1;
  }
  if (s->reduced_motion < 0) {
    i32 animations = desktop_ini_bool(desktop_ini_value(ini, "Settings", "gtk-enable-animations"));
    if (animations >= 0) s->reduced_motion = animations == 0;
  }
}

void kde_globals_ini(Str ini, DesktopSettings* s) {
  Color c;
  if (!s->accent.a && desktop_rgb_list(desktop_ini_value(ini, "General", "AccentColor"), &c)) s->accent = c;
  if (s->dark < 0) {
    Str scheme = desktop_ini_value(ini, "General", "ColorScheme");
    if (desktop_rgb_list(desktop_ini_value(ini, "Colors:Window", "BackgroundNormal"), &c))
      s->dark = 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b < 128 ? 1 : 0;
    else if (scheme.len())
      s->dark = desktop_contains_nocase(scheme, "dark") ? 1 : 0;  // "BreezeDark"
  }
  if (s->reduced_motion < 0) {
    Str factor = desktop_ini_value(ini, "KDE", "AnimationDurationFactor");  // 0: animations off
    if (factor.len()) {
      bool zero = true;
      for (char ch : factor) zero &= ch == '0' || ch == '.';
      s->reduced_motion = zero;
    }
  }
}

SystemTheme theme_from_desktop(const DesktopSettings& s) {
  return {.dark = s.dark == 1, .shell_dark = s.dark == 1, .reduced_motion = s.reduced_motion == 1, .accent = s.accent};
}

SystemTheme theme_from_portal(const PortalAppearance& p, const SystemTheme& base) {
  SystemTheme t = base;
  if (p.color_scheme == 1 || p.color_scheme == 2) t.dark = t.shell_dark = p.color_scheme == 1;
  if (p.contrast >= 0) t.high_contrast = p.contrast == 1;  // unknown values mean no preference
  if (p.reduced_motion >= 0 || p.animations >= 0) t.reduced_motion = p.reduced_motion == 1 || p.animations == 0;
  bool set = true;
  for (f64 c : p.accent) set &= c >= 0 && c <= 1;
  if (set)
    t.accent = {(u8)lround(p.accent[0] * 255), (u8)lround(p.accent[1] * 255), (u8)lround(p.accent[2] * 255), 255};
  return t;
}

// ---------------------------------------------------------------------------------------------
// Data

TransferData transfer_copy(Arena& a, const TransferData& d) {
  TransferData c;
  c.text = copy_str(a, d.text);
  c.html = copy_str(a, d.html);
  if (d.png.len) {
    u8* p = arena_array<u8>(a, d.png.len);
    memcpy(p, d.png.data, d.png.len);
    c.png = {p, d.png.len};
  }
  if (d.files.len) {
    Str* f = arena_array<Str>(a, d.files.len);
    for (usize i = 0; i < d.files.len; i++) f[i] = copy_str(a, d.files[i]);
    c.files = {f, d.files.len};
  }
  c.files_effect = d.files_effect;
  if (d.custom.len) {
    CustomData* cd = arena_array<CustomData>(a, d.custom.len);
    for (usize i = 0; i < d.custom.len; i++) {
      cd[i].type = copy_str(a, d.custom[i].type);
      u8* p = arena_array<u8>(a, max<usize>(d.custom[i].bytes.len, 1));
      if (d.custom[i].bytes.len) memcpy(p, d.custom[i].bytes.data, d.custom[i].bytes.len);
      cd[i].bytes = {p, d.custom[i].bytes.len};
    }
    c.custom = {cd, d.custom.len};
  }
  c.sensitive = d.sensitive;
  return c;
}

Str pattern_extension(Str pattern) {
  isize dot = find(pattern, '.');
  if (dot < 0) return {};
  Str ext = sub(pattern, (usize)dot + 1);
  if (!ext.len() || find(ext, '*') >= 0 || find(ext, '?') >= 0) return {};
  return ext;
}

}  // namespace iw::platform::util

namespace iw::platform {

PostedHold::PostedHold() { util::posted_holds++; }

PostedHold::~PostedHold() {
  if (--util::posted_holds || !util::posted_deferred) return;
  util::posted_deferred = false;
  util::posted_wake();
}

}  // namespace iw::platform
