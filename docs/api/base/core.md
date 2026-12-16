# `base/core.h`

Core type aliases, monotonic timing, small value utilities, assertions, and compiler trait macros shared by every native module.

`base/core.h` establishes the project's C++20 subset (no exceptions, no RTTI, no C++ standard library headers) using only C standard headers (`<stdint.h>`, `<stddef.h>`, `<string.h>`, `<stdarg.h>`, `<math.h>`). It defines short numeric aliases (`u8` through `isize`), formatted logging (`log_info`) and fatal panic macros (`IW_PANIC`, `IW_CHECK`, `IW_ASSERT`), monotonic clock queries (`time_ns`, `ticks_to_ns`, `ms_since`), `constexpr` value helpers (`min`, `max`, `clamp`, `abs`, `move`, `forward`, `swap`, `align_up`, `ctz64`), and compile-time trait helpers (`is_same`, `IW_COUNT`, `IW_TRIVIAL_COPY`, `IW_TRIVIAL_DTOR`).

Public signatures in this header also reference internal helper macro attributes `IW_INLINE` and `IW_PRINTF` plus the reference-stripping trait `RemoveRef` defined in `base/core.h`.

```cpp
using u8 = uint8_t;
```

Unsigned 8-bit integer alias (`uint8_t`, range `0` to `255`). Used throughout Inkwell for raw byte buffers, UTF-8 byte inspection, RGBA color channels, and compact bitfield flags without depending on `<cstdint>`.

