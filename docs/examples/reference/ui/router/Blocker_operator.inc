#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

// A Blocker changes when it blocks a navigation or lets it go.
bool example(const Blocker& before, const Blocker& now) { return before == now; }
