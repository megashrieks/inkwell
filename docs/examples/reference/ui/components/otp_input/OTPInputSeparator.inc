#include "ui/components/otp_input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return OTPInput({.default_value = "318492",
          .max_length = 6,
          .pattern = OTPInputPattern::Digits},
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
