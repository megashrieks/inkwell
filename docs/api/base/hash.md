# `base/hash.h`

Non-cryptographic 64-bit hashing helpers and an open-addressed Robin Hood `HashMap<K, V>`.

`base/hash.h` provides integer and byte hashing primitives (`hash_u64`, `hash_bytes`, `hash_combine`, and `hash_of` overloads) together with `HashMap<K, V>`, a move-only hash table that stores keys, 32-bit tags, and values in a single padding-free heap allocation using Robin Hood linear probing and backward-shift removal (no tombstones). Keys and values in `HashMap` must be bitwise relocatable with at most 16-byte alignment, and any mutation (`get_or_add`, `set`, `remove`, `reserve`, `clear`, or `release`) can relocate slots and invalidate pointers or references previously returned from the map.

Public signatures share `u32`, `i32`, `u64`, `i64`, `usize`, and `IW_INLINE` (`base/core.h`), plus `Str` (`base/str.h`).

```cpp
IW_INLINE u64 hash_u64(u64 x);
```

Mixes a 64-bit unsigned integer using three xorshift-33 steps interleaved with two odd 64-bit multiplications (`0xff51afd7ed558ccd` and `0xc4ceb9fe1a85ec53`). The function is bijective over `u64` (mapping `0` to `0`) and non-cryptographic; it avalanches all 64 input bits across all 64 output bits in O(1) and serves as the mixer behind `hash_combine` and the integer and pointer `hash_of` overloads.

