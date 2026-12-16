// bench_gpu_shadows: the GPU backends (bench/gpu_scenes.h) drawing CSS box shadows on 10k boxes: shadow-md, shadow-xl (large blur) and focus rings (no blur).
#include "gpu_scenes.h"

using namespace iw;
using namespace iw::bench;

IW_GPU_CASES(shadows_10k, GpuScene::Shadows)
IW_GPU_CASES(big_shadows_10k, GpuScene::BigShadows)
IW_GPU_CASES(rings_10k, GpuScene::Rings)

// Implementation files last (unity build).
#include "gpu/gpu.cpp"
#include "gpu/gpu_cpu.cpp"
#include "unity_base.inc"
#include "unity_gpu.inc"
