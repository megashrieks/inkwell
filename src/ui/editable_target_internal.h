#pragma once
#include "ui/dom.h"

namespace iw::ui::editable_detail {

enum class Setting : u8 { Inherit, Editable, ReadOnly };

inline Setting setting(const Element* e) {
#ifdef IW_TEST_EDITABILITY_VISIT
  IW_TEST_EDITABILITY_VISIT();
#endif
  if (e->tag == Tag::Input || e->tag == Tag::TextArea) return Setting::Editable;
  if (const Attr* a = find_attr(e, "contenteditable"))
    return a->value == "false" ? Setting::ReadOnly : Setting::Editable;
  return Setting::Inherit;
}

inline bool editable_target(const Element* e) {
  for (; e; e = e->parent) {
    Setting s = setting(e);
    if (s != Setting::Inherit) return s == Setting::Editable;
  }
  return false;
}

}  // namespace iw::ui::editable_detail
