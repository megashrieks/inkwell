#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

#if IW_DEBUG
i32 example(const RenderEntry& e) { return e.reason == RenderReason::Props ? e.first_diff_byte : e.hook; }
#endif
