#include "ui/class_literals.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::class_literals;

constexpr Str title = join([] { return parts("text-sm", "font-bold"); });
