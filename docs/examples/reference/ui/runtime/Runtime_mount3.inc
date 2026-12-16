#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

static Node* Page() { return txt("", "Notes"); }

void example(Runtime& host) { host.mount<Page>(); }
