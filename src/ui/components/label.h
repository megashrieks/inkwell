#pragma once
// Label: a label element naming a control, either
// by its id (htmlFor: for_id) or by wrapping it. Clicking it activates the control like browsers'
// labels (the events module's default action for a click on a label, see ui/events.h): the control
// takes the focus (a text field shows it) and is clicked (a checkbox or a switch toggles); a press
// on interactive content inside the label is that content's own. Captions inherit the surface's
// ink and leave room between wrapped lines. A disabled peer or group softens the same ink.
//
//   div("flex items-center gap-3", Checkbox({.id = "terms"}),
//          Label({.for_id = "terms"}, "Accept terms and conditions"))
//   Label({.for_id = "email", .classes = "sr-only"}, "Email")
#include "ui/components/common.h"

namespace iw::ui::components {

inline constexpr Str kLabel =
    "flex items-center gap-2 text-xs font-normal text-muted-foreground leading-none select-none "
    "peer-disabled:opacity-70 peer-disabled:cursor-not-allowed "
    "group-data-[disabled=true]:opacity-70 group-data-[disabled=true]:pointer-events-none";

struct LabelProps {
  Str for_id;   // htmlFor: the id of the control it labels (empty: the control inside it)
  Str classes;  // merged last (cn)
};

// <Label htmlFor=...>: for_id names the control it labels (empty: the control inside it).
template<typename... C> Node* Label(const LabelProps& p, C&&... children) {
  Node* n = el(Tag::Label, detail::merge(kLabel, p.classes), forward<C>(children)...)->data("slot", "label");
  if (p.for_id.len()) n->attr("for", p.for_id);
  return n;
}

}  // namespace iw::ui::components
