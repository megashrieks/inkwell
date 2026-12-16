#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

void example(Screen& host) { host.mount(+[]() { return txt("", "Notes"); }); }