Example (`type_u8.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr u8 initial_count = 4;
```

Declares a compile-time `constexpr u8 initial_count = 4` constant using the `u8` alias from `base/core.h`. Use `u8` for exact single-byte unsigned quantities, pixel channels, and binary buffers where width must not vary across platforms.

```cpp
using u16 = uint16_t;
```

Unsigned 16-bit integer alias (`uint16_t`, range `0` to `65535`). Used for UTF-16 code units, compact glyph or index tables, and small unsigned protocol fields requiring an exact two-byte width.

Example (`type_u16.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr u16 initial_count = 4;
```

Declares a compile-time `constexpr u16 initial_count = 4` constant using the `u16` alias. Prefer `u16` for exact two-byte unsigned counts, UTF-16 buffers, and packed vertex or atlas indices that must keep predictable layout.

```cpp
using u32 = uint32_t;
```

Unsigned 32-bit integer alias (`uint32_t`, range `0` to `4294967295`). Primary unsigned type for array lengths (`Array::len`), Unicode code points, packed colors, and loop indices across the engine.

Example (`type_u32.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr u32 initial_count = 4;
```

Declares a compile-time `constexpr u32 initial_count = 4` constant using the `u32` alias. Because `Array` capacities, glyph counts, and hash table slots all use `u32`, declaring counters as `u32` avoids signed-unsigned conversion warnings under `/W4 /WX`.

```cpp
using u64 = uint64_t;
```

Unsigned 64-bit integer alias (`uint64_t`, range `0` to `18446744073709551615`). Used for monotonic nanosecond timestamps (`time_ns`), 64-bit hashes, bitsets (`ctz64`), PRNG state, and byte totals that can exceed 4 GiB.

Example (`type_u64.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr u64 initial_count = 4;
```

Declares a compile-time `constexpr u64 initial_count = 4` constant using the `u64` alias. Reach for `u64` whenever holding timestamps from `time_ns()`, 64-bit hash digests, bitmasks, or cumulative memory counters.

```cpp
using i8 = int8_t;
```

Signed 8-bit integer alias (`int8_t`, range `-128` to `127`). Used for compact signed deltas, small sentinel values, and fixed-layout binary fields where `char` signedness must not vary by architecture.

Example (`type_i8.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr i8 initial_count = 4;
```

Declares a compile-time `constexpr i8 initial_count = 4` constant using the `i8` alias. Prefer `i8` over plain `char` whenever doing signed byte arithmetic so behavior stays identical on platforms where `char` is unsigned.

```cpp
using i16 = int16_t;
```

Signed 16-bit integer alias (`int16_t`, range `-32768` to `32767`). Used for compact signed pixel offsets, font metrics (such as bearing or kerning deltas), and audio samples requiring exact two-byte signed storage.

Example (`type_i16.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr i16 initial_count = 4;
```

Declares a compile-time `constexpr i16 initial_count = 4` constant using the `i16` alias. Use `i16` for signed metrics and compact relative coordinates whose values fit comfortably within `-32768..32767`.

```cpp
using i32 = int32_t;
```

Signed 32-bit integer alias (`int32_t`, range `-2147483648` to `2147483647`). Standard signed integer type for calendar fields, screen coordinates, signed deltas, and sentinel indices such as `-1`.

Example (`type_i32.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr i32 initial_count = 4;
```

Declares a compile-time `constexpr i32 initial_count = 4` constant using the `i32` alias. Prefer `i32` for signed counts, calendar arithmetic, and pixel positions where exact 32-bit width matters across 64-bit platforms.

```cpp
using i64 = int64_t;
```

Signed 64-bit integer alias (`int64_t`, range `-9223372036854775808` to `9223372036854775807`). Used for large signed offsets, calendar day numbers (`day_number`), integer JSON numbers, and signed nanosecond deltas that may overflow 32-bit signed integers.

Example (`type_i64.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr i64 initial_count = 4;
```

Declares a compile-time `constexpr i64 initial_count = 4` constant using the `i64` alias. Use `i64` for signed 64-bit measurements, epoch timestamps, or integer payloads whose range exceeds 32-bit signed limits.

```cpp
using f32 = float;
```

Single-precision 32-bit IEEE 754 floating-point alias (`float`, 24 bits of mantissa precision). Default floating-point type across Inkwell for UI layout coordinates, colors, animation progress, transforms, and GPU vertex attributes.

Example (`type_f32.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr f32 initial_count = 4;
```

Declares a compile-time `constexpr f32 initial_count = 4` constant using the `f32` alias. Using `f32` keeps layout coordinates, style widths, and GPU uniforms compact and consistent with the renderer's 32-bit float pipeline.

```cpp
using f64 = double;
```

Double-precision 64-bit IEEE 754 floating-point alias (`double`, 53 bits of mantissa precision). Used when single precision loses accuracy, such as elapsed milliseconds (`ms_since`), numeric JSON values, and chart or slider calculations with wide domains.

Example (`type_f64.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr f64 initial_count = 4;
```

Declares a compile-time `constexpr f64 initial_count = 4` constant using the `f64` alias. Choose `f64` for high-precision durations (`ms_since`), parsed JSON numbers, and accumulations where 24 bits of `f32` mantissa precision are insufficient.

```cpp
using usize = size_t;
```

Pointer-sized unsigned integer alias (`size_t`, 64-bit on 64-bit targets). Used for byte sizes, memory alignments (`align_up`), `Slice::len`, `Str::len`, and virtual memory or heap allocation parameters across every platform module.

Example (`type_usize.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr usize initial_count = 4;
```

Declares a compile-time `constexpr usize initial_count = 4` constant using the `usize` alias. Use `usize` for byte counts, pointer offsets, and buffer lengths that must scale with the target address space.

```cpp
using isize = ptrdiff_t;
```

Pointer-sized signed integer alias (`ptrdiff_t`). Used for signed pointer differences and search return values such as `find(...)`, which return a non-negative byte offset or `-1` when not found.

Example (`type_isize.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr isize initial_count = 4;
```

Declares a compile-time `constexpr isize initial_count = 4` constant using the `isize` alias. Use `isize` for signed byte strides or search results that need both full pointer-range offsets and negative not-found sentinels.

```cpp
void log_info(const char* fmt, ...) IW_PRINTF(1, 2);
```

Formats a `printf`-style diagnostic line into a 2048-byte stack buffer (truncating cleanly at 2047 characters plus NUL), writes it with a trailing newline to `stderr` (calling `fflush`), and on Windows also emits it to `OutputDebugStringA`. Format strings and arguments are checked at compile time on Clang via `IW_PRINTF(1, 2)`. Under `IW_DEBUG`, output routes through the internal diagnostic log sink so debug tests can observe messages.

Example (`log_info.inc`):

```cpp
#include "base/core.h"

using namespace iw;

void example(int count) { log_info("Saved %d notes", count); }
```

Logs `"Saved <count> notes"` to `stderr` (and the Windows debug output stream when present) by calling `log_info("Saved %d notes", count)`. Keep messages concise because output longer than 2047 bytes is truncated by the fixed stack buffer.

```cpp
u64 time_ns();
```

Returns a monotonic timestamp in nanoseconds (`u64`). On Windows reads `QueryPerformanceCounter` and converts ticks with `ticks_to_ns`; on POSIX reads `clock_gettime(CLOCK_MONOTONIC, ...)`. The epoch is arbitrary and never steps backward with wall-clock changes, so subtract two readings (or pass an earlier reading to `ms_since`) to measure elapsed intervals.

Example (`time_ns.inc`):

```cpp
#include "base/core.h"

using namespace iw;

auto example() {
  return time_ns();
}
```

Captures the current monotonic clock reading in nanoseconds by calling `time_ns()` and returning the `u64` timestamp. Store an initial `t0 = time_ns()` before an operation and compute `time_ns() - t0` or `ms_since(t0)` afterward to measure elapsed time.

```cpp
u64 ticks_to_ns(u64 ticks);
```

Converts an external raw monotonic counter reading `ticks` onto the same nanosecond scale as `time_ns()`. On Windows divides `QueryPerformanceCounter` ticks by the cached `QueryPerformanceFrequency` (using an exact `ticks * 100` fast path for the common 10 MHz clock and overflow-safe quotient-plus-remainder scaling otherwise); on POSIX returns `ticks` unchanged because the clock is already in `CLOCK_MONOTONIC` nanoseconds.

Example (`ticks_to_ns.inc`):

```cpp
#include "base/core.h"

using namespace iw;

auto example() {
  return ticks_to_ns(1);
}
```

Converts a single raw monotonic counter tick (`1`) into nanoseconds via `ticks_to_ns(1)`. Useful when a launcher or benchmark harness passes a start counter captured outside the process (such as a Windows `QueryPerformanceCounter` tick) and wants elapsed startup time on the `time_ns()` clock.

```cpp
inline f64 ms_since(u64 t0);
```

Inline helper returning `(f64)(time_ns() - t0) * 1e-6`, the elapsed duration in milliseconds since an earlier `time_ns()` reading `t0`. Because `time_ns() - t0` uses unsigned 64-bit subtraction, `t0` must come from an earlier `time_ns()` (or `ticks_to_ns(...)`) call on the same monotonic clock; passing a future timestamp wraps to a huge positive duration.

Example (`ms_since.inc`):

```cpp
#include "base/core.h"

using namespace iw;

auto example() {
  return ms_since(1);
}
```

Computes elapsed milliseconds relative to timestamp `1` via `ms_since(1)` and returns the `f64` duration. In real code, pass a `t0` previously recorded from `time_ns()` (or converted via `ticks_to_ns`) rather than a literal constant.

```cpp
template<typename T> IW_INLINE constexpr T min(T a, T b);
```

`constexpr` minimum returning `b < a ? b : a`. Requires `T` to support `<` and copy/move return; when `a` and `b` compare equal (or either floating-point argument is NaN, making `b < a` false), returns `a`. Avoids pulling in `<algorithm>` while remaining usable in compile-time constant expressions.

Example (`min.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr int example = iw::min(4, 8);
```

Evaluates `iw::min(4, 8)` at compile time into `constexpr int example` (`4`). Qualifying with `iw::` avoids collisions with platform macros or similarly named helpers while keeping expressions fully `constexpr`.

```cpp
template<typename T> IW_INLINE constexpr T max(T a, T b);
```

`constexpr` maximum returning `a < b ? b : a`. When `a` and `b` compare equal (or either floating-point argument is NaN, making `a < b` false), returns `a`. Works in `constexpr` contexts and template code without `<algorithm>`.

Example (`max.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr int example = iw::max(4, 8);
```

Evaluates `iw::max(4, 8)` at compile time into `constexpr int example` (`8`). Use `iw::max` for layout bounds, capacity floors, and compile-time sizing calculations without depending on the C++ standard library.

```cpp
template<typename T> IW_INLINE constexpr T clamp(T v, T lo, T hi);
```

`constexpr` clamp returning `lo < v ? (v < hi ? v : hi) : lo`, constraining `v` to `[lo, hi]` when `lo <= hi`. Callers must guarantee `lo <= hi`; if `v` is a NaN float, `lo < v` is false and `clamp` returns `lo`.

Example (`clamp.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr int example = iw::clamp(20, 0, 10);
```

Clamps `20` to the inclusive range `[0, 10]` at compile time via `iw::clamp(20, 0, 10)`, yielding `constexpr int example` equal to `10`. Ensure `lo <= hi` before calling because `clamp` does not swap inverted bounds.

```cpp
template<typename T> IW_INLINE constexpr T abs(T v);
```

`constexpr` absolute value returning `v < 0 ? -v : v`. Works for signed integers and floating-point types. Avoid passing the most negative two's-complement integer (`INT32_MIN` or `INT64_MIN`), whose negation overflows signed arithmetic; for `-0.0f`, `-0.0f < 0` is false so `-0.0f` is returned unchanged.

Example (`abs.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr int example = iw::abs(-12);
```

Evaluates `iw::abs(-12)` at compile time into `constexpr int example` (`12`). Prefer `iw::abs` for signed integer deltas and `constexpr` numeric constants without needing `<cstdlib>` or `<cmath>` overloads, avoiding signed minimum overflow.

```cpp
template<typename T> IW_INLINE constexpr typename RemoveRef<T>::Type&& move(T&& v);
```

`constexpr` unconditional cast `static_cast<typename RemoveRef<T>::Type&&>(v)`, enabling move construction and move assignment for move-only types such as `Array<T>` and `String` without `<utility>`. Performs no runtime work by itself; ownership transfers only when consumed by a move constructor or move assignment operator.

Example (`move.inc`):

```cpp
#include "base/core.h"

using namespace iw;

int example(int label) { int owned = move(label); return owned; }
```

Casts local parameter `label` to an rvalue reference via `move(label)` to initialize `owned` and return it. On trivial types like `int` this compiles to a plain copy, while on move-only types like `Array<T>` it invokes the move constructor.

```cpp
template<typename T> IW_INLINE constexpr T&& forward(typename RemoveRef<T>::Type& v);
```

Lvalue-reference overload of perfect forwarding (`forward(typename RemoveRef<T>::Type& v)`), returning `static_cast<T&&>(v)`. Preserves lvalues when `T` is deduced as an lvalue reference (`U&`) and casts to an rvalue reference when `T` is a non-reference type (`U`), powering variadic forwarding in `Array::emplace` and `heap_new`.

Example (`forward.inc`):

```cpp
#include "base/core.h"

using namespace iw;

int example(int value) { return forward<int>(value); }
```

Forwards the named lvalue parameter `value` with explicit template argument `int` via `forward<int>(value)`, yielding an `int&&` that initializes the returned `int`. In generic templates, write `forward<T>(arg)` where `T` is the deduced forwarding-reference parameter.

```cpp
template<typename T> IW_INLINE constexpr T&& forward(typename RemoveRef<T>::Type&& v);
```

Rvalue-reference overload of perfect forwarding (`forward(typename RemoveRef<T>::Type&& v)`), returning `static_cast<T&&>(v)` so prvalues and xvalues passed to forwarding templates resolve cleanly. Note that unlike standard-library `forward`, this minimal overload does not `static_assert` against passing an lvalue-reference `T` for an rvalue argument, so always forward with the original deduced `T`.

Example (`forward2.inc`):

```cpp
#include "base/core.h"

using namespace iw;

int example() { return forward<int>(7); }
```

Invokes the rvalue overload of `forward` on the integer literal `7` via `forward<int>(7)` and returns the forwarded `int`. Demonstrates forwarding a temporary expression when no named lvalue variable is bound.

```cpp
template<typename T> IW_INLINE void swap(T& a, T& b);
```

Exchanges `a` and `b` using three moves (`T t = move(a); a = move(b); b = move(t);`). Works with move-only types (`Array<T>`, `String`) as well as trivial values, without pulling in `<utility>`. Self-swapping (`swap(x, x)`) is safe for standard move-assignable types whose move assignment tolerates self-move.

Example (`swap.inc`):

```cpp
#include "base/core.h"

using namespace iw;

void example(int& first, int& last) { swap(first, last); }
```

Exchanges two `int&` references `first` and `last` in place by calling `swap(first, last)`. Because `swap` moves rather than copies, the same call works unchanged for move-only containers such as `Array` or `String`.

```cpp
IW_INLINE constexpr usize align_up(usize v, usize a);
```

`constexpr` rounds `v` upward to the next multiple of `a` via `(v + a - 1) & ~(a - 1)`. **`a` must be a non-zero power of two**, and `v` must be `<= ~(usize)0 - (a - 1)` to prevent unsigned wraparound. Used extensively for arena allocation alignment and 64 KiB virtual-memory commit granules.

Example (`align_up.inc`):

```cpp
#include "base/core.h"

using namespace iw;

auto example() {
  return align_up(1, 1);
}
```

Calls `align_up(1, 1)` and returns `1`, the smallest multiple of alignment `1` greater than or equal to `1`. Pass any power-of-two alignment such as `16` or `64` (for example, `align_up(17, 16) == 32`) when computing aligned buffer offsets.

```cpp
IW_INLINE u32 ctz64(u64 v);
```

Returns the 0-based index (`0` to `63`) of the lowest set bit in `v`, using `__builtin_ctzll(v)` on Clang and `_BitScanForward64` on MSVC. **`v` must be non-zero**: passing `0` is undefined behavior on Clang and returns an indeterminate index on MSVC.

Example (`ctz64.inc`):

```cpp
#include "base/core.h"

using namespace iw;

auto example() {
  return ctz64(1);
}
```

Queries the trailing-zero bit count of `1` via `ctz64(1)`, returning `0` because bit `0` is set. Always ensure `v != 0` (for example in a `while (mask) { u32 bit = ctz64(mask); mask &= mask - 1; }` loop) before calling `ctz64`.

```cpp
#define IW_COUNT(array)
```

Compile-time macro `(sizeof(a) / sizeof((a)[0]))` returning the element count of a fixed-size C array as `usize`. Never pass a pointer (including a function parameter whose array type decayed to a pointer): `sizeof(ptr) / sizeof(*ptr)` compiles silently and yields the wrong count.

Example (`IW_COUNT.inc`):

```cpp
#include "base/core.h"

using namespace iw;

constexpr int months[] = {3, 6, 9};
static_assert(IW_COUNT(months) == 3);
```

Defines a three-element `constexpr int months[] = {3, 6, 9}` array and verifies at compile time with `static_assert(IW_COUNT(months) == 3)`. Use `IW_COUNT` directly on true array variables rather than pointers passed through function parameters.

```cpp
#define IW_CHECK(condition)
```

Runtime invariant check active in **both debug and release builds**: if `!(condition)` (hinted `IW_UNLIKELY`), invokes `IW_PANIC("check failed: %s", #condition)` and terminates the process. Use `IW_CHECK` for unrecoverable safety invariants (such as overflow guards or mandatory OS handles) that must never be stripped in release builds.

Example (`IW_CHECK.inc`):

```cpp
#include "base/core.h"

using namespace iw;

void example(int count) { IW_CHECK(count >= 0); }
```

Verifies `count >= 0` unconditionally in both debug and release configurations via `IW_CHECK(count >= 0)`. If a caller supplies a negative `count`, the macro formats the failed expression with file and line and terminates via `panic`.

```cpp
#define IW_ASSERT(condition)
```

Debug-only invariant check: expands to `IW_CHECK(condition)` when `IW_DEBUG` is non-zero, and to `((void)sizeof(!(condition)))` when `IW_DEBUG` is `0`. Because release builds compile-check the expression inside `sizeof` without evaluating it, never place required side effects inside `IW_ASSERT`.

Example (`IW_ASSERT.inc`):

```cpp
#include "base/core.h"

using namespace iw;

void example(int count) { IW_ASSERT(count >= 0); }
```

Asserts `count >= 0` in debug builds via `IW_ASSERT(count >= 0)` while stripping the runtime branch in release builds. Keep the condition pure and side-effect-free so debug and release builds execute identical program logic when the invariant holds.

```cpp
#define IW_TRIVIAL_COPY(T)
```

Compile-time type-trait macro expanding to `__is_trivially_copyable(T)`. Returns `true` when `T` can be copied with raw `memcpy` and zeroed for padding with `clear_padding`; enforced by `static_assert` in `Array::append` and prop-comparison machinery.

Example (`IW_TRIVIAL_COPY.inc`):

```cpp
#include "base/core.h"

using namespace iw;

static_assert(IW_TRIVIAL_COPY(int));
```

Asserts at compile time via `static_assert(IW_TRIVIAL_COPY(int))` that `int` is trivially copyable. Use `IW_TRIVIAL_COPY(T)` inside `static_assert` or `if constexpr` branches before copying raw element bytes with `memcpy`.

```cpp
#define IW_TRIVIAL_DTOR(T)
```

Compile-time type-trait macro expanding to `__is_trivially_destructible(T)`. Returns `true` when `~T()` is a no-op so containers and linear arenas can discard elements without running destructors; required by `Array::push_uninit`, `arena_new`, and `arena_array`.

Example (`IW_TRIVIAL_DTOR.inc`):

```cpp
#include "base/core.h"

using namespace iw;

static_assert(IW_TRIVIAL_DTOR(int));
```

Asserts at compile time via `static_assert(IW_TRIVIAL_DTOR(int))` that `int` needs no destructor call. Containers like `Array::clear` skip per-element destructor loops and arena helpers enforce this trait at compile time because arenas never run destructors on reset.

```cpp
#define IW_PANIC(...)
```

Unconditionally aborts the process by calling `::iw::panic(__FILE__, __LINE__, ...)`. Formats `file:line: <message>` into a 2048-byte buffer, writes to `stderr` (and `OutputDebugStringA` on Windows), breaks into an attached Windows debugger via `IW_BREAK()`, invokes any registered one-shot panic hook (`set_panic_hook`, cleared before calling so recursive panics cannot loop), and traps via `IW_TRAP()`.

Example (`IW_PANIC.inc`):

```cpp
#include "base/core.h"

using namespace iw;

void require_item_count(int n) { if (n < 0) IW_PANIC("Expected a nonnegative count, got %d", n); }
```

Checks `n < 0` in `require_item_count` and calls `IW_PANIC("Expected a nonnegative count, got %d", n)` on invalid input. Because `panic` is `[[noreturn]]`, the compiler knows control never continues past `IW_PANIC`.

```cpp
template<typename A, typename B> inline constexpr bool is_same;
```

`inline constexpr bool` variable template that evaluates to `true` if and only if types `A` and `B` are identical (including `const`/`volatile` qualifiers and references), and `false` otherwise. Replaces `<type_traits>`'s type-identity trait in `if constexpr` branches and C++20 `requires` clauses such as `Slice`'s const-converting constructor.

Example (`is_same.inc`):

```cpp
#include "base/core.h"

using namespace iw;

static_assert(is_same<u8, unsigned char>);
```

Checks at compile time with `static_assert(is_same<u8, unsigned char>)` that `u8` aliases `unsigned char` on this target. Use `is_same<A, B>` in `requires` constraints and `if constexpr` dispatch without pulling in `<type_traits>`.
