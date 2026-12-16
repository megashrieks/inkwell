Core type aliases, monotonic timing, small value utilities, assertions, and compiler trait macros shared by every native module.

`base/core.h` establishes the project's C++20 subset (no exceptions, no RTTI, no C++ standard library headers) using only C standard headers (`<stdint.h>`, `<stddef.h>`, `<string.h>`, `<stdarg.h>`, `<math.h>`). It defines short numeric aliases (`u8` through `isize`), formatted logging (`log_info`) and fatal panic macros (`IW_PANIC`, `IW_CHECK`, `IW_ASSERT`), monotonic clock queries (`time_ns`, `ticks_to_ns`, `ms_since`), `constexpr` value helpers (`min`, `max`, `clamp`, `abs`, `move`, `forward`, `swap`, `align_up`, `ctz64`), and compile-time trait helpers (`is_same`, `IW_COUNT`, `IW_TRIVIAL_COPY`, `IW_TRIVIAL_DTOR`).

Public signatures in this header also reference internal helper macro attributes `IW_INLINE` and `IW_PRINTF` plus the reference-stripping trait `RemoveRef` defined in `base/core.h`.

## u8

Unsigned 8-bit integer alias (`uint8_t`, range `0` to `255`). Used throughout Inkwell for raw byte buffers, UTF-8 byte inspection, RGBA color channels, and compact bitfield flags without depending on `<cstdint>`.

## type_u8.inc

Declares a compile-time `constexpr u8 initial_count = 4` constant using the `u8` alias from `base/core.h`. Use `u8` for exact single-byte unsigned quantities, pixel channels, and binary buffers where width must not vary across platforms.

## u16

Unsigned 16-bit integer alias (`uint16_t`, range `0` to `65535`). Used for UTF-16 code units, compact glyph or index tables, and small unsigned protocol fields requiring an exact two-byte width.

## type_u16.inc

Declares a compile-time `constexpr u16 initial_count = 4` constant using the `u16` alias. Prefer `u16` for exact two-byte unsigned counts, UTF-16 buffers, and packed vertex or atlas indices that must keep predictable layout.

## u32

Unsigned 32-bit integer alias (`uint32_t`, range `0` to `4294967295`). Primary unsigned type for array lengths (`Array::len`), Unicode code points, packed colors, and loop indices across the engine.

## type_u32.inc

Declares a compile-time `constexpr u32 initial_count = 4` constant using the `u32` alias. Because `Array` capacities, glyph counts, and hash table slots all use `u32`, declaring counters as `u32` avoids signed-unsigned conversion warnings under `/W4 /WX`.

## u64

Unsigned 64-bit integer alias (`uint64_t`, range `0` to `18446744073709551615`). Used for monotonic nanosecond timestamps (`time_ns`), 64-bit hashes, bitsets (`ctz64`), PRNG state, and byte totals that can exceed 4 GiB.

## type_u64.inc

Declares a compile-time `constexpr u64 initial_count = 4` constant using the `u64` alias. Reach for `u64` whenever holding timestamps from `time_ns()`, 64-bit hash digests, bitmasks, or cumulative memory counters.

## i8

Signed 8-bit integer alias (`int8_t`, range `-128` to `127`). Used for compact signed deltas, small sentinel values, and fixed-layout binary fields where `char` signedness must not vary by architecture.

## type_i8.inc

Declares a compile-time `constexpr i8 initial_count = 4` constant using the `i8` alias. Prefer `i8` over plain `char` whenever doing signed byte arithmetic so behavior stays identical on platforms where `char` is unsigned.

## i16

Signed 16-bit integer alias (`int16_t`, range `-32768` to `32767`). Used for compact signed pixel offsets, font metrics (such as bearing or kerning deltas), and audio samples requiring exact two-byte signed storage.

## type_i16.inc

Declares a compile-time `constexpr i16 initial_count = 4` constant using the `i16` alias. Use `i16` for signed metrics and compact relative coordinates whose values fit comfortably within `-32768..32767`.

