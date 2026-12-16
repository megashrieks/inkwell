#pragma once
#include "base/base.h"
#include <windows.h>

namespace iw::win_path_detail {

IW_INLINE bool is_sep(char c) { return c == '/' || c == '\\'; }

// Length of the root of path: "C:\" 3, "\\server\share\" up to and with the separator after the
// share, "\\?\C:\" 7, "/" 1; 0 for a relative path.
inline usize root_len(Str p) {
  if (p.len() >= 4 && is_sep(p[0]) && is_sep(p[1]) && (p[2] == '?' || p[2] == '.') && is_sep(p[3])) {
    Str rest = sub(p, 4);
    if (rest.len() >= 4 && (rest[0] == 'U' || rest[0] == 'u') && (rest[1] == 'N' || rest[1] == 'n') &&
        (rest[2] == 'C' || rest[2] == 'c') && is_sep(rest[3])) {
      usize i = 8;
      for (int part = 0; part < 2; part++) {
        while (i < p.len() && !is_sep(p[i])) i++;
        if (i < p.len()) i++;
      }
      return i;
    }
    return p.len() >= 7 && p[5] == ':' ? 7 : min<usize>(p.len(), 4);
  }
  if (p.len() >= 2 && is_sep(p[0]) && is_sep(p[1])) {
    usize i = 2;
    for (int part = 0; part < 2; part++) {
      while (i < p.len() && !is_sep(p[i])) i++;
      if (i < p.len()) i++;
    }
    return i;
  }
  if (p.len() >= 2 && p[1] == ':') return p.len() >= 3 && is_sep(p[2]) ? 3 : 2;
  return p.len() && is_sep(p[0]) ? 1 : 0;
}

// UTF-16 to WTF-8 (unpaired surrogates encoded like any other code point). out: 3 bytes per unit.
inline usize win_to_utf8(const wchar_t* s, usize n, char* out) {
  usize o = 0;
  for (usize i = 0; i < n; i++) {
    u32 c = s[i];
    if (c < 0x80) {
      out[o++] = (char)c;
    } else if (c < 0x800) {
      out[o++] = (char)(0xC0 | (c >> 6));
      out[o++] = (char)(0x80 | (c & 0x3F));
    } else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
      u32 cp = 0x10000 + ((c - 0xD800) << 10) + ((u32)s[i + 1] - 0xDC00);
      i++;
      out[o++] = (char)(0xF0 | (cp >> 18));
      out[o++] = (char)(0x80 | ((cp >> 12) & 0x3F));
      out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
      out[o++] = (char)(0x80 | (cp & 0x3F));
    } else {
      out[o++] = (char)(0xE0 | (c >> 12));
      out[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
      out[o++] = (char)(0x80 | (c & 0x3F));
    }
  }
  return o;
}

inline Str win_utf8(Arena& a, const wchar_t* s, usize n) {
  char* p = (char*)arena_alloc(a, n * 3 + 1, 1);
  usize len = win_to_utf8(s, n, p);
  p[len] = 0;
  return {p, len};
}

// WTF-8 to UTF-16: three-byte surrogates become the unit they encode; invalid bytes U+FFFD.
// out: one unit per byte. Returns the units written.
inline usize win_to_utf16(const char* s, usize n, wchar_t* out) {
  usize o = 0;
  for (usize i = 0; i < n;) {
    u8 c = (u8)s[i];
    if (c < 0x80) {
      out[o++] = c;
      i++;
      continue;
    }
    u32 cp = 0xFFFD;
    usize len = 1;
    auto cont = [&](usize k) { return i + k < n && ((u8)s[i + k] & 0xC0) == 0x80; };
    if ((c & 0xE0) == 0xC0 && cont(1)) {
      u32 v = ((c & 0x1Fu) << 6) | ((u8)s[i + 1] & 0x3Fu);
      if (v >= 0x80) cp = v, len = 2;
    } else if ((c & 0xF0) == 0xE0 && cont(1) && cont(2)) {
      u32 v = ((c & 0x0Fu) << 12) | (((u8)s[i + 1] & 0x3Fu) << 6) | ((u8)s[i + 2] & 0x3Fu);
      if (v >= 0x800) cp = v, len = 3;
    } else if ((c & 0xF8) == 0xF0 && cont(1) && cont(2) && cont(3)) {
      u32 v = ((c & 0x07u) << 18) | (((u8)s[i + 1] & 0x3Fu) << 12) | (((u8)s[i + 2] & 0x3Fu) << 6) | ((u8)s[i + 3] & 0x3Fu);
      if (v >= 0x10000 && v <= 0x10FFFF) cp = v, len = 4;
    }
    if (cp >= 0x10000) {
      cp -= 0x10000;
      out[o++] = (wchar_t)(0xD800 + (cp >> 10));
      out[o++] = (wchar_t)(0xDC00 + (cp & 0x3FF));
    } else {
      out[o++] = (wchar_t)cp;
    }
    i += len;
  }
  return o;
}

// The path the OS gets: \\?\C:\a\b, \\?\UNC\server\share\a, or \\.\device, with '/' made '\',
// empty and "." components dropped and ".." applied (Win32 would do that, \\?\ paths are taken
// literally). Relative paths are resolved against the current directory first.
inline wchar_t* win_path(Arena& a, Str path) {
  usize root = root_len(path);
  bool verbatim = path.len() >= 4 && is_sep(path[0]) && is_sep(path[1]) && (path[2] == '?' || path[2] == '.') &&
                  is_sep(path[3]);
  bool absolute = verbatim || (root >= 3 && path[1] == ':') || (root >= 2 && is_sep(path[0]) && is_sep(path[1]));
  if (!absolute) {
    // "a\b", "C:a", "\a": what the process's current directories make of them.
    wchar_t* rel = arena_array<wchar_t>(a, path.len() + 1);
    rel[win_to_utf16(path.ptr, path.len(), rel)] = 0;
    DWORD n = GetFullPathNameW(rel, 0, nullptr, nullptr);
    if (!n) return rel;
    wchar_t* full = arena_array<wchar_t>(a, n);
    DWORD got = GetFullPathNameW(rel, n, full, nullptr);
    if (!got || got >= n) return rel;
    Str abs = win_utf8(a, full, got);
    if (root_len(abs) < 2) return full;
    return win_path(a, abs);
  }
  // Prefix, then the root's own text.
  String out;
  usize i = 0;
  if (verbatim) {
    out.append(path[2] == '.' ? Str("\\\\.\\") : Str("\\\\?\\"));
    i = 4;
    if (root > 4) {
      for (usize k = 4; k < root; k++) out.append(is_sep(path[k]) ? '\\' : path[k]);
      i = root;
    }
  } else if (is_sep(path[0])) {
    out.append("\\\\?\\UNC\\");
    for (usize k = 2; k < root; k++) out.append(is_sep(path[k]) ? '\\' : path[k]);
    i = root;
  } else {
    out.append("\\\\?\\");
    out.append(path[0]);
    out.append(":\\");
    i = 3;
  }
  if (out.len() && out.buf[out.len() - 1] != '\\') out.append('\\');
  usize base = out.len();  // ".." stops here
  while (i < path.len()) {
    usize j = i;
    while (j < path.len() && !is_sep(path[j])) j++;
    Str comp = Str(path.ptr + i, j - i);
    i = j + 1;
    if (!comp.len() || comp == ".") continue;
    if (comp == "..") {
      // Drop the last component and the separator before it (never the root).
      usize n = out.len();
      while (n > base && out.buf[n - 1] != '\\') n--;
      if (n > base) n--;
      out.buf.len = (u32)n + 1;
      out.buf[n] = 0;
      continue;
    }
    if (out.len() > base) out.append('\\');
    out.append(comp);
  }
  // A root keeps its separator ("\\?\C:\"); anything longer loses a trailing one.
  if (out.len() > base && out.buf[out.len() - 1] == '\\') {
    out.buf.len--;
    out.buf[out.buf.len - 1] = 0;
  }
  wchar_t* w = arena_array<wchar_t>(a, out.len() + 1);
  w[win_to_utf16(out.c_str(), out.len(), w)] = 0;
  return w;
}

inline bool local_data(DWORD attrs, DWORD tag) {
  return !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN |
                    FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) &&
         (!(attrs & FILE_ATTRIBUTE_REPARSE_POINT) || tag == IO_REPARSE_TAG_DEDUP);
}

}  // namespace iw::win_path_detail
