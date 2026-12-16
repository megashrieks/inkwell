// bench_gpu_quads: the GPU backends (bench/gpu_scenes.h) drawing rounded rects with borders (10k), the same turned by transforms (10k), and 100k small translucent rounded rects.
#include "gpu_scenes.h"

using namespace iw;
using namespace iw::bench;

IW_GPU_CASES(rects_10k, GpuScene::Rects)
IW_GPU_CASES(turned_rects_10k, GpuScene::TurnedRects)
IW_GPU_CASES(small_rects_100k, GpuScene::SmallRects)

// Implementation files last (unity build).
#include "gpu/gpu.cpp"
#include "gpu/gpu_cpu.cpp"
#include "unity_base.inc"
#include "unity_gpu.inc"
