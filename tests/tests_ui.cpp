// UI core tests: elements, utility classes and the cascade, layout, the component tree, paint and events
// (src/ui). One translation unit of the tests executable (tests.cpp).
#include "test_hooks.h"
#include "test.h"
#include <stdio.h>
#include <stdlib.h>

#include "test_ui_dom.cpp"
#include "test_ui_style.cpp"
#include "test_themes.cpp"
#include "test_ui_layout.cpp"
#include "test_ui_tree.cpp"
#include "test_ui_state_diagnostics.cpp"
#include "test_live_geometry.cpp"
#include "test_ui_paint.cpp"
#include "test_ui_events.cpp"

#include "ui/theme.cpp"
#include "ui/classes.cpp"
#include "ui/cascade.cpp"
#include "ui/layout.cpp"
#include "test_ui_layout_pool.cpp"  // private layout cache pools
#include "ui/tree.cpp"
#include "ui/paint.cpp"
#include "ui/events.cpp"
#include "ui/footprint.cpp"  // after the modules whose private types it sizes
