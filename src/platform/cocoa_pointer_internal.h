#pragma once
#include "platform/platform.h"

namespace iw::platform::cocoa_detail {

struct ButtonGesture {
  MouseButton primary = MouseButton::Left;

  MouseButton translate(MouseButton physical, bool down, u8 mods) {
    if (physical != MouseButton::Left) return physical;
    // Choose once: releasing or pressing Control mid-gesture cannot change which button is up.
    if (down) primary = (mods & ModCtrl) ? MouseButton::Right : MouseButton::Left;
    MouseButton logical = primary;
    if (!down) primary = MouseButton::Left;
    return logical;
  }
};

}  // namespace iw::platform::cocoa_detail
