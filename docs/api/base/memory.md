# `base/memory.h`

General-purpose heap allocation, memory usage diagnostics, and virtual-memory linear arenas for bulk lifetimes.

`base/memory.h` provides two complementary allocation models. The general-purpose heap (`heap_alloc`, `heap_alloc_zero`, `heap_realloc`, `heap_free`, `heap_new`, `heap_delete`) treats out-of-memory as fatal (`IW_PANIC`), allocates from a dedicated private Windows heap (`HeapCreate`) on non-ASan Windows builds and from C runtime `malloc`/`calloc`/`realloc`/`free` on POSIX or ASan builds, and tracks per-thread call counts (`heap_alloc_count`) and heap usage snapshots (`HeapUse`, `heap_use`). The linear arena (`Arena`, `arena_init`, `arena_alloc`, `arena_reset`, `arena_trim`, `arena_destroy`, `ArenaScope`, `scratch`) reserves virtual address space and commits 64 KiB granules geometrically on demand for fast pointer-bump allocations that never run destructors.

Public signatures share `u64`, `usize`, and `IW_INLINE` (`base/core.h`). The `type_ArenaScope.inc` example also calls `log_info` (`base/core.h`).

```cpp
void* heap_alloc(usize size);
```

Allocates `size` uninitialized bytes from Inkwell's heap (passing `1` to the underlying allocator when `size == 0` so a unique non-null pointer is always returned), increments the calling thread's `heap_alloc_count()`, and panics via `IW_PANIC` on out-of-memory. Guarantees at least 16-byte alignment (relied upon by `heap_new`). Free every returned block with `heap_free`.

