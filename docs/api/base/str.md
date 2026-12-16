# `base/str.h`

Non-owning UTF-8 byte views (`Str`), UTF-8 code-point conversion, and owning null-terminated strings (`String`).

`base/str.h` defines the core text types used across inkwell. `Str` is a lightweight 16-byte pointer-and-length view (`const char* ptr`, `usize len_`) that is **not** guaranteed to be null-terminated and measures UTF-8 bytes rather than code points; its `consteval` array constructor accepts only compile-time string literals so mutable `char buf[N]` arrays never silently decay to views of their full buffer size (use `cstr(buf)` or `Str(buf, n)` instead). `String` is a move-only owning UTF-8 string backed by `Array<char>` that always keeps a trailing NUL byte (`c_str()` returns `""` when empty) and handles self-appends and formatted appends safely across buffer growth.

Public signatures share `usize`, `isize`, `u32`, and `IW_PRINTF` (`base/core.h`), plus `va_list` from `<stdarg.h>`.

```cpp
struct Str {
  const char* ptr = nullptr;
  constexpr Str() = default;
  constexpr Str(const char* p, usize n);
  template<usize N> consteval Str(const char (&lit)[N]);
  constexpr char operator[](usize i) const;
  constexpr usize len() const;
  constexpr bool empty() const;
  const char* begin() const;
  const char* end() const;
};
```

Non-owning UTF-8 byte view (`{const char* ptr = nullptr; usize len_ = 0;}`). Never allocates, does not own its storage, and is not null-terminated unless its backing buffer happens to contain a trailing `'\0'`. `Str(const char* p, usize n)` constructs a view over `n` bytes at `p`, while `template<usize N> consteval Str(const char (&lit)[N])` binds only compile-time string literals with length `N - 1`, rejecting runtime `char[N]` buffers at compile time. `operator[]`, `len()`, `empty()`, `begin()`, and `end()` operate on bytes.

Example (`type_Str.inc`):

```cpp
#include "base/str.h"

using namespace iw;

decltype(auto) example(const Str& self) {
  return self.end();
}
```

Returns the one-past-the-end byte pointer `self.end()` (`ptr + len_`) of a `Str` view. Pairing `begin()` and `end()` supports range-based `for (char c : s)` iteration and pointer-difference length calculations without null termination.

```cpp
// Str member
constexpr char operator[](usize i) const;
```

Returns the byte at zero-based index `i` (`ptr[i]`) without runtime bounds checking (unlike `Array::operator[]`). Callers must ensure `i < len()` before indexing; for safe clamped slicing, use `sub(s, from, n)`.

Example (`Str_operator.inc`):

```cpp
#include "base/str.h"

using namespace iw;

decltype(auto) example(const Str& self) {
  return self.operator[](1);
}
```

Reads the second byte `self.operator[](1)` (equivalent to `self[1]`) from a `Str` view. Ensure `self.len() > 1` before calling because `Str::operator[]` does not assert or clamp out-of-range indices.

```cpp
// Str member
constexpr usize len() const;
  constexpr bool empty() const;
```

`len()` returns the byte count `len_` (not Unicode code points or grapheme clusters), and `empty()` returns `len_ == 0`. Both are `constexpr` and execute in O(1) without scanning memory.

Example (`Str_empty.inc`):

```cpp
#include "base/str.h"

using namespace iw;

decltype(auto) example(const Str& self) {
  return self.empty();
}
```

Checks whether a `Str` view contains zero bytes by calling `self.empty()`. Safe on default-constructed views whose `ptr` is `nullptr` as well as zero-length slices pointing into a live buffer.

```cpp
// Str member
const char* begin() const;
```

Returns `ptr`, pointing to the first UTF-8 byte of the view (or `nullptr` for a default-constructed empty `Str`). Forms a half-open byte range `[begin(), end())` for range-based `for` loops and byte scans.

Example (`Str_begin.inc`):

