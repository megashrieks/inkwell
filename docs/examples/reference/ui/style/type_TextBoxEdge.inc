#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

// text-box-edge-cap: a trim cuts to the cap height above and the baseline below.
bool example(const Style& s) { return s.text.text_box_edge == TextBoxEdge::Cap; }
