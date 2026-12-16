#pragma once
#include "base/str.h"

namespace iw::ui::class_literals {

template<typename T, usize N> struct LiteralArray {
  T values[N];
  constexpr const T& operator[](usize i) const { return values[i]; }
};

constexpr Str part(Str s) { return s; }
template<usize N> constexpr Str part(const char (&s)[N]) { return {s, N - 1}; }
template<typename... S> constexpr auto parts(const S&... s) {
  return LiteralArray<Str, sizeof...(S)>{{part(s)...}};
}

// Each recipe is evaluated only at compile time. Its Str points into exact-sized,
// read-only storage, never into a temporary or a first-use cache.
template<class Recipe> inline constexpr auto bytes = [] {
  constexpr auto p = Recipe{}();
  constexpr usize length = [](auto p) {
    usize n = 0;
    for (Str s : p.values) if (s.len()) n += (n != 0) + s.len();
    return n;
  }(p);
  LiteralArray<char, length + 1> out{};
  usize n = 0;
  for (Str s : p.values) {
    if (!s.len()) continue;
    if (n) out.values[n++] = ' ';
    for (usize i = 0; i < s.len(); ++i) out.values[n++] = s[i];
  }
  return out;
}();

template<class Recipe> consteval Str join(Recipe) {
  return {bytes<Recipe>.values, sizeof(bytes<Recipe>.values) - 1};
}
template<const Str&... S> inline constexpr Str joined = join([] { return parts(S...); });

template<usize... I> struct Indices {};
template<usize N, usize... I> consteval auto indices() {
  if constexpr (N == 0) return Indices<I...>{};
  else return indices<N - 1, N - 1, I...>();
}

template<usize I, class Recipe, usize... J> consteval auto row(Recipe, Indices<J...>) {
  return LiteralArray<Str, sizeof...(J)>{{join([] { return Recipe{}(I, J); })...}};
}
template<usize R, usize C, class Recipe> consteval auto table(Recipe recipe) {
  return [&]<usize... I>(Indices<I...>) {
    return LiteralArray<LiteralArray<Str, C>, R>{{row<I>(recipe, indices<C>())...}};
  }(indices<R>());
}

template<const Str& Base, auto& Variants> consteval auto variants() {
  return row<0>([](usize, usize i) { return parts(Base, Variants[i]); }, indices<IW_COUNT(Variants)>());
}
template<const Str& Base, auto& Variants, auto& Sizes, const Str&... Tail> consteval auto variants() {
  return table<IW_COUNT(Variants), IW_COUNT(Sizes)>([](usize v, usize s) {
    return parts(Base, Variants[v], Sizes[s], Tail...);
  });
}

// A constant selection folds to the literal address and immediate length rather
// than a wide load that keeps the whole table alive. Dynamic selections still
// load both fields directly, with no extra pointer indirection.
template<usize R, usize C> struct SelectableViews {
  const char* text[R][C];
  usize lengths[R][C];
  constexpr Str operator()(usize i, usize j) const { return {text[i][j], lengths[i][j]}; }
};
template<usize R, usize C, class Recipe> consteval auto selectable_table(Recipe recipe) {
  auto views = table<R, C>(recipe);
  SelectableViews<R, C> out{};
  for (usize i = 0; i < R; ++i) for (usize j = 0; j < C; ++j) {
    out.text[i][j] = views[i][j].ptr;
    out.lengths[i][j] = views[i][j].len();
  }
  return out;
}
}  // namespace iw::ui::class_literals
