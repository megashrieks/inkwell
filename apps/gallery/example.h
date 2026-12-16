#pragma once
#include "section.h"

namespace gallery {

constexpr Str kExampleList = "flex flex-col gap-10";

inline Node* example(Str title, Node* content) {
  return div("flex flex-col items-start gap-2",
                el(Tag::H3, "text-sm font-medium text-muted-foreground", title), content);
}

template<typename... C> Node* styled_label(Str for_id, Str classes, C&&... children) {
  return Label(LabelProps{.for_id = for_id, .classes = classes}, forward<C>(children)...);
}

}  // namespace gallery
