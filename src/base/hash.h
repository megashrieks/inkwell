#pragma once
#include "base/str.h"

namespace iw {

IW_INLINE u64 hash_u64(u64 x) {
  x ^= x >> 33;
  x *= 0xff51afd7ed558ccdull;
  x ^= x >> 33;
  x *= 0xc4ceb9fe1a85ec53ull;
  x ^= x >> 33;
  return x;
}
u64 hash_bytes(const void* p, usize n, u64 seed = 0);
IW_INLINE u64 hash_combine(u64 h, u64 v) { return hash_u64(h ^ (v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2))); }

IW_INLINE u64 hash_of(u64 v) { return hash_u64(v); }
IW_INLINE u64 hash_of(i64 v) { return hash_u64((u64)v); }
IW_INLINE u64 hash_of(u32 v) { return hash_u64(v); }
IW_INLINE u64 hash_of(i32 v) { return hash_u64((u64)(u32)v); }
IW_INLINE u64 hash_of(Str s) { return hash_bytes(s.ptr, s.len()); }
template<typename T> IW_INLINE u64 hash_of(T* p) { return hash_u64((u64)(uintptr_t)p); }

// The 32-bit slot hash HashMap keeps (0 marks an empty slot).
constexpr u32 hash_fold32(u64 h) {
  u32 r = (u32)(h ^ (h >> 32));
  return r ? r : 1u;
}

// hash_bytes evaluated at compile time (the same value; a test compares them). Byte reads and a
// 32-bit split multiply, so it runs in constant evaluation; at run time call hash_bytes.
namespace hash_constexpr {
constexpr void mum(u64* a, u64* b) {
  u64 x = *a, y = *b;
  u64 xl = (u32)x, xh = x >> 32, yl = (u32)y, yh = y >> 32;
  u64 ll = xl * yl, lh = xl * yh, hl = xh * yl, hh = xh * yh;
  u64 mid = (ll >> 32) + (u32)lh + (u32)hl;
  *a = (mid << 32) | (u32)ll;
  *b = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
}
constexpr u64 mix(u64 a, u64 b) {
  mum(&a, &b);
  return a ^ b;
}
constexpr u64 rd(const char* p, u32 n) {
  u64 v = 0;
  for (u32 i = 0; i < n; i++) v |= (u64)(u8)p[i] << (8 * i);
  return v;
}
}  // namespace hash_constexpr

constexpr u64 hash_bytes_constexpr(const char* p, usize len, u64 seed = 0) {
  using namespace hash_constexpr;
  constexpr u64 s0 = 0x2d358dccaa6c78a5ull, s1 = 0x8bb84b93962eacc9ull, s2 = 0x4b33a62ed433d4a3ull,
                s3 = 0x4d5a2da51de1aa47ull;
  seed ^= mix(seed ^ s0, s1);
  u64 a, b;
  if (len <= 16) {
    if (len >= 4) {
      a = (rd(p, 4) << 32) | rd(p + ((len >> 3) << 2), 4);
      b = (rd(p + len - 4, 4) << 32) | rd(p + len - 4 - ((len >> 3) << 2), 4);
    } else if (len > 0) {
      a = ((u64)(u8)p[0] << 16) | ((u64)(u8)p[len >> 1] << 8) | (u8)p[len - 1];
      b = 0;
    } else {
      a = b = 0;
    }
  } else {
    usize i = len;
    if (i > 48) {
      u64 see1 = seed, see2 = seed;
      do {
        seed = mix(rd(p, 8) ^ s1, rd(p + 8, 8) ^ seed);
        see1 = mix(rd(p + 16, 8) ^ s2, rd(p + 24, 8) ^ see1);
        see2 = mix(rd(p + 32, 8) ^ s3, rd(p + 40, 8) ^ see2);
        p += 48;
        i -= 48;
      } while (i > 48);
      seed ^= see1 ^ see2;
    }
    while (i > 16) {
      seed = mix(rd(p, 8) ^ s1, rd(p + 8, 8) ^ seed);
      i -= 16;
      p += 16;
    }
    a = rd(p + i - 16, 8);
    b = rd(p + i - 8, 8);
  }
  a ^= s1;
  b ^= seed;
  mum(&a, &b);
  return mix(a ^ s0 ^ len, b ^ s1);
}

