#pragma once
// Example grids: boxes showing what classes do, each with its class string and a link that opens
// it in the class editor.
#include "class_editor.h"

namespace playground {

// The stage of effect examples (a muted area the box sits on).
constexpr Str kEffectStage = "flex h-28 items-center justify-center rounded-lg bg-muted/40 p-4";

// One example: the stage (ex.parent, or the default stage) holding an element with ex.target and
// its content, the classes under it, and a link to the class editor with the example loaded.
inline Node* example_cell(const ClassExample& ex, u32 key) {
  return div(kExampleCell,
                div(ex.parent.len() ? ex.parent : kExampleStage, div(ex.target, example_content(ex.content))),
                div("flex items-center justify-between gap-2", txt(kExampleLabel, ex.name.len() ? ex.name : ex.target),
                       Link({.to = "/classes", .classes = "shrink-0 text-xs text-primary-text underline-offset-4 hover:underline",
                                 .state = (u64)(uintptr_t)&ex},
                            "Edit"))
                    ->attr("title", ex.target))
      ->key(key);
}

template<usize N> Node* example_grid(const ClassExample (&items)[N], Str grid = "grid gap-6 sm:grid-cols-2 lg:grid-cols-3") {
  return div(grid, map(Slice<const ClassExample>(items, N), [&](const ClassExample& ex, u32 i) { return example_cell(ex, i); }));
}

}  // namespace playground
