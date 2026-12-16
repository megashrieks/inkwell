#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

void example(Runtime& host) { host.mount(+[](const int& i) { return txt("", fmt("%d", i)); }, 2); }
