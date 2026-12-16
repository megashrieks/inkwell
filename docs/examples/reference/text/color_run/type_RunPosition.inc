#include "text/color_run.h"

using namespace iw;
using namespace iw::text;

// The 2 in "H2O": smaller, below the baseline.
constexpr ColorRun example = {.from = 1, .to = 2, .position = RunPosition::Sub};
