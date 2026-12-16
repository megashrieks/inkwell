# `base/fn.h`

Non-allocating type-erased callable with fixed inline storage for UI callbacks and worker entry points.

`Fn<R(A...), Cap>` stores any trivially copyable, trivially destructible callable (such as a function pointer or value-capturing lambda) inside an inline 8-byte-aligned buffer of `Cap` bytes (`32` by default) without heap allocation. Unused storage and capture padding bytes are zeroed via `clear_padding`, giving equal callables identical byte representations so memoized UI component props containing callbacks compare equal across renders.

Public signatures share `usize` and `is_same` (`base/core.h`).

```cpp
template<typename Sig, usize Cap = 32> struct Fn;
template<typename R, typename... A, usize Cap> struct Fn<R(A...), Cap> {
  Fn() = default;
  Fn(decltype(nullptr));
  template<typename F> requires(!is_same<F, Fn>) Fn(F f);
  R operator()(A... args) const;
  explicit operator bool() const;
};
```

Type-erased callable template `Fn<R(A...), Cap = 32>` holding a function pointer thunk and `alignas(8) unsigned char storage_[Cap]` initialized to zero. Default construction and `Fn(nullptr)` produce an empty callable (`static_cast<bool>(fn) == false`). Converting from any callable `F` (when `!is_same<F, Fn>`) enforces `sizeof(F) <= Cap`, `alignof(F) <= 8`, and `IW_TRIVIAL_COPY(F) && IW_TRIVIAL_DTOR(F)` at compile time, rejecting owning captures such as `String` or `Array`, and zeroes struct padding with `clear_padding` (captured floats still compare by raw bits, so `+0.0f` and `-0.0f` differ). `operator()(A... args) const` asserts non-null via `IW_ASSERT` in debug builds and calls `F::operator()` on `const F&`, so mutable lambdas are not accepted. Because `Fn` performs no lifetime tracking, capture IDs, state handles, or pointers whose targets outlive the callback rather than `[&]` references to short-lived render locals.

Example (`type_Fn.inc`):

```cpp
#include "base/fn.h"

using namespace iw;

void example(int* saved) {
  Fn<void(int)> store = [saved](int value) { *saved = value; };
  store(4);
}
```

Wraps a pointer-capturing lambda `[saved](int value) { *saved = value; }` in `Fn<void(int)> store` and invokes `store(4)` to write `4` through `saved`. Capturing the pointer `saved` by value stays trivially copyable and fits easily within the default 32-byte inline buffer, provided the pointed-to `int` outlives every call to `store`.
