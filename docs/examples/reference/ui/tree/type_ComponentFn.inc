#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

constexpr ComponentFn<int> count = +[](const int& n) { return txt("", fmt("%d", n)); };
