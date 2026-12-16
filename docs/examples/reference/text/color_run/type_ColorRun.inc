#include "text/color_run.h"

using namespace iw;
using namespace iw::text;

// "Use printf for H2O, not the old deadline": the code font, a subscript, bold, and a gray line
// through "old deadline". Pass the array as a Slice<const ColorRun> to txt or text_layout_set.
constexpr ColorRun example[] = {
    {.from = 4, .to = 10, .family = RunFamily::Mono},
    {.from = 16, .to = 17, .position = RunPosition::Sub},
    {.from = 20, .to = 23, .weight = 700},
    {.from = 28, .to = 40, .light = rgb(0x808080), .strike = 1},
};
