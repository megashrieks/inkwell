// bench_overhead_deep: the UI stack against the direct path (bench/overhead.h) on a tree 128 levels deep:
// the first frame, and frames of the interactions (hover, scroll, one text change, theme, resize).
#include "overhead.h"

using namespace iw;
using namespace iw::bench;

IW_OVERHEAD_CASES(deep, SceneKind::Deep)

// Implementation files last (unity build).
#include "unity_ui.inc"
#include "unity_gpu.inc"
