#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

#if IW_DEBUG
usize example(const Ui& ui) { return ui.render_log().len; }
#endif