// Robin Hood probing with backward-shift deletion, load <= 0.8. One allocation, no per-slot
// padding. Keys and values are bitwise relocatable (as in Array); insert/remove invalidates pointers.
template<typename K, typename V> struct HashMap {
 private:
  friend struct HashMapTestAccess;

  // Usually one {key, tag, value}. Where alignment would waste bytes, pack the smallest
  // power-of-two group without padding, e.g. two pointer/hash/pointer entries in 40 bytes.
  template<u32 N> struct Group {
    alignas(K) u8 keys[N][sizeof(K)];
    u32 tags[N];  // 0: empty. Integers store distance + 1; other keys store the hash.
    alignas(V) u8 vals[N][sizeof(V)];
  };
  template<u32 N = 1> static consteval u32 group_size() {
    if constexpr (sizeof(Group<N>) == N * (sizeof(K) + sizeof(u32) + sizeof(V))) return N;
    else return group_size<N * 2>();
  }
  static constexpr u32 width = group_size();
  // A pointer to this class needs no layout while a recursive key or value is incomplete.
  struct Block : Group<width> {
    static_assert(width <= 16 && alignof(Group<width>) <= 16, "HashMap keys and values require at most 16-byte alignment");
  };
  Block* blocks = nullptr;
  u32 shift = 0;
  static constexpr bool integer_key = __is_integral(K);

  struct Slot {
    u32& tag;
    K* key;
    V* val;
  };
  static Slot at(Block* table, u32 i) {
    Block& b = table[i / width];
    u32 j = i % width;
    return {b.tags[j], (K*)b.keys[j], (V*)b.vals[j]};
  }
  Slot at(u32 i) const { return at(blocks, i); }
  u32 home(u32 h) const {
    if constexpr (integer_key) return h >> shift;
    else return h & (cap - 1);
  }

 public:
  u32 cap = 0;  // power of two
  u32 len = 0;

  HashMap() = default;
  HashMap(const HashMap&) = delete;
  HashMap& operator=(const HashMap&) = delete;
  HashMap(HashMap&& o) { take(o); }
  HashMap& operator=(HashMap&& o) {
    if (this != &o) {
      release();
      take(o);
    }
    return *this;
  }
  ~HashMap() { release(); }

  static u32 hash32(const K& k) {
    if constexpr (integer_key) {
      u32 r = (u32)(((u64)k * 0x9e3779b97f4a7c15ull) >> 32);
      return r ? r : 1u;
    } else {
      return hash_fold32(hash_of(k));
    }
  }
  u32 dist(u32 i) const {
    if constexpr (integer_key) return at(i).tag ? at(i).tag - 1 : i;
    else return (i - home(at(i).tag)) & (cap - 1);
  }

  V* find(const K& k) const {
    if (!len) return nullptr;
    return find_with_hash(k, hash32(k));
  }
  // h: hash32(k), computed before (for example at compile time).
  V* find(const K& k, u32 h) const {
    IW_ASSERT(h != 0 && h == hash32(k));
    if (!len || !h) return nullptr;
    return find_with_hash(k, h);
  }
  bool contains(const K& k) const { return find(k) != nullptr; }

  // Returns the value for k, default-constructing it first if absent.
  V& get_or_add(const K& k, bool* added = nullptr) {
    if (IW_UNLIKELY(needs_grow(len, cap))) {
      if (cap && blocks) {
        u32 existing = find_index(k);
        if (existing != cap) {
          if (added) *added = false;
          return *at(existing).val;
        }
      }
      rehash(next_capacity(cap));
    }
    u32 h = hash32(k), mask = cap - 1;
    u32 i = home(h), d = 0;
    for (;; i = (i + 1) & mask, d++) {
      Slot s = at(i);
      if (!s.tag) break;
      if ((integer_key || s.tag == h) && *s.key == k) {
        if (added) *added = false;
        return *s.val;
      }
      if (dist(i) < d) {
        // k is absent and belongs here: shift the rest of the run forward by one slot.
        u32 j = i;
        while (at(j).tag) j = (j + 1) & mask;
        while (j != i) {
          u32 p = (j - 1) & mask;
          relocate(at(p), at(j));
          if constexpr (integer_key) ++at(j).tag;
          j = p;
        }
        break;
      }
    }
    Slot s = at(i);
    s.tag = integer_key ? d + 1 : h;
    IW_NEW(s.key) K(k);
    IW_NEW(s.val) V();
    len++;
    if (added) *added = true;
    return *s.val;
  }
  V& set(const K& k, V v) {
    V& slot = get_or_add(k);
    slot = move(v);
    return slot;
  }

  bool remove(const K& k) {
    if (!len) return false;
    u32 i = find_index(k, hash32(k));
    if (i == cap) return false;
    at(i).key->~K();
    at(i).val->~V();
    for (;;) {
      u32 n = (i + 1) & (cap - 1);
      if (!at(n).tag || dist(n) == 0) break;
      relocate(at(n), at(i));
      if constexpr (integer_key) --at(i).tag;
      i = n;
    }
    at(i).tag = 0;
    len--;
    return true;
  }

  void clear() {
    if (!len) return;
#ifdef IW_TEST_HASH_CLEAR
    IW_TEST_HASH_CLEAR(cap);
#endif
    if constexpr (IW_TRIVIAL_DTOR(K) && IW_TRIVIAL_DTOR(V)) {
      for (u32 b = 0; b < cap / width; b++) memset(blocks[b].tags, 0, sizeof(blocks[b].tags));
    } else {
      for (u32 i = 0; i < cap; i++) {
        Slot s = at(i);
        if (!s.tag) continue;
        s.key->~K();
        s.val->~V();
        s.tag = 0;
      }
    }
    len = 0;
  }
  void release() {
    if constexpr (!IW_TRIVIAL_DTOR(K) || !IW_TRIVIAL_DTOR(V)) clear();
    heap_free(blocks);
    blocks = nullptr;
    cap = len = 0;
  }
  void reserve(u32 n) {
    u32 c = capacity_for(n);
    if (c > cap) rehash(c);
  }
  template<typename F> void each(F&& f) {
    for (u32 i = 0; i < cap; i++) {
      Slot s = at(i);
      if (s.tag) f(*s.key, *s.val);
    }
  }
  // const HashMap<u64, u32>& counts = ...; counts.each([&](u64, const u32& n) { total += n; });
  template<typename F> void each(F&& f) const {
    for (u32 i = 0; i < cap; i++) {
      Slot s = at(i);
      if (s.tag) f(static_cast<const K&>(*s.key), static_cast<const V&>(*s.val));
    }
  }

 private:
  V* find_with_hash(const K& k, u32 h) const {
    u32 i = find_index(k, h);
    return i == cap ? nullptr : at(i).val;
  }
  u32 find_index(const K& k) const { return len ? find_index(k, hash32(k)) : cap; }
  IW_INLINE u32 find_index(const K& k, u32 h) const {
    u32 mask = cap - 1;
    for (u32 i = home(h), d = 0;; i = (i + 1) & mask, d++) {
#ifdef IW_TEST_HASH_SLOT
      IW_TEST_HASH_SLOT(this);
#endif
      Slot s = at(i);
      if constexpr (integer_key) {
        if (s.tag < d + 1) return cap;  // Empty or past the Robin Hood search boundary.
        if (*s.key == k) return i;
      } else {
        if (!s.tag) return cap;
        if (s.tag == h && *s.key == k) return i;
        if (dist(i) < d) return cap;
      }
    }
  }
  static void relocate(Slot src, Slot dst) {
    dst.tag = src.tag;
    memcpy((void*)dst.key, src.key, sizeof(K));
    memcpy((void*)dst.val, src.val, sizeof(V));
  }
  void take(HashMap& o) {
    blocks = o.blocks;
    shift = o.shift;
    cap = o.cap;
    len = o.len;
    o.blocks = nullptr;
    o.cap = o.len = 0;
  }
  static constexpr u32 kMaxCap = 1u << 31;
  static constexpr u32 kMaxLen = (u32)(((u64)kMaxCap * 4) / 5);

  static bool needs_grow(u32 count, u32 capacity) { return ((u64)count + 1) * 5 > (u64)capacity * 4; }
  static u32 next_capacity(u32 capacity) {
    if (IW_UNLIKELY(capacity >= kMaxCap)) IW_PANIC("HashMap: capacity %u cannot grow past %u", capacity, kMaxCap);
    return capacity ? capacity * 2 : 16;
  }
  static u32 capacity_for(u32 n) {
    if (IW_UNLIKELY(n > kMaxLen)) IW_PANIC("HashMap::reserve: %u exceeds max length %u", n, kMaxLen);
    u32 c = 16;
    while ((u64)c * 4 < (u64)n * 5) c *= 2;
    return c;
  }
  void rehash(u32 new_cap) {
    IW_CHECK(new_cap >= 16 && (new_cap & (new_cap - 1)) == 0);
    usize block_count = (usize)(new_cap / width);
    if (IW_UNLIKELY(block_count > (usize)-1 / sizeof(Block))) IW_PANIC("HashMap: allocation size overflow");
    Block* old = blocks;
    u32 ocap = cap;
    blocks = (Block*)heap_alloc_zero(block_count * sizeof(Block));
    cap = new_cap;
    shift = 32 - ctz64(new_cap);
    u32 mask = new_cap - 1;
    for (u32 s = 0; s < ocap; s++) {
      Slot carry = at(old, s);
      if (!carry.tag) continue;
      u32 h = carry.tag;
      if constexpr (integer_key) h = hash32(*carry.key);
      for (u32 i = home(h), d = 0;; i = (i + 1) & mask, d++) {
        Slot dst = at(i);
        if (!dst.tag) {
          relocate(carry, dst);
          if constexpr (integer_key) dst.tag = d + 1;
          break;
        }
        u32 di = dist(i);
        if (di < d) {  // Carry the displaced entry in the now unused old slot.
          Group<1> scratch;
          Slot tmp{scratch.tags[0], (K*)scratch.keys[0], (V*)scratch.vals[0]};
          relocate(dst, tmp);
          relocate(carry, dst);
          if constexpr (integer_key) dst.tag = d + 1;
          relocate(tmp, carry);
          d = di;
        }
      }
    }
    heap_free(old);
  }
};

}  // namespace iw
