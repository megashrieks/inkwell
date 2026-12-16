#pragma once
// These element helpers render inline without allocating a component instance or copying props.
// Component class strings: new-york-v4 registry, github.com/shadcn-ui/ui, MIT license, Copyright (c) 2023 shadcn.
//
//   components::Button({.variant = components::ButtonVariant::Outline, .on_click = save},
//                  icon("", icons::Save), "Save")
//
// The caller's extra classes are appended last and win any conflicts. Fixed variants select
// complete class strings from read-only tables, including on the first render.
#include "ui/class_literals.h"
#include "ui/tree.h"

namespace iw::ui::components {

// The direction of a separator, a button group, a tab list or a roving focus group. Unset: none
// given (a roving focus group then moves with both arrow pairs).
enum class Orientation : u8 { Unset, Horizontal, Vertical };

inline Str orientation_name(Orientation o) {
  return o == Orientation::Horizontal ? Str("horizontal") : o == Orientation::Vertical ? Str("vertical") : Str();
}

namespace detail {

// The length of a text child is data, not a different component implementation.
template<class T> constexpr T&& child_view(T&& child) { return forward<T>(child); }
template<usize N> constexpr Str child_view(const char (&text)[N]) { return {text, N - 1}; }

// base followed by extra, in the render region (cn(base, className)).
inline Str merge(Str base, Str extra) {
  if (!extra.len()) return base;
  return fmt("%.*s %.*s", (int)base.len(), base.ptr, (int)extra.len(), extra.ptr);
}

// Callbacks compare like the tree's memo compares them: the same function with the same captures
// (for the operator== of props that hold callbacks).
template<typename Sig, usize Cap> bool callbacks_equal(const Fn<Sig, Cap>& a, const Fn<Sig, Cap>& b) {
  return memcmp(&a, &b, sizeof a) == 0;
}
using ui::detail::same_view;

}  // namespace detail

}  // namespace iw::ui::components
