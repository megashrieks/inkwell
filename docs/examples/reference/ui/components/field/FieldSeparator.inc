#include "ui/components/button.h"
#include "ui/components/field.h"
#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldGroup({.classes = "w-full"},
      Field({}, FieldLabel({.for_id = "signin-email"}, "Email"),
            Input({.placeholder = "ana@example.com", .type = "email", .id = "signin-email"})),
      FieldSeparator({}, "Or continue with"),
      Button({.variant = ButtonVariant::Outline, .classes = "w-full"}, "Sign in with passkey"),
      FieldSeparator({}),
      FieldDescription({}, "Passkeys work on this device without a password."));
}
