# `base/array.h`

Contiguous sequence views (`Slice<T>`) and move-only growable heap arrays (`Array<T>`).

`Slice<T>` is a lightweight non-owning `{data, len}` pair (`usize` length) that passes contiguous arrays without copying and converts implicitly from `Slice<T>` to `Slice<const T>`. `Array<T>` owns a single heap buffer allocated through `heap_realloc` and freed through `heap_free` (`base/memory.h`, where out-of-memory is fatal) with `u32` `len` and `cap` fields.

`Array<T>` relocates elements with `heap_realloc`, `memmove`, and `memcpy` when growing, inserting, or removing, so `T` must be trivially relocatable (it must not store pointers into itself). Calling `clear()` destroys elements without releasing the buffer, allowing per-frame arrays to stop allocating after warm-up; call `release()` to return heap memory immediately.

Public signatures share core types `usize`, `u32`, and `is_same` (`base/core.h`).

```cpp
template<typename T> struct Slice {
  T* data = nullptr;
  usize len = 0;
  constexpr Slice() = default;
  constexpr Slice(T* d, usize n);
  template<typename U>
    requires(is_same<const U, T>)
  constexpr Slice(Slice<U> s);
  T& operator[](usize i) const;
  T* begin() const;
  T* end() const;
  bool empty() const;
};
```

Non-owning view over `len` contiguous `T` elements starting at `data` (`nullptr` and `0` when default-constructed). Provides `constexpr` constructors for empty views, `(T* d, usize n)` ranges, and implicit const-qualification from `Slice<U>` to `Slice<const U>` (`requires(is_same<const U, T>)`). Because `Slice` is shallow-const like a pointer, `operator[]`, `begin`, and `end` are `const`-qualified members returning `T&` and `T*`.

