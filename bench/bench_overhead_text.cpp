// bench_overhead_text: the UI stack against the direct path (bench/overhead.h) on an article of wrapped paragraphs with headings, icon lists and a sidebar of links:
// the first frame, and frames of the interactions (hover, focus ring, scroll, one text change, theme, resize).
#include "overhead.h"

using namespace iw;
using namespace iw::bench;

IW_OVERHEAD_CASES(text, SceneKind::Text)
BENCH(overhead_text_focus) { overhead_interaction(b, SceneKind::Text, Interaction::Focus); }

// Implementation files last (unity build).
#include "unity_ui.inc"
#include "unity_gpu.inc"