```cpp
#include "base/str.h"

using namespace iw;

decltype(auto) example(const Str& self) {
  return self.begin();
}
```

Obtains the starting byte pointer of a `Str` view via `self.begin()`. Do not pass `begin()` directly to C APIs expecting a NUL-terminated string unless you know the backing buffer is NUL-terminated after `end()`.

```cpp
// Str member
const char* end() const;
```

Returns `ptr + len_`, pointing one byte past the last byte of the view. Together with `begin()`, enables range-based `for` loops over bytes and `memchr`/`memcmp` spans without relying on a trailing `'\0'`.

Example: `type_Str.inc`, above.

```cpp
inline Str cstr(const char* s);
```

Wraps a NUL-terminated C string `s` into a non-owning `Str` by measuring its length with `strlen(s)`. Safely handles `nullptr` by returning an empty `Str(nullptr, 0)` instead of dereferencing null.

Example (`cstr.inc`):

```cpp
#include "base/str.h"

using namespace iw;

auto example(const char* s) {
  return cstr(s);
}
```

Converts a C string pointer `s` (possibly `nullptr`) into a `Str` view via `cstr(s)`. Use `cstr` when passing runtime `char[]` buffers or C API strings where `Str`'s `consteval` literal constructor does not apply.

```cpp
inline bool operator==(Str a, Str b);
```

Compares two `Str` views for exact byte-for-byte equality (`a.len() == b.len()` and, when non-empty, `memcmp(a.ptr, b.ptr, a.len()) == 0`). Safely compares empty views even when `ptr` is `nullptr`.

Example (`operator.inc`):

```cpp
#include "base/str.h"

using namespace iw;

auto example() {
  return operator==("Notes", "Notes");
}
```

Invokes `operator==("Notes", "Notes")` to test exact byte equality of two `Str` values (returning `true`). In normal code write `a == b`; both views compare byte lengths first before invoking `memcmp`.

```cpp
inline bool operator!=(Str a, Str b);
```

Returns the logical negation of `operator==(a, b)`, reporting `true` whenever two `Str` views differ in byte length or at any byte index. Safely handles default-constructed empty views whose `ptr` is `nullptr`.

Example (`operator2.inc`):

```cpp
#include "base/str.h"

using namespace iw;

auto example() {
  return operator!=("Notes", "Notes");
}
```

Invokes `operator!=("Notes", "Notes")` to test whether two `Str` values differ in byte length or content, returning `false` for identical literals. In idiomatic code write `a != b`.

```cpp
inline Str sub(Str s, usize from, usize n = (usize)-1);
```

Returns a clamped sub-view of `s` starting at byte offset `from` for at most `n` bytes (defaulting to the rest of `s`). Clamps `from` to `min(from, s.len())` and `n` to `min(n, s.len() - from)`, so out-of-range offsets never panic or read past `s.end()`. Note that `sub` operates on byte offsets and does not adjust for UTF-8 code-point boundaries.

Example (`sub.inc`):

```cpp
#include "base/str.h"

using namespace iw;

auto example() {
  return sub("Notes", 1);
}
```

Slices `"Notes"` starting at byte offset `1` through the end of the string via `sub("Notes", 1)`, producing `"otes"`. Because `sub` clamps both `from` and `n`, slicing past the end safely yields an empty `Str`.

```cpp
inline bool starts_with(Str s, Str p);
```

Returns `true` if `s` begins with the exact byte prefix `p`. An empty prefix `p` always returns `true` (even when `s` is empty); otherwise requires `s.len() >= p.len()` and matching leading bytes via `memcmp`.

Example (`starts_with.inc`):

```cpp
#include "base/str.h"

using namespace iw;

auto example() {
  return starts_with("Notes", "Notes");
}
```

Tests whether `"Notes"` begins with `"Notes"` via `starts_with("Notes", "Notes")`, returning `true`. Use `starts_with` for case-sensitive byte-prefix checks such as URL scheme detection, path prefixes, or command routing.