## i32

Signed 32-bit integer alias (`int32_t`, range `-2147483648` to `2147483647`). Standard signed integer type for calendar fields, screen coordinates, signed deltas, and sentinel indices such as `-1`.

## type_i32.inc

Declares a compile-time `constexpr i32 initial_count = 4` constant using the `i32` alias. Prefer `i32` for signed counts, calendar arithmetic, and pixel positions where exact 32-bit width matters across 64-bit platforms.

## i64

Signed 64-bit integer alias (`int64_t`, range `-9223372036854775808` to `9223372036854775807`). Used for large signed offsets, calendar day numbers (`day_number`), integer JSON numbers, and signed nanosecond deltas that may overflow 32-bit signed integers.

## type_i64.inc

Declares a compile-time `constexpr i64 initial_count = 4` constant using the `i64` alias. Use `i64` for signed 64-bit measurements, epoch timestamps, or integer payloads whose range exceeds 32-bit signed limits.

## f32

Single-precision 32-bit IEEE 754 floating-point alias (`float`, 24 bits of mantissa precision). Default floating-point type across Inkwell for UI layout coordinates, colors, animation progress, transforms, and GPU vertex attributes.

## type_f32.inc

Declares a compile-time `constexpr f32 initial_count = 4` constant using the `f32` alias. Using `f32` keeps layout coordinates, style widths, and GPU uniforms compact and consistent with the renderer's 32-bit float pipeline.

## f64

Double-precision 64-bit IEEE 754 floating-point alias (`double`, 53 bits of mantissa precision). Used when single precision loses accuracy, such as elapsed milliseconds (`ms_since`), numeric JSON values, and chart or slider calculations with wide domains.

## type_f64.inc

Declares a compile-time `constexpr f64 initial_count = 4` constant using the `f64` alias. Choose `f64` for high-precision durations (`ms_since`), parsed JSON numbers, and accumulations where 24 bits of `f32` mantissa precision are insufficient.

## usize

Pointer-sized unsigned integer alias (`size_t`, 64-bit on 64-bit targets). Used for byte sizes, memory alignments (`align_up`), `Slice::len`, `Str::len`, and virtual memory or heap allocation parameters across every platform module.

## type_usize.inc

Declares a compile-time `constexpr usize initial_count = 4` constant using the `usize` alias. Use `usize` for byte counts, pointer offsets, and buffer lengths that must scale with the target address space.

## isize

Pointer-sized signed integer alias (`ptrdiff_t`). Used for signed pointer differences and search return values such as `find(...)`, which return a non-negative byte offset or `-1` when not found.

## type_isize.inc

Declares a compile-time `constexpr isize initial_count = 4` constant using the `isize` alias. Use `isize` for signed byte strides or search results that need both full pointer-range offsets and negative not-found sentinels.

## log_info

Formats a `printf`-style diagnostic line into a 2048-byte stack buffer (truncating cleanly at 2047 characters plus NUL), writes it with a trailing newline to `stderr` (calling `fflush`), and on Windows also emits it to `OutputDebugStringA`. Format strings and arguments are checked at compile time on Clang via `IW_PRINTF(1, 2)`. Under `IW_DEBUG`, output routes through the internal diagnostic log sink so debug tests can observe messages.

## log_info.inc

Logs `"Saved <count> notes"` to `stderr` (and the Windows debug output stream when present) by calling `log_info("Saved %d notes", count)`. Keep messages concise because output longer than 2047 bytes is truncated by the fixed stack buffer.

## time_ns

Returns a monotonic timestamp in nanoseconds (`u64`). On Windows reads `QueryPerformanceCounter` and converts ticks with `ticks_to_ns`; on POSIX reads `clock_gettime(CLOCK_MONOTONIC, ...)`. The epoch is arbitrary and never steps backward with wall-clock changes, so subtract two readings (or pass an earlier reading to `ms_since`) to measure elapsed intervals.

