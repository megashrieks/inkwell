#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

#if IW_DEBUG
bool example(const Screen& screen) { return screen.expect_rendered({"Counter"}); }
#endif
