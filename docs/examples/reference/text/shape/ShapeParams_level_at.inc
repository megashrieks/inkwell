#include "text/shape.h"

using namespace iw;
using namespace iw::text;

bool example(const ShapeParams& params, u32 index) { return params.level_at(index) & 1; }
