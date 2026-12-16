#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

#if IW_DEBUG
void example(Ui& ui) { ui.set_render_logging(true, RenderLogOptions{.highlight_updates = true}); }
#endif
