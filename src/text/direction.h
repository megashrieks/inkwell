#pragma once
#include "base/core.h"

namespace iw::text {
// Paragraph base direction. Auto uses the first strong character, or Ltr if none exists.
enum class Direction : u8 { Ltr, Rtl, Auto };
}  // namespace iw::text
