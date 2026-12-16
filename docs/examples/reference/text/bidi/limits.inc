#include "text/bidi.h"

using namespace iw;
using namespace iw::text;

bool example(u8 level) { return level != kBidiRemoved && level <= kBidiMaxDepth; }
constexpr u8 infer_direction = kBidiAuto;
