#include "text/color_run.h"

using namespace iw;
using namespace iw::text;

// "Note" in "Note: saved": one weight step bolder than the element (400 gives 700).
constexpr ColorRun example = {.from = 0, .to = 4, .weight = kRunBolder};
