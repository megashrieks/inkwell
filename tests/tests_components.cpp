// inkwell ui component tests (src/ui/components) and the virtual list. One translation unit of the tests
// executable (tests.cpp).
#include "test_hooks.h"
#include "test.h"
#include <stdio.h>
#include <stdlib.h>
// The slider tests capture stderr through a pipe.
#if IW_OS_WINDOWS
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

#include "test_code_block.cpp"
#include "test_ui_toaster.cpp"
#include "test_ui_progress.cpp"
#include "test_ui_shimmer.cpp"
#include "test_ui_overlay.cpp"
#include "test_ui_a11y.cpp"
#include "test_ui_calendar_activation.cpp"
#include "test_ui_calendar.cpp"
#include "test_calendar_equality.cpp"
#include "test_consumer_examples.cpp"
#include "test_ui_calendar_pointer_focus.cpp"
#include "test_ui_date_picker.cpp"
#include "test_ui_date_picker_reopen.cpp"
#include "test_ui_virtual_list.cpp"
#include "test_ui_titlebar.cpp"
#include "test_text_input.cpp"
#include "test_ui_rtl.cpp"
#include "test_ui_dialog.cpp"
#include "test_ui_drawer.cpp"
#include "test_ui_popover.cpp"
#include "test_ui_menu.cpp"
#include "test_ui_command_dialog_session.cpp"
#include "test_ui_command.cpp"
#include "test_ui_command_scale.cpp"
#include "test_ui_theme_picker.cpp"
#include "test_ui_select.cpp"
#include "test_ui_multi_select.cpp"
#include "test_ui_nav.cpp"
#include "test_ui_controls.cpp"
#include "test_ui_callout.cpp"
#include "test_ui_table.cpp"
#include "test_ui_data_table.cpp"
#include "test_images.cpp"
#include "test_color_glyph_page.cpp"  // after test_images.cpp: uses its ImageTestBackend
#include "test_colr_rgba_page.cpp"
#include "test_sbix.cpp"
#include "test_sbix_png.cpp"
#include "test_sbix_cpu.cpp"
#include "test_ui_fields.cpp"
#include "test_ui_avatar.cpp"
#include "test_ui_attachment.cpp"
#include "test_ui_aspect_ratio.cpp"
#include "test_ui_scroll_area.cpp"
#include "test_ui_carousel.cpp"
#include "test_ui_questionnaire.cpp"
#include "test_ui_slider.cpp"
#include "test_ui_charts.cpp"
#include "test_ui_range_slider.cpp"
#include "test_ui_resizable.cpp"

#include "ui/virtual_list.cpp"
#include "test_ui_virtual_list_heights.cpp"  // internals (vl::Heights): after the implementation
#include "test_class_literals.cpp"  // the virtual table's internal class tables
