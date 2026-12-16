#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col gap-3",
      Input({.placeholder = "name@example.com", .type = "email", .id = "email"}),
      Input({.type = "password", .default_value = "s3cr3t-key"}),
      Input({.type = "file"}),
      Input({.default_value = "not-an-email", .invalid = true}),
      Input({.default_value = "Archived workspace", .disabled = true}));
}

