// bench_overhead_gallery: the UI stack against the direct path (bench/overhead.h) on the gallery app's page (buttons, badges, a card, form controls, a 200-row scroll area):
// the first frame, and frames of the interactions (hover, focus ring, scroll, one text change, theme, resize).
#include "overhead.h"

using namespace iw;
using namespace iw::bench;

IW_OVERHEAD_CASES(gallery, SceneKind::Gallery)
BENCH(overhead_gallery_focus) { overhead_interaction(b, SceneKind::Gallery, Interaction::Focus); }

// Implementation files last (unity build).
#include "unity_ui.inc"
#include "unity_gpu.inc"
