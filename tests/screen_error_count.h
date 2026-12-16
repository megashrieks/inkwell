#pragma once
#include "ui/testing.h"

namespace iw::test {
struct ScreenErrorCount {
  ui::testing::Screen& screen;
  Fn<void(const char*)> saved;
  u32 count = 0;
  explicit ScreenErrorCount(ui::testing::Screen& s) : screen(s), saved(s.on_error) {
    screen.on_error = [this](const char*) { ++count; };
  }
  ~ScreenErrorCount() { screen.on_error = saved; }
  ScreenErrorCount(const ScreenErrorCount&) = delete;
  ScreenErrorCount& operator=(const ScreenErrorCount&) = delete;
};
}
