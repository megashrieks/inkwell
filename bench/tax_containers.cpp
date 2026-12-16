// Abstraction tax: the base containers against raw pointer loops. Each pair computes the same result.
// Codegen (clang-cl /O2, #160 / #376): the Array range-for and a[i] loops compile to the same
// instructions as the pointer loops (vectorized sum; a[i]'s assert compiles out); Array::push
// keeps len in a register across iterations by storing len = n + 1 after writing data[n], while
// still reloading data and cap and storing len per element (a u32 store through data may alias
// this under -fno-strict-aliasing, so it does not vectorize).
//   tax_containers_array_sum     range-for over Array<u32> (64k) vs a pointer loop
//   tax_containers_array_index   a[i] indexing over Array<u32> (64k) vs a pointer loop
//   tax_containers_array_push    clear + 4096 push into a reserved Array<u32> vs writes into a buffer
//   tax_containers_array_push_uninit  same work, one bulk append before the fill loop
//   tax_containers_map_find      4096 lookups in HashMap<u64, u32> (4096 keys) vs a hand-written
//                                linear probing table (keys and values side by side, load 0.5,
//                                Fibonacci hashing)
//   tax_containers_str_find      find(Str, Str) over 1024 strings vs memchr + memcmp
#include "tax.h"

using namespace iw;
using namespace iw::bench;

namespace {

constexpr u32 kSumLen = 65536, kPushLen = 4096, kMapKeys = 4096, kStrings = 1024;

u64 lcg(u64* s) {
  *s = *s * 6364136223846793005ull + 1442695040888963407ull;
  return *s >> 16;
}

// A hand-written integer map: power-of-two slots of {key, value}, key 0 reserved for empty.
struct HandMap {
  struct Slot {
    u64 key;
    u32 val;
  };
  Slot* slots = nullptr;
  u32 shift = 64, mask = 0;
  void init(u32 n) {
    u32 cap = 16;
    while (cap < n * 2) cap *= 2;
    slots = (Slot*)heap_alloc(sizeof(Slot) * cap);
    memset(slots, 0, sizeof(Slot) * cap);
    mask = cap - 1;
    shift = 64;
    for (u32 c = cap; c > 1; c >>= 1) shift--;
  }
  u32 home(u64 k) const { return (u32)((k * 0x9E3779B97F4A7C15ull) >> shift); }
  void put(u64 k, u32 v) {
    for (u32 i = home(k);; i = (i + 1) & mask)
      if (slots[i].key == 0 || slots[i].key == k) {
        slots[i] = {k, v};
        return;
      }
  }
  const u32* find(u64 k) const {
    for (u32 i = home(k);; i = (i + 1) & mask) {
      if (slots[i].key == k) return &slots[i].val;
      if (slots[i].key == 0) return nullptr;
    }
  }
  ~HandMap() { heap_free(slots); }
};

IW_NOINLINE u64 array_sum(const Array<u32>& a) {
  u64 s = 0;
  for (u32 v : a) s += v;
  return s;
}
IW_NOINLINE u64 raw_sum(const u32* p, usize n) {
  u64 s = 0;
  for (const u32* e = p + n; p != e; p++) s += *p;
  return s;
}
IW_NOINLINE u64 array_index_sum(const Array<u32>& a) {
  u64 s = 0;
  for (u32 i = 0; i < a.len; i++) s += a[i] * (i & 7);
  return s;
}
IW_NOINLINE u64 raw_index_sum(const u32* p, u32 n) {
  u64 s = 0;
  for (u32 i = 0; i < n; i++) s += p[i] * (i & 7);
  return s;
}
IW_NOINLINE void array_fill(Array<u32>* a, u32 n) {
  a->clear();
  for (u32 i = 0; i < n; i++) a->push(i * 3);
}
IW_NOINLINE void array_bulk_fill(Array<u32>* a, u32 n) {
  a->clear();
  u32* out = a->push_uninit(n);
  for (u32 i = 0; i < n; i++) out[i] = i * 3;
}
IW_NOINLINE u32 raw_fill(u32* p, u32 n) {
  u32 k = 0;
  for (u32 i = 0; i < n; i++) p[k++] = i * 3;
  return k;
}

isize hand_find(const char* s, usize n, const char* needle, usize m) {
  if (m == 0) return 0;
  if (m > n) return -1;
  const char* end = s + n - m + 1;
  for (const char* p = s; p < end;) {
    const char* q = (const char*)memchr(p, needle[0], (usize)(end - p));
    if (!q) return -1;
    if (memcmp(q, needle, m) == 0) return q - s;
    p = q + 1;
  }
  return -1;
}

}  // namespace

