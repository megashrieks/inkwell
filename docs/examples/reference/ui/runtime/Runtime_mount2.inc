#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

void example(Runtime& host) { host.mount(+[]() { return txt("", "Notes"); }); }