## time_ns.inc

Captures the current monotonic clock reading in nanoseconds by calling `time_ns()` and returning the `u64` timestamp. Store an initial `t0 = time_ns()` before an operation and compute `time_ns() - t0` or `ms_since(t0)` afterward to measure elapsed time.

## ticks_to_ns

Converts an external raw monotonic counter reading `ticks` onto the same nanosecond scale as `time_ns()`. On Windows divides `QueryPerformanceCounter` ticks by the cached `QueryPerformanceFrequency` (using an exact `ticks * 100` fast path for the common 10 MHz clock and overflow-safe quotient-plus-remainder scaling otherwise); on POSIX returns `ticks` unchanged because the clock is already in `CLOCK_MONOTONIC` nanoseconds.

## ticks_to_ns.inc

Converts a single raw monotonic counter tick (`1`) into nanoseconds via `ticks_to_ns(1)`. Useful when a launcher or benchmark harness passes a start counter captured outside the process (such as a Windows `QueryPerformanceCounter` tick) and wants elapsed startup time on the `time_ns()` clock.

## ms_since

Inline helper returning `(f64)(time_ns() - t0) * 1e-6`, the elapsed duration in milliseconds since an earlier `time_ns()` reading `t0`. Because `time_ns() - t0` uses unsigned 64-bit subtraction, `t0` must come from an earlier `time_ns()` (or `ticks_to_ns(...)`) call on the same monotonic clock; passing a future timestamp wraps to a huge positive duration.

## ms_since.inc

Computes elapsed milliseconds relative to timestamp `1` via `ms_since(1)` and returns the `f64` duration. In real code, pass a `t0` previously recorded from `time_ns()` (or converted via `ticks_to_ns`) rather than a literal constant.

## min

`constexpr` minimum returning `b < a ? b : a`. Requires `T` to support `<` and copy/move return; when `a` and `b` compare equal (or either floating-point argument is NaN, making `b < a` false), returns `a`. Avoids pulling in `<algorithm>` while remaining usable in compile-time constant expressions.

## min.inc

Evaluates `iw::min(4, 8)` at compile time into `constexpr int example` (`4`). Qualifying with `iw::` avoids collisions with platform macros or similarly named helpers while keeping expressions fully `constexpr`.

## max

`constexpr` maximum returning `a < b ? b : a`. When `a` and `b` compare equal (or either floating-point argument is NaN, making `a < b` false), returns `a`. Works in `constexpr` contexts and template code without `<algorithm>`.

## max.inc

Evaluates `iw::max(4, 8)` at compile time into `constexpr int example` (`8`). Use `iw::max` for layout bounds, capacity floors, and compile-time sizing calculations without depending on the C++ standard library.

## clamp

`constexpr` clamp returning `lo < v ? (v < hi ? v : hi) : lo`, constraining `v` to `[lo, hi]` when `lo <= hi`. Callers must guarantee `lo <= hi`; if `v` is a NaN float, `lo < v` is false and `clamp` returns `lo`.

## clamp.inc

Clamps `20` to the inclusive range `[0, 10]` at compile time via `iw::clamp(20, 0, 10)`, yielding `constexpr int example` equal to `10`. Ensure `lo <= hi` before calling because `clamp` does not swap inverted bounds.

## abs

`constexpr` absolute value returning `v < 0 ? -v : v`. Works for signed integers and floating-point types. Avoid passing the most negative two's-complement integer (`INT32_MIN` or `INT64_MIN`), whose negation overflows signed arithmetic; for `-0.0f`, `-0.0f < 0` is false so `-0.0f` is returned unchanged.

## abs.inc

Evaluates `iw::abs(-12)` at compile time into `constexpr int example` (`12`). Prefer `iw::abs` for signed integer deltas and `constexpr` numeric constants without needing `<cstdlib>` or `<cmath>` overloads, avoiding signed minimum overflow.

