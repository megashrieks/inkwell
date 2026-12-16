#pragma once
// Stable merge sort for the profiling tools (sorting collapsed stacks, symbols, report rows).
// less(a, b) is a strict weak order. Temporary memory comes from the scratch arena.
#include "base/base.h"

namespace iw::perf {

template<typename T, typename Less> void sort(T* v, u32 n, Less&& less) {
  static_assert(IW_TRIVIAL_COPY(T), "sort moves elements with memcpy");
  usize count = n;
  if (count < 2) return;
  if (count <= 16) {
    for (usize i = 1; i < count; i++) {
      T x = v[i];
      usize j = i;
      for (; j > 0 && less(x, v[j - 1]); j--) v[j] = v[j - 1];
      v[j] = x;
    }
    return;
  }
  ArenaScope scope(scratch());
  T* tmp = arena_array<T>(scratch(), count);
  // Bottom-up: runs of 16 by insertion, then merges of doubling width between v and tmp.
  for (usize s = 0; s < count; s += 16) {
    usize e = min<usize>(s + 16, count);
    for (usize i = s + 1; i < e; i++) {
      T x = v[i];
      usize j = i;
      for (; j > s && less(x, v[j - 1]); j--) v[j] = v[j - 1];
      v[j] = x;
    }
  }
  T* src = v;
  T* dst = tmp;
  for (usize w = 16; w < count; w *= 2) {
    for (usize lo = 0; lo < count; lo += 2 * w) {
      usize mid = min<usize>(lo + w, count), hi = min<usize>(lo + 2 * w, count), a = lo, b = mid, o = lo;
      while (a < mid && b < hi) dst[o++] = less(src[b], src[a]) ? src[b++] : src[a++];
      while (a < mid) dst[o++] = src[a++];
      while (b < hi) dst[o++] = src[b++];
    }
    T* t = src;
    src = dst;
    dst = t;
  }
  if (src != v) memcpy((void*)v, (const void*)src, count * sizeof(T));
}

// Byte order of strings (what sorted collapsed stacks use).
inline bool str_less(Str a, Str b) {
  usize n = min(a.len(), b.len());
  int c = n ? memcmp(a.ptr, b.ptr, n) : 0;
  return c < 0 || (c == 0 && a.len() < b.len());
}

}  // namespace iw::perf
