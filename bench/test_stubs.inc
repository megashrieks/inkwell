// The test runner's reporting functions (tests/test.h) for bench executables that reuse test helpers
// (the model benchmarks' fixture documents): failures go to stderr and fail the process at exit.
#include <stdio.h>
#include <stdlib.h>

namespace iw::test {

bool verbose() { return false; }

void fail(const char* file, int line, const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  fprintf(stderr, "%s:%d: ", file, line);
  vfprintf(stderr, fmt, args);
  fprintf(stderr, "\n");
  va_end(args);
  exit(1);
}

bool check_near(const char* file, int line, const char* ea, const char* eb, double a, double b, double eps) {
  if (fabs(a - b) <= eps) return true;
  fail(file, line, "expected %s == %s within %g (%.9g, %.9g)", ea, eb, eps, a, b);
  return false;
}

void show(String& o, bool v) { o.append(v ? Str("true") : Str("false")); }
void show(String& o, char v) { o.appendf("%d", (int)v); }
void show(String& o, int v) { o.appendf("%d", v); }
void show(String& o, unsigned v) { o.appendf("%u", v); }
void show(String& o, long v) { o.appendf("%ld", v); }
void show(String& o, unsigned long v) { o.appendf("%lu", v); }
void show(String& o, long long v) { o.appendf("%lld", v); }
void show(String& o, unsigned long long v) { o.appendf("%llu", v); }
void show(String& o, double v) { o.appendf("%.9g", v); }
void show(String& o, const char* v) { o.append(v ? cstr(v) : Str("null")); }
void show(String& o, const void* v) { o.appendf("%p", v); }
void show(String& o, decltype(nullptr)) { o.append("null"); }
void show(String& o, Str v) { o.append(v); }
void show(String& o, V2 v) { o.appendf("(%g, %g)", (f64)v.x, (f64)v.y); }
void show(String& o, Rect r) { o.appendf("[%g, %g, %g, %g]", (f64)r.x0, (f64)r.y0, (f64)r.x1, (f64)r.y1); }
void show(String& o, RectI r) { o.appendf("[%d, %d, %d, %d]", r.x0, r.y0, r.x1, r.y1); }
void show(String& o, Color c) { o.appendf("#%02x%02x%02x%02x", (unsigned)c.r, (unsigned)c.g, (unsigned)c.b, (unsigned)c.a); }

}  // namespace iw::test