Example (`heap_alloc.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example() {
  return heap_alloc(1);
}
```

Allocates a 1-byte uninitialized heap block via `heap_alloc(1)` and returns the resulting `void*` pointer. Callers own the returned memory and must eventually pass it to `heap_free` (or resize it with `heap_realloc`).

```cpp
void* heap_alloc_zero(usize size);
```

Allocates `size` zero-initialized bytes (`HEAP_ZERO_MEMORY` on non-ASan Windows; `calloc(1, size ? size : 1)` on POSIX and ASan builds), increments the calling thread's `heap_alloc_count()`, and panics on out-of-memory. Always returns a non-null pointer even when `size == 0`, which must be released via `heap_free`.

Example (`heap_alloc_zero.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example() {
  return heap_alloc_zero(1);
}
```

Allocates a 1-byte zero-initialized block from the heap via `heap_alloc_zero(1)` and returns its `void*` address. Prefer `heap_alloc_zero` over `heap_alloc` plus `memset` for large allocations where OS fresh pages are already zero-filled.

```cpp
void* heap_realloc(void* p, usize size);
```

Resizes an existing heap block `p` to `size` bytes (acting as `heap_alloc(size)` when `p == nullptr`), increments the calling thread's `heap_alloc_count()`, and panics on out-of-memory. Passes `size ? size : 1` to the underlying allocator, so `size == 0` returns a live 1-byte block rather than freeing `p` (use `heap_free` to release). Relocates raw bytes when the block moves; never pass pointers not obtained from `heap_alloc*`/`heap_realloc`.

Example (`heap_realloc.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example(void* p) {
  return heap_realloc(p, 1);
}
```

Resizes heap block `p` (or allocates a new 1-byte block if `p` is `nullptr`) via `heap_realloc(p, 1)` and returns the potentially moved `void*` address. Always overwrite `p` with the returned pointer because reallocation can move the block to a new address.

```cpp
void heap_free(void* p);
```

Releases a heap block previously returned by `heap_alloc`, `heap_alloc_zero`, or `heap_realloc`. Safely ignores `nullptr`, does not modify `heap_alloc_count()`, and does not run C++ destructors (use `heap_delete<T>` for non-trivial objects). Passing a pointer twice or from another allocator is undefined behavior.

Example (`heap_free.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example(void* p) {
  return heap_free(p);
}
```

Releases heap pointer `p` via `heap_free(p)`. Passing `nullptr` is a guaranteed no-op, while non-null pointers must originate from `heap_alloc`, `heap_alloc_zero`, or `heap_realloc` and must never be dereferenced or freed again afterward.

```cpp
u64 heap_alloc_count();
```

Returns the cumulative `u64` count of `heap_alloc`, `heap_alloc_zero`, and `heap_realloc` calls executed on the **calling thread** (`thread_local` counter; `heap_free` does not change it). Benchmarks and tests snapshot `heap_alloc_count()` before and after steady-state frames to assert zero per-frame heap allocations.

Example (`heap_alloc_count.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example() {
  return heap_alloc_count();
}
```

Reads the current thread's cumulative heap allocation counter via `heap_alloc_count()` and returns the `u64` total. Snapshot this value before and after a hot loop or steady-state frame and subtract the two readings to verify zero heap allocations.

```cpp
struct HeapUse {
  u64 live = 0;
  u64 committed = 0;
  bool exact = false;
};
```

Snapshot returned by `heap_use()` reporting `{u64 live = 0; u64 committed = 0; bool exact = false;}`. `live` is bytes in active allocated blocks, `committed` is total memory held by the heap including free blocks, and `exact` is `true` only when the measurement isolates Inkwell's private heap (non-ASan Windows) rather than the entire process C heap.

Example (`type_HeapUse.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example(const HeapUse& value) { return value.live; }
```

Extracts the `live` allocated-byte count from a `const HeapUse& value` snapshot via `value.live`. Check `value.exact` alongside `value.live` and `value.committed` when presenting memory diagnostics so whole-process POSIX numbers are not conflated with Inkwell-only Windows numbers.

```cpp
HeapUse heap_use();
```

Queries current heap memory consumption and returns a `HeapUse` snapshot. On non-ASan Windows, calls `HeapSummary` on Inkwell's private heap (`exact == true`; walking ~100k blocks takes milliseconds, so call for reports rather than every frame). On non-ASan macOS (`malloc_zone_statistics`) and Linux (`mallinfo2`), reports whole-process C heap totals including drivers and system libraries (`exact == false`). Under `IW_ASAN`, returns `{0, 0, false}`.

Example (`heap_use.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example() {
  return heap_use();
}
```

Captures a point-in-time `HeapUse` snapshot of live and committed heap bytes via `heap_use()`. Reserve `heap_use()` for memory diagnostics and leak reports rather than per-frame HUD polling because walking a large OS heap can take milliseconds.

```cpp
template<typename T, typename... A> T* heap_new(A&&... args);
```

Allocates `sizeof(T)` bytes via `heap_alloc` and placement-constructs `T(forward<A>(args)...)` with `IW_NEW`, returning `T*`. Enforces `static_assert(alignof(T) <= 16)` at compile time to match `heap_alloc`'s 16-byte alignment guarantee. Out-of-memory panics; pair every `heap_new` with `heap_delete`.

```cpp
template<typename T> void heap_delete(T* p);
```

Destroys and frees an object allocated with `heap_new<T>`: safely returns immediately when `p == nullptr`, otherwise runs `p->~T()` and calls `heap_free(p)`. Do not pass pointers allocated from an `Arena` or arrays requiring multiple destructor calls.

Example (`heap_new.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

void example() {
  int* count = heap_new<int>(3);
  heap_delete(count);
}
```

Constructs an `int` initialized to `3` on the heap via `heap_new<int>(3)` and immediately destroys and frees it with `heap_delete(count)`. Pair every `heap_new<T>` allocation with `heap_delete` so non-trivial destructors run before the heap block is released.

```cpp
struct Arena;
```

Linear bump allocator over reserved virtual memory storing `base`, `reserved`, `committed`, `pos`, and `peak` (opaque in the consumer declaration; zero-initialized `Arena{}` is valid and reserves the default 8 GiB virtual address space on first allocation). Memory is released only in bulk via `arena_reset` or `arena_destroy` without running element destructors, so arenas hold only trivially destructible types. Released ranges are poisoned under `IW_ASAN` and filled with `0xDD` in non-ASan `IW_DEBUG` builds.

```cpp
void arena_init(Arena& a, usize reserve = (usize)1 << 33);
```

Explicitly initializes an uninitialized `Arena& a` (`IW_CHECK(!a.base)`), rounding `reserve` (default `(usize)1 << 33`, 8 GiB) up to a 64 KiB commit-granule multiple, reserving virtual address space with `vm_reserve`, registering its base (up to 1024 live arenas), and zeroing `committed`, `pos`, and `peak`. Optional because a zero-initialized `Arena{}` lazily calls `arena_init(a)` on first use; call explicitly when a custom reservation cap is desired.

Example (`type_Arena.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example(Arena& a) {
  return arena_init(a);
}
```

Initializes an uninitialized `Arena& a` with the default 8 GiB (`(usize)1 << 33`) virtual address reservation by calling `arena_init(a)`. Physical pages are not committed until the first allocation occurs, and `a` must not already be initialized (`IW_CHECK(!a.base)`).

```cpp
void arena_destroy(Arena& a);
```

Releases all virtual memory owned by `a` and resets `a = Arena{}`. Safe on an uninitialized or already-destroyed `Arena`: when `a.base` is non-null, unpoisons committed memory under ASan, releases the reservation via `vm_release`, subtracts `a.committed` from global `arena_committed_bytes()`, and unregisters the base. Invalidates every pointer previously allocated from `a`.

Example (`arena_destroy.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example(Arena& a) {
  return arena_destroy(a);
}
```

Tears down `Arena& a` via `arena_destroy(a)`, releasing its entire virtual memory reservation back to the OS and resetting it to an empty `Arena{}`. Safe to call even if `a` was never allocated from, and leaves `a` reusable if needed later.

```cpp
void arena_reset(Arena& a, usize pos = 0);
```

Rewinds `a.pos` back to `pos` (default `0`), asserting `IW_CHECK(pos <= a.pos)` and updating `a.peak = max(a.peak, a.pos)`. When `pos < a.pos`, poisons `[pos, old_pos)` under `IW_ASAN` or fills it with `0xDD` in non-ASan `IW_DEBUG` builds to catch use-after-reset bugs immediately. Keeps committed pages mapped for fast reuse without OS page faults; call `arena_trim` to decommit excess pages.

Example (`arena_reset.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example(Arena& a) {
  return arena_reset(a);
}
```

Rewinds `Arena& a` back to byte offset `0` with `arena_reset(a)`, invalidating all prior allocations in O(1) while retaining committed pages for the next frame. In debug and ASan builds, the reclaimed range is stamped `0xDD` or poisoned so stale reads fail immediately.

```cpp
void arena_trim(Arena& a, usize keep = 0);
```

Decommits committed virtual pages past `align_up(max(a.pos, keep), 64 KiB)` (default `keep = 0`), returning physical memory to the OS while keeping `a.pos` and the virtual address reservation intact. No-op when `!a.base` or `keep >= a.committed` (or the aligned target is already `>= a.committed`). Unpoisons the trimmed tail under ASan and decrements global `arena_committed_bytes()`. Ideal after a temporary high-water spike such as initial layout or loading.

Example (`arena_trim.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example(Arena& a) {
  return arena_trim(a);
}
```

Decommits any committed 64 KiB granules beyond `a.pos` in `Arena& a` via `arena_trim(a)` (with default `keep = 0`). Use after `arena_reset` following an unusually large frame or import spike so idle pages do not stay committed for the lifetime of the arena.

```cpp
u64 arena_committed_bytes();
```

Returns the current process-wide total (`u64`, relaxed atomic load) of bytes committed across all live `Arena` instances. Committed pages become physically resident only when first written, and this counter decreases whenever `arena_trim` decommits pages or `arena_destroy` releases an arena.

Example (`arena_committed_bytes.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example() {
  return arena_committed_bytes();
}
```

Queries the current process-wide sum of committed bytes across all active arenas via `arena_committed_bytes()`. Useful for memory reports and verifying that `arena_trim` or `arena_destroy` returned committed pages after transient spikes.

```cpp
u64 arena_peak_committed_bytes();
```

Returns the process-wide high-water mark (`u64`, relaxed atomic load) reached by `arena_committed_bytes()` since process start. Monotonically non-decreasing across the process lifetime; pair with `arena_committed_bytes()` in memory reports to spot transient allocation spikes.

Example (`arena_peak_committed_bytes.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example() {
  return arena_peak_committed_bytes();
}
```

Reads the highest process-wide committed arena byte total observed so far via `arena_peak_committed_bytes()`. Compare this peak against current `arena_committed_bytes()` in benchmarks to measure transient memory spikes relative to steady-state usage.

```cpp
IW_INLINE void* arena_alloc(Arena& a, usize size, usize align = 16);
```

Allocates `size` uninitialized bytes from `a` aligned to `align` (default `16`, must be a non-zero power of two). Takes a fast inline pointer-bump path when `!IW_ASAN`, `align <= 64 KiB`, and enough committed bytes remain; otherwise enters `arena_alloc_slow`, which validates `align`, lazily initializes `a`, commits geometrically (`1.5x`, rounded to 64 KiB granules), updates `a.peak`, unpoisons under ASan, and panics via `IW_PANIC` if `reserved` is exceeded.

Example (`arena_alloc.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example(Arena& a) {
  return arena_alloc(a, 1);
}
```

Allocates `1` uninitialized byte from `Arena& a` with the default 16-byte alignment via `arena_alloc(a, 1)` and returns the resulting `void*`. Memory stays valid until `a` is reset past this mark, trimmed after reset, or destroyed.

```cpp
inline void* arena_alloc_zero(Arena& a, usize size, usize align = 16);
```

Allocates `size` bytes aligned to `align` (default `16`, non-zero power of two) via `arena_alloc(a, size, align)` and zeroes the range with `memset` whenever `size != 0`. Inherits lazy initialization, geometric 64 KiB commits, ASan unpoisoning, and fatal exhaustion panics from `arena_alloc`.

Example (`arena_alloc_zero.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

auto example(Arena& a) {
  return arena_alloc_zero(a, 1);
}
```

Allocates `1` zeroed byte from `Arena& a` (default 16-byte alignment) via `arena_alloc_zero(a, 1)` and returns the `void*` pointer. Prefer `arena_alloc_zero` when allocating structs or tables that must start cleared even when reusing a previously written arena region.

```cpp
template<typename T> T* arena_array(Arena& a, usize n);
```

Allocates space for `n` uninitialized elements of type `T` from `a` aligned to `alignof(T)`. Enforces `static_assert(IW_TRIVIAL_DTOR(T))` because arenas never run destructors, and checks `IW_CHECK(n <= ~(usize)0 / sizeof(T))` when `sizeof(T) > 1` to guard multiplication overflow before calling `arena_alloc`.

Example (`arena_array.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

int* example(Arena& region) { return arena_array<int>(region, 8); }
```

Allocates an uninitialized contiguous buffer of `8` `int` slots in `Arena& region` via `arena_array<int>(region, 8)` and returns the `int*` base pointer. Callers must write each slot before reading it, and the allocation lives until `region` is reset or destroyed.

```cpp
template<typename T, typename... A> T* arena_new(Arena& a, A&&... args);
```

Allocates `sizeof(T)` bytes aligned to `alignof(T)` from `a` via `arena_alloc` and placement-constructs `T(forward<A>(args)...)` with `IW_NEW`, returning `T*`. Enforces `static_assert(IW_TRIVIAL_DTOR(T))` at compile time because arena resets reclaim memory without invoking `~T()`.

Example (`arena_new.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

int* example(Arena& region) { return arena_new<int>(region, 42); }
```

Allocates and initializes a single `int` with value `42` inside `Arena& region` via `arena_new<int>(region, 42)` and returns its `int*` pointer. Because `int` is trivially destructible, the object needs no explicit delete and is reclaimed in bulk when `region` resets.

```cpp
struct [[nodiscard]] ArenaScope {
  Arena& arena;
  usize mark;
  explicit ArenaScope(Arena& a);
  ~ArenaScope();
};
```

Non-copyable `[[nodiscard]]` RAII guard saving `mark = a.pos` on construction and calling `arena_reset(arena, mark)` on destruction. Reclaims every temporary allocation made inside the scope in O(1) while leaving earlier allocations in `arena` intact. `[[nodiscard]]` catches accidental nameless temporaries like `ArenaScope(a);` that would reset immediately.

Example (`type_ArenaScope.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

void example(Arena& region) { ArenaScope scope(region); int* count = arena_new<int>(region, 3); log_info("%d", *count); }
```

Saves `region`'s current offset with `ArenaScope scope(region)`, constructs a temporary `int` (`3`) via `arena_new`, logs it with `log_info("%d", *count)`, and automatically rewinds `region` back to its saved mark when `scope` exits. Wrap every temporary `scratch()` use in an `ArenaScope` like this.

```cpp
Arena& scratch();
```

Returns a reference to the calling thread's dedicated `thread_local Arena` for short-lived temporary allocations (such as UTF-16 path conversion or format buffers). Constant-initialized with no TLS guard; lazily reserves virtual memory on first use and is automatically destroyed when threads created by `thread_start`/`thread_try_start` exit. Always wrap uses in an `ArenaScope`, and never return pointers into `scratch()` to a caller sharing the same thread's scratch arena.

Example (`scratch.inc`):

```cpp
#include "base/memory.h"

using namespace iw;

Arena& example() {
  return scratch();
}
```

Obtains a mutable reference to the calling thread's `thread_local` temporary arena via `scratch()`. Pair `scratch()` with an `ArenaScope` inside any function that performs temporary formatting or path conversion so the thread's scratch position stays bounded across calls.
