#pragma once
#include "base/array.h"

namespace iw {

// UTF-8 string view (pointer + length, not null-terminated). len() counts bytes, as on String.
// The literal constructor is consteval, so only real string literals convert implicitly;
// char buffers must go through cstr() or the (ptr, len) constructor.
struct Str {
  const char* ptr = nullptr;
  usize len_ = 0;
  constexpr Str() = default;
  constexpr Str(const char* p, usize n) : ptr(p), len_(n) {}
  template<usize N> consteval Str(const char (&lit)[N]) : ptr(lit), len_(N - 1) {}
  constexpr char operator[](usize i) const { return ptr[i]; }
  IW_INLINE constexpr usize len() const { return len_; }
  constexpr bool empty() const { return len() == 0; }
  const char* begin() const { return ptr; }
  const char* end() const { return ptr + len(); }
};

inline Str cstr(const char* s) { return Str(s, s ? strlen(s) : 0); }
inline bool operator==(Str a, Str b) { return a.len() == b.len() && (a.len() == 0 || memcmp(a.ptr, b.ptr, a.len()) == 0); }
inline bool operator!=(Str a, Str b) { return !(a == b); }
inline Str sub(Str s, usize from, usize n = (usize)-1) {
  from = min(from, s.len());
  n = min(n, s.len() - from);
  return Str(s.ptr + from, n);
}
inline bool starts_with(Str s, Str p) { return p.empty() || (s.len() >= p.len() && memcmp(s.ptr, p.ptr, p.len()) == 0); }
inline bool ends_with(Str s, Str p) { return p.empty() || (s.len() >= p.len() && memcmp(s.ptr + (s.len() - p.len()), p.ptr, p.len()) == 0); }
isize find(Str s, char c, usize from = 0);
isize find(Str s, Str needle, usize from = 0);

// Decodes one code point from s (n > 0 bytes). Returns the bytes consumed (1..4).
// Invalid, overlong, surrogate or truncated sequences decode as U+FFFD and consume one byte.
u32 utf8_decode(const char* s, usize n, u32* cp);
// Encodes cp into out (4 bytes available). Returns the byte count; invalid cp encodes U+FFFD.
u32 utf8_encode(u32 cp, char* out);

// Owning, growable, null-terminated string.
struct String {
  Array<char> buf;  // empty, or ends with a 0 byte

  String() = default;
  explicit String(Str s) { append(s); }
  // Copies are explicit (clone()); the message is what a by-value capture of a String reports.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc++26-extensions"
  String(const String&) = delete("String does not copy implicitly: call .clone() for a copy; in a callback, capture a "
                                 "state handle or an id instead (Fn captures must be trivially copyable)");
  String& operator=(const String&) = delete("String does not copy implicitly: call .clone() for a copy");
#pragma clang diagnostic pop
  String(String&&) = default;
  String& operator=(String&&) = default;
  // Make an independent owning copy: String saved = name.clone().
  String clone() const { return String(str()); }
  usize len() const { return buf.len ? buf.len - 1 : 0; }
  Str str() const { return Str(buf.data, len()); }
  const char* c_str() const { return buf.len ? buf.data : ""; }
  void clear() { buf.clear(); }
  void append(Str s);
  void append(char c) { append(Str(&c, 1)); }
  void appendf(const char* fmt, ...) IW_PRINTF(2, 3);
  void vappendf(const char* fmt, va_list args);
};

}  // namespace iw