## move

`constexpr` unconditional cast `static_cast<typename RemoveRef<T>::Type&&>(v)`, enabling move construction and move assignment for move-only types such as `Array<T>` and `String` without `<utility>`. Performs no runtime work by itself; ownership transfers only when consumed by a move constructor or move assignment operator.

## move.inc

Casts local parameter `label` to an rvalue reference via `move(label)` to initialize `owned` and return it. On trivial types like `int` this compiles to a plain copy, while on move-only types like `Array<T>` it invokes the move constructor.

## forward

Lvalue-reference overload of perfect forwarding (`forward(typename RemoveRef<T>::Type& v)`), returning `static_cast<T&&>(v)`. Preserves lvalues when `T` is deduced as an lvalue reference (`U&`) and casts to an rvalue reference when `T` is a non-reference type (`U`), powering variadic forwarding in `Array::emplace` and `heap_new`.

## forward.inc

Forwards the named lvalue parameter `value` with explicit template argument `int` via `forward<int>(value)`, yielding an `int&&` that initializes the returned `int`. In generic templates, write `forward<T>(arg)` where `T` is the deduced forwarding-reference parameter.

## forward-1

Rvalue-reference overload of perfect forwarding (`forward(typename RemoveRef<T>::Type&& v)`), returning `static_cast<T&&>(v)` so prvalues and xvalues passed to forwarding templates resolve cleanly. Note that unlike standard-library `forward`, this minimal overload does not `static_assert` against passing an lvalue-reference `T` for an rvalue argument, so always forward with the original deduced `T`.

## forward2.inc

Invokes the rvalue overload of `forward` on the integer literal `7` via `forward<int>(7)` and returns the forwarded `int`. Demonstrates forwarding a temporary expression when no named lvalue variable is bound.

## swap

Exchanges `a` and `b` using three moves (`T t = move(a); a = move(b); b = move(t);`). Works with move-only types (`Array<T>`, `String`) as well as trivial values, without pulling in `<utility>`. Self-swapping (`swap(x, x)`) is safe for standard move-assignable types whose move assignment tolerates self-move.

## swap.inc

Exchanges two `int&` references `first` and `last` in place by calling `swap(first, last)`. Because `swap` moves rather than copies, the same call works unchanged for move-only containers such as `Array` or `String`.

## align_up

`constexpr` rounds `v` upward to the next multiple of `a` via `(v + a - 1) & ~(a - 1)`. **`a` must be a non-zero power of two**, and `v` must be `<= ~(usize)0 - (a - 1)` to prevent unsigned wraparound. Used extensively for arena allocation alignment and 64 KiB virtual-memory commit granules.

## align_up.inc

Calls `align_up(1, 1)` and returns `1`, the smallest multiple of alignment `1` greater than or equal to `1`. Pass any power-of-two alignment such as `16` or `64` (for example, `align_up(17, 16) == 32`) when computing aligned buffer offsets.

## ctz64

Returns the 0-based index (`0` to `63`) of the lowest set bit in `v`, using `__builtin_ctzll(v)` on Clang and `_BitScanForward64` on MSVC. **`v` must be non-zero**: passing `0` is undefined behavior on Clang and returns an indeterminate index on MSVC.

## ctz64.inc

Queries the trailing-zero bit count of `1` via `ctz64(1)`, returning `0` because bit `0` is set. Always ensure `v != 0` (for example in a `while (mask) { u32 bit = ctz64(mask); mask &= mask - 1; }` loop) before calling `ctz64`.

## IW_COUNT

Compile-time macro `(sizeof(a) / sizeof((a)[0]))` returning the element count of a fixed-size C array as `usize`. Never pass a pointer (including a function parameter whose array type decayed to a pointer): `sizeof(ptr) / sizeof(*ptr)` compiles silently and yields the wrong count.

## IW_COUNT.inc

