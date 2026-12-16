#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

void example() { EffectFn mounted = [] { log_info("Mounted"); }; use_effect(mounted); }
