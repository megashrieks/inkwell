Header-only C++20 compile-time utility class string builders in `namespace iw::ui::class_literals`. Public signatures share `Str` (`base/str.h`).

While `parts` is `constexpr` (callable at runtime as well) and returns a `LiteralArray<Str, N>` without instantiating `bytes<Recipe>`, `join`, `variants`, and `joined` evaluate strictly at compile time into exact-sized, NUL-terminated `inline constexpr` read-only storage (`bytes<Recipe>`), so returned `Str` views never point into temporaries, allocate heap memory, or trigger runtime initialization caches. Empty segments are skipped without inserting extra spaces; non-empty segments are copied verbatim and separated by a single ASCII space (`' '`).

## parts

Packs a parameter pack of `Str` values or string literals (`const char (&)[N]`, with trailing NUL stripped by `part`) into a `constexpr LiteralArray<Str, sizeof...(S)>`. Intended as the return value of a stateless recipe lambda passed to `join` so class lists assemble cleanly without runtime string concatenation.

## join

`consteval` function taking a default-constructible, captureless `Recipe` callable whose `Recipe{}()` returns a struct with a `.values` range of `Str` parts (such as `LiteralArray<Str, N>` from `parts(...)`, not a raw C array). Skips empty parts, concatenates non-empty segments verbatim with single ASCII spaces into exact-sized NUL-terminated static storage (`bytes<Recipe>`), and returns a `Str` view covering `length` bytes (empty `Str` with `"\0"` storage when all parts are empty).

## parts.inc

Combines `parts` and `join` with a captureless lambda to produce `constexpr Str title = "text-sm font-bold"` backed by exact-sized read-only static storage with zero runtime formatting cost.

## variants

Two-parameter `consteval` overload `variants<Base, Variants>()` building a 1D `LiteralArray<Str, N>` (`N = IW_COUNT(Variants)`) where element `i` is `join` of `parts(Base, Variants[i])`. Both `Base` (`const Str&`) and `Variants` (`auto&` C-style `Str` array) must have static storage duration (`inline constexpr` or namespace-scope `constexpr`) so they can be bound as non-type template reference parameters.

## variants.inc

Defines `inline constexpr Str base = "rounded"` and a two-element `tones` array, then calls `variants<base, tones>()` to materialize a compile-time table containing `"rounded bg-primary"` and `"rounded bg-muted"`.

## variants-1

Multi-axis `consteval` overload `variants<Base, Variants, Sizes, Tail...>()` building a 2D `LiteralArray<LiteralArray<Str, C>, R>` (`R = IW_COUNT(Variants)`, `C = IW_COUNT(Sizes)`) where `table[v][s]` joins `parts(Base, Variants[v], Sizes[s], Tail...)` with any optional trailing `const Str&` segments appended after each size. All template arguments must refer to static-storage `constexpr` objects.

## variants2.inc

Builds a `2x2` compile-time matrix `choices` via `variants<base, tones, sizes>()` pairing `"rounded"` with every `(tone, size)` combination (`"rounded bg-primary p-2"` through `"rounded bg-muted p-4"`), indexable as `choices[v][s]`.

## joined

`inline constexpr Str` variable template `joined<S...>` equivalent to `join([] { return parts(S...); })`. Concatenates one or more static-storage `const Str&` constants at compile time into read-only NUL-terminated storage, skipping empty inputs and inserting single spaces between non-empty segments.

## joined.inc

Binds `inline constexpr Str size = "text-sm"` and `weight = "font-bold"` as non-type template arguments to `joined<size, weight>`, producing `constexpr Str heading` (`"text-sm font-bold"`) directly at compile time.
