#pragma once
#include "gpu/gpu.h"

namespace iw::gpu {
struct SurfaceOptions;
}

namespace iw::gpu::surface_detail {

// The CPU frame is the demand signal: only warm a target the visible document actually used.
// These helpers are private to the Windows CPU-to-D3D11 surface handoff.
V2i cpu_layer_hint(Backend* cpu);
void warm_layer(D3D11Device* device, V2i size);
// D3D11Options::driver_threads for the device of a surface created with o, Auto resolved: false
// for {}, true for {.render_thread = false}.
bool use_driver_threads(const SurfaceOptions& o);

}  // namespace iw::gpu::surface_detail