```cpp
inline bool ends_with(Str s, Str p);
```

Returns `true` if `s` ends with the exact byte suffix `p`. An empty suffix `p` always returns `true` (even when `s` is empty); otherwise requires `s.len() >= p.len()` and matching trailing bytes via `memcmp`.

Example (`ends_with.inc`):

```cpp
#include "base/str.h"

using namespace iw;

auto example() {
  return ends_with("Notes", "Notes");
}
```

Tests whether `"Notes"` ends with `"Notes"` via `ends_with("Notes", "Notes")`, returning `true`. Useful for case-sensitive byte-suffix checks such as matching file extensions, trailing delimiters, or line endings.

```cpp
isize find(Str s, char c, usize from = 0);
```

Searches `s` for the first occurrence of single byte `c` at or after byte offset `from` (default `0`) using `memchr`. Returns its zero-based byte offset as `isize`, or `-1` if `from >= s.len()` or `c` is absent.

Example (`find.inc`):

```cpp
#include "base/str.h"

using namespace iw;

auto example(char c) {
  return find("Notes", c);
}
```

Searches `"Notes"` from offset `0` for single byte `c` via `find("Notes", c)`, returning the matching zero-based byte index or `-1` if `c` does not appear in the view.

```cpp
isize find(Str s, Str needle, usize from = 0);
```

Searches `s` for the first occurrence of substring `needle` at or after byte offset `from` (default `0`). If `needle` is empty, returns `(isize)from` when `from <= s.len()` and `-1` otherwise; for non-empty `needle`, scans candidate start bytes with `memchr` and verifies with `memcmp`, returning the zero-based byte offset or `-1` if not found.

Example (`find2.inc`):

```cpp
#include "base/str.h"

using namespace iw;

auto example() {
  return find("Notes", "Notes");
}
```

Searches `"Notes"` for the substring `"Notes"` starting at byte offset `0` via `find("Notes", "Notes")`, returning `0`. Pass a non-zero `from` offset in a loop to locate successive matches.

```cpp
u32 utf8_decode(const char* s, usize n, u32* cp);
```

Decodes one UTF-8 code point from `s[0..n)` into `*cp` and returns the number of bytes consumed (`1..4`). Callers must ensure `n > 0` because `utf8_decode` reads `s[0]` directly. Invalid lead bytes, truncated multi-byte sequences (`n < expected`), invalid continuation bytes, overlong encodings, UTF-16 surrogates (`U+D800..U+DFFF`), and values above `U+10FFFF` all store replacement character `0xFFFD` into `*cp` and consume `1` byte so loops always make progress.

Example (`utf8_decode.inc`):

```cpp
#include "base/str.h"

using namespace iw;

auto example(const char* s, u32* cp) {
  return utf8_decode(s, 1, cp);
}
```

Decodes a single UTF-8 sequence starting at `s` with `1` byte available into `*cp` via `utf8_decode(s, 1, cp)`, returning `1`. For multi-byte input, pass the remaining byte count `end - p` and advance `p` by the returned byte length.

```cpp
u32 utf8_encode(u32 cp, char* out);
```

Encodes Unicode scalar value `cp` into `out` as 1 to 4 UTF-8 bytes (without writing a trailing NUL) and returns the byte count written (`1..4`). Callers must provide at least 4 writable bytes at `out`. Surrogate code points (`U+D800..U+DFFF`) and values above `U+10FFFF` are replaced with `U+FFFD` (3 bytes: `0xEF 0xBF 0xBD`).

Example (`utf8_encode.inc`):

```cpp
#include "base/str.h"

using namespace iw;

auto example(char* out) {
  return utf8_encode(1, out);
}
```

Encodes code point `U+0001` into caller-supplied buffer `out` (at least 4 bytes) via `utf8_encode(1, out)`, writing one byte and returning `1`. Append `Str(out, n)` to build UTF-8 text without extra heap allocations.

