// bench_overhead_list: the UI stack against the direct path (bench/overhead.h) on 10k rows in a scroll container:
// the first frame, and frames of the interactions (hover, scroll, one text change, theme, resize).
#include "overhead.h"

using namespace iw;
using namespace iw::bench;

IW_OVERHEAD_CASES(list, SceneKind::List)

// Implementation files last (unity build).
#include "unity_ui.inc"
#include "unity_gpu.inc"
