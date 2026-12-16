// Graphics, text, codec and icon tests (src/gfx, src/text, src/codec, ui/icons): one translation unit
// of the tests executable (tests.cpp).
#include "test_hooks.h"
#include "test.h"
#include <stdio.h>
#include <stdlib.h>

#include "test_syntax.cpp"
#include "test_gfx.cpp"
#include "test_text.cpp"
#include "test_text_layout.cpp"
#include "test_text_bidi.cpp"
#include "test_text_block.cpp"
#include "test_text_runs.cpp"
#include "test_icons.cpp"
#include "test_codec.cpp"
#include "test_cbdt.cpp"
#include "test_color_emoji.cpp"

#include "gfx/raster.cpp"
#include "gfx/svg.cpp"
#include "gfx/stroke.cpp"
#define IW_TEST_FONT_READ() (++::iw::test_text::font_reads)
#include "text/font.cpp"
#undef IW_TEST_FONT_READ
#define IW_TEST_EMBOLDEN_STEP() (++::iw::test_text::embolden_steps)
#include "text/glyph_atlas.cpp"
#undef IW_TEST_EMBOLDEN_STEP
#include "text/fonts.cpp"
#if IW_OS_LINUX
#include "test_linux_font_discovery.cpp"  // after fonts.cpp: exercises its discovery internals
#endif
#include "text/bidi.cpp"
#define IW_TEST_SHAPE_LEVELS(levels, n) ::iw::test_text_bidi::record_levels(levels, n)
#define IW_TEST_FACE_DIRECTION_CHECK() (++::iw::test_text_bidi::face_direction_checks)
#include "text/shape.cpp"
#undef IW_TEST_FACE_DIRECTION_CHECK
#undef IW_TEST_SHAPE_LEVELS
#include "text/syntax.cpp"
#include "text/linebreak.cpp"
#include "text/text_layout.cpp"
#include "test_label_storage.cpp"  // after text_layout.cpp: reaches its internals (tlx)
#include "text/boundaries.cpp"
#include "text/text_block.cpp"
#include "codec/inflate.cpp"
#include "codec/deflate.cpp"
#include "codec/png.cpp"
#include "codec/jpeg.cpp"
#include "codec/image.cpp"
#include "ui/icons.cpp"
#include "text/native_shape.cpp"
