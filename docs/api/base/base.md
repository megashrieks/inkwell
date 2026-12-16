# `base/base.h`

Umbrella base header bundling core primitives with file I/O, OS threads, synchronization primitives, and a deterministic pseudo-random generator.

Including `base/base.h` pulls in `base/core.h`, `base/memory.h`, `base/array.h`, `base/str.h`, `base/hash.h`, `base/fn.h`, `base/math.h`, and `base/profile.h`, then exposes read-only file mapping (`FileMap`, `file_map`, `file_unmap`), whole-file reads and writes (`file_read`, `file_write`), recursive directory creation (`dir_create`), threads (`Thread`, `thread_start`, `thread_try_start`, `thread_join`, `cpu_count`), locks and condition variables (`Mutex`, `mutex_lock`, `mutex_unlock`, `MutexLock`, `CondVar`, `cond_wait`, `cond_wake_one`, `cond_wake_all`), and `Rng`.

Public signatures share `u8`, `u32`, `u64`, `f32`, and `usize` (`base/core.h`), `Array` (`base/array.h`), `Str` (`base/str.h`), and `Fn` (`base/fn.h`).

```cpp
struct FileMap {
  const u8* data = nullptr;
  usize size = 0;
};
```

Read-only memory-mapped view of a regular file storing `const u8* data = nullptr` and `usize size = 0`. Pages fault in on first access, making large read-only assets cheap to open. An empty regular file maps cleanly with `data == nullptr` and `size == 0`; always release a mapped `FileMap` with `file_unmap`.

