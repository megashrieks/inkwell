#include "ui/components/field.h"
#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  static constexpr Str kEmailErrors[] = {Str("Enter an email address.")};
  static constexpr Str kPassErrors[] = {Str("Use at least 8 characters."), Str("Add one number."),
                                        Str("Use at least 8 characters.")};
  return FieldGroup({.classes = "w-full"},
      Field({.invalid = true}, FieldLabel({.for_id = "err-email"}, "Email"),
            Input({.placeholder = "ana@example.com", .type = "email", .id = "err-email", .invalid = true}),
            FieldError({.errors = Slice<const Str>{kEmailErrors, 1}})),
      Field({.invalid = true}, FieldLabel({.for_id = "err-pass"}, "Password"),
            Input({.type = "password", .id = "err-pass", .default_value = "short", .invalid = true}),
            FieldError({.errors = Slice<const Str>{kPassErrors, 3}})));
}
