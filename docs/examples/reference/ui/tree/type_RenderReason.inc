#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

#if IW_DEBUG
u32 example(const Ui& ui) {
  u32 props = 0;
  for (const RenderEntry& e : ui.render_log()) props += e.reason == RenderReason::Props;
  return props;
}
#endif
