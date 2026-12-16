#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(Fn<bool(const BlockerArgs&)> should_block) {
  return use_blocker_if(should_block);
}