```cpp
struct String {
  String() = default;
  explicit String(Str s);
  String clone() const;
  usize len() const;
  Str str() const;
  const char* c_str() const;
  void clear();
  void append(Str s);
  void append(char c);
  void appendf(const char* fmt, ...) IW_PRINTF(2, 3);
  void vappendf(const char* fmt, va_list args);
};
```

Move-only owning growable UTF-8 string backed by `Array<char>`. Copy construction and copy assignment are explicitly deleted (`= delete`) so expensive heap copies require an explicit `.clone()`. When empty (`buf.len == 0`), `String` performs zero heap allocations while `c_str()` still returns `""`; once non-empty, `buf` holds `len() + 1` bytes including a maintained trailing `'\0'`. Maximum length is bounded by `len + 1 <= 0xFFFFFFFF` (enforced via `IW_CHECK`).

Example (`type_String.inc`):

```cpp
#include "base/str.h"

using namespace iw;

String example(Str title) { String label("Note: "); label.append(title); return label; }
```

Constructs an owning `String` initialized with `"Note: "`, appends `title`, and moves the resulting `String` back to the caller. Moving transfers the underlying heap buffer without copying bytes.

```cpp
// String member
String clone() const;
```

Returns an independent owning copy (`String(str())`) allocated on the heap (or an unallocated empty `String` if `*this` is empty). Use `clone()` whenever two owners need separate copies of a `String`.

Example (`String_clone.inc`):

```cpp
#include "base/str.h"

using namespace iw;

decltype(auto) example(const String& self) {
  return self.clone();
}
```

Creates a new owning `String` copy of `self` via `self.clone()`. Because `String` deletes implicit copy construction and assignment, `clone()` makes every heap string duplication explicit at the call site.

```cpp
// String member
usize len() const;
```

Returns the number of UTF-8 content bytes currently stored (`buf.len ? buf.len - 1 : 0`), excluding the maintained internal trailing NUL terminator. Executes in O(1) without scanning bytes.

Example (`String_len.inc`):

```cpp
#include "base/str.h"

using namespace iw;

usize example(const String& title) { return title.len(); }
```

Returns the UTF-8 byte length of `title` via `title.len()`, excluding its trailing NUL terminator. An empty, moved-from, or freshly cleared `String` reports length `0` in constant time.

```cpp
// String member
Str str() const;
```

Returns a borrowed non-owning `Str(buf.data, len())` view over the string's bytes. The returned `Str` is invalidated by any operation that mutates or reallocates the `String` (`append`, `appendf`, `clear`, move assignment, or destruction).

Example (`String_str.inc`):

```cpp
#include "base/str.h"

using namespace iw;

decltype(auto) example(const String& self) {
  return self.str();
}
```

Borrows a non-owning `Str` view of `self` via `self.str()` for zero-copy passing to `Str`-based helpers (`starts_with`, `find`, `sub`, parsers). Ensure `self` is not modified or destroyed while the returned `Str` is in use.

```cpp
// String member
const char* c_str() const;
```

Returns a valid NUL-terminated `const char*` (`buf.len ? buf.data : ""`). Always returns a non-null pointer even for default-constructed, moved-from, or cleared `String` instances; invalidated by subsequent mutations or destruction.

Example (`String_c_str.inc`):

```cpp
#include "base/str.h"

using namespace iw;

decltype(auto) example(const String& self) {
  return self.c_str();
}
```

Obtains a guaranteed non-null, NUL-terminated `const char*` from `self` via `self.c_str()`. Safe to pass directly to C APIs, platform calls, and `printf`-style format strings even when `self` is empty.

```cpp
// String member
void clear();
```

Resets the string's byte length to `0` (`buf.clear()`) while retaining its allocated heap capacity for subsequent appends. After `clear()`, `len()` returns `0`, `str()` is empty, and `c_str()` returns `""`.

Example (`String_clear.inc`):

```cpp
#include "base/str.h"

using namespace iw;

decltype(auto) example(String& self) {
  return self.clear();
}
```

