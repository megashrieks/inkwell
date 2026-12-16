#pragma once
#include "base/core.h"

namespace iw {

// Type-erased callable with inline storage and no heap allocation.
// Capture ids and state handles by value: [page_id], not a reference to a render local.
// [&] can compile, but calling the callback after render returns can read a dead local.
// Debug ASan can report that read as stack-use-after-return; Fn cannot check lifetimes.
// Owning captures such as String and Array are not trivially copyable. Any trivially copyable capture
// works, padding and floating point included: [p, flag], [opacity].
template<typename Sig, usize Cap = 32> struct Fn;

template<typename R, typename... A, usize Cap> struct Fn<R(A...), Cap> {
  using Invoke = R (*)(const void*, A...);
  Invoke invoke_ = nullptr;
  alignas(8) unsigned char storage_[Cap] = {};

  Fn() = default;
  Fn(decltype(nullptr)) {}

  // Unused storage and the captures' padding are zeroed (clear_padding), so equal callables (same
  // function, same captured values) have equal bytes: memoized component props holding callbacks
  // stay equal across renders. Captured floats compare by bits: +0 and -0 differ.
  template<typename F>
    requires(!is_same<F, Fn>)
  Fn(F f) {
    static_assert(sizeof(F) <= Cap, "Fn: captures too large, capture ids instead of objects");
    static_assert(alignof(F) <= 8, "Fn: capture alignment above 8");
    static_assert(IW_TRIVIAL_COPY(F) && IW_TRIVIAL_DTOR(F),
                  "Fn: captures must be trivially copyable (ids and values, not owning objects)");
    if constexpr (IW_TRIVIAL_COPY(F) && IW_TRIVIAL_DTOR(F)) {  // false: the assert above reports it alone
      clear_padding(IW_NEW(storage_) F(f));
      invoke_ = [](const void* s, A... args) -> R { return (*static_cast<const F*>(s))(forward<A>(args)...); };
    }
  }

  R operator()(A... args) const {
    IW_ASSERT(invoke_);
    return invoke_(storage_, forward<A>(args)...);
  }
  explicit operator bool() const { return invoke_ != nullptr; }
};

}  // namespace iw