Defines a three-element `constexpr int months[] = {3, 6, 9}` array and verifies at compile time with `static_assert(IW_COUNT(months) == 3)`. Use `IW_COUNT` directly on true array variables rather than pointers passed through function parameters.

## IW_CHECK

Runtime invariant check active in **both debug and release builds**: if `!(condition)` (hinted `IW_UNLIKELY`), invokes `IW_PANIC("check failed: %s", #condition)` and terminates the process. Use `IW_CHECK` for unrecoverable safety invariants (such as overflow guards or mandatory OS handles) that must never be stripped in release builds.

## IW_CHECK.inc

Verifies `count >= 0` unconditionally in both debug and release configurations via `IW_CHECK(count >= 0)`. If a caller supplies a negative `count`, the macro formats the failed expression with file and line and terminates via `panic`.

## IW_ASSERT

Debug-only invariant check: expands to `IW_CHECK(condition)` when `IW_DEBUG` is non-zero, and to `((void)sizeof(!(condition)))` when `IW_DEBUG` is `0`. Because release builds compile-check the expression inside `sizeof` without evaluating it, never place required side effects inside `IW_ASSERT`.

## IW_ASSERT.inc

Asserts `count >= 0` in debug builds via `IW_ASSERT(count >= 0)` while stripping the runtime branch in release builds. Keep the condition pure and side-effect-free so debug and release builds execute identical program logic when the invariant holds.

## IW_TRIVIAL_COPY

Compile-time type-trait macro expanding to `__is_trivially_copyable(T)`. Returns `true` when `T` can be copied with raw `memcpy` and zeroed for padding with `clear_padding`; enforced by `static_assert` in `Array::append` and prop-comparison machinery.

## IW_TRIVIAL_COPY.inc

Asserts at compile time via `static_assert(IW_TRIVIAL_COPY(int))` that `int` is trivially copyable. Use `IW_TRIVIAL_COPY(T)` inside `static_assert` or `if constexpr` branches before copying raw element bytes with `memcpy`.

## IW_TRIVIAL_DTOR

Compile-time type-trait macro expanding to `__is_trivially_destructible(T)`. Returns `true` when `~T()` is a no-op so containers and linear arenas can discard elements without running destructors; required by `Array::push_uninit`, `arena_new`, and `arena_array`.

## IW_TRIVIAL_DTOR.inc

Asserts at compile time via `static_assert(IW_TRIVIAL_DTOR(int))` that `int` needs no destructor call. Containers like `Array::clear` skip per-element destructor loops and arena helpers enforce this trait at compile time because arenas never run destructors on reset.

## IW_PANIC

Unconditionally aborts the process by calling `::iw::panic(__FILE__, __LINE__, ...)`. Formats `file:line: <message>` into a 2048-byte buffer, writes to `stderr` (and `OutputDebugStringA` on Windows), breaks into an attached Windows debugger via `IW_BREAK()`, invokes any registered one-shot panic hook (`set_panic_hook`, cleared before calling so recursive panics cannot loop), and traps via `IW_TRAP()`.

## IW_PANIC.inc

Checks `n < 0` in `require_item_count` and calls `IW_PANIC("Expected a nonnegative count, got %d", n)` on invalid input. Because `panic` is `[[noreturn]]`, the compiler knows control never continues past `IW_PANIC`.

## is_same

`inline constexpr bool` variable template that evaluates to `true` if and only if types `A` and `B` are identical (including `const`/`volatile` qualifiers and references), and `false` otherwise. Replaces `<type_traits>`'s type-identity trait in `if constexpr` branches and C++20 `requires` clauses such as `Slice`'s const-converting constructor.

## is_same.inc

Checks at compile time with `static_assert(is_same<u8, unsigned char>)` that `u8` aliases `unsigned char` on this target. Use `is_same<A, B>` in `requires` constraints and `if constexpr` dispatch without pulling in `<type_traits>`.
