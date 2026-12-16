#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

// text-box-trim-both on a txt: no space above its first line or below its last shown line.
bool example(const Style& s) { return s.text_box_trim == TextBoxTrim::Both; }
