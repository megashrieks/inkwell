#pragma once
#include "base/array.h"

#if IW_ASAN
extern "C" void __asan_poison_memory_region(void const volatile* addr, size_t size);
extern "C" void __asan_unpoison_memory_region(void const volatile* addr, size_t size);
#define IW_SLAB_POISON(p, n) __asan_poison_memory_region((p), (n))
#define IW_SLAB_UNPOISON(p, n) __asan_unpoison_memory_region((p), (n))
#else
#define IW_SLAB_POISON(p, n) ((void)(p), (void)(n))
#define IW_SLAB_UNPOISON(p, n) ((void)(p), (void)(n))
#endif

namespace iw::pool_internal {

// Pool: size classes of 16, 32, 48, 64 bytes, then four classes per power of two (80, 96, 112,
// 128, 160...: at most 25% slack), carved from slabs up to 4 KB blocks. A class's slabs start at
// 4 KB and double up to 64 KB, and blocks are carved from the newest one on demand, so a rarely
// used class holds little and untouched blocks stay out of the working set. Free blocks are kept
// for reuse (never returned to the heap until the pool is destroyed), so a steady state allocates
// nothing. Callers pass the size they allocated when they release.

// A fixed quantum uses one shared carving slab and an exact free list per aligned size.
// The tree uses the geometric classes above; bounded, already aligned label blocks use the quantum.
template<u32 kClasses, usize kQuantum = 0> struct SizePool {
  static_assert(!kQuantum || (kQuantum >= sizeof(void*) && !(kQuantum & (kQuantum - 1))));
  static constexpr usize kSlab = 64 * 1024;
  static constexpr usize kSlabFirst = 4 * 1024;
  static constexpr usize kSlabBlockMax = 4096;
  struct Free {
    Free* next;
  };
  struct Chunk {
    void* p;
    usize size;
  };
  struct Slab {
    u8* at = nullptr;  // the next block to carve
    u8* end = nullptr;
    usize size = 0;    // of the newest slab
  };
  Free* free_[kClasses] = {};
  Slab slab_[kQuantum ? 1 : kClasses];
  Array<Chunk> chunks;
  u64 in_use = 0;
  u64 reserved = 0;

  static u32 class_of(usize n) {
    if constexpr (kQuantum) {
      usize q = n ? (n - 1) / kQuantum : 0;
      return q < kClasses ? (u32)q : kClasses;
    }
    if (n <= 64) return n ? (u32)((n - 1) >> 4) : 0;
    u32 k = 63 - (u32)__builtin_clzll((u64)(n - 1));  // floor(log2(n - 1)) >= 6
    return 4 + (k - 6) * 4 + (u32)(((n - 1) >> (k - 2)) & 3);
  }
  static usize class_size(u32 c) {
    if constexpr (kQuantum) return ((usize)c + 1) * kQuantum;
    if (c < 4) return (usize)(c + 1) * 16;
    u32 k = 6 + (c - 4) / 4, sub = (c - 4) % 4;
    return ((usize)1 << k) + (usize)(sub + 1) * ((usize)1 << (k - 2));
  }
  static usize capacity(usize n) { return class_size(class_of(n)); }

  void* alloc(usize n) {
    u32 c = class_of(n);
    IW_CHECK(c < kClasses);
    Free* b = free_[c];
    if (IW_UNLIKELY(!b)) b = refill(c);
    free_[c] = b->next;
    IW_SLAB_UNPOISON(b, class_size(c));
    in_use += class_size(c);
    return b;
  }
  void release(void* p, usize n) {
    if (!p) return;
    u32 c = class_of(n);
    IW_CHECK(c < kClasses);
    usize size = class_size(c);
    Free* b = (Free*)p;
    b->next = free_[c];
    free_[c] = b;
    in_use -= size;
    IW_SLAB_POISON((u8*)p + sizeof(Free), size - sizeof(Free));
  }
  // One block carved from the class's newest slab (a new slab when it is used up), pushed on the
  // free list for alloc to pop.
  Free* refill(u32 c) {
    usize size = class_size(c);
    Slab& s = slab_[kQuantum ? 0 : c];
    if (!s.at || (usize)(s.end - s.at) < size) {
      usize total = size > kSlabBlockMax ? size : s.size ? min(s.size * 2, kSlab) : max(kSlabFirst, size);
      u8* mem = (u8*)heap_alloc(total);
      chunks.push(Chunk{mem, total});
      reserved += total;
      IW_SLAB_POISON(mem, total);
      s.at = mem;
      s.end = mem + total;
      s.size = total;
    }
    Free* b = (Free*)s.at;
    s.at += size;
    IW_SLAB_UNPOISON(b, sizeof(Free));
    b->next = free_[c];
    free_[c] = b;
    return b;
  }
  void destroy() {
    for (Chunk& k : chunks) {
      IW_SLAB_UNPOISON(k.p, k.size);
      heap_free(k.p);
    }
    chunks.release();
    for (Free*& f : free_) f = nullptr;
    for (Slab& s : slab_) s = {};
    in_use = reserved = 0;
  }
};
}  // namespace iw::pool_internal

#undef IW_SLAB_POISON
#undef IW_SLAB_UNPOISON
