#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

void example() { Callback ready = [] { log_info("Ready"); }; use_timeout(ready, 50); }
