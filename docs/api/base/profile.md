# `base/profile.h`

Low-overhead per-thread profiler zones and counter tracks exported as Trace Event JSON.

`base/profile.h` compiles lightweight zone instrumentation into every build: while profiling is off, each `IW_ZONE` or `ProfileZone` costs one relaxed atomic check (`profile_on()`). While recording (`profile_begin()` through `profile_end()`), each thread appends 32-byte events into a private `Arena` (`base/memory.h`) across up to 64 thread log slots, leaving `heap_alloc_count()` unchanged during steady-state capture. Zone and counter `name` pointers are stored without copying and must outlive the profile (pass string literals); thread names passed to `profile_thread_name` are copied into an inline 48-byte buffer.

Public signatures share `u32`, `u64`, `f64`, and `IW_INLINE` (`base/core.h`) plus `Str` (`base/str.h`).

```cpp
IW_INLINE bool profile_on();
```

Returns whether profiling is currently recording via a relaxed atomic load of the global recording flag. Used as the fast-path guard inside `ProfileZone`, `profile_zone_begin`, `profile_zone_end`, and `profile_counter` so inactive instrumentation adds only one predictable branch.

Example (`profile_on.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

auto example() {
  return profile_on();
}
```

Reads the global profiling state with `profile_on()` and returns `bool`. Callers can use `profile_on()` to skip preparing expensive counter arguments or diagnostic labels when no capture is active.

```cpp
bool profile_begin();
```

Starts recording zones and counters across all threads and returns `true`, or returns `false` without changing state if profiling is already active. Advances the global profile epoch (skipping `0`), captures `time_ns()` as timestamp origin `t0`, clears the end timestamp, and publishes the active epoch with release semantics. Prior events are dropped lazily on each thread's first write in the new epoch while keeping virtual reservations warm.

Example (`profile_begin.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

auto example() {
  return profile_begin();
}
```

Starts a global profiling capture across every thread via `profile_begin()` and returns whether recording transitioned from off to on. Check the returned `bool` if multiple callers might attempt to start overlapping captures.

```cpp
void profile_end();
```

Stops recording across all threads (no-op if already off). Clears the global recording flag and active epoch, then acquires and releases every registered thread log spinlock in sequence to guarantee no thread is mid-append when `profile_end()` returns, and records the end timestamp. Recorded events stay intact for `profile_stats()` and `profile_write_chrome()` until `profile_reset()` or the next `profile_begin()`.

Example (`profile_end.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

auto example() {
  return profile_end();
}
```

Ends the active profiling capture by calling `profile_end()`, draining any in-flight event writes from worker threads before returning. Follow `profile_end()` with `profile_stats()` or `profile_write_chrome(...)` to inspect or save the captured events.

```cpp
void profile_reset();
```

Drops all recorded events from the current profile epoch while retaining each thread log's reserved virtual memory for reuse. If recording is currently active, stops recording and drains all thread log locks first (like `profile_end`), then advances the global epoch so stale logs reset on their next event and ended threads' slots become reusable.

Example (`profile_reset.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

auto example() {
  return profile_reset();
}
```

Discards the current profile's recorded events (stopping an active capture first if needed) via `profile_reset()`. Calling `profile_reset()` after exporting frees ended worker threads' log slots for future threads while keeping existing arenas reserved.

```cpp
void profile_zone_begin(const char* name);
```

Records a zone-begin event (`"B"`) with the current `time_ns()` timestamp and pointer `name` on the calling thread while `profile_on()` is `true`; does nothing while profiling is off or if all 64 thread log slots are occupied. Does **not** copy `name`, so `name` must remain valid until `profile_reset()` or the next `profile_begin()` (use string literals). Prefer `IW_ZONE` or `ProfileZone` so begin and end events always pair cleanly.

Example (`profile_zone_begin.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

auto example(const char* name) {
  return profile_zone_begin(name);
}
```

Manually records the start of a named profiler zone via `profile_zone_begin(name)`. Ensure `name` points to static-lifetime storage (such as a string literal) and pair every manual begin with `profile_zone_end()` on the same thread.

```cpp
void profile_zone_end();
```

Records a zone-end event (`"E"`) with the current `time_ns()` timestamp on the calling thread while `profile_on()` is `true`; does nothing while off or if all 64 thread slots are full. Unmatched ends at depth `0` (for example from a manual zone started in an earlier profile) are skipped during export, and zones left open at export are closed automatically at the profile end timestamp.

Example (`profile_zone_end.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

auto example() {
  return profile_zone_end();
}
```

Manually closes the innermost open profiler zone on the calling thread via `profile_zone_end()`. When scoping a zone to a C++ block, prefer `IW_ZONE` or `ProfileZone` so early returns and mid-zone toggles never produce mismatched events.

```cpp
void profile_counter(const char* name, f64 value);
```

Records a counter track sample (`"C"`) named `name` with floating-point `value` on the calling thread while `profile_on()` is `true`; no-op while off or if all 64 thread slots are full. Stores `name` by pointer without copying (pass string literals), and formats `value` with `%.9g` when exported.

Example (`profile_counter.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

auto example(const char* name) {
  return profile_counter(name, 1.0);
}
```

Samples a numeric counter track named `name` at value `1.0` via `profile_counter(name, 1.0)`. Use counter samples to plot per-frame metrics such as layout node counts, draw calls, or committed memory alongside timeline flame charts.

```cpp
void profile_thread_name(const char* name);
```

Assigns a human-readable trace label (`"thread_name"` metadata) to the calling thread's log slot, copying `name` into a 48-byte buffer (truncated at 47 characters plus NUL; default `"thread <id>"`). Safe to call before or during profiling; silently ignored if all 64 thread log slots are full. Threads launched by `thread_start` or `thread_try_start` release their slots automatically at thread exit via `profile_thread_exit()`.

Example (`profile_thread_name.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

auto example(const char* name) {
  return profile_thread_name(name);
}
```

Labels the calling thread in exported traces via `profile_thread_name(name)`. Because `profile_thread_name` copies the string into the thread log's inline buffer, `name` does not need to remain alive after the call returns.

```cpp
struct ProfileStats {
  u64 events = 0;
  u64 bytes = 0;
  u32 threads = 0;
};
```

Summary returned by `profile_stats()` for the current profile epoch: `u64 events = 0` (total begin, end, and counter events recorded), `u64 bytes = 0` (`events * 32`, exact payload bytes rather than virtual arena reservation), and `u32 threads = 0` (distinct thread logs with at least one event in the current epoch).

Example (`type_ProfileStats.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

auto example(const ProfileStats& value) { return value.events; }
```

Reads the total recorded event count from a `const ProfileStats& value` snapshot via `value.events`. Pair `value.events` with `value.bytes` and `value.threads` to verify capture coverage and memory footprint before exporting.

```cpp
ProfileStats profile_stats();
```

Collects and returns a `ProfileStats` summary across all thread logs belonging to the current profile epoch (acquiring the global lock and each thread log's spinlock briefly). Safe to call either while recording or after `profile_end()`; returns all zeroes after `profile_reset()`.

Example (`profile_stats.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

auto example() {
  return profile_stats();
}
```

Snapshots the current epoch's recorded event count, payload byte total, and active thread count via `profile_stats()`. Call after `profile_end()` (or during a live capture) to log summary statistics or assert that expected zones were recorded.

```cpp
bool profile_write_chrome(Str path);
```

Exports all events in the current profile epoch to `path` as Trace Event JSON (`{"displayTimeUnit":"ns","traceEvents":[...]}`) with `"process_name"` `"inkwell"`, per-thread `"thread_name"` metadata, `"B"`/`"E"` zone spans, and `"C"` counter samples. Timestamps are microseconds since `profile_begin()` formatted with three decimal places (nanosecond precision); names escape `"` and `\` and omit control bytes below `0x20`. Any zones still open are closed at `max(t_end, last_event)` (or `last_event` if still recording). Allocates a temporary 64 KiB write buffer on the heap; returns `false` if opening, writing, or closing `path` fails (on POSIX, paths empty or `>= 1024` bytes also fail).

Example (`profile_write_chrome.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

auto example(Str path) {
  return profile_write_chrome(path);
}
```

Writes the current profile's captured zones and counters to `path` in Trace Event JSON format via `profile_write_chrome(path)` and returns `bool` indicating whether opening, flushing, and closing the output file succeeded.

```cpp
struct ProfileZone {
  bool on;
  IW_INLINE explicit ProfileZone(const char* name);
  IW_INLINE ~ProfileZone();
};
```

Non-copyable RAII scope guard holding `bool on = profile_on()`. Calls `profile_zone_begin(name)` in its constructor only when `on` is `true`, and calls `profile_zone_end()` in its destructor only when `on` was `true` at construction. Capturing `on` at entry guarantees a zone entered while profiling was off records neither begin nor end even if `profile_begin()` runs mid-scope. `name` must outlive the profile.

Example (`type_ProfileZone.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

void example() { ProfileZone region("Load notes"); }
```

Constructs a scoped `ProfileZone region("Load notes")` that records a `"Load notes"` begin event on entry if profiling is active and automatically emits the matching end event when `region` leaves scope.

```cpp
#define IW_ZONE(name)
```

Convenience macro expanding to `const ::iw::ProfileZone iw_zone_<__LINE__>(name)`, creating a uniquely named `ProfileZone` spanning from the macro invocation to the end of the enclosing block. Pass a string literal `name` and place at most one `IW_ZONE(...)` per source line because `__LINE__` forms the local variable name.

Example (`IW_ZONE.inc`):

```cpp
#include "base/profile.h"

using namespace iw;

void example() { IW_ZONE("Prepare notes"); }
```

Instruments the enclosing scope with `IW_ZONE("Prepare notes")`, compiling down to a single `profile_on()` check when profiling is off and a matched begin/end pair in the thread's trace log when profiling is on.
