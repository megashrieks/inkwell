// UI runtime tests: the runtime and testing Screen, router, animation, gestures, sidebar (src/ui). One
// translation unit of the tests executable (tests.cpp).
#include "test_hooks.h"
#include "test.h"
#include <stdio.h>
#include <stdlib.h>

#include "test_ui_runtime.cpp"
#include "test_ui_thread.cpp"
#include "test_ui_screen.cpp"
#include "test_static_selection.cpp"
#include "test_ui_router.cpp"
#include "test_ui_anim.cpp"
#include "test_ui_sidebar.cpp"
#include "test_ui_gesture.cpp"
#include "test_ui_scroll_snap.cpp"

#include "ui/testing.cpp"
#include "ui/overlay.cpp"
#include "ui/anim.cpp"
#include "ui/gesture.cpp"
#include "ui/runtime.cpp"
#include "ui/window.cpp"
#include "ui/a11y.cpp"
#include "ui/router.cpp"
#include "ui/text_edit.cpp"
#include "ui/text_input.cpp"
#include "ui/static_selection.cpp"
#include "ui/app_window.cpp"
