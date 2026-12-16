#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

Element* example(const Queries& region) { return region.get_by_role(Role::Button, "Save"); }
