#pragma once
#include "ui/events.h"

namespace iw::ui {

namespace input_detail {
struct Origin {
  Element* owner = nullptr;
  u64 generation = 0;  // zero: ordinary input
  u64 sequence = 0;
};
struct Dispatch {
  EventRoute watch;
  Dispatch* previous;
  Origin origin;
  Element* press_focus = nullptr;
  bool retained_caret = false;
  Dispatch(Document*, Origin);
  ~Dispatch();
};
Origin capture(Document*, const platform::Event&);
Element* eligible(Document*);
// el (not a text field) has a use_ime that is not disabled (ui/text_input.cpp).
bool seam_takes(TextInput*, const Element*);
bool current(Document*, Origin);
bool finish_result(TextInput*, Origin, const platform::Event&, bool prevented);
bool drain_results(TextInput*);
bool apply_result(TextInput*, Origin, u32 codepoint);
void reveal_retained(Document*, Element*);
Dispatch* active(Document*);
void invalidate(Document*);
inline bool password(const Element* el) {
  const Attr* a = el->tag == Tag::Input ? find_attr(el, "type") : nullptr;
  return a && a->value == Str("password");
}
}  // namespace input_detail
}  // namespace iw::ui
