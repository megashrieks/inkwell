#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(Controlled<bool> value) { return use_controllable_state(value, false); }

// Str: the component keeps its own copy, so the default may be a transient string.
auto example_str(Controlled<Str> value) { return use_controllable_state(value, Str("general")); }
