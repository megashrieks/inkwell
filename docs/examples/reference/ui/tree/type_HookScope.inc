#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

StateHandle<int> use_count(Site site = Site()) {
  HookScope scope(site);
  return use_state(0);
}