Example (`hash_u64.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

auto example() {
  return hash_u64(1);
}
```

Hashes the integer key `1` with `hash_u64(1)` to produce a well-distributed 64-bit value suitable for table indexing, deterministic seed derivation, or quick integer mixing. Because `hash_u64` is a fixed pure function, it returns the same 64-bit output across runs and platforms in a single inline operation.

```cpp
u64 hash_bytes(const void* p, usize n, u64 seed = 0);
```

Computes a deterministic, non-cryptographic 64-bit hash over `n` bytes starting at `p`, mixed with `seed` (default `0`). Reads bytes in little-endian order via `memcpy` through folded 128-bit multiply-xor lanes with dedicated fast paths for `<= 16`, `17..48`, and `> 48` bytes. When `n == 0`, `p` is not dereferenced (passing `nullptr` is safe) and a deterministic seeded hash is returned (non-zero for default `seed == 0`, with no non-zero guard across arbitrary 64-bit seeds). Runs in O(n) time and O(1) stack space; not intended for cryptographic integrity or adversarial key isolation.

Example (`hash_bytes.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

auto example() {
  Str key = "session:42";
  return hash_bytes(key.ptr, key.len());
}
```

Hashes the UTF-8 byte range of `Str key = "session:42"` with `hash_bytes(key.ptr, key.len())` using the default seed `0`. Pass a non-zero third argument when you need independent hash domains over identical byte buffers, and note that zero-length calls with `nullptr` are safe because `hash_bytes` never reads memory when `n == 0`.

```cpp
IW_INLINE u64 hash_combine(u64 h, u64 v);
```

Folds a new 64-bit hash value `v` into an accumulated hash `h` via `hash_u64(h ^ (v + 0x9e3779b97f4a7c15 + (h << 6) + (h >> 2)))`. Combination is order-dependent (`hash_combine(a, b)` differs from `hash_combine(b, a)` in general), making it suitable for chaining fields in custom `hash_of` overloads for multi-field structs in O(1).

Example (`hash_combine.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

auto example(u32 row, u32 col) {
  return hash_combine(hash_of(row), hash_of(col));
}
```

Combines the hashes of two 32-bit coordinates (`row` and `col`) into a single order-dependent 64-bit key using `hash_combine(hash_of(row), hash_of(col))`. Swapping `row` and `col` yields a distinct hash, avoiding symmetric collisions on grids, pairs, and composite lookup keys.

```cpp
IW_INLINE u64 hash_of(u64 v);
```

Hashes an unsigned 64-bit value `v` by forwarding to `hash_u64(v)`. `HashMap<K, V>` invokes `hash_of(k)` via ADL for non-integral key types (define a matching `u64 hash_of(const MyKey&)` in your key's namespace to use custom structs as keys); integral keys bypass `hash_of` and use a specialized multiplicative hash directly inside `HashMap`.

Example (`hash_of.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

u64 example(u64 v) { return hash_of(v); }
```

Computes the 64-bit hash of an unsigned 64-bit integer `v` through `hash_of(v)`. Use `hash_of` instead of calling `hash_u64` directly in generic code or custom struct hashers so all supported key types share a uniform overloading point.

```cpp
IW_INLINE u64 hash_of(i64 v);
```

Reinterprets a signed 64-bit integer `v` as `u64` and passes the bit pattern to `hash_u64`. This preserves all 64 bits (including negative values and `INT64_MIN`) without undefined signed overflow, producing the same deterministic O(1) distribution as the unsigned `u64` overload.

Example (`hash_of2.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

u64 example(i64 v) { return hash_of(v); }
```

Computes the 64-bit hash of a signed 64-bit integer `v` through `hash_of(v)`. Negative values are cast to their two's-complement `u64` bit patterns before mixing, so distinct `i64` keys never collapse to the same input.

```cpp
IW_INLINE u64 hash_of(u32 v);
```

Zero-extends an unsigned 32-bit integer `v` to `u64` and hashes it with `hash_u64`. Every distinct 32-bit value maps to a distinct 64-bit hash in O(1) time without requiring a separate 32-bit mixing table.

Example (`hash_of3.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

u64 example(u32 v) { return hash_of(v); }
```

Computes the 64-bit hash of an unsigned 32-bit integer `v` through `hash_of(v)`. Passing a `u32` selects this overload automatically, zero-extending `v` into `hash_u64` with no extra wrapper or cast required at the call site.

```cpp
IW_INLINE u64 hash_of(i32 v);
```

Casts a signed 32-bit integer `v` to `u32` before zero-extending to `u64`, avoiding sign-extension of negative inputs into the upper 32 bits, and hashes the resulting 64-bit value with `hash_u64`. Runs in O(1) and keeps the 32-bit bit pattern consistent with unsigned `u32` keys.

Example (`hash_of4.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

u64 example(i32 v) { return hash_of(v); }
```

Computes the 64-bit hash of a signed 32-bit integer `v` through `hash_of(v)`. Because negative `i32` inputs are cast through `u32` before widening to `u64`, `hash_of((i32)-1)` matches `hash_of(0xffffffffu)` rather than `hash_of((u64)-1)`.

```cpp
IW_INLINE u64 hash_of(Str s);
```

Hashes the raw UTF-8 byte sequence of `s` by calling `hash_bytes(s.ptr, s.len())` with seed `0`. Safe on default-constructed empty `Str` views (`ptr == nullptr`, `len() == 0`) because `hash_bytes` does not dereference `ptr` when `len() == 0`. Runs in O(s.len()) time and enables `HashMap<Str, V>` out of the box.

Example (`hash_of5.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

u64 example(Str s) { return hash_of(s); }
```

Computes the 64-bit content hash of a `Str` view `s` through `hash_of(s)`. Two `Str` views with identical UTF-8 bytes produce the same hash regardless of buffer address, and empty views with `ptr == nullptr` are handled safely.

```cpp
template<typename T> IW_INLINE u64 hash_of(T* p);
```

Hashes a pointer `p` by address identity (`hash_u64((u64)(uintptr_t)p)`) without dereferencing `p`. Safe for `nullptr` or opaque object handles, and enables `HashMap<T*, V>` to key by object identity in O(1) time. Two distinct pointers to equal values hash differently.

Example (`hash_of6.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

u64 example(const int* key) { return hash_of(key); }
```

Computes the identity hash of a `const int*` pointer address through `hash_of(key)` without reading `*key`. Because `hash_of` hashes the address itself, `key` may be `nullptr` or point to an incomplete type so long as callers compare keys by pointer identity.

```cpp
template<typename K, typename V> struct HashMap {
  u32 cap = 0;
  u32 len = 0;
  HashMap() = default;
  HashMap(HashMap&& o);
  ~HashMap();
  V* find(const K& k) const;
  bool contains(const K& k) const;
  V& get_or_add(const K& k, bool* added = nullptr);
  V& set(const K& k, V v);
  bool remove(const K& k);
  void clear();
  void release();
  void reserve(u32 n);
  template<typename F> void each(F&& f);
  template<typename F> void each(F&& f) const;
};
```

Move-only open-addressed hash table using Robin Hood linear probing and backward-shift deletion. Entries live in a single heap allocation packed into power-of-two slot groups with zero per-slot padding.

- **Key and value requirements**: both `K` and `V` must be bitwise relocatable (`memcpy` during probe shifts, removals, and rehashes; no self-referential internal pointers) and need at most 16-byte alignment (enforced at compile time). `K` must support `operator==` and copy construction; non-integral `K` must provide an ADL-discoverable `hash_of(const K&)` returning `u64`. `V` must be default-constructible for `get_or_add` and `set`, and move-assignable for `set`.
- **Capacity and growth**: default construction allocates nothing (`cap == 0`, `len == 0`). First insertion allocates `16` slots; the table doubles whenever `(len + 1) * 5 > cap * 4`, keeping load `<= 0.8`. Maximum capacity is `1u << 31` (`1,717,986,918` live entries); exceeding the limit panics. Treat `cap` and `len` as read-only.
- **Lifetime and invalidation**: non-copyable; move construction transfers ownership in O(1), while move assignment first releases the destination (O(1) when `K` and `V` are trivially destructible, or O(dest.cap) when destroying non-trivial destination entries) before taking ownership, leaving the source empty (`cap == 0`, `len == 0`), and `~HashMap()` calls `release()`. Any `get_or_add`, `set`, `remove`, `reserve`, `clear`, or `release` can shift or destroy entries and invalidates all previously returned `V*` pointers and `V&` references (even without rehashing).

Example (`type_HashMap.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

void example(HashMap<u32, Str>& self) {
  self.set(1, "alpha");
  self.set(2, "beta");
  if (Str* name = self.find(1)) log_info("%.*s", (int)name->len(), name->ptr);
  self.clear();
}
```

Populates a `HashMap<u32, Str>` with two entries via `set`, looks up key `1` with `find` and logs its value when present, and calls `self.clear()` to drop all entries while retaining the allocated slot buffer for subsequent reuse.

```cpp
// HashMap member
V* find(const K& k) const;
```

Looks up key `k` and returns a pointer to its stored value `V*`, or `nullptr` if `k` is absent (or `len == 0`). The method is `const`-qualified so lookups work through `const HashMap&`, yet it returns a mutable `V*` allowing in-place value updates without changing table structure. Expected O(1); worst-case O(cap). Returned pointers are invalidated by any subsequent insertion, removal, `reserve`, `clear`, or `release`.

Example (`HashMap_find.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

decltype(auto) example(const HashMap<u32, Str>& self, const u32& k) {
  return self.find(k);
}
```

Queries `self.find(k)` on a `const HashMap<u32, Str>&`, returning a `Str*` pointing to the stored value or `nullptr` when `k` is absent. Check the returned pointer against `nullptr` before dereferencing, and do not store it across any operation that modifies the map.

```cpp
// HashMap member
bool contains(const K& k) const;
```

Returns `true` if `k` is present in the map (`find(k) != nullptr`), or `false` otherwise. Expected O(1) lookup without mutating the map or allocating; prefer `find` when you also need the associated value so you do not probe the table twice.

Example (`HashMap_contains.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

decltype(auto) example(const HashMap<u32, Str>& self, const u32& k) {
  return self.contains(k);
}
```

Tests membership of key `k` in a `const HashMap<u32, Str>&` using `self.contains(k)`. When you only need a presence check (such as deduplicating IDs or guarding against duplicate inserts), `contains` communicates intent without exposing a value pointer.

```cpp
// HashMap member
V& get_or_add(const K& k, bool* added = nullptr);
```

Returns a reference to the value stored for `k`, inserting a default-constructed `V()` if `k` is absent. When `added` is non-null, writes `*added = true` on insertion and `*added = false` when an existing entry was returned. If the table is at the `0.8` load threshold, an existing key is found and returned without rehashing; only a genuinely new key triggers growth. Amortized O(1). Inserting a new key shifts displaced Robin Hood entries and invalidates previously held pointers and references into the map.

Example (`HashMap_get_or_add.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

decltype(auto) example(HashMap<u32, Str>& self, const u32& k) {
  return self.get_or_add(k);
}
```

Retrieves or default-inserts the `Str` slot for key `k` in `HashMap<u32, Str>` via `self.get_or_add(k)`. Pass a non-null `bool*` second argument when you need to distinguish newly inserted slots from existing entries without performing a separate `find` first.

```cpp
// HashMap member
V& set(const K& k, V v);
```

Inserts `k` or overwrites its existing value by calling `get_or_add(k)` and move-assigning `v` into the slot, returning a reference to the stored value. Amortized O(1). May grow the table or shift entries on insertion, invalidating previously obtained pointers and references into the map.

Example (`HashMap_set.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

decltype(auto) example(HashMap<u32, Str>& self, const u32& k, Str v) {
  return self.set(k, v);
}
```

Stores or overwrites the `Str` value `v` for key `k` with `self.set(k, v)`, returning a `Str&` reference to the stored entry. Because `set` takes `v` by value and moves it into the slot, move-only value types work directly with `move(v)`.

```cpp
// HashMap member
bool remove(const K& k);
```

Removes `k` if present, runs `~K()` and `~V()`, shifts the trailing Robin Hood probe run backward by one slot (leaving zero tombstones), decrements `len`, and returns `true`. Returns `false` without mutating the table when `k` is absent or `len == 0`. Does not shrink `cap`. Expected O(1). A successful removal shifts entries and invalidates previously held pointers and references into the map.

Example (`HashMap_remove.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

decltype(auto) example(HashMap<u32, Str>& self, const u32& k) {
  return self.remove(k);
}
```

Deletes key `k` from `HashMap<u32, Str>` via `self.remove(k)`, returning `true` when an entry was erased and `false` when `k` was absent. Subsequent lookups stay fast without tombstones because backward-shift deletion compacts the probe cluster immediately.

```cpp
// HashMap member
void clear();
```

Removes all live entries (running `~K()` and `~V()` when either type has a non-trivial destructor, otherwise zeroing slot tags directly) and sets `len = 0` while preserving `cap` and the backing allocation for subsequent reuse. Returns immediately when `len == 0`; otherwise O(cap). Invalidates all pointers and references into the map.

Example: `type_HashMap.inc`, above.

```cpp
// HashMap member
void release();
```

Destroys all live entries (for non-trivially destructible `K` or `V`), frees the heap allocation, and resets `cap = 0` and `len = 0`. Safe on an already-empty map, and the map remains valid for future insertions afterward. Also runs from `~HashMap()` and move assignment.

Example (`HashMap_release.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

decltype(auto) example(HashMap<u32, Str>& self) {
  return self.release();
}
```

Destroys any remaining entries and frees the backing buffer of `self` with `self.release()`, returning both `len` and `cap` to `0`. Use `release` instead of `clear` when retiring a temporarily large map whose memory should be returned to the heap immediately.

```cpp
// HashMap member
void reserve(u32 n);
```

Ensures the table has enough power-of-two capacity (`>= 16`) to hold at least `n` entries at load `<= 0.8` (`cap * 4 >= n * 5`). Rehashes into a larger allocation if the required capacity exceeds current `cap` (including allocating the minimum `16` slots when `cap == 0`, even for `n == 0`); never shrinks an existing allocation. Panics if `n > 1,717,986,918`. Runs in O(old_cap + new_cap) when growing and invalidates all pointers and references into the map.

Example (`HashMap_reserve.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

decltype(auto) example(HashMap<u32, Str>& self) {
  return self.reserve(64);
}
```

Pre-allocates capacity for at least `64` entries in `HashMap<u32, Str>` with `self.reserve(64)` so subsequent insertions stay below the `0.8` load factor without incremental rehashes. Here `64` entries require `128` slots (since `64 * 5 = 320 > 64 * 4`).

```cpp
// HashMap member
template<typename F> void each(F&& f);
```

Visits every occupied slot in internal bucket order (not insertion or sorted order) and invokes `f(K&, V&)`. Runs in O(cap). The callback must not insert, remove, rehash, clear, or release the map while iterating, and must not modify the key in a way that alters its hash or equality.

Example (`HashMap_each.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

void example(HashMap<u32, Str>& self) { self.each([](u32 key, Str name) { log_info("%u: %.*s", key, (int)name.len(), name.ptr); }); }
```

Iterates over every entry in a mutable `HashMap<u32, Str>&` via `self.each(...)`, logging each `(key, name)` pair in internal table order. Accept `V&` in the callback when updating values in place, and avoid structurally mutating the map or altering keys during traversal.

```cpp
// HashMap member
template<typename F> void each(F&& f) const;
```

Const overload of `each`: visits every occupied slot in internal bucket order and invokes `f(const K&, const V&)`. Runs in O(cap). The map must not be structurally mutated during traversal, and the visit order depends on key hashes and table capacity rather than insertion order.

Example (`HashMap_each2.inc`):

```cpp
#include "base/hash.h"

using namespace iw;

void example(const HashMap<u32, Str>& self) { self.each([](u32 key, Str name) { log_info("%u: %.*s", key, (int)name.len(), name.ptr); }); }
```

Iterates over every entry in a `const HashMap<u32, Str>&` via `self.each(...)`, logging each read-only `(key, name)` pair in internal table order. Use this overload when aggregating, searching, or exporting entries from an immutable map reference.
