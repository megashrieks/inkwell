#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

const int* example(const RouteMatch& match) { return match.get<int>(); }
