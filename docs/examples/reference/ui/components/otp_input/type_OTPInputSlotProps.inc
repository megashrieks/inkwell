#include "ui/components/otp_input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return OTPInput({.default_value = "7319",
          .max_length = 4,
          .pattern = OTPInputPattern::Digits},
      OTPInputGroup({},
          OTPInputSlot(OTPInputSlotProps{.index = 0}),
          OTPInputSlot(OTPInputSlotProps{.index = 1}),
          OTPInputSlot(OTPInputSlotProps{.index = 2}),
          OTPInputSlot(OTPInputSlotProps{.index = 3, .invalid = true})));
}
