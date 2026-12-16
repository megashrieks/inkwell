#pragma once
// Test runner. TEST(name) { ... } registers a test before main runs. EXPECT* records a failure
// and continues; REQUIRE* records it and returns from the test, so use REQUIRE in the test body
// only. Every failed check is repeated as "FAIL test: file:line message" next to the totals.
// Return test::skip(reason) when an external capability required by this test is unavailable.
// On Windows, use DESKTOP_TEST for windows shown on the shared desktop, CLIPBOARD_TEST for
// the native clipboard, and DRIVE_TEST for temporary drive letters. Each fixture child owns
// its resource mutex until exit. ISOLATED_TEST has a watchdog but needs no resource lock.
//
//   tests                    run every test
//   tests utf8 atlas         run the tests whose name contains any of the words
//   tests -v                 also print every test with its time
#include "base/base.h"

namespace iw::test {

// A deadlock/missing OS event must fail rather than hang the whole suite. This is not a
// performance budget: always check the completion condition before consulting the watchdog.
constexpr u64 kWatchdogNs = 120'000'000'000ull;

struct ThreadFlag {
  bool value = false;
  operator bool() const { return __atomic_load_n(&value, __ATOMIC_ACQUIRE); }
  void operator=(bool set) { __atomic_store_n(&value, set, __ATOMIC_RELEASE); }
};

struct Case {
  const char* name;
  const char* file;
  int line;
  void (*fn)();
  Case* next;
  enum Mode { Normal, Clipboard, Desktop, Drive, Isolated } mode;
};

// Appends c to the registry. Registration order is declaration order (one translation unit).
struct Register {
  explicit Register(Case* c);
};

void fail(const char* file, int line, const char* fmt, ...) IW_PRINTF(3, 4);
void skip(const char* why);
// True when the runner got -v: benchmark tests measure and print their numbers then (otherwise they
// run briefly).
bool verbose();

// Values in failure messages.
void show(String& o, bool v);
void show(String& o, char v);
void show(String& o, int v);
void show(String& o, unsigned v);
void show(String& o, long v);
void show(String& o, unsigned long v);
void show(String& o, long long v);
void show(String& o, unsigned long long v);
void show(String& o, double v);
void show(String& o, const char* v);
void show(String& o, const void* v);
void show(String& o, decltype(nullptr));
void show(String& o, Str v);
void show(String& o, V2 v);
void show(String& o, Rect v);
void show(String& o, RectI v);
void show(String& o, Color v);
template<typename T>
  requires(__is_enum(T))
void show(String& o, T v) {
  show(o, (long long)v);
}

template<typename T> inline constexpr bool is_int = false;
template<> inline constexpr bool is_int<char> = true;
template<> inline constexpr bool is_int<signed char> = true;
template<> inline constexpr bool is_int<unsigned char> = true;
template<> inline constexpr bool is_int<short> = true;
template<> inline constexpr bool is_int<unsigned short> = true;
template<> inline constexpr bool is_int<int> = true;
template<> inline constexpr bool is_int<unsigned> = true;
template<> inline constexpr bool is_int<long> = true;
template<> inline constexpr bool is_int<unsigned long> = true;
template<> inline constexpr bool is_int<long long> = true;
template<> inline constexpr bool is_int<unsigned long long> = true;

// Integers compare by value whatever their signedness (EXPECT_EQ(array.len, 3) just works).
template<typename A, typename B> bool equal(const A& a, const B& b) {
  if constexpr (is_int<A> && is_int<B>) {
    constexpr bool sa = (A)-1 < (A)0, sb = (B)-1 < (B)0;
    if constexpr (sa && sb) return (long long)a == (long long)b;
    else if constexpr (!sa && !sb) return (unsigned long long)a == (unsigned long long)b;
    else if constexpr (sa) return a >= 0 && (unsigned long long)a == (unsigned long long)b;
    else return b >= 0 && (unsigned long long)a == (unsigned long long)b;
  } else {
    return a == b;
  }
}

// String literals become Str, so EXPECT_EQ(s.str(), "abc") compares contents.
template<typename T> IW_INLINE const T& operand(const T& v) { return v; }
template<usize N> IW_INLINE Str operand(const char (&s)[N]) { return Str(s, N - 1); }

template<typename A, typename B>
bool check_eq(const char* file, int line, const char* ea, const char* eb, const A& a, const B& b) {
  if (equal(a, b)) return true;
  String sa, sb;
  show(sa, a);
  show(sb, b);
  fail(file, line, "expected %s == %s\n    left:  %s\n    right: %s", ea, eb, sa.c_str(), sb.c_str());
  return false;
}

bool check_near(const char* file, int line, const char* ea, const char* eb, double a, double b, double eps);

}  // namespace iw::test

#define IW_TEST_CASE(name, mode) \
  static void iw_test_##name(); \
  static ::iw::test::Case iw_case_##name = {#name, __FILE__, __LINE__, iw_test_##name, nullptr, ::iw::test::Case::mode}; \
  static const ::iw::test::Register iw_register_##name(&iw_case_##name); \
  static void iw_test_##name()
#define TEST(name) IW_TEST_CASE(name, Normal)
#define CLIPBOARD_TEST(name) IW_TEST_CASE(name, Clipboard)
#define DESKTOP_TEST(name) IW_TEST_CASE(name, Desktop)
#define DRIVE_TEST(name) IW_TEST_CASE(name, Drive)
#define ISOLATED_TEST(name) IW_TEST_CASE(name, Isolated)

#define EXPECT(c) ((c) ? (void)0 : ::iw::test::fail(__FILE__, __LINE__, "expected %s", #c))
// EXPECTF(cond, fmt, ...): EXPECT with a custom message, for checks inside loops.
#define EXPECTF(c, fmt, ...) ((c) ? (void)0 : ::iw::test::fail(__FILE__, __LINE__, "expected %s: " fmt, #c __VA_OPT__(,) __VA_ARGS__))
#define REQUIRE(c) \
  do { \
    if (!(c)) { \
      ::iw::test::fail(__FILE__, __LINE__, "required %s", #c); \
      return; \
    } \
  } while (0)
#define EXPECT_EQ(a, b) \
  ((void)::iw::test::check_eq(__FILE__, __LINE__, #a, #b, ::iw::test::operand(a), ::iw::test::operand(b)))
#define REQUIRE_EQ(a, b) \
  do { \
    if (!::iw::test::check_eq(__FILE__, __LINE__, #a, #b, ::iw::test::operand(a), ::iw::test::operand(b))) return; \
  } while (0)
#define EXPECT_NEAR(a, b, eps) \
  ((void)::iw::test::check_near(__FILE__, __LINE__, #a, #b, (double)(a), (double)(b), (double)(eps)))
