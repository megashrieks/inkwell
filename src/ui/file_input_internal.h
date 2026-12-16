#pragma once
#include "ui/dom.h"

namespace iw::ui::file_input_detail {

inline bool matches(const Element* el) {
  const Attr* type = el && el->tag == Tag::Input ? find_attr(el, "type") : nullptr;
  return type && type->value == Str("file");
}

void activate(Document* doc, Element* el);
void cancel(Document* doc, Element* el = nullptr);

inline Str filename(Str path) {
  usize i = path.len();
  while (i) {
    char c = path[i - 1];
    if (c == '/') break;
#if IW_OS_WINDOWS
    if (c == '\\') break;
#endif
    i--;
  }
  return i ? sub(path, i) : path;
}

inline Str shown_value(const Element* el, Str value) {
  return matches(el) ? filename(value) : value;
}

}  // namespace iw::ui::file_input_detail
