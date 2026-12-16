#pragma once
// Direction: DirectionProvider and use_direction, the reading direction the components of a subtree
// work in. The provider shares it with the components below: what they render in the top layer
// (anchored content: popovers, menus, selects, tooltips) takes it as its dir attribute, since the
// top layer does not inherit the direction of its trigger. Boxes and text in the tree follow the
// dir attribute, so put dir="rtl" on an element above the content too (or on the root). Arrow
// keys of rows (tabs, toggle and radio groups, menubars, submenus, sliders, calendars) follow the
// direction of their element.
//
//   DirectionProvider({.direction = Direction::Rtl}, div("...", ...)->attr("dir", "rtl"))
//   Direction d = use_direction();  // in a component below
#include "ui/components/common.h"
#include "ui/overlay.h"

namespace iw::ui::components {

struct DirectionProviderProps {
  Direction direction = Direction::Ltr;
};

// <DirectionProvider direction="rtl">: what use_direction and anchored content read below.
template<typename... C> Node* DirectionProvider(const DirectionProviderProps& p, C&&... children) {
  return provide(kDirectionContext, (u8)(1 + (u8)p.direction), forward<C>(children)...);
}

// The direction of the nearest provider above (left to right without one).
inline Direction use_direction(Site site = Site()) {
  u8 v = use_context(kDirectionContext, site);
  return v ? (Direction)(v - 1) : Direction::Ltr;
}

}  // namespace iw::ui::components