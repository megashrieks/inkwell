#include "platform/xsettings.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  int dark = iw::platform::xsettings_dark(data, size);
  IW_CHECK(dark >= -1 && dark <= 1);
  return 0;
}

#include "platform/platform_util.cpp"
#include "base/base.cpp"
