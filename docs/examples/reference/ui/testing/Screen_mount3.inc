#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

struct ChipProps { Str label; };
static Node* Chip(const ChipProps& p) { return txt("", p.label); }

void example(Screen& host) { host.mount<Chip>({"Ready"}); }