BENCH(tax_containers_array_sum) {
  Array<u32> a;
  u64 seed = 1;
  for (u32 i = 0; i < kSumLen; i++) a.push((u32)lcg(&seed));
  u64 x = 0, y = 0;
  b.pair([&] { x += array_sum(*opaque(&a)); }, [&] { y += raw_sum(opaque(a.data), a.len); },
         [&] { return array_sum(a) == raw_sum(a.data, a.len); });
  keep(x + y);
}

BENCH(tax_containers_array_index) {
  Array<u32> a;
  u64 seed = 2;
  for (u32 i = 0; i < kSumLen; i++) a.push((u32)lcg(&seed));
  u64 x = 0, y = 0;
  b.pair([&] { x += array_index_sum(*opaque(&a)); }, [&] { y += raw_index_sum(opaque(a.data), a.len); },
         [&] { return array_index_sum(a) == raw_index_sum(a.data, a.len); });
  keep(x + y);
}

template<auto fill> static void measure_array_fill(Bench& b) {
  Array<u32> a;
  a.reserve(kPushLen);
  u32* buf = (u32*)heap_alloc(sizeof(u32) * kPushLen);
  fill(&a, kPushLen);
  u32 n = raw_fill(buf, kPushLen);
  b.pair([&] { fill(opaque(&a), kPushLen); }, [&] { keep(raw_fill(opaque(buf), kPushLen)); },
         [&] { return n == a.len && memcmp(buf, a.data, sizeof(u32) * n) == 0; });
  heap_free(buf);
}

BENCH(tax_containers_array_push) { measure_array_fill<array_fill>(b); }
BENCH(tax_containers_array_push_uninit) { measure_array_fill<array_bulk_fill>(b); }

BENCH(tax_containers_map_find) {
  HashMap<u64, u32> map;
  HandMap hand;
  hand.init(kMapKeys);
  Array<u64> keys;
  u64 seed = 3;
  for (u32 i = 0; i < kMapKeys; i++) {
    u64 k = lcg(&seed) | 1;
    keys.push(k);
    map.get_or_add(k) = i;
    hand.put(k, i);
  }
  // Lookups: three hits for each miss, in a shuffled order.
  Array<u64> probes;
  for (u32 i = 0; i < kMapKeys; i++) probes.push(i & 3 ? keys[(u32)lcg(&seed) % kMapKeys] : (lcg(&seed) | 1));
  auto abs = [&] {
    u64 s = 0;
    for (u64 k : probes)
      if (const u32* v = map.find(k)) s += *v + 1;
    return s;
  };
  auto hnd = [&] {
    u64 s = 0;
    for (u64 k : probes)
      if (const u32* v = hand.find(k)) s += *v + 1;
    return s;
  };
  report_bytes(b, (f64)map.cap * (sizeof(u32) + sizeof(u64) + sizeof(u32)), (f64)(hand.mask + 1) * sizeof(HandMap::Slot));
  b.pair([&] { keep(abs()); }, [&] { keep(hnd()); }, [&] { return abs() == hnd(); });
}

BENCH(tax_containers_str_find) {
  // Class-string-like texts and needles (half of them present).
  static const char* const kWords[] = {"flex", "items-center", "gap-2", "rounded-md", "px-4", "text-sm", "font-medium",
                                       "hover:bg-accent", "border", "shadow-xs", "h-9", "justify-between"};
  Array<String> texts;
  Array<Str> needles;
  u64 seed = 4;
  for (u32 i = 0; i < kStrings; i++) {
    String s;
    for (u32 w = 0; w < 6; w++) {
      if (w) s.append(" ");
      s.append(cstr(kWords[lcg(&seed) % 12]));
    }
    texts.push(move(s));
    needles.push(cstr(kWords[lcg(&seed) % 12]));
  }
  auto abs = [&] {
    i64 s = 0;
    for (u32 i = 0; i < kStrings; i++) s += find(texts[i].str(), needles[i]);
    return s;
  };
  auto hnd = [&] {
    i64 s = 0;
    for (u32 i = 0; i < kStrings; i++) {
      Str t = texts[i].str();
      s += hand_find(t.ptr, t.len(), needles[i].ptr, needles[i].len());
    }
    return s;
  };
  b.pair([&] { keep((u64)abs()); }, [&] { keep((u64)hnd()); }, [&] { return abs() == hnd(); });
}

#include "unity_ui.inc"