Empties `self` via `self.clear()` without releasing its heap buffer, allowing a loop to reuse one `String` as a scratch formatting buffer across iterations without repeated heap allocations.

```cpp
// String member
void append(Str s);
```

Appends all bytes of `s` to the string and maintains the trailing NUL terminator (no-op when `s.empty()`). Checks `old_len + s.len() + 1 <= 0xFFFFFFFF` via `IW_CHECK`. Safely handles self-append (when `s.ptr` aliases bytes inside this `String`'s buffer) by computing the relative offset before growing `buf` and re-basing the source pointer afterward.

Example (`String_append.inc`):

```cpp
#include "base/str.h"

using namespace iw;

decltype(auto) example(String& self) {
  return self.append("Notes");
}
```

Appends the literal `"Notes"` to `self` via `self.append("Notes")`. Growth is geometric through the underlying `Array<char>`, and appending a slice borrowed from `self.str()` is safe even when reallocation occurs.

```cpp
// String member
void append(char c);
```

Appends a single byte `c` by forwarding to `append(Str(&c, 1))`, preserving the trailing NUL terminator after `c`. Appending `'\0'` embeds a NUL byte inside `len()` while still keeping an extra trailing NUL at `buf[len()]`.

Example (`String_append2.inc`):

```cpp
#include "base/str.h"

using namespace iw;

decltype(auto) example(String& self, char c) {
  return self.append(c);
}
```

Appends a single byte `c` to `self` via `self.append(c)` while keeping `self.c_str()` NUL-terminated. For multi-byte UTF-8 code points, encode with `utf8_encode` into a 4-byte buffer and call `append(Str(buf, n))` instead.

```cpp
// String member
void appendf(const char* fmt, ...) IW_PRINTF(2, 3);
```

Formats `printf`-style arguments (`IW_PRINTF(2, 3)`) and appends the result to `*this` by forwarding to `vappendf`. Formats into a 256-byte stack buffer on the fast path; if the output is 256 bytes or longer, formats into the thread-local `scratch()` arena under an `ArenaScope` before calling `append`, so arguments pointing into `*this` remain valid even if the `String` reallocates. Negative `vsnprintf` errors are ignored without modifying `*this`.

Example (`String_appendf.inc`):

```cpp
#include "base/str.h"

using namespace iw;

void example(String& label, int index) { label.appendf("Note %d", index); }
```

Appends a formatted label such as `"Note 3"` to `label` via `label.appendf("Note %d", index)`. Compiler format-string checking (`IW_PRINTF`) validates argument types against `fmt` at compile time and handles arbitrary formatted lengths.

```cpp
// String member
void vappendf(const char* fmt, va_list args);
```

`va_list` counterpart to `appendf`: formats `fmt` and `args` into a 256-byte stack buffer first, falling back to a temporary `scratch()` arena allocation when the formatted output reaches or exceeds 256 bytes, then appends the result. Copies `args` with `va_copy` before probing length, so callers still own `va_end(args)`.

Example (`String_vappendf.inc`):

```cpp
#include "base/str.h"

using namespace iw;

decltype(auto) example(String& self, const char* fmt, va_list args) {
  return self.vappendf(fmt, args);
}
```

Appends formatted text from an existing `va_list` to `self` via `self.vappendf(fmt, args)`. Use `vappendf` when implementing custom wrapper logging or formatting functions that accept variadic arguments and forward them safely.

```cpp
// Str member
constexpr usize len() const;
```

Returns the byte length `len_` of a `Str` view as a `constexpr usize`. Counts UTF-8 bytes rather than Unicode code points or visual display columns, and executes in O(1) without scanning memory.

Example (`Str_len.inc`):

```cpp
#include "base/str.h"

using namespace iw;

usize example(Str title) { return title.len(); }
```

Reads the UTF-8 byte count of `title` via `title.len()` in constant time. Returns `0` for default-constructed or empty `Str` views without dereferencing `ptr`, and counts bytes rather than Unicode code points.