Example (`type_Slice.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(const Slice<const int>& self) {
  return self.end();
}
```

Takes a `const Slice<const int>&` view and returns its one-past-the-end pointer via `self.end()`. Pair `begin()` and `end()` to iterate a slice in range-based `for` loops or compute subranges without copying the underlying buffer, keeping in mind that `Slice` does not own the memory it points to.

```cpp
// Slice member
T& operator[](usize i) const;
```

Returns a reference `T&` to element `i` (`data[i]`). Asserts `i < len` with `IW_ASSERT` in debug builds (`IW_DEBUG`); out-of-bounds indexing is undefined behavior in release builds. Because `Slice` is shallow-const, `operator[]` is a `const` member that still yields mutable `T&` for `Slice<T>` and `const T&` for `Slice<const T>`.

Example (`Slice_operator.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(const Slice<const int>& self) {
  return self.operator[](1);
}
```

Indexes a read-only `Slice<const int>` at position `1` by invoking `self.operator[](1)` directly and returning the resulting `const int&` reference. Callers must guarantee the slice holds at least two elements before indexing position `1`, because bounds are checked only by `IW_ASSERT` in debug builds.

```cpp
// Slice member
T* begin() const;
```

Returns `data`, the pointer to the first element, or `nullptr` for a default-constructed empty slice. Together with `end()`, it enables range-based `for` loops and pointer-range algorithms without copying elements. Always verify `!empty()` or compare against `end()` before dereferencing the returned pointer.

Example (`Slice_begin.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(const Slice<const int>& self) {
  return self.begin();
}
```

Returns the start pointer of a `Slice<const int>` via `self.begin()`. For a non-empty slice this points to element `0`; for a default-constructed empty slice it is `nullptr`, so compare `begin()` against `end()` or check `empty()` before dereferencing the returned pointer.

```cpp
// Slice member
T* end() const;
```

Returns `data + len`, the one-past-the-end sentinel pointer for half-open `[begin(), end())` iteration. Equal to `begin()` when `empty()` is `true` (including `nullptr + 0 == nullptr` on a default-constructed `Slice`). Never dereference the returned pointer; use it only for range bounds and distance calculations.

Example: `type_Slice.inc`, above.

```cpp
// Slice member
bool empty() const;
```

Returns `len == 0` without reading or dereferencing `data`. Safe to call on a default-constructed `Slice` whose `data` pointer is `nullptr` as well as on a zero-length view into a live buffer. Use `empty()` to guard indexing or `data` access before touching elements.

Example (`Slice_empty.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(const Slice<const int>& self) {
  return self.empty();
}
```

Checks whether a `Slice<const int>` contains zero elements by calling `self.empty()`. Use this guard before indexing element `0` or passing `self.data` to APIs that require a non-null pointer, since a default-constructed empty slice leaves `data` as `nullptr`.

```cpp
template<typename T> struct Array {
  T* data = nullptr;
  u32 len = 0;
  u32 cap = 0;
  Array() = default;
  Array(Array&& o);
  ~Array();
  T& operator[](usize i);
  const T& operator[](usize i) const;
  T* begin();
  T* end();
  const T* begin() const;
  const T* end() const;
  bool empty() const;
  T& last();
  const T& last() const;
  Slice<T> slice();
  Slice<const T> slice() const;
  void release();
  void set_capacity(u32 n);
  void reserve(u32 n);
  void grow_for(u32 n);
  T& push(T v);
  template<typename... A> T& emplace(A&&... a);
  T* push_uninit(u32 n);
  void append(const T* src, u32 n);
  void pop();
  void clear();
  void resize(u32 n);
  void insert(u32 i, T v);
  void remove(u32 i);
  void remove_range(u32 from, u32 to);
  void remove_swap(u32 i);
};
```

Move-only growable heap array storing `T* data`, `u32 len`, and `u32 cap` (maximum capacity `UINT32_MAX`). Copy construction and copy assignment are deleted; moving transfers ownership and zeroes the moved-from array (`data = nullptr`, `len = cap = 0`), while move assignment releases existing elements first and guards self-assignment. The destructor calls `release()`. Any operation that reallocates or shifts elements invalidates existing pointers, references, and `Slice` views into `data`.

Example (`type_Array.inc`):

```cpp
#include "base/array.h"

using namespace iw;

void example(Array<int>& counts) { counts.emplace(7); }
```

Appends an integer to an `Array<int>` by calling `counts.emplace(7)`, constructing the new element directly in the trailing slot. When `len == cap`, `emplace` grows capacity geometrically via `grow_for` (minimum `8`, then `1.5x`) before placement-constructing the element and advancing `len`.

```cpp
// Array member
T& operator[](usize i);
```

Returns a mutable reference `T&` to element `i` (`data[i]`) for in-place reads or writes. Asserts `i < len` via `IW_ASSERT` in debug builds (`IW_DEBUG`); callers must keep `i` within `[0, len)`, and the returned reference is invalidated if the array later grows, shrinks, or shifts elements.

Example (`Array_operator.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.operator[](1);
}
```

Accesses element `1` of a mutable `Array<int>` via `self.operator[](1)` and returns `int&` so the caller can read or overwrite the slot in place. Ensure `self.len > 1` before calling, because debug builds assert `i < len` and release builds perform unchecked pointer indexing.

```cpp
// Array member
const T& operator[](usize i) const;
```

Const overload returning `const T&` to element `i` (`data[i]`) for read-only access on a `const Array<T>`. Asserts `i < len` via `IW_ASSERT` in debug builds (`IW_DEBUG`), performs unchecked indexing in release builds, and yields a reference valid only while the buffer is not reallocated.

Example (`Array_operator2.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(const Array<int>& self) {
  return self.operator[](1);
}
```

Reads element `1` from a `const Array<int>&` via `self.operator[](1)`, returning `const int&` without allowing mutation. As with the mutable overload, the caller must ensure `self.len > 1` beforehand so the debug bounds assertion holds and no out-of-bounds read occurs.

```cpp
// Array member
T* begin();
```

Returns `T*` pointing to `data` (the mutable iterator start), or `nullptr` before any allocation or after `release()`. Pairs with `end()` for range-based `for` loops and contiguous algorithms; invalidated by any call that calls `heap_realloc` or `release()`.

Example (`Array_begin.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.begin();
}
```

Obtains a mutable `int*` pointer to the first element of `Array<int>` through `self.begin()`. This pointer stays valid only until an operation grows, shrinks, or releases the array buffer, so avoid caching it across calls that modify capacity.

```cpp
// Array member
T* end();
```

Returns `T*` pointing to `data + len`, the mutable one-past-the-end sentinel pointer. Equal to `begin()` when `empty()` is `true` (including `nullptr` on an unallocated array). Never dereference `end()`, and recompute it after any operation that changes `len` or `cap`.

Example (`Array_end.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.end();
}
```

Obtains the mutable one-past-the-end `int*` sentinel of `Array<int>` through `self.end()`. Combine `begin()` and `end()` for half-open `[begin, end)` loops or pointer-difference calculations, and never dereference the returned sentinel or retain it after capacity changes.

```cpp
// Array member
const T* begin() const;
```

Const overload returning `const T*` pointing to `data` for read-only iteration over a `const Array<T>`. Returns `nullptr` on a default-constructed or released array; pair with the const `end()` overload in range-based `for` loops and check `!empty()` before dereferencing.

Example (`Array_begin2.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(const Array<int>& self) {
  return self.begin();
}
```

Obtains a read-only `const int*` pointer to the start of a `const Array<int>&` via `self.begin()`. Use it alongside the const `end()` overload when traversing an array that cannot be modified, checking `empty()` before dereferencing.

```cpp
// Array member
const T* end() const;
```

Const overload returning `const T*` pointing to `data + len` as the read-only one-past-the-end sentinel. Matches const `begin()` whenever `len == 0` and must never be dereferenced; becomes invalid if another mutable handle reallocates, shifts, or releases the array.

Example (`Array_end2.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(const Array<int>& self) {
  return self.end();
}
```

Obtains the read-only `const int*` sentinel `data + len` from a `const Array<int>&` via `self.end()`. Pair it with const `begin()` in range loops or search routines; as with all array iterators, the pointer becomes stale if another reference reallocates the underlying array.

```cpp
// Array member
bool empty() const;
```

Returns `len == 0` without dereferencing `data`. Remains `true` after `clear()` even though `cap` and the heap allocation in `data` stay warm for reuse. Use `empty()` before calling `last()` or `pop()`, which assert `len != 0`.

Example (`Array_empty.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(const Array<int>& self) {
  return self.empty();
}
```

Tests whether a `const Array<int>&` holds zero live elements by calling `self.empty()`. Prefer checking `empty()` before calling `last()` or `pop()`, both of which assert `len != 0` in debug builds, regardless of whether `cap` is currently non-zero.

```cpp
// Array member
T& last();
```

Returns a mutable reference `T&` to the trailing element `data[len - 1]` for stack-style inspection or in-place mutation. Asserts `len != 0` via `IW_ASSERT(len)` in debug builds; calling on an empty array is undefined behavior in release builds.

Example (`Array_last.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.last();
}
```

Returns a mutable `int&` reference to the final element of `Array<int>` via `self.last()`, allowing callers to inspect or update the back of a stack without writing `self[self.len - 1]`. Ensure `!self.empty()` first so the debug assertion does not fire.

```cpp
// Array member
const T& last() const;
```

Const overload returning `const T&` to the trailing element `data[len - 1]` on a `const Array<T>`. Asserts `len != 0` via `IW_ASSERT(len)` in debug builds and performs no bounds fallback in release builds, so check `!empty()` first.

Example (`Array_last2.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(const Array<int>& self) {
  return self.last();
}
```

Reads the trailing element of a `const Array<int>&` via `self.last()` and returns `const int&`. Callers must verify `!self.empty()` beforehand because `last()` asserts `len != 0` in debug builds and indexes `data[len - 1]` directly without fallback.

```cpp
// Array member
Slice<T> slice();
```

Returns a mutable non-owning `Slice<T>{data, len}` viewing all live elements without copying or allocating. The returned slice is invalidated by any subsequent operation on the `Array` that reallocates `data`, calls `release()`, or destroys the array.

Example (`Array_slice.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.slice();
}
```

Borrows a mutable `Slice<int>` over all live elements of `Array<int>` via `self.slice()`. Pass the returned slice to helper functions that accept contiguous spans without committing them to heap ownership, and do not retain the slice past mutations that reallocate `self`.

```cpp
// Array member
Slice<const T> slice() const;
```

Const overload returning a read-only non-owning `Slice<const T>{data, len}` viewing all live elements without allocating or copying. The returned view stays valid only while the owning `Array` remains alive and keeps its current buffer allocation unchanged.

Example (`Array_slice2.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(const Array<int>& self) {
  return self.slice();
}
```

Borrows a read-only `Slice<const int>` from a `const Array<int>&` via `self.slice()`. Because `Slice<const int>` is a `{data, len}` view, creating it performs no allocation or copy, and its lifetime is tied strictly to the array's current buffer.

```cpp
// Array member
void release();
```

Destroys all live elements via `clear()`, frees `data` with `heap_free`, and resets `data = nullptr` and `cap = 0`. Safe to call on an already-empty or already-released array, and invoked automatically by `~Array()`.

Example (`Array_release.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.release();
}
```

Destroys all elements in `Array<int>` and returns its backing buffer to the heap via `self.release()`. Unlike `clear()`, which retains `cap` for later reuse, `release()` drops `cap` back to `0` and sets `data` to `nullptr`, making the array safe to reuse or destroy cleanly.

```cpp
// Array member
void set_capacity(u32 n);
```

Sets exact capacity to `n`, asserting `n >= len` via `IW_ASSERT`. When `n == 0` (which requires `len == 0`), calls `release()`; otherwise reallocates `data` to `(usize)n * sizeof(T)` bytes with `heap_realloc` and updates `cap = n`. Can both grow and shrink capacity; invalidates all pointers into `data`.

Example (`Array_set_capacity.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.set_capacity(1);
}
```

Sets the exact heap allocation of `Array<int>` to `1` slot via `self.set_capacity(1)`. Because `set_capacity` asserts `n >= len` and calls `heap_realloc` unconditionally for non-zero `n`, callers use it to shrink excess capacity to fit or allocate an exact size, never inside tight append loops.

```cpp
// Array member
void reserve(u32 n);
```

Ensures capacity is at least `n`: if `n > cap`, calls `set_capacity(n)` to allocate exact capacity `n`; if `n <= cap`, does nothing. Use `reserve(total)` once when the final element count is known up front; for repeated batches where the final total is unknown, prefer `grow_for` to avoid O(n^2) reallocations.

Example (`Array_reserve.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.reserve(1);
}
```

Ensures `Array<int>` has capacity for at least `1` element by calling `self.reserve(1)`. If `cap` is already `1` or greater, the call is a no-op; otherwise it allocates exact capacity `1` via `set_capacity`, avoiding over-allocation when the final count is known in advance.

```cpp
// Array member
void grow_for(u32 n);
```

Ensures capacity is at least `n` using geometric `1.5x` growth: when `n > cap`, grows to `max(n, cap < 8 ? 8 : cap + cap / 2)` (clamped to `UINT32_MAX` to avoid `u32` overflow). Prefer `grow_for(len + batch_bound)` over `reserve` when reserving ahead of repeated batches so total reallocations stay amortized O(1).

Example (`Array_grow_for.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.grow_for(1);
}
```

Ensures `Array<int>` can hold at least `1` element via `self.grow_for(1)`. Unlike `reserve(1)`, an empty array with `cap == 0` grows immediately to the initial floor of `8` slots (and subsequent growth scales by `1.5x`), keeping repeated append batches amortized constant time.

```cpp
// Array member
T& push(T v);
```

Appends `v` by value, returning `T&` to the newly constructed element. When `len == cap`, checks `IW_CHECK(len < UINT32_MAX)` and grows via `grow_for(len + 1)` before placement-moving `T(move(v))`. Taking `v` by value guarantees `arr.push(arr[0])` remains safe even if growth reallocates `data`.

Example (`Array_push.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self, int v) {
  return self.push(v);
}
```

Appends an `int` value `v` to the end of `Array<int>` via `self.push(v)` and returns a reference to the stored element. Because `push` accepts its argument by value, passing an element read from `self` stays valid even when pushing triggers a buffer reallocation.

```cpp
// Array member
template<typename... A> T& emplace(A&&... a);
```

Constructs a `T` directly at the back via `IW_NEW(data + len++) T(forward<A>(a)...)` and returns `T&`, growing via `grow_for(len + 1)` (after `IW_CHECK(len < UINT32_MAX)`) when `len == cap`. Unlike `push`, arguments are forwarded by reference, so do not pass references into the same `Array` if reallocation could occur.

Example: `type_Array.inc`, above.

```cpp
// Array member
T* push_uninit(u32 n);
```

Reserves and appends `n` uninitialized slots in one step, advancing `len += n` and returning `T*` to the first new slot. Requires `IW_TRIVIAL_DTOR(T)` (`static_assert`) and checks `IW_CHECK(n <= UINT32_MAX - len)` before calling `grow_for(len + n)` when `n > cap - len`. Eliminates per-element capacity checks in hot bulk fills; callers must overwrite all `n` slots (or placement-construct non-trivial `T` via `IW_NEW`) and must not grow the array while writing through the returned pointer.

Example (`Array_push_uninit.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.push_uninit(1);
}
```

Appends `1` uninitialized `int` slot to `Array<int>` with `self.push_uninit(1)` and returns its `int*` address so the caller can write directly into the buffer. Only trivially destructible types are allowed, and the caller must initialize the returned slot before reading it or growing `self`.

```cpp
// Array member
void append(const T* src, u32 n);
```

Bulk-copies `n` elements from `src` to the back via `memcpy`, advancing `len += n`. Requires `IW_TRIVIAL_COPY(T)` (`static_assert`), returns immediately when `n == 0`, and checks `IW_CHECK(n <= UINT32_MAX - len)` before `grow_for(len + n)` when `n > cap - len`. `src` must not alias into `self` (reallocation invalidates pointers into `self`, and `memcpy` forbids overlapping ranges).

Example (`Array_append.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self, const int* src) {
  return self.append(src, 1);
}
```

Copies `1` `int` from external pointer `src` onto the end of `Array<int>` via `self.append(src, 1)`. Because `append` requires a trivially copyable element type and copies raw bytes with `memcpy`, it is faster than a `push` loop for contiguous input buffers that do not overlap `self`.

```cpp
// Array member
void pop();
```

Removes the trailing element in O(1) time: asserts `len != 0` via `IW_ASSERT(len)`, decrements `len`, and invokes `data[len].~T()`. Retains `cap` and `data` without shrinking the buffer so subsequent pushes reuse the freed slot immediately.

Example (`Array_pop.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.pop();
}
```

Removes the trailing element of `Array<int>` via `self.pop()`, decrementing `len` by one and running the element destructor without freeing capacity. Callers must ensure `!self.empty()` before calling `pop()`, because debug builds assert `len != 0`.

```cpp
// Array member
void clear();
```

Destroys all elements in `[0, len)` (skipped at compile time when `IW_TRIVIAL_DTOR(T)` is true) and resets `len = 0` while preserving `data` and `cap`. Ideal for scratch buffers cleared every frame.

Example (`Array_clear.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.clear();
}
```

Empties `Array<int>` by calling `self.clear()`, resetting `len` to `0` while keeping the heap buffer and `cap` intact. Reusing a cleared array across frames avoids repeated heap allocations once the array reaches its steady-state high-water mark.

```cpp
// Array member
void resize(u32 n);
```

Changes `len` to `n`. When `n < len`, destroys elements in `[n, len)` (for non-trivially destructible `T`) without shrinking `cap`. When `n >= len`, grows capacity via `grow_for(n)` and value-initializes each new slot in `[len, n)` with `IW_NEW(data + i) T()`.

Example (`Array_resize.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.resize(1);
}
```

Adjusts the length of `Array<int>` to `1` via `self.resize(1)`. If `self` was empty, it grows capacity if needed and zero-initializes slot `0` with `int()`; if `self` already held more than one element, trailing elements past index `0` are discarded while capacity stays unchanged.

```cpp
// Array member
void insert(u32 i, T v);
```

Inserts `v` (taken by value, safe when reading from `self`) at index `i`, asserting `i <= len`. Grows via `grow_for(len + 1)` (checking `IW_CHECK(len < UINT32_MAX)`) when `len == cap`, shifts `[i, len)` right by one slot with `memmove`, placement-moves `v` into `data + i`, and increments `len`. Runs in O(len - i) time.

Example (`Array_insert.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self, int v) {
  return self.insert(1, v);
}
```

Inserts `v` at index `1` of `Array<int>` via `self.insert(1, v)`, shifting any existing elements at index `1` and above one position to the right. The caller must ensure `self.len >= 1` because `insert` asserts `i <= len`, and `v` is taken by value so self-insertion remains safe on growth.

```cpp
// Array member
void remove(u32 i);
```

Removes the single element at index `i` while preserving order by delegating to `remove_range(i, i + 1)` (valid for `i < len`). Destroys `data[i]`, shifts `[i + 1, len)` left by one slot with `memmove`, and decrements `len`. Runs in O(len - i) time and retains `cap`.

Example (`Array_remove.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.remove(1);
}
```

Deletes element `1` from `Array<int>` via `self.remove(1)` while keeping the relative order of all remaining elements intact. Because `remove` delegates to `remove_range(i, i + 1)`, ensure `self.len > 1` beforehand and expect O(len - i) byte movement for elements following the erased slot.

```cpp
// Array member
void remove_range(u32 from, u32 to);
```

Removes the half-open range `[from, to)`, asserting `from <= to && to <= len`. Returns immediately when `from == to`; otherwise destroys `[from, to)` (when `!IW_TRIVIAL_DTOR(T)`), shifts `[to, len)` down to `from` with `memmove`, and subtracts `to - from` from `len`. Retains `cap`.

Example (`Array_remove_range.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.remove_range(1, 1);
}
```

Invokes `self.remove_range(1, 1)` on `Array<int>`, demonstrating a valid empty half-open range (`from == to`) that exits early without shifting elements when `self.len >= 1`. Passing `from < to <= self.len` destroys that slice and compacts all trailing elements leftward in one `memmove`.

```cpp
// Array member
void remove_swap(u32 i);
```

Removes element `i` in O(1) time without preserving order. Asserts `i < len`, runs `data[i].~T()`, copies raw bytes from `data[len - 1]` into `data[i]` via `memcpy` when `i != len - 1`, and decrements `len`. Because the moved element is relocated by raw bytes, `T` must not hold self-referential pointers.

Example (`Array_remove_swap.inc`):

```cpp
#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.remove_swap(1);
}
```

Deletes element `1` of `Array<int>` in constant time via `self.remove_swap(1)` by destroying slot `1` and overwriting it with the raw bytes of the final element before decrementing `len`. Use `remove_swap` when element ordering does not matter and `self.len > 1` is guaranteed.
