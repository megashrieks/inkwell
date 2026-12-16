// Checked by clang -verify: typos in class string literals fail at compile time with the bad class
// and closest known name in the notes, while dynamic Str values take the run-time path.
#include "ui/tree.h"

namespace iw::ui {
constexpr Classes kValid = "flex items-center gap-2 hover:bg-accent scrollbar-hover:bg-muted typeset";

Node* ValidAndDynamic(Str dynamic_classes) {
  (void)kValid;
  return div(dynamic_classes, div(Str("intentionally-unknown-runtime-class")));
}

Node* UnknownUtility() {
  // expected-note@ui/class_check.h:* {{non-constexpr function 'unknown_class_in_literal' cannot be used in a constant expression}}
  // expected-note@ui/class_check.h:* {{in call to 'unknown_class({&"flex itmes-center"[5], 12}, &"items-center"[0])'}}
  // expected-error@+1 {{call to consteval function 'iw::ui::Classes::Classes}}
  return div("flex itmes-center");
}

Node* UnknownVariant() {
  // expected-note@ui/class_check.h:* {{non-constexpr function 'unknown_variant_in_literal' cannot be used in a constant expression}}
  // expected-note@ui/class_check.h:* {{in call to 'unknown_variant({&"hovr:bg-muted"[0], 4}, &"hover"[0])'}}
  // expected-error@+1 {{call to consteval function 'iw::ui::Classes::Classes}}
  return div("hovr:bg-muted");
}

Node* EmptyLeadingVariant() {
  // expected-note@ui/class_check.h:* {{non-constexpr function 'unknown_variant_in_literal' cannot be used in a constant expression}}
  // expected-note@ui/class_check.h:* {{in call to 'unknown_variant({&":flex"[0], 5}, nullptr)'}}
  // expected-error@+1 {{call to consteval function 'iw::ui::Classes::Classes}}
  return div(":flex");
}

Node* EmptyMiddleVariant() {
  // expected-note@ui/class_check.h:* {{non-constexpr function 'unknown_variant_in_literal' cannot be used in a constant expression}}
  // expected-note@ui/class_check.h:* {{in call to 'unknown_variant({&"hover::flex"[0], 11}, nullptr)'}}
  // expected-error@+1 {{call to consteval function 'iw::ui::Classes::Classes}}
  return div("hover::flex");
}

Node* EmptyTrailingUtility() {
  // expected-note@ui/class_check.h:* {{non-constexpr function 'unknown_class_in_literal' cannot be used in a constant expression}}
  // expected-note@ui/class_check.h:* {{in call to 'unknown_class({&"hover:"[0], 6}, nullptr)'}}
  // expected-error@+1 {{call to consteval function 'iw::ui::Classes::Classes}}
  return div("hover:");
}

Node* BareColon() {
  // expected-note@ui/class_check.h:* {{non-constexpr function 'unknown_class_in_literal' cannot be used in a constant expression}}
  // expected-note@ui/class_check.h:* {{in call to 'unknown_class({&":"[0], 1}, nullptr)'}}
  // expected-error@+1 {{call to consteval function 'iw::ui::Classes::Classes}}
  return div(":");
}
}  // namespace iw::ui
