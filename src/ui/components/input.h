#pragma once
#include "ui/components/common.h"
#include "ui/components/numeric_attr.h"
#include "ui/overlay.h"

namespace iw::ui::components {

constexpr Str kInput =
    "rounded-none flex h-8 w-full min-w-0 border border-transparent bg-transparent px-2 py-1 text-sm text-foreground "
    "transition-colors outline-none selection:bg-selection selection:text-selection-foreground file:inline-flex "
    "file:h-7 file:border-0 file:bg-transparent file:text-sm file:font-medium file:text-foreground "
    "placeholder:text-muted-foreground hover:border-foreground/50 focus:border-foreground/50 "
    "disabled:pointer-events-none disabled:cursor-not-allowed disabled:bg-muted disabled:border-transparent "
    "disabled:text-muted-foreground aria-invalid:border-destructive aria-invalid:hover:border-destructive "
    "aria-invalid:focus:border-destructive aria-invalid:focus-visible:ring-1 aria-invalid:focus-visible:ring-destructive";

// Input and Textarea props (React's input and textarea props). Uncontrolled by default: the control
// starts from default_value and keeps what the user types; with `value` set it shows `value`, and
// on_input must store the new value (e.text) for an edit to stay:
//   Input({.value = title.get(), .on_input = [title](Event& e) { title.set(String(e.text)); }})
struct InputProps {
  Str classes;
  Str placeholder;
  Str type = "text";      // Input: text, password, email, number, search, tel, url, file
  Str id;
  Str name;
  overlay::Controlled<Str> value;  // set: controlled, the control shows it
  Str default_value;      // uncontrolled initial value
  bool disabled = false;
  bool read_only = false;
  bool invalid = false;   // aria-invalid
  u32 max_length = 0;     // maxlength in UTF-16 code units, 0: none
  // e.text in both is valid during the call only: copy it to keep it, e.g. [s](Event& e) { s.set(String(e.text)); }
  Fn<void(Event&)> on_input;   // the user changed the value: e.text is the new value
  Fn<void(Event&)> on_change;  // committed value in e.text; file: full selected path, basename shown, no event on cancel
  Fn<void(Event&)> on_text;    // typed text before it goes in (prevent_default rejects it)
};

namespace detail {
inline Node* text_control(Node* n, const InputProps& p) {
  if (p.placeholder.len()) n->placeholder(p.placeholder);
  if (p.id.len()) n->attr("id", p.id);
  if (p.name.len()) n->attr("name", p.name);
  if (p.value.set) n->value(str(p.value.value));  // the node outlives the call: copy a String value
  else if (p.default_value.len()) n->default_value(p.default_value);
  if (p.disabled) n->disabled();
  if (p.read_only) n->read_only();
  if (p.invalid) n->aria("invalid", "true");
  if (p.max_length) n->attr("maxlength", decimal_attr_value(p.max_length));
  if (p.on_input) n->on(EventType::Input, p.on_input);
  if (p.on_change) n->on(EventType::Change, p.on_change);
  if (p.on_text) n->on(EventType::Text, p.on_text);
  return n;
}
#if IW_DEBUG
// An edit can reach a set value: through the callback (a file input's is on_change), or none comes
// (read only, disabled).
inline bool takes_edits(const InputProps& p) {
  return p.on_input || (p.type == "file" && p.on_change) || p.read_only || p.disabled;
}
#endif
}  // namespace detail

// <Input>: a single line text field.
inline Node* Input(const InputProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, detail::takes_edits(p),
                                    "Input: .value with no on_input drops every edit; "
                                    "use .default_value for a starting value");
#endif
  Node* n = el(Tag::Input, detail::merge(kInput, p.classes))->data("slot", "input")->attr("type", p.type);
  return detail::text_control(n, p);
}

}  // namespace iw::ui::components
