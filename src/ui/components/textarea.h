#pragma once
#include "ui/components/input.h"

namespace iw::ui::components {

constexpr Str kTextarea =
    "rounded-none flex min-h-16 w-full min-w-0 field-sizing-content border border-transparent bg-transparent px-2 py-1 "
    "text-sm text-foreground transition-colors outline-none selection:bg-selection selection:text-selection-foreground "
    "placeholder:text-muted-foreground hover:border-foreground/50 focus:border-foreground/50 "
    "disabled:cursor-not-allowed disabled:bg-muted disabled:border-transparent "
    "disabled:text-muted-foreground aria-invalid:border-destructive aria-invalid:hover:border-destructive "
    "aria-invalid:focus:border-destructive aria-invalid:focus-visible:ring-1 aria-invalid:focus-visible:ring-destructive";

// <Textarea>: a writing field that grows with its text from 4 rem.
inline Node* Textarea(const InputProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, detail::takes_edits(p),
                                    "Textarea: .value with no on_input drops every edit; "
                                    "use .default_value for a starting value");
#endif
  Node* n = el(Tag::TextArea, detail::merge(kTextarea, p.classes))->data("slot", "textarea");
  return detail::text_control(n, p);
}

}  // namespace iw::ui::components
