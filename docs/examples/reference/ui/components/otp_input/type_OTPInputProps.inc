#include "ui/components/otp_input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto code = use_state(String("482"));
  return OTPInput({.id = "verify-code",
          .value = code.get().str(),
          .max_length = 6,
          .pattern = OTPInputPattern::Digits,
          .on_value_change = [code](Str v) { code.set(String(v)); }},
      OTPInputGroup({},
          OTPInputSlot({.index = 0}),
          OTPInputSlot({.index = 1}),
          OTPInputSlot({.index = 2})),
      OTPInputSeparator(),
      OTPInputGroup({},
          OTPInputSlot({.index = 3}),
          OTPInputSlot({.index = 4}),
          OTPInputSlot({.index = 5})));
}
