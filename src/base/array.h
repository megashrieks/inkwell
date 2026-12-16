#pragma once
#include "base/memory.h"

namespace iw {

// Non-owning view of contiguous elements.
template<typename T> struct Slice {
  T* data = nullptr;
  usize len = 0;
  constexpr Slice() = default;
  constexpr Slice(T* d, usize n) : data(d), len(n) {}
  // Slice<T> converts to Slice<const T>.
  template<typename U>
    requires(is_same<const U, T>)
  constexpr Slice(Slice<U> s) : data(s.data), len(s.len) {}
  T& operator[](usize i) const {
    IW_ASSERT(i < len);
    return data[i];
  }
  T* begin() const { return data; }
  T* end() const { return data + len; }
  bool empty() const { return len == 0; }
};

// Growable heap array. Elements are relocated with memcpy when the buffer grows, so T must not
// hold pointers into itself (true for every type in this codebase). Move-only.
// clear() keeps the capacity, so arrays reused every frame stop allocating after warm-up.
template<typename T> struct Array {
  T* data = nullptr;
  u32 len = 0;
  u32 cap = 0;

  Array() = default;
  Array(const Array&) = delete;
  Array& operator=(const Array&) = delete;
  Array(Array&& o) : data(o.data), len(o.len), cap(o.cap) {
    o.data = nullptr;
    o.len = o.cap = 0;
  }
  Array& operator=(Array&& o) {
    if (this != &o) {
      release();
      data = o.data;
      len = o.len;
      cap = o.cap;
      o.data = nullptr;
      o.len = o.cap = 0;
    }
    return *this;
  }
  ~Array() { release(); }

  T& operator[](usize i) {
    IW_ASSERT(i < len);
    return data[i];
  }
  const T& operator[](usize i) const {
    IW_ASSERT(i < len);
    return data[i];
  }
  T* begin() { return data; }
  T* end() { return data + len; }
  const T* begin() const { return data; }
  const T* end() const { return data + len; }
  bool empty() const { return len == 0; }
  T& last() {
    IW_ASSERT(len);
    return data[len - 1];
  }
  const T& last() const {
    IW_ASSERT(len);
    return data[len - 1];
  }
  Slice<T> slice() { return {data, len}; }
  Slice<const T> slice() const { return {data, len}; }

  void release() {
    clear();
    heap_free((void*)data);
    data = nullptr;
    cap = 0;
  }
  void set_capacity(u32 n) {
    IW_ASSERT(n >= len);
    if (n == 0) {
      release();
      return;
    }
    data = (T*)heap_realloc((void*)data, (usize)n * sizeof(T));
    cap = n;
  }
  void reserve(u32 n) {
    if (n > cap) set_capacity(n);
  }
  // Grows geometrically (1.5x) so repeated pushes are amortized O(1).
  void grow_for(u32 n) {
    if (n > cap) {
      u32 grown = cap < 8 ? 8 : (cap > UINT32_MAX - cap / 2 ? UINT32_MAX : cap + cap / 2);
      set_capacity(max<u32>(n, grown));
    }
  }

  // Construct one element. Takes v by value, so pushing an element of this array is safe.
  // For an unknown count, use push. If you know the final total, reserve(total) once. For an
  // upper bound on just the next batch, use grow_for(len + bound): reserve grows to the exact
  // capacity and can reallocate on every batch. For an exact batch size, see push_uninit below.
  T& push(T v) {
    if (IW_UNLIKELY(len == cap)) {
      IW_CHECK(len < UINT32_MAX);
      grow_for(len + 1);
    }
    u32 n = len;
    T* slot = IW_NEW(data + n) T(move(v));
    len = n + 1;
    return *slot;
  }
  template<typename... A> T& emplace(A&&... a) {
    if (IW_UNLIKELY(len == cap)) {
      IW_CHECK(len < UINT32_MAX);
      grow_for(len + 1);
    }
    u32 n = len;
    T* slot = IW_NEW(data + n) T(forward<A>(a)...);
    len = n + 1;
    return *slot;
  }
  // Append n slots without constructing T; len advances once. For Array<u32> out and const u32* v:
  //   for (u32 i = 0; i < n; i++) out.push(v[i] * 2);
  // becomes:
  //   u32* w = out.push_uninit(n);
  //   for (u32 i = 0; i < n; i++) w[i] = v[i] * 2;
  // Assignment is fine for a full overwrite of plain data. If T needs construction or its
  // assignment might read the old value, use push or construct each slot: IW_NEW(w + i) T(value).
  // Growth invalidates pointers into out (including input pointers). Do not grow out while
  // filling w. In #208 (Windows x86-64-v2), 4096 reserved single pushes took 11.65x the time
  // of a raw u32 fill; the bulk fill matched it.
  T* push_uninit(u32 n) {
    static_assert(IW_TRIVIAL_DTOR(T), "push_uninit needs a trivially destructible type; use push or emplace instead");
    if (IW_UNLIKELY(n > cap - len)) {
      IW_CHECK(n <= UINT32_MAX - len);
      grow_for(len + n);
    }
    T* p = data + len;
    len += n;
    return p;
  }
  void append(const T* src, u32 n) {
    static_assert(IW_TRIVIAL_COPY(T), "append copies bytes");
    if (n == 0) return;
    if (IW_UNLIKELY(n > cap - len)) {
      IW_CHECK(n <= UINT32_MAX - len);
      grow_for(len + n);
    }
    memcpy((void*)(data + len), (const void*)src, (usize)n * sizeof(T));
    len += n;
  }
  void pop() {
    IW_ASSERT(len);
    --len;
    data[len].~T();
  }
  void clear() {
    if constexpr (!IW_TRIVIAL_DTOR(T))
      for (u32 i = 0; i < len; i++) data[i].~T();
    len = 0;
  }
  void resize(u32 n) {
    if (n < len) {
      if constexpr (!IW_TRIVIAL_DTOR(T))
        for (u32 i = n; i < len; i++) data[i].~T();
    } else {
      grow_for(n);
      for (u32 i = len; i < n; i++) IW_NEW(data + i) T();
    }
    len = n;
  }
  void insert(u32 i, T v) {
    IW_ASSERT(i <= len);
    if (IW_UNLIKELY(len == cap)) {
      IW_CHECK(len < UINT32_MAX);
      grow_for(len + 1);
    }
    memmove((void*)(data + i + 1), (void*)(data + i), (usize)(len - i) * sizeof(T));
    IW_NEW(data + i) T(move(v));
    len++;
  }
  void remove(u32 i) { remove_range(i, i + 1); }
  void remove_range(u32 from, u32 to) {
    IW_ASSERT(from <= to && to <= len);
    if (from == to) return;
    if constexpr (!IW_TRIVIAL_DTOR(T))
      for (u32 i = from; i < to; i++) data[i].~T();
    memmove((void*)(data + from), (void*)(data + to), (usize)(len - to) * sizeof(T));
    len -= to - from;
  }
  void remove_swap(u32 i) {
    IW_ASSERT(i < len);
    data[i].~T();
    if (i != len - 1) memcpy((void*)(data + i), (void*)(data + len - 1), sizeof(T));
    len--;
  }
};

}  // namespace iw
