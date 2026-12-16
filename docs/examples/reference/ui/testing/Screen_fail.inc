#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

void example(Screen& screen, int count) { if (count < 0) screen.fail("Negative count: %d", count); }
