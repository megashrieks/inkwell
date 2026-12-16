#include "ui/testing.h"
#include "ui/components/date_picker.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;
using namespace iw::ui::testing;

void example(Screen& host) { host.mount(DatePicker, {.placeholder = "Choose a due date"}); }
