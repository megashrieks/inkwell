#pragma once
#include "gpu/gpu.h"

namespace iw::gpu::detail {
u16 store_contour(DrawList& dl, Rect box, const CornerRadii& radii, const gfx::Xform& transform, u16 parent);
}
