#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

void example(StateHandle<int> count) { count.update([](int& n) { ++n; }); }
