# `ui/class_literals.h`

Header-only C++20 compile-time utility class string builders in `namespace iw::ui::class_literals`. Public signatures share `Str` (`base/str.h`).

While `parts` is `constexpr` (callable at runtime as well) and returns a `LiteralArray<Str, N>` without instantiating `bytes<Recipe>`, `join`, `variants`, and `joined` evaluate strictly at compile time into exact-sized, NUL-terminated `inline constexpr` read-only storage (`bytes<Recipe>`), so returned `Str` views never point into temporaries, allocate heap memory, or trigger runtime initialization caches. Empty segments are skipped without inserting extra spaces; non-empty segments are copied verbatim and separated by a single ASCII space (`' '`).

```cpp
template<typename... S> constexpr auto parts(const S&... s);
```

Packs a parameter pack of `Str` values or string literals (`const char (&)[N]`, with trailing NUL stripped by `part`) into a `constexpr LiteralArray<Str, sizeof...(S)>`. Intended as the return value of a stateless recipe lambda passed to `join` so class lists assemble cleanly without runtime string concatenation.

```cpp
template<class Recipe> consteval Str join(Recipe);
```

`consteval` function taking a default-constructible, captureless `Recipe` callable whose `Recipe{}()` returns a struct with a `.values` range of `Str` parts (such as `LiteralArray<Str, N>` from `parts(...)`, not a raw C array). Skips empty parts, concatenates non-empty segments verbatim with single ASCII spaces into exact-sized NUL-terminated static storage (`bytes<Recipe>`), and returns a `Str` view covering `length` bytes (empty `Str` with `"\0"` storage when all parts are empty).

Example (`parts.inc`):

```cpp
#include "ui/class_literals.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::class_literals;

constexpr Str title = join([] { return parts("text-sm", "font-bold"); });
```

Combines `parts` and `join` with a captureless lambda to produce `constexpr Str title = "text-sm font-bold"` backed by exact-sized read-only static storage with zero runtime formatting cost.

```cpp
template<const Str& Base, auto& Variants> consteval auto variants();
```

Two-parameter `consteval` overload `variants<Base, Variants>()` building a 1D `LiteralArray<Str, N>` (`N = IW_COUNT(Variants)`) where element `i` is `join` of `parts(Base, Variants[i])`. Both `Base` (`const Str&`) and `Variants` (`auto&` C-style `Str` array) must have static storage duration (`inline constexpr` or namespace-scope `constexpr`) so they can be bound as non-type template reference parameters.

Example (`variants.inc`):

```cpp
#include "ui/class_literals.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::class_literals;

inline constexpr Str base = "rounded";
inline constexpr Str tones[] = {"bg-primary", "bg-muted"};
constexpr auto choices = variants<base, tones>();
```

Defines `inline constexpr Str base = "rounded"` and a two-element `tones` array, then calls `variants<base, tones>()` to materialize a compile-time table containing `"rounded bg-primary"` and `"rounded bg-muted"`.

```cpp
template<const Str& Base, auto& Variants, auto& Sizes, const Str&... Tail> consteval auto variants();
```

Multi-axis `consteval` overload `variants<Base, Variants, Sizes, Tail...>()` building a 2D `LiteralArray<LiteralArray<Str, C>, R>` (`R = IW_COUNT(Variants)`, `C = IW_COUNT(Sizes)`) where `table[v][s]` joins `parts(Base, Variants[v], Sizes[s], Tail...)` with any optional trailing `const Str&` segments appended after each size. All template arguments must refer to static-storage `constexpr` objects.

Example (`variants2.inc`):

```cpp
#include "ui/class_literals.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::class_literals;

inline constexpr Str base = "rounded";
inline constexpr Str tones[] = {"bg-primary", "bg-muted"};
inline constexpr Str sizes[] = {"p-2", "p-4"};
constexpr auto choices = variants<base, tones, sizes>();
```

Builds a `2x2` compile-time matrix `choices` via `variants<base, tones, sizes>()` pairing `"rounded"` with every `(tone, size)` combination (`"rounded bg-primary p-2"` through `"rounded bg-muted p-4"`), indexable as `choices[v][s]`.

```cpp
template<const Str&... S> inline constexpr Str joined;
```

`inline constexpr Str` variable template `joined<S...>` equivalent to `join([] { return parts(S...); })`. Concatenates one or more static-storage `const Str&` constants at compile time into read-only NUL-terminated storage, skipping empty inputs and inserting single spaces between non-empty segments.

Example (`joined.inc`):

```cpp
#include "ui/class_literals.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::class_literals;

inline constexpr Str size = "text-sm";
inline constexpr Str weight = "font-bold";
constexpr Str heading = joined<size, weight>;
```

Binds `inline constexpr Str size = "text-sm"` and `weight = "font-bold"` as non-type template arguments to `joined<size, weight>`, producing `constexpr Str heading` (`"text-sm font-bold"`) directly at compile time.
