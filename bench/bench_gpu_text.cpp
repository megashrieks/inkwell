// bench_gpu_text: the GPU backends (bench/gpu_scenes.h) drawing a screen of text: 30k glyph quads from a gray atlas.
#include "gpu_scenes.h"

using namespace iw;
using namespace iw::bench;

IW_GPU_CASES(glyphs_30k, GpuScene::Glyphs)

// Implementation files last (unity build).
#include "gpu/gpu.cpp"
#include "gpu/gpu_cpu.cpp"
#include "unity_base.inc"
#include "unity_gpu.inc"
