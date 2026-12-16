#pragma once
#include "base/core.h"

namespace iw {

// General purpose heap (C runtime). Out of memory is fatal.
void* heap_alloc(usize size);
void* heap_alloc_zero(usize size);
void* heap_realloc(void* p, usize size);
void heap_free(void* p);
// heap_alloc, heap_alloc_zero and heap_realloc calls made by this thread so far. Benchmarks and
// tests check with it that steady-state frames allocate nothing.
u64 heap_alloc_count();
// What the heap holds, for memory reports (nothing is counted per allocation). Windows: heap_alloc
// has a heap of its own (exact: ours only); walking it takes milliseconds with 100k blocks, so
// call it for reports, not every frame. Linux and macOS: the C heap of the whole process (drivers'
// and system libraries' blocks included). Sanitizer builds: nothing (exact false, zeros).
struct HeapUse {
  u64 live = 0;       // bytes in blocks
  u64 committed = 0;  // memory the heap holds (free blocks included)
  bool exact = false; // ours only
};
HeapUse heap_use();
// The OS heap behind heap_alloc (Windows: the HANDLE of our heap), null when it is the C runtime's.
void* heap_os_handle();

template<typename T, typename... A> T* heap_new(A&&... args) {
  static_assert(alignof(T) <= 16, "heap_alloc guarantees 16-byte alignment");
  return IW_NEW(heap_alloc(sizeof(T))) T(forward<A>(args)...);
}
template<typename T> void heap_delete(T* p) {
  if (!p) return;
  p->~T();
  heap_free((void*)p);
}

// Virtual memory: reserve address space, commit pages on demand.
void* vm_reserve(usize size);
void vm_commit(void* p, usize size);
// Gives committed pages back (their contents are lost; the address range stays reserved).
void vm_decommit(void* p, usize size);
void vm_release(void* p, usize size);

// Linear allocator over reserved virtual memory. Allocation is a pointer bump; memory is released
// in bulk by resetting to an earlier position. Objects in an arena never run destructors, so only
// trivially destructible types may live there (enforced by arena_new / arena_array).
// A zero-initialized Arena is valid: it reserves address space on first use.
// Released memory is poisoned under ASan, so a read after reset is reported at the faulting line.
struct Arena {
  u8* base = nullptr;
  usize reserved = 0;
  usize committed = 0;
  usize pos = 0;
  usize peak = 0;  // the highest pos seen by arena_alloc_slow and arena_reset (callers may lower it to measure a stretch)
};

void arena_init(Arena& a, usize reserve = (usize)1 << 33);
void arena_destroy(Arena& a);
void* arena_alloc_slow(Arena& a, usize size, usize align);
void arena_reset(Arena& a, usize pos = 0);
// Decommits the pages past the current position and keep bytes, so a spike of temporary use (a
// first frame, a big layout) does not keep its memory for the life of the arena.
void arena_trim(Arena& a, usize keep = 0);
// Bytes committed by every arena now and at most so far (pages become resident when first written).
u64 arena_committed_bytes();
u64 arena_peak_committed_bytes();
// The live arenas' reservations (memory reports recognize their regions): up to cap bases.
u32 arena_bases(const void** bases, u32 cap);

IW_INLINE void* arena_alloc(Arena& a, usize size, usize align = 16) {
  // Invalid alignments (zero or non-power-of-two) and alignments above the 64 KiB commit granule
  // (which can place start past a.committed) route through arena_alloc_slow; constant-folded away
  // for all compile-time power-of-two alignments <= 64 KiB.
  if (IW_UNLIKELY(align == 0 || align > (64u << 10) || (align & (align - 1)) != 0) || IW_ASAN)
    return arena_alloc_slow(a, size, align);
  usize start = align_up(a.pos, align);
  if (IW_UNLIKELY(size > a.committed - start)) return arena_alloc_slow(a, size, align);
  a.pos = start + size;
  return a.base + start;
}

inline void* arena_alloc_zero(Arena& a, usize size, usize align = 16) {
  void* p = arena_alloc(a, size, align);
  if (size) memset(p, 0, size);
  return p;
}

template<typename T> T* arena_array(Arena& a, usize n) {
  static_assert(IW_TRIVIAL_DTOR(T), "arena memory is released without running destructors");
  if constexpr (sizeof(T) > 1) IW_CHECK(n <= ~(usize)0 / sizeof(T));
  return (T*)arena_alloc(a, sizeof(T) * n, alignof(T));
}

template<typename T, typename... A> T* arena_new(Arena& a, A&&... args) {
  static_assert(IW_TRIVIAL_DTOR(T), "arena memory is released without running destructors");
  return IW_NEW(arena_alloc(a, sizeof(T), alignof(T))) T(forward<A>(args)...);
}

// Restores the arena position when the scope ends.
struct [[nodiscard]] ArenaScope {
  Arena& arena;
  usize mark;
  explicit ArenaScope(Arena& a) : arena(a), mark(a.pos) {}
  ~ArenaScope() { arena_reset(arena, mark); }
  ArenaScope(const ArenaScope&) = delete;
  ArenaScope& operator=(const ArenaScope&) = delete;
};

// Per-thread arena for temporary work. Wrap uses in an ArenaScope.
Arena& scratch();

}  // namespace iw