Example (`type_FileMap.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example(FileMap* f) {
  return file_unmap(f);
}
```

Passes a `FileMap*` pointer to `file_unmap(f)` to release the active OS mapping and reset both `data` and `size` to zero. Calling `file_unmap` is safe even on a default-constructed `FileMap` or a zero-byte file map where `data` is `nullptr`.

```cpp
bool file_map(Str path, FileMap* out);
```

Maps a regular file at `path` read-only into `*out` (`PAGE_READONLY` on Windows, `PROT_READ` with `MAP_PRIVATE` on POSIX) and returns `true` on success. Resets `*out = {}` up front and rejects non-regular files (directories, pipes, devices) and empty paths. Zero-byte regular files succeed with `out->data == nullptr` and `out->size == 0` because OS mapping APIs reject zero-length views. Closes the underlying OS file handle before returning; the mapping keeps it alive until `file_unmap`.

Example (`file_map.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example(Str path, FileMap* out) {
  return file_map(path, out);
}
```

Opens `path` as a read-only memory-mapped view into `out` via `file_map(path, out)` and returns its `bool` status. Check the return value before reading `out->data`, handle `out->size == 0` (where `data` is `nullptr`), and pair every successful call with `file_unmap(out)`.

```cpp
void file_unmap(FileMap* f);
```

Unmaps `f->data` when non-null (`UnmapViewOfFile` on Windows; `munmap(f->data, f->size)` on POSIX) and zeroes `*f` (`data = nullptr`, `size = 0`). Safe to call on a default-initialized `FileMap`, a zero-byte mapping, or after a previous `file_unmap`. Any pointers borrowed from `f->data` become invalid immediately.

Example: `type_FileMap.inc`, above.

```cpp
bool file_read(Str path, Array<u8>* out);
```

Reads the entire regular file at `path` into `*out` and returns `true` on success. Calls `out->clear()` at entry even when the read fails, keeping `out->cap` warm for reuse. Rejects non-regular files and files of `0xFFFFFFFF` bytes or larger (`u32` `Array` length bound). On Windows reads sequentially via `ReadFile`; on POSIX maps the file, copies bytes into `out`, and unmaps.

Example (`file_read.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example(Str path, Array<u8>* out) {
  return file_read(path, out);
}
```

Loads the contents of `path` into a byte buffer via `file_read(path, out)` and returns `true` on success. Because `file_read` clears `out` up front while keeping its existing capacity, callers can reuse one `Array<u8>` across repeated loads without reallocating after warm-up.

```cpp
bool file_write(Str path, const void* data, usize size);
```

Writes `size` bytes from `data` to `path`, creating the file or truncating any existing file (`CREATE_ALWAYS` on Windows; `0644` with `O_CREAT | O_TRUNC` on POSIX). Not atomic: a crash or I/O error mid-write can leave a partial or truncated file. Fails if `path` is empty (or on Windows if `size > 0xFFFFFFFF`); writing `0` bytes creates or truncates the file cleanly.

Example (`file_write.inc`):

```cpp
#include "base/base.h"

using namespace iw;

bool example(Str path) { constexpr char text[] = "Notes"; return file_write(path, text, sizeof(text) - 1); }
```

Writes the five ASCII bytes of `"Notes"` (excluding the trailing NUL via `sizeof(text) - 1`) to `path` with `file_write` and returns whether the full write succeeded. Use a temporary file plus rename in higher layers when crash-atomic replacement is required.

```cpp
bool dir_create(Str path);
```

Creates directory `path` along with any missing parent directories and returns `true` if `path` exists as a directory afterward (including when it already existed). Splits components on `/` and `\` on Windows (skipping drive prefixes like `C:`) and on `/` with mode `0755` on POSIX. Returns `false` if `path` cannot be created or names an existing regular file.

Example (`dir_create.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example(Str path) {
  return dir_create(path);
}
```

Ensures directory `path` and every missing ancestor directory exist by calling `dir_create(path)` and returning the resulting `bool`. Because `dir_create` treats pre-existing directories as success and rejects existing files at `path`, callers can run it idempotently before writing output files.

```cpp
struct Thread;
```

Opaque handle representing a running OS thread allocated on the heap (`CreateThread` on Windows; `pthread_create` on POSIX). Every `Thread` returned by `thread_start` or `thread_try_start` owns an OS thread handle and must be passed to `thread_join` (or detached internally) exactly once to wait for completion and free its resources.

Example (`type_Thread.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example(Thread* t) {
  return thread_join(t);
}
```

Waits for worker thread `t` to finish executing its callback and frees the `Thread` handle via `thread_join(t)`. Pass only a non-null handle returned by `thread_start` or a non-null `thread_try_start`, and never join the same handle more than once.

```cpp
Thread* thread_start(Fn<void()> fn, const char* name);
```

Starts a new OS thread running `fn` and panics via `IW_CHECK` if OS thread creation fails. Optional `name` (may be `nullptr`) labels the thread for debuggers and profilers (up to 63 UTF-16 code units via `SetThreadDescription` on Windows; truncated to 15 bytes on POSIX). When `fn` returns, the worker automatically calls `profile_thread_exit()` and destroys its thread-local `scratch()` arena. Because `Fn<void()>` is non-owning (`base/fn.h`), all state captured by `fn` must outlive the worker until `thread_join` returns.

Example (`thread_start.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example(Fn<void()> fn, const char* name) {
  return thread_start(fn, name);
}
```

Launches a mandatory background OS thread executing `fn` with debug label `name` via `thread_start(fn, name)` and returns the non-null `Thread*` handle. Keep any objects referenced by `fn` alive until the caller later calls `thread_join` on the returned handle.

```cpp
[[nodiscard]] Thread* thread_try_start(Fn<void()> fn, const char* name);
```

Optional-work variant of `thread_start`, marked `[[nodiscard]]`: returns `nullptr` without invoking `fn` if the OS cannot create the thread, instead of panicking. Sets the same OS debug name and runs the same worker teardown (`profile_thread_exit()` and `arena_destroy(scratch())`) when creation succeeds. Use when the caller can fall back to running `work` inline.

Example (`thread_try_start.inc`):

```cpp
#include "base/base.h"

using namespace iw;

void example(Fn<void()> work) {
  if (Thread* worker = thread_try_start(work, "optional worker")) thread_join(worker);
  else work();
}
```

Attempts to offload `work` to a background thread named `"optional worker"` via `thread_try_start`; when a non-null handle is returned it joins the worker, and when OS thread creation fails it runs `work()` synchronously on the calling thread instead of aborting.

```cpp
void thread_join(Thread* t);
```

Blocks the calling thread until `t`'s callback returns (`WaitForSingleObject` on Windows; `pthread_join` on POSIX), closes the OS thread handle, and frees `t`. Must be called exactly once on a valid non-null `Thread*` handle; after `thread_join` returns, `t` is invalid and all memory written by the worker is visible to the caller.

Example: `type_Thread.inc`, above.

```cpp
u32 cpu_count();
```

Returns the number of logical processors available to the process (`GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)` on Windows; `sysconf(_SC_NPROCESSORS_ONLN)` on POSIX), clamped to at least `1`. Useful for sizing worker pools without hardcoding core counts or dividing by zero on unexpected OS queries.

Example (`cpu_count.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example() {
  return cpu_count();
}
```

Queries the active logical processor count for the current process with `cpu_count()` and returns the `u32` result (always at least `1`). Callers typically use this value once at startup to bound parallel worker counts or batch partitioning.

```cpp
struct Mutex {
  Mutex();
  ~Mutex();
};
```

Non-copyable, non-recursive mutual exclusion lock stored inline (`SRWLOCK` on Windows; `pthread_mutex_t` on POSIX). Must be constructed before use because zero-filled memory is not a valid `pthread_mutex_t` on every platform; a static `Mutex` may live until process exit. Prefer `MutexLock` over manual `mutex_lock` / `mutex_unlock` calls to prevent leaked locks on early returns.

```cpp
void mutex_lock(Mutex* m);
```

Acquires exclusive ownership of `*m` (`AcquireSRWLockExclusive` on Windows; `pthread_mutex_lock` on POSIX), blocking if another thread holds it. `Mutex` is non-recursive, so re-locking on the same thread deadlocks; release with `mutex_unlock` on the same thread or use `MutexLock` for scoped locking.

Example (`type_Mutex.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example(Mutex* m) {
  return mutex_lock(m);
}
```

Acquires exclusive ownership of `Mutex* m` by calling `mutex_lock(m)`, blocking until no other thread holds the lock. Every call to `mutex_lock` must be paired with `mutex_unlock(m)` on the same thread, and locking an already-held `Mutex` on the same thread deadlocks.

```cpp
void mutex_unlock(Mutex* m);
```

Releases exclusive ownership of `*m` (`ReleaseSRWLockExclusive` on Windows; `pthread_mutex_unlock` on POSIX). The calling thread must currently hold `*m`; unlocking an unowned mutex is undefined behavior.

Example (`mutex_unlock.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example(Mutex* m) {
  return mutex_unlock(m);
}
```

Releases a previously locked `Mutex* m` via `mutex_unlock(m)` so waiting threads can enter the critical section. Call `mutex_unlock` strictly from the thread that acquired `m`, or prefer `MutexLock` so unlocking happens automatically when leaving scope.

```cpp
struct CondVar {
  CondVar();
  ~CondVar();
};
```

Non-copyable condition variable stored inline (`CONDITION_VARIABLE` on Windows; `pthread_cond_t` configured with `CLOCK_MONOTONIC` on Linux and default attributes elsewhere). Must be constructed before use and paired with a `Mutex` protecting the shared predicate. Wakeups may be spurious, so always recheck the predicate in a loop.

Example (`type_CondVar.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example(CondVar* c) {
  return cond_wake_one(c);
}
```

Wakes at most one thread currently blocked in `cond_wait` on `CondVar* c` via `cond_wake_one(c)`. Update the shared predicate under the associated `Mutex` before waking so the resumed thread observes the new state without missing a signal.

```cpp
void cond_wait(CondVar* c, Mutex* m);
```

Atomically releases `*m` (which the calling thread must currently hold locked), sleeps until woken on `*c` (`SleepConditionVariableSRW` on Windows; `pthread_cond_wait` on POSIX), and re-acquires `*m` before returning. Because wakeups can be spurious, callers must wrap `cond_wait` in a `while (!ready)` loop that retests the shared state.

Example (`cond_wait.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example(CondVar* c, Mutex* m) {
  return cond_wait(c, m);
}
```

Blocks the current thread on `CondVar* c` while atomically releasing and later re-acquiring locked `Mutex* m` via `cond_wait(c, m)`. In production code, always guard this call inside a `while` loop checking the protected condition so spurious wakeups cannot proceed prematurely.

```cpp
void cond_wake_one(CondVar* c);
```

Wakes a single thread waiting on `*c` (`WakeConditionVariable` on Windows; `pthread_cond_signal` on POSIX), or does nothing if no thread is currently waiting. Call after updating the shared state protected by the paired `Mutex` (either while still holding the lock or right after unlocking).

Example: `type_CondVar.inc`, above.

```cpp
void cond_wake_all(CondVar* c);
```

Wakes every thread currently waiting on `*c` (`WakeAllConditionVariable` on Windows; `pthread_cond_broadcast` on POSIX). Use when a state change unblocks multiple waiters at once (such as shutdown or broadcasting a shared result) instead of waking a single worker.

Example (`cond_wake_all.inc`):

```cpp
#include "base/base.h"

using namespace iw;

auto example(CondVar* c) {
  return cond_wake_all(c);
}
```

Notifies every thread sleeping on `CondVar* c` by calling `cond_wake_all(c)`. Each woken thread re-acquires its paired `Mutex` one at a time and re-evaluates its wait predicate, making `cond_wake_all` suited for shutdown flags and multi-consumer state changes.

```cpp
struct [[nodiscard]] MutexLock {
  Mutex& m;
  explicit MutexLock(Mutex& mu);
  ~MutexLock();
};
```

Non-copyable `[[nodiscard]]` RAII guard holding a `Mutex& m` reference: calls `mutex_lock(&m)` in its constructor and `mutex_unlock(&m)` in its destructor. The `[[nodiscard]]` attribute catches accidental temporary expressions like `MutexLock(mu);` that would unlock immediately before the protected statements run.

Example (`type_MutexLock.inc`):

```cpp
#include "base/base.h"

using namespace iw;

void example(Mutex& lock, int& count) { MutexLock held(lock); ++count; }
```

Acquires `lock` for the duration of the function with `MutexLock held(lock)` and increments `count` safely inside the critical section. When `example` returns, `held`'s destructor automatically calls `mutex_unlock(&lock)`, keeping lock lifetime early-return-safe.

```cpp
struct Rng {
  u64 state = 0x853c49e6748fea9bull;
  u32 next();
  u32 below(u32 n);
  f32 unit();
  f32 range(f32 lo, f32 hi);
};
```

Deterministic 64-bit PCG-XSH-RR pseudo-random number generator initialized to `state = 0x853c49e6748fea9bull`. Built for tests, benchmarks, and deterministic procedural content rather than cryptography: seeding `state` to any fixed `u64` reproduces the exact same stream of `next`, `below`, `unit`, and `range` values across platforms.

```cpp
// Rng member
u32 next();
```

Advances `state = state * 6364136223846793005ull + 1442695040888963407ull` and applies the PCG XSH-RR output permutation (`((s >> 18) ^ s) >> 27` rotated right by `s >> 59`), returning a full-range 32-bit `u32`. Every other `Rng` method draws exactly one call from `next()`.

Example (`type_Rng.inc`):

```cpp
#include "base/base.h"

using namespace iw;

decltype(auto) example(Rng& self) {
  return self.next();
}
```

Advances `Rng& self` by one step and returns the next pseudo-random `u32` via `self.next()`. Because `Rng` carries only a single `u64 state` field with a fixed default seed, copying or resetting `state` lets tests replay identical sequences deterministically.

```cpp
// Rng member
u32 below(u32 n);
```

Maps one `next()` draw into `[0, n)` via branchless multiply-high `(u32)(((u64)next() * n) >> 32)`. Safe when `n == 0` (returns `0` without dividing by zero). Fast and nearly uniform for typical bounds, though unlike rejection sampling it does not eliminate the tiny `< n / 2^32` rounding bias when `n` does not divide `2^32`.

Example (`Rng_below.inc`):

```cpp
#include "base/base.h"

using namespace iw;

decltype(auto) example(Rng& self) {
  return self.below(1);
}
```

Draws an integer in `[0, 1)` from `Rng& self` via `self.below(1)`, which always returns `0` while still advancing `self.state` by one step. Pass any non-zero upper bound `n` to pick an array index in `[0, n)` without modulo division.

```cpp
// Rng member
f32 unit();
```

Returns `(f32)(next() >> 8) * (1.0f / 16777216.0f)`: a uniform 24-bit `f32` in the half-open interval `[0.0f, 1.0f)` with spacing `2^-24`. Uses the top 24 bits of `next()` so every value maps cleanly onto an exact `f32` mantissa without rounding up to `1.0f`.

Example (`Rng_unit.inc`):

```cpp
#include "base/base.h"

using namespace iw;

decltype(auto) example(Rng& self) {
  return self.unit();
}
```

Generates a single uniform floating-point sample in `[0.0f, 1.0f)` from `Rng& self` via `self.unit()`. Callers use `unit()` for probabilities, normalized weights, or jitter factors where the upper endpoint `1.0f` must never be reached.

```cpp
// Rng member
f32 range(f32 lo, f32 hi);
```

Returns `lo + (hi - lo) * unit()`, linearly mapping `[0.0f, 1.0f)` onto `[lo, hi)` when `lo < hi`. When `lo == hi`, returns `lo` (still advancing `state` by one step); when `lo > hi`, produces values in `(hi, lo]`.

Example (`Rng_range.inc`):

```cpp
#include "base/base.h"

using namespace iw;

decltype(auto) example(Rng& self) {
  return self.range(1.f, 1.f);
}
```

Samples `self.range(1.f, 1.f)`, returning `1.f` because `lo` and `hi` are equal while still advancing `self.state` by one `next()` draw. Supply distinct bounds such as `self.range(-4.f, 4.f)` to produce half-open floating-point samples across `[lo, hi)`.
