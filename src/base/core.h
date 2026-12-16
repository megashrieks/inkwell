#pragma once
// Core definitions shared by every inkwell native module.
//
// Codebase rules (C++20 subset): no exceptions, no RTTI, no C++ standard library (the C library
// is fine). Own containers (base/array.h, base/hash.h), arenas for bulk lifetimes
// (base/memory.h), designated-initializer option structs, virtual interfaces only at subsystem
// boundaries (platform, gpu backend, plugins). Compiler: clang everywhere (clang-cl on Windows).

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>

#if defined(_WIN32)
#define IW_OS_WINDOWS 1
#elif defined(__APPLE__)
#define IW_OS_MACOS 1
#elif defined(__linux__)
#define IW_OS_LINUX 1
#else
#error "unsupported platform"
#endif

#if defined(__clang__)
#define IW_CLANG 1
#define IW_INLINE inline __attribute__((always_inline))
#define IW_NOINLINE __attribute__((noinline))
#define IW_PRINTF(fmt, args) __attribute__((format(printf, fmt, args)))
#define IW_LIKELY(x) __builtin_expect(!!(x), 1)
#define IW_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define IW_BREAK() __builtin_debugtrap()
#define IW_TRAP() __builtin_trap()
#elif defined(_MSC_VER)
#include <intrin.h>
#define IW_MSVC 1
#define IW_INLINE __forceinline
#define IW_NOINLINE __declspec(noinline)
#define IW_PRINTF(fmt, args)
#define IW_LIKELY(x) (x)
#define IW_UNLIKELY(x) (x)
#define IW_BREAK() __debugbreak()
#define IW_TRAP() __fastfail(7)
#else
#error "unsupported compiler (use clang)"
#endif

#if defined(__SANITIZE_ADDRESS__)
#define IW_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define IW_ASAN 1
#endif
#endif
#ifndef IW_ASAN
#define IW_ASAN 0
#endif

#ifndef IW_DEBUG
#define IW_DEBUG 0
#endif

namespace iw {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i8 = int8_t;
using i16 = int16_t;
using i32 = int32_t;
using i64 = int64_t;
using f32 = float;
using f64 = double;
using usize = size_t;
using isize = ptrdiff_t;

[[noreturn]] void panic(const char* file, int line, const char* fmt, ...) IW_PRINTF(3, 4);
void log_info(const char* fmt, ...) IW_PRINTF(1, 2);
// Called with the formatted message before a panic terminates the process (GUI apps show it).
void set_panic_hook(void (*hook)(const char* message));
bool has_panic_hook();

// Monotonic clock in nanoseconds.
u64 time_ns();
// Converts a raw monotonic counter value from outside the process to the time_ns clock:
// QueryPerformanceCounter ticks on Windows (what .NET Stopwatch.GetTimestamp returns),
// CLOCK_MONOTONIC nanoseconds elsewhere. Benchmarks use it to measure launch time.
u64 ticks_to_ns(u64 ticks);
inline f64 ms_since(u64 t0) { return (f64)(time_ns() - t0) * 1e-6; }

template<typename T> IW_INLINE constexpr T min(T a, T b) { return b < a ? b : a; }
template<typename T> IW_INLINE constexpr T max(T a, T b) { return a < b ? b : a; }
template<typename T> IW_INLINE constexpr T clamp(T v, T lo, T hi) { return lo < v ? (v < hi ? v : hi) : lo; }
template<typename T> IW_INLINE constexpr T abs(T v) { return v < 0 ? -v : v; }

template<typename T> struct RemoveRef { using Type = T; };
template<typename T> struct RemoveRef<T&> { using Type = T; };
template<typename T> struct RemoveRef<T&&> { using Type = T; };
template<typename A, typename B> inline constexpr bool is_same = false;
template<typename A> inline constexpr bool is_same<A, A> = true;

template<typename T> IW_INLINE constexpr typename RemoveRef<T>::Type&& move(T&& v) {
  return static_cast<typename RemoveRef<T>::Type&&>(v);
}
template<typename T> IW_INLINE constexpr T&& forward(typename RemoveRef<T>::Type& v) { return static_cast<T&&>(v); }
template<typename T> IW_INLINE constexpr T&& forward(typename RemoveRef<T>::Type&& v) { return static_cast<T&&>(v); }
template<typename T> IW_INLINE void swap(T& a, T& b) {
  T t = move(a);
  a = move(b);
  b = move(t);
}

IW_INLINE constexpr usize align_up(usize v, usize a) { return (v + a - 1) & ~(a - 1); }

// Index of the lowest set bit. v must not be 0.
IW_INLINE u32 ctz64(u64 v) {
#if IW_CLANG
  return (u32)__builtin_ctzll(v);
#else
  unsigned long i;
  _BitScanForward64(&i, v);
  return (u32)i;
#endif
}

}  // namespace iw

// Placement new without <new>. The private tag type keeps it from clashing with the standard
// one. Not noexcept on purpose: a non-throwing allocation function forces a null check on every
// placement.
struct IwPlacement {};
inline void* operator new(size_t, IwPlacement, void* p) { return p; }
inline void operator delete(void*, IwPlacement, void*) {}
#define IW_NEW(ptr) new (IwPlacement{}, (ptr))

#define IW_PANIC(...) ::iw::panic(__FILE__, __LINE__, __VA_ARGS__)
#define IW_CHECK(c) \
  do { \
    if (IW_UNLIKELY(!(c))) IW_PANIC("check failed: %s", #c); \
  } while (0)
#if IW_DEBUG
#define IW_ASSERT(c) IW_CHECK(c)
#else
#define IW_ASSERT(c) ((void)sizeof(!(c)))
#endif

#define IW_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define IW_TRIVIAL_DTOR(T) __is_trivially_destructible(T)
#define IW_TRIVIAL_COPY(T) __is_trivially_copyable(T)

// Copies of trivially copyable values carry the source's padding bytes. clear_padding zeroes the
// padding of *p, so equal values have equal bytes: memo compares props and Fn captures by bytes.
#if !__has_builtin(__builtin_clear_padding)
#error "inkwell needs clang 23 or newer (__builtin_clear_padding): set IW_LLVM to the bin folder of LLVM 23, see CONTRIBUTING.md"
#endif

namespace iw {
template<typename T> IW_INLINE T* clear_padding(T* p) {
  if constexpr (__is_empty(T)) memset((void*)p, 0, sizeof(T));  // an empty object's byte is all padding
  else if constexpr (IW_TRIVIAL_COPY(T)) __builtin_clear_padding(p);
  return p;
}
}  // namespace iw
